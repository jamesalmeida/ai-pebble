import SwiftUI

/// All pebbles on this account: delete one (#111). Deleting removes its
/// History, memories and settings, and its token stops working.
struct PebblesView: View {
    let pebbles: [Pebble]
    @Environment(AppSession.self) private var session
    @State private var pendingDelete: Pebble?
    @State private var adding = false
    @State private var error: String?

    var body: some View {
        List {
            Section {
                ForEach(pebbles) { pebble in
                    VStack(alignment: .leading, spacing: 2) {
                        Text(pebble.name)
                        Text(pebble.firmwareVersion.map { "Firmware \(Int($0))" } ?? "Never connected")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                    .swipeActions {
                        Button("Delete", role: .destructive) { pendingDelete = pebble }
                    }
                    .contextMenu {
                        Button("Delete", systemImage: "trash", role: .destructive) { pendingDelete = pebble }
                    }
                }
            } footer: {
                Text("Swipe left on a pebble to delete it.")
            }
            Section {
                Button("Add pebble", systemImage: "plus.circle") { adding = true }
            }
            if let error {
                Text(error).foregroundStyle(.red)
            }
        }
        .navigationTitle("Pebbles")
        .sheet(isPresented: $adding) { AddPebbleView() }
        .confirmationDialog(
            "Delete \(pendingDelete?.name ?? "this pebble")?",
            isPresented: Binding(get: { pendingDelete != nil }, set: { if !$0 { pendingDelete = nil } }),
            titleVisibility: .visible,
            presenting: pendingDelete
        ) { pebble in
            Button("Delete pebble", role: .destructive) {
                Task { await delete(pebble) }
            }
        } message: { _ in
            Text("Its conversations, memories and settings are deleted, and the device stops working until you add it again with a new token.")
        }
    }

    private func delete(_ pebble: Pebble) async {
        error = nil
        do {
            try await session.mutate("devices:remove", ["deviceId": pebble.id])
        } catch {
            self.error = "Couldn't delete \(pebble.name). Try again."
        }
    }
}
