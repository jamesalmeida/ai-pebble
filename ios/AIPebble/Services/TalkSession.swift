import Accelerate
import AVFoundation
import Foundation
import Observation
import os

/// Loudness shared between the audio threads and the orb's frame loop.
final class LevelMeter: @unchecked Sendable {
    private let lock = OSAllocatedUnfairLock(initialState: Float(0))
    var level: Float {
        get { lock.withLock { $0 } }
        set { lock.withLock { $0 = newValue } }
    }
}

/// Recorded 16 kHz PCM16, appended from the microphone tap.
final class CaptureBuffer: @unchecked Sendable {
    static let maxBytes = 16_000 * 2 * 60
    private let lock = OSAllocatedUnfairLock(initialState: Data())
    func reset() { lock.withLock { $0 = Data() } }
    func append(_ data: Data) { lock.withLock { if $0.count < Self.maxBytes { $0.append(data) } } }
    var data: Data { lock.withLock { $0 } }
}

/// Hold to talk in the app, as the selected pebble: same `/v1/utter` turn
/// (via `/v1/app/utter`), same thread, memories, names and voice. The puck's
/// faces map to `phase`: idle → listening (holding) → thinking → talking.
@MainActor
@Observable
final class TalkSession {
    enum Phase: Equatable { case idle, listening, thinking, talking }

    private(set) var phase: Phase = .idle
    /// The friend's reply, growing as it streams in (the kid's own words are
    /// not shown, same as on the puck).
    private(set) var reply = ""
    /// A short line for refusals and failures.
    private(set) var notice: String?
    /// When set, the next question starts a new conversation (`X-Thread: new`).
    var startNew = false

    /// Microphone loudness while listening; speaker loudness while talking.
    @ObservationIgnored let micMeter = LevelMeter()
    @ObservationIgnored let speakerMeter = LevelMeter()

    /// What the orb should follow right now (0…1). Cheap; read every frame.
    func voiceLevel() -> Float {
        switch phase {
        case .listening: micMeter.level
        case .talking: speakerMeter.level
        default: 0
        }
    }
    @ObservationIgnored private let session: AppSession
    @ObservationIgnored private let engine = AVAudioEngine()
    @ObservationIgnored private let player = AVAudioPlayerNode()
    @ObservationIgnored private let capture = CaptureBuffer()
    @ObservationIgnored private var pressedAt: Date?
    @ObservationIgnored private var turn: Task<Void, Never>?
    @ObservationIgnored private var request: StreamingRequest?
    @ObservationIgnored private var engineReady = false
    @ObservationIgnored private var outputTap = false
    /// Buffers scheduled on the player that haven't finished playing.
    @ObservationIgnored private var pendingBuffers = 0
    @ObservationIgnored private var streamEnded = false
    @ObservationIgnored private var playing = false
    @ObservationIgnored private var queuedBytes = 0

