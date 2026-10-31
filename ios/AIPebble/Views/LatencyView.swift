import SwiftUI

/// Admin latency log (#89): device (release → ear) and server (first byte)
/// samples, paired by turn.
struct LatencyView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var samples: [LatencySample]?

    private struct Turn: Identifiable {
        let id: String
        var date: Double
        var device: Double?
        var server: Double?
        var engine: String?
        var firmware: Double?
    }

    private var turns: [Turn] {
        var byId: [String: Turn] = [:]
        for s in samples ?? [] {
            let key = s.turnId ?? s.id
            var t = byId[key] ?? Turn(id: key, date: s.createdAt)
            t.date = max(t.date, s.createdAt)
            if s.source == "device" { t.device = s.tFirstAudioMs } else { t.server = s.tFirstAudioMs }
            t.engine = t.engine ?? s.voiceEngine
            t.firmware = t.firmware ?? s.firmwareVersion
            byId[key] = t
        }
        return byId.values.sorted { $0.date > $1.date }
    }

    var body: some View {
        List {
            if samples == nil {
                ProgressView()
            } else if turns.isEmpty {
                Text("No samples yet. Turn on the response timer and ask the pebble something.")
                    .foregroundStyle(.secondary)
            }
            ForEach(turns) { t in
                VStack(alignment: .leading, spacing: 4) {
                    Text(Date(timeIntervalSince1970: t.date / 1000).formatted(date: .abbreviated, time: .standard))
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    HStack {
                        metric("To ear", t.device)
                        metric("Server", t.server)
                    }
                    Text([t.engine, t.firmware.map { "fw \(Int($0))" }].compactMap { $0 }.joined(separator: " · "))
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
            }
        }
        .navigationTitle("Latency log")
        .task(id: pebble.id) {
            for await value in session.feed("latency:listRecent", ["deviceId": pebble.id], as: [LatencySample].self) {
                samples = value
            }
        }
    }

    private func metric(_ label: String, _ ms: Double?) -> some View {
        VStack(alignment: .leading) {
            Text(label).font(.caption).foregroundStyle(.secondary)
            Text(ms.map { String(format: "%.2f s", $0 / 1000) } ?? "—").font(.body.monospacedDigit())
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }
}
