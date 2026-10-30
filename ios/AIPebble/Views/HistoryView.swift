import ConvexMobile
import SwiftUI

/// Read-only History for one pebble (`messages:listHistory`), newest first,
/// with unread flags on top.
struct HistoryView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var bundle: HistoryBundle?
    @State private var marking = false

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
                Section("Conversations") {
                    if bundle.threads.isEmpty {
                        Text("No conversations yet.")
                            .foregroundStyle(.secondary)
                    }
                    ForEach(bundle.threads) { thread in
                        NavigationLink(value: thread) {
                            ThreadRow(thread: thread)
                        }
                    }
                }
            } else {
                ProgressView()
            }
        }
        .navigationTitle(pebble.name)
        .navigationDestination(for: HistoryThread.self) { thread in
            ThreadView(thread: thread)
        }
        .task(id: pebble.id) {
            bundle = nil
            let feed = session.client
                .subscribe(
                    to: "messages:listHistory",
                    with: ["deviceId": pebble.id],
                    yielding: HistoryBundle.self
                )
                .map(Optional.some)
                .replaceError(with: nil)
                .values
            for await value in feed {
                if let value { bundle = value }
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