    nonisolated(unsafe) private static let playFormat = AVAudioFormat(commonFormat: .pcmFormatFloat32, sampleRate: 16_000,
                                                  channels: 1, interleaved: false)!
    nonisolated(unsafe) private static let captureFormat = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 16_000,
                                                     channels: 1, interleaved: true)!
    /// Shorter than this is a tap, not a question (the puck's TAP_MS).
    private static let minHold: TimeInterval = 0.28
    /// Start speaking once ~100 ms is buffered, as the puck does.
    private static let prebufferBytes = 3200

    private static let log = Logger(subsystem: "com.gsv.aipebble", category: "talk")

    init(session: AppSession) {
        self.session = session
        engine.attach(player)
        engine.connect(player, to: engine.mainMixerNode, format: Self.playFormat)
    }

    // MARK: Hold to talk

    /// Finger down. While a turn is in flight this cancels it instead (like
    /// pressing BOOT on the puck while it's thinking).
    func press() {
        switch phase {
        case .thinking, .talking:
            cancel()
            return
        case .listening:
            return
        case .idle:
            break
        }
        notice = nil
        pressedAt = .now
        phase = .listening
        Task { await startListening() }
    }

    /// Finger up: send what was recorded.
    func release(pebbleId: String?) {
        guard phase == .listening else { return }
        stopListening()
        let held = pressedAt.map { Date.now.timeIntervalSince($0) } ?? 0
        let pcm = capture.data
        guard held >= Self.minHold, pcm.count >= 16_000 / 2 else {
            phase = .idle
            notice = "Hold the button while you talk."
            return
        }
        guard let pebbleId else {
            phase = .idle
            notice = "Add a pebble first."
            return
        }
        phase = .thinking
        reply = ""
        let wav = WavFile.pcm16(pcm)
        let newThread = startNew
        turn = Task { await send(wav, pebbleId: pebbleId, newThread: newThread) }
    }

    func cancel() {
        turn?.cancel()
        turn = nil
        request?.cancel()
        request = nil
        stopListening()
        player.stop()
        resetPlayback()
        micMeter.level = 0; speakerMeter.level = 0
        phase = .idle
    }

    /// Leaving the Talk screen: stop everything and release the microphone.
    func suspend() {
        cancel()
        if engine.isRunning { engine.stop() }
        try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
    }

    // MARK: Audio

    private func prepareEngine() throws {
        let audio = AVAudioSession.sharedInstance()
        try audio.setCategory(.playAndRecord, mode: .default, options: [.defaultToSpeaker, .allowBluetoothA2DP])
        try audio.setActive(true)
        if !outputTap {
            // The orb follows what is actually coming out of the speaker.
            engine.mainMixerNode.installTap(onBus: 0, bufferSize: 1024, format: nil,
                                            block: Self.levelTap(speakerMeter))
            outputTap = true
        }
        if !engine.isRunning {
            // Touch the input before starting so the microphone is part of
            // the graph; adding it to a running engine fails on some routes.
            _ = engine.inputNode
            engine.prepare()
            try engine.start()
        }
        engineReady = true
    }

    private func startListening() async {
        guard await AVAudioApplication.requestRecordPermission() else {
            phase = .idle
            notice = "Microphone access is off. Turn it on in Settings → AI Pebble."
            return
        }
        guard phase == .listening else { return }
        do {
            try prepareEngine()
            let input = engine.inputNode
            let inFormat = input.outputFormat(forBus: 0)
            guard inFormat.sampleRate > 0,
                  let converter = AVAudioConverter(from: inFormat, to: Self.captureFormat) else {
                throw CocoaError(.featureUnsupported)
            }
            capture.reset()
            input.removeTap(onBus: 0)
            input.installTap(onBus: 0, bufferSize: 2048, format: inFormat,
                             block: Self.captureTap(converter: converter, capture: capture, meter: micMeter))
            // Released before the microphone came up.
            if phase != .listening { stopListening() }
        } catch {
            Self.log.error("microphone start failed: \(String(describing: error), privacy: .public)")
            stopListening()
            phase = .idle
            notice = "Couldn't start the microphone."
        }
    }

    private func stopListening() {
        if engineReady { engine.inputNode.removeTap(onBus: 0) }
        micMeter.level = 0; speakerMeter.level = 0
    }

    private func resetPlayback() {
        pendingBuffers = 0
        streamEnded = false
        playing = false
        queuedBytes = 0
    }

    private func schedule(pcm: Data) {
        let frames = pcm.count / 2
        guard frames > 0, let buffer = AVAudioPCMBuffer(pcmFormat: Self.playFormat,
                                                        frameCapacity: AVAudioFrameCount(frames)) else { return }
        buffer.frameLength = AVAudioFrameCount(frames)
        let out = buffer.floatChannelData![0]
        pcm.withUnsafeBytes { raw in
            let samples = raw.bindMemory(to: Int16.self)
            for i in 0..<frames { out[i] = Float(Int16(littleEndian: samples[i])) / 32768 }
        }
        pendingBuffers += 1
        queuedBytes += pcm.count
        player.scheduleBuffer(buffer, completionCallbackType: .dataPlayedBack,
                              completionHandler: Self.playedBack { [weak self] in self?.bufferFinished() })
        if !playing, queuedBytes >= Self.prebufferBytes {
            startPlaying()
        }
    }

    private func startPlaying() {
        guard !playing else { return }
        playing = true
        if !engine.isRunning { try? engine.start() }
        player.play()
        if phase == .thinking { phase = .talking }
    }

    private func bufferFinished() {
        guard pendingBuffers > 0 else { return }
        pendingBuffers -= 1
        finishIfDone()
    }

    private func finishIfDone() {
        guard streamEnded, pendingBuffers == 0, phase == .thinking || phase == .talking else { return }
        player.stop()
        resetPlayback()
        micMeter.level = 0; speakerMeter.level = 0
        phase = .idle
        turn = nil
    }

    // Audio-thread callbacks. Built outside the main actor so they never
    // inherit its isolation (they run on Core Audio's threads).

    nonisolated private static func rms(_ buffer: AVAudioPCMBuffer) -> Float? {
        guard let ch = buffer.floatChannelData?[0], buffer.frameLength > 0 else { return nil }
        var value: Float = 0
        vDSP_rmsqv(ch, 1, &value, vDSP_Length(buffer.frameLength))
        return value
    }

    nonisolated private static func levelTap(_ meter: LevelMeter) -> AVAudioNodeTapBlock {
        { buffer, _ in
            if let value = rms(buffer) { meter.level = VoiceLevel.fromRMS(value) }
        }
    }

    nonisolated private static func captureTap(converter: AVAudioConverter, capture: CaptureBuffer,
                                               meter: LevelMeter) -> AVAudioNodeTapBlock {
        let outFormat = captureFormat
        return { buffer, _ in
            if let value = rms(buffer) { meter.level = VoiceLevel.fromRMS(value) }
            let ratio = outFormat.sampleRate / buffer.format.sampleRate
            let capacity = AVAudioFrameCount(Double(buffer.frameLength) * ratio) + 32
            guard let out = AVAudioPCMBuffer(pcmFormat: outFormat, frameCapacity: capacity) else { return }
            var given = false
            var error: NSError?
            converter.convert(to: out, error: &error) { _, status in
                if given { status.pointee = .noDataNow; return nil }
                given = true
                status.pointee = .haveData
                return buffer
            }
            if error == nil, out.frameLength > 0, let samples = out.int16ChannelData?[0] {
                capture.append(Data(bytes: samples, count: Int(out.frameLength) * 2))
            }
        }
    }

    nonisolated private static func playedBack(
        _ done: @escaping @MainActor @Sendable () -> Void
    ) -> AVAudioPlayerNodeCompletionHandler {
        { _ in Task { @MainActor in done() } }
    }

    // MARK: Network

    private func send(_ wav: Data, pebbleId: String, newThread: Bool) async {
        resetPlayback()
        if !engineReady { try? prepareEngine() }
        for attempt in 0..<2 {
            do {
                let token = try await session.auth.bearerToken(forceRefresh: attempt > 0)
                let outcome = try await stream(wav, token: token, pebbleId: pebbleId, newThread: newThread)
                if outcome == .unauthorized, attempt == 0 { continue }
                if outcome == .unauthorized { fail("Please sign in again.") }
                return
            } catch is CancellationError {
                return
            } catch is PebbleAuthError {
                fail("Please sign in again.")
                return
            } catch {
                if Task.isCancelled { return }
                fail("Couldn't reach the pebble's server. Try again.")
                return
            }
        }
    }

    private enum Outcome { case done, unauthorized }

    private func stream(_ wav: Data, token: String, pebbleId: String, newThread: Bool) async throws -> Outcome {
        var req = URLRequest(url: ConvexConfig.siteURL.appending(path: "v1/app/utter"))
        req.httpMethod = "POST"
        req.timeoutInterval = 30
        req.setValue("Bearer \(token)", forHTTPHeaderField: "Authorization")
        req.setValue("audio/wav", forHTTPHeaderField: "Content-Type")
        req.setValue(pebbleId, forHTTPHeaderField: "X-Pebble-Device")
        req.setValue("1", forHTTPHeaderField: "X-Pebble-Stream")
        req.setValue(newThread ? "new" : "continue", forHTTPHeaderField: "X-Thread")

        let streaming = StreamingRequest()
        request = streaming
        var parser = UtterFrameParser()
        var status = 0
        var refused: String?
        var errorBody = Data()
        for try await event in streaming.start(req, body: wav) {
            try Task.checkCancellation()
            switch event {
            case .response(let http):
                status = http.statusCode
                refused = http.value(forHTTPHeaderField: "X-Pebble-Refused")
            case .data(let chunk):
                guard status == 200 else {
                    errorBody.append(chunk)
                    continue
                }
                for frame in try parser.push(chunk) where handle(frame) == false {
                    request = nil
                    return .done
                }
            }
        }
        try Task.checkCancellation()
        request = nil
        switch status {
        case 200:
            // Body ended without END or ERROR.
            if !streamEnded { fail("The reply was cut off. Try again.") }
        case 401: return .unauthorized
        case 404: fail("This pebble isn't on your account anymore.")
        case 423:
            fail(refused == "quiet"
                 ? "It's quiet hours for this pebble."
                 : "This pebble is paused. A parent can unpause it in Settings.")
        default:
            let text = String(data: errorBody, encoding: .utf8) ?? ""
            fail(text.isEmpty ? "Something went wrong (\(status))." : "Something went wrong: \(text)")
        }
        return .done
    }

    /// Returns false once the turn is over (END or ERROR).
    private func handle(_ frame: UtterFrame) -> Bool {
        switch UtterFrameType(rawValue: frame.type) {
        case .audio:
            schedule(pcm: frame.payload)
        case .replyDelta:
            reply += String(decoding: frame.payload, as: UTF8.self)
        case .end:
            if let json = try? JSONSerialization.jsonObject(with: frame.payload) as? [String: Any],
               let text = json["reply"] as? String, !text.isEmpty {
                reply = text
            }
            startNew = false
            streamEnded = true
            startPlaying()
            finishIfDone()
            return false
        case .error:
            let json = try? JSONSerialization.jsonObject(with: frame.payload) as? [String: Any]
            fail((json?["message"] as? String).map { "Sorry, that didn't work: \($0)" } ?? "Sorry, that didn't work.")
            return false
        case .meta, .userTranscript, .none:
            break
        }
        return true
    }

    private func fail(_ message: String) {
        player.stop()
        resetPlayback()
        micMeter.level = 0; speakerMeter.level = 0
        notice = message
        phase = .idle
        turn = nil
        request = nil
    }
}
