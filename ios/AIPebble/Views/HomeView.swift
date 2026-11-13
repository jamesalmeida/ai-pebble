import ConvexMobile
import SwiftUI

/// Pebble picker + Activity / Settings tabs (structure follows #109).
struct HomeView: View {
    @Environment(AppSession.self) private var session
    @State private var pebbles: [Pebble]?
    @AppStorage("selectedPebbleId") private var selectedId = ""

    private var selected: Pebble? {
        pebbles?.first { $0.id == selectedId } ?? pebbles?.first
    }

    var body: some View {
        TabView {
            Tab("Talk", systemImage: "waveform") {
                TalkView(pebble: selected) { pebbleMenu }
            }
            Tab("Activity", systemImage: "bubble.left.and.bubble.right") {
                if let pebble = selected {
                    // New identity per pebble: its search and open conversation start fresh.
                    ActivityView(pebble: pebble) { pebbleMenu }
                        .id(pebble.id)
                } else {
                    NavigationStack {
                        Group {
                            if pebbles == nil {
                                ProgressView()
                            } else {
                                ContentUnavailableView(
                                    "No pebbles yet",
                                    systemImage: "circle.dashed",
                                    description: Text("Add a pebble in the parent web app first.")
                                )
                            }
                        }
                        .toolbar { pebbleMenu }
                    }
                }
            }
            Tab("Settings", systemImage: "gearshape") {
                NavigationStack {
                    SettingsView(pebble: selected, pebbles: pebbles ?? [])
                        .toolbar { pebbleMenu }
                }
            }
        }
        .onChange(of: selected?.id, initial: true) { _, id in
            session.link.use(pebbleId: id)
            session.selectedPebbleId = id
        }
        .task {
            let feed = session.client
                .subscribe(to: "devices:list", yielding: [Pebble].self)
                .replaceError(with: [])
                .values
            for await list in feed {
                pebbles = list.sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
            }
        }
    }

    @ToolbarContentBuilder
    private var pebbleMenu: some ToolbarContent {
        if let pebbles, pebbles.count > 1 {
            ToolbarItem(placement: .topBarLeading) {
                Menu {
                    ForEach(pebbles) { pebble in
                        Button(pebble.name) { selectedId = pebble.id }
                    }
                } label: {
                    Label(selected?.name ?? "Pebble", systemImage: "circle.circle")
                }
            }
        }
    }
}
