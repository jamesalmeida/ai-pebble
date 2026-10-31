import AVFoundation
import Foundation
import Observation

/// Plays a favorite's re-TTS WAV (`favoriteReplay:replay`), even with the
/// ring/silent switch on.
@MainActor
@Observable
final class ReplayPlayer {
    static let shared = ReplayPlayer()
    private(set) var playingId: String?
    private(set) var loadingId: String?
    @ObservationIgnored private var player: AVAudioPlayer?

    func play(_ messageId: String, using session: AppSession) async {
        if playingId == messageId {
            stop()
            return
        }
        stop()
        loadingId = messageId
        defer { loadingId = nil }
        do {
            let wav: ConvexBytes = try await session.client.action(
                "favoriteReplay:replay", with: ["messageId": messageId]
            )
            try AVAudioSession.sharedInstance().setCategory(.playback)
            try AVAudioSession.sharedInstance().setActive(true)
            let p = try AVAudioPlayer(data: wav.data)
            player = p
            playingId = messageId
            p.play()
            let id = messageId
            Task { [weak self] in
                try? await Task.sleep(for: .seconds(p.duration + 0.2))
                if self?.playingId == id { self?.playingId = nil }
            }
        } catch {
            playingId = nil
        }
    }

    func stop() {
        player?.stop()
        player = nil
        playingId = nil
    }
}
