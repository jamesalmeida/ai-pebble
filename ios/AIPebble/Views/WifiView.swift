import ConvexMobile
import SwiftUI

/// Saved networks the puck last reported, in join priority (#11 / fw 50).
/// Names only: passwords stay on the puck. Adding, removing and instant
/// reordering all go over Bluetooth (fw 58).
struct WifiView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var report: WifiSnapshot??
    @State private var order: [String] = []
    @State private var error: String?

    private var link: PebbleLink { session.link }

    private var isLinked: Bool {
        switch link.status {
        case .waiting, .connected: true
        case .notLinked, .unavailable, .needsLinking: false
        }
    }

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
                        row(index: index, ssid: ssid, report: r)
                    }
                    .onMove { from, to in
                        order.move(fromOffsets: from, toOffset: to)
                        Task { await save(r) }
                    }
                } header: {
                    Text("Join order")
                } footer: {
                    Text("Touch and hold a network, then drag it. Swipe left to remove one. " + status(r) + " Reported \(Date(timeIntervalSince1970: r.reportedAt / 1000).formatted(date: .abbreviated, time: .shortened)); “Connected” is as of that report.")
                }
            }
            Section {
                NavigationLink("Add a network") { BluetoothWifiView(pebbleId: pebble.id) }
                PebbleLinkRow(pebbleId: pebble.id)
            } footer: {
                Text("Connects straight to the pebble over Bluetooth, so it works even when the pebble is offline. It holds up to 16 networks.")
            }
            if let message = error ?? link.refusal {
                Text(message).foregroundStyle(.red)
            }
        }
        .navigationTitle("Saved Wi-Fi")
        .task(id: pebble.id) {
            for await value in session.feed("wifi:getForDevice", ["deviceId": pebble.id], as: WifiSnapshot?.self) {
                report = .some(value)
                order = value?.priority ?? []
            }
        }
    }

    private func row(index: Int, ssid: String, report r: WifiSnapshot) -> some View {
        let removing = link.pending.forgets.contains(ssid)
        return HStack {
            Text("\(index + 1).").foregroundStyle(.secondary).monospacedDigit()
            Text(ssid)
            Spacer()
            if removing {
                Text("Removing when the pebble wakes").font(.caption).foregroundStyle(.secondary)
            } else if ssid == r.connected {
                Text("Connected").font(.caption).foregroundStyle(.tint)
            }
            Image(systemName: "line.3.horizontal")
                .foregroundStyle(.tertiary)
                .accessibilityHidden(true)
        }
        .swipeActions(edge: .trailing, allowsFullSwipe: false) {
            if order.count > 1 && !removing {
                Button("Delete", role: .destructive) { remove(ssid) }
            }
        }
        .accessibilityAction(named: "Move up") { move(ssid, by: -1, report: r) }
        .accessibilityAction(named: "Move down") { move(ssid, by: 1, report: r) }
    }

    private func move(_ ssid: String, by offset: Int, report r: WifiSnapshot) {
        guard let from = order.firstIndex(of: ssid), order.indices.contains(from + offset) else { return }
        order.swapAt(from, from + offset)
        Task { await save(r) }
    }

    private func remove(_ ssid: String) {
        error = nil
        guard isLinked else {
            error = "Link the pebble over Bluetooth first. The password lives on the pebble, so only it can remove a network."
            return
        }
        link.forget(ssid: ssid)
    }

    private func status(_ r: WifiSnapshot) -> String {
        let applied = r.appliedRevision ?? 0
        if r.revision > applied {
            return isLinked
                ? "Saved. It reaches the pebble when it next wakes nearby."
                : "Saved. The pebble picks this up at its next firmware check."
        }
        if r.revision > 0 && r.revision == applied { return "Order confirmed on the pebble." }
        if applied > r.revision { return "The pebble has a newer order. Reorder to update it." }
        return "The pebble tries them from the top."
    }

    private func save(_ r: WifiSnapshot) async {
        error = nil
        do {
            let revision: Double = try await session.client.mutation(
                "wifi:reorder",
                with: [
                    "deviceId": pebble.id,
                    "ssids": order.map { $0 as ConvexEncodable? },
                    "expectedRevision": r.revision,
                ]
            )
            link.send(order: order, revision: Int(revision))
        } catch {
            self.error = "Couldn't save the order. Pull the latest list and try again."
            order = r.priority
        }
    }
}

/// Shows whether changes reach the puck straight away, and links it if not.
struct PebbleLinkRow: View {
    let pebbleId: String
    @Environment(AppSession.self) private var session

    var body: some View {
        switch session.link.status {
        case .connected:
            LabeledContent("Bluetooth", value: "Connected")
        case .waiting:
            LabeledContent("Bluetooth", value: "Waiting for the pebble")
        case .unavailable(let message):
            Text(message).foregroundStyle(.secondary)
        case .notLinked:
            NavigationLink("Link over Bluetooth") { BluetoothWifiView(pebbleId: pebbleId, purpose: .link) }
        case .needsLinking:
            NavigationLink("Link over Bluetooth again") { BluetoothWifiView(pebbleId: pebbleId, purpose: .link) }
        }
    }
}
