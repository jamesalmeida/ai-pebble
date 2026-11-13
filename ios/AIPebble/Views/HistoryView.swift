import ConvexMobile
import SwiftUI

/// Conversation list for one pebble: search, unread flags, favorites and
/// export — same as the web desk Activity. `ActivityView` owns the live data.
struct HistoryView: View {
    let pebble: Pebble
    let store: ActivityStore
    /// Rows select in place beside the conversation instead of pushing it.
    let selectsInPlace: Bool
    /// Search, favorites and export. Off in the sidebar, where they sit at the
    /// top right of the conversation column instead.
    var showsActions = true
    @Environment(AppSession.self) private var session
    @State private var marking = false

    var body: some View {
        @Bindable var store = store
        let query = store.query
        List {
            if let bundle = store.listed {
                let unread = Int(bundle.unreadFlagCount)
                if unread > 0 {
                    Section {
                        HStack {
                            Label(
                                unread == 1 ? "1 new flag" : "\(unread) new flags",
                                systemImage: "flag.fill"
                            )
                            .foregroundStyle(.pink)
                            Spacer()
                            Button("Mark seen") { Task { await markSeen() } }
                                .disabled(marking)
                        }
                    }
                }
                Section(query.isEmpty ? "Conversations" : "Results") {
                    if bundle.threads.isEmpty && bundle.earlier.isEmpty {
                        Text(query.isEmpty ? "No conversations yet." : "Nothing matches “\(query)”.")
                            .foregroundStyle(.secondary)
                    }
                    ForEach(bundle.threads) { thread in
                        if selectsInPlace {
                            selectableRow(thread)
                        } else {
                            NavigationLink(value: thread.id) {
                                ThreadRow(thread: thread)
                            }
                        }
                    }
                }
                if !bundle.earlier.isEmpty {
                    Section("Earlier") {
                        ForEach(bundle.earlier) { MessageBubble(message: $0) }
                            .listRowSeparator(.hidden)
                    }
                }
            } else {
                ProgressView()
            }
        }
        .navigationTitle(pebble.name)
        .modifier(HistoryActions(pebble: pebble, store: store, enabled: showsActions))
    }

    private func selectableRow(_ thread: HistoryThread) -> some View {
        let isOpen = store.openThreadId == thread.id
        return Button {
            store.path = [thread.id]
        } label: {
            ThreadRow(thread: thread)
                .frame(maxWidth: .infinity, alignment: .leading)
                .contentShape(.rect)
        }
        .buttonStyle(.plain)
        .listRowBackground(isOpen ? Color.accentColor.opacity(0.25) : nil)
        .accessibilityAddTraits(isOpen ? .isSelected : [])
    }

    private func markSeen() async {
        marking = true
        defer { marking = false }
        let _: MarkedFlags? = try? await session.client.mutation(
            "messages:markFlagsSeen",
            with: ["deviceId": pebble.id]
        )
    }
}

/// Search, favorites and export for the conversation list. On the list's own
/// toolbar on a narrow screen; at the top right of the conversation column
/// when they're side by side (James, iPhone Duo: the buttons belong on the far
/// right). Search filters the list either way through the shared store.
struct HistoryActions: ViewModifier {
    let pebble: Pebble
    let store: ActivityStore
    var enabled = true
    @Environment(AppSession.self) private var session
    @State private var exportFile: ExportFile?
    @State private var exporting = false

    func body(content: Content) -> some View {
        @Bindable var store = store
        if enabled {
            content
                .searchable(text: $store.search, prompt: "Search conversations")
                .toolbar {
                    ToolbarItemGroup(placement: .topBarTrailing) {
                        NavigationLink {
                            FavoritesView(pebble: pebble)
                        } label: {
                            Label("Favorites", systemImage: "star")
                        }
                        Menu {
                            Button("Plain text") { Task { await export(json: false) } }
                            Button("JSON") { Task { await export(json: true) } }
                        } label: {
                            Label("Export", systemImage: "square.and.arrow.up")
                        }
                        .disabled(exporting)
                    }
                }
                .sheet(item: $exportFile) { file in
                    ShareSheet(items: [file.url])
                }
        } else {
            content
        }
    }

    private func export(json: Bool) async {
        exporting = true
        defer { exporting = false }
        guard let data = await session.once(
            "messages:exportHistory", ["deviceId": pebble.id], as: HistoryExport.self
        ) else { return }
        let text = json ? HistoryExportFormat.json(data) : HistoryExportFormat.text(data)
        let url = FileManager.default.temporaryDirectory
            .appendingPathComponent(HistoryExportFormat.filename(data, ext: json ? "json" : "txt"))
        do {
            try text.write(to: url, atomically: true, encoding: .utf8)
            exportFile = ExportFile(url: url)
        } catch {}
    }
}

struct ExportFile: Identifiable {
    let url: URL
    var id: String { url.path }
}

struct ShareSheet: UIViewControllerRepresentable {
    let items: [Any]
    func makeUIViewController(context: Context) -> UIActivityViewController {
        UIActivityViewController(activityItems: items, applicationActivities: nil)
    }
    func updateUIViewController(_ controller: UIActivityViewController, context: Context) {}
}

private struct ThreadRow: View {
    let thread: HistoryThread

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Text(thread.title ?? thread.startedDate.formatted(date: .abbreviated, time: .shortened))
                    .font(.headline)
                    .lineLimit(1)
                if thread.flagged {
                    Image(systemName: "flag.fill")
                        .foregroundStyle(.pink)
                        .accessibilityLabel("Flagged")
                }
            }
            if thread.title != nil {
                Text(thread.startedDate.formatted(date: .abbreviated, time: .shortened))
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            if let first = thread.messages.first(where: { $0.role == "user" }) {
                Text(first.text)
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
                    .lineLimit(2)
            }
        }
        .padding(.vertical, 2)
    }
}
