import ConvexMobile
import SwiftUI

/// History for one pebble (`messages:listHistory`): search, unread flags,
/// favorites and export — same as the web desk Activity.
struct HistoryView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var bundle: HistoryBundle?
    @State private var search = ""
    @State private var query = ""
    @State private var marking = false
    @State private var exportFile: ExportFile?
    @State private var exporting = false

    var body: some View {
        List {
            if let bundle {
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
                        NavigationLink(value: thread.id) {
                            ThreadRow(thread: thread)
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
        .searchable(text: $search, prompt: "Search conversations")
        .navigationDestination(for: String.self) { threadId in
            ThreadView(threadId: threadId, bundle: bundle)
        }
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
        .task(id: search) {
            // Debounce typing before re-subscribing with the new query.
            try? await Task.sleep(for: .milliseconds(300))
            if !Task.isCancelled { query = search.trimmingCharacters(in: .whitespaces) }
        }
        .task(id: "\(pebble.id)|\(query)") {
            var args: [String: ConvexEncodable?] = ["deviceId": pebble.id]
            if !query.isEmpty { args["q"] = query }
            for await value in session.feed("messages:listHistory", args, as: HistoryBundle.self) {
                bundle = value
            }
        }
    }

    private func markSeen() async {
        marking = true
        defer { marking = false }
        let _: MarkedFlags? = try? await session.client.mutation(
            "messages:markFlagsSeen",
            with: ["deviceId": pebble.id]
        )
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
