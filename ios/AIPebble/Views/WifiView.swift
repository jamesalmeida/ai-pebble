import ConvexMobile
import SwiftUI

/// Saved networks the puck last reported, in join priority (#11 / fw 50).
/// Names only: passwords stay on the puck. New networks go over Bluetooth.
struct WifiView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var report: WifiSnapshot??
    @State private var order: [String] = []
    @State private var error: String?

    var body: some View {
        List {
            switch report {
            case .none:
                ProgressView()
            case .some(.none):
                Text("No report yet. The pebble reports its saved networks when it checks for firmware (at startup, or Settings → Device → Firmware on the pebble).")
                    .foregroundStyle(.secondary)
            case .some(.some(let r)):
                Section {
                    ForEach(Array(order.enumerated()), id: \.element) { index, ssid in
                        HStack {
                            Text("\(index + 1).").foregroundStyle(.secondary).monospacedDigit()
                            Text(ssid)
                            Spacer()
                            if ssid == r.connected {
                                Text("Connected").font(.caption).foregroundStyle(.tint)
                            }
                        }
                    }
                    .onMove { from, to in
                        order.move(fromOffsets: from, toOffset: to)
                        Task { await save(r) }
                    }
                } header: {
                    Text("Join order")
                } footer: {
                    Text(status(r) + " Reported \(Date(timeIntervalSince1970: r.reportedAt / 1000).formatted(date: .abbreviated, time: .shortened)); “Connected” is as of that report.")
                }
            }
            Section {
                NavigationLink("Add a network") { BluetoothWifiView() }
            } footer: {
                Text("Connects straight to the pebble over Bluetooth, so it works even when the pebble is offline.")
            }
            if let error {
                Text(error).foregroundStyle(.red)
            }
        }
        .navigationTitle("Saved Wi-Fi")
        .toolbar { EditButton() }
        .task(id: pebble.id) {
            for await value in session.feed("wifi:getForDevice", ["deviceId": pebble.id], as: WifiSnapshot?.self) {
                report = .some(value)
                order = value?.priority ?? []
            }
        }
    }

    private func status(_ r: WifiSnapshot) -> String {
        let applied = r.appliedRevision ?? 0
        if r.revision > applied { return "Saved — waiting for the pebble to apply this order." }
        if r.revision > 0 && r.revision == applied { return "Order confirmed on the pebble." }
        if applied > r.revision { return "The pebble has a newer order. Reorder to update it." }
        return "Drag to keep your preferred networks first."
    }

    private func save(_ r: WifiSnapshot) async {
        error = nil
        do {
            let _: Double = try await session.client.mutation(
                "wifi:reorder",
                with: [
                    "deviceId": pebble.id,
                    "ssids": order.map { $0 as ConvexEncodable? },
                    "expectedRevision": r.revision,
                ]
            )
        } catch {
            self.error = "Couldn't save the order. Pull the latest list and try again."
            order = r.priority
        }
    }
}
