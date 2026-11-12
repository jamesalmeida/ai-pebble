import Foundation

/// The `/v1/utter` reply format the puck reads (`application/x-pebble-utter-v1`):
/// frames of `[u8 type][u32 big-endian length][payload]`. See `web/convex/utterStream.ts`.
enum UtterFrameType: UInt8 {
    case meta = 1, userTranscript = 2, replyDelta = 3, audio = 4, end = 5, error = 6
}

struct UtterFrame: Equatable {
    let type: UInt8
    let payload: Data
}

/// Incremental frame parser: feed it network chunks of any size.
struct UtterFrameParser {
    /// Larger than any real frame (AUDIO is at most 4 KB); anything bigger
    /// means the bytes are not this format.
    static let maxPayload = 1 << 20

    enum Failure: Error { case oversized }

    private var buffer = Data()
    private var offset = 0

    mutating func push(_ chunk: Data) throws -> [UtterFrame] {
        buffer.append(chunk)
        var frames: [UtterFrame] = []
        while buffer.count - offset >= 5 {
            let base = buffer.startIndex + offset
            let length = Int(buffer[base + 1]) << 24 | Int(buffer[base + 2]) << 16
                | Int(buffer[base + 3]) << 8 | Int(buffer[base + 4])
            guard length <= Self.maxPayload else { throw Failure.oversized }
            guard buffer.count - offset >= 5 + length else { break }
            frames.append(UtterFrame(type: buffer[base], payload: Data(buffer[(base + 5)..<(base + 5 + length)])))
            offset += 5 + length
        }
        if offset > 64 * 1024 {
            buffer.removeSubrange(buffer.startIndex..<(buffer.startIndex + offset))
            offset = 0
        }
        return frames
    }
}

/// 16 kHz mono PCM16 WAV, as the puck uploads (before its ADPCM step).
enum WavFile {
    static func pcm16(_ samples: Data, sampleRate: UInt32 = 16_000) -> Data {
        var d = Data()
        func put32(_ v: UInt32) { withUnsafeBytes(of: v.littleEndian) { d.append(contentsOf: $0) } }
        func put16(_ v: UInt16) { withUnsafeBytes(of: v.littleEndian) { d.append(contentsOf: $0) } }
        d.append(contentsOf: Array("RIFF".utf8)); put32(36 + UInt32(samples.count))
        d.append(contentsOf: Array("WAVE".utf8))
        d.append(contentsOf: Array("fmt ".utf8)); put32(16); put16(1); put16(1)
        put32(sampleRate); put32(sampleRate * 2); put16(2); put16(16)
        d.append(contentsOf: Array("data".utf8)); put32(UInt32(samples.count))
        d.append(samples)
        return d
    }
}

/// Streams one HTTP response body as it arrives (URLSession's async bytes API
/// yields one byte at a time, which is slow for a minute of audio).
final class StreamingRequest: NSObject, URLSessionDataDelegate, @unchecked Sendable {
    enum Event {
        case response(HTTPURLResponse)
        case data(Data)
    }

    private var continuation: AsyncThrowingStream<Event, Error>.Continuation?
    private var session: URLSession?

    func start(_ request: URLRequest, body: Data) -> AsyncThrowingStream<Event, Error> {
        AsyncThrowingStream { continuation in
            self.continuation = continuation
            let session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)
            self.session = session
            session.uploadTask(with: request, from: body).resume()
            continuation.onTermination = { [weak self] _ in self?.cancel() }
        }
    }

    func cancel() {
        session?.invalidateAndCancel()
        session = nil
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive response: URLResponse,
                    completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
        if let http = response as? HTTPURLResponse { continuation?.yield(.response(http)) }
        completionHandler(.allow)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        continuation?.yield(.data(data))
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        if let error { continuation?.finish(throwing: error) } else { continuation?.finish() }
        continuation = nil
        session.finishTasksAndInvalidate()
    }
}
