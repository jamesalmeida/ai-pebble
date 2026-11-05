import ConvexMobile
import Observation
import SwiftUI

/// Live History shared by the conversation list and the open conversation.
///
/// This is a reference type on purpose: a screen pushed onto a
/// `NavigationStack` keeps whatever values it was built with, so a plain
/// value passed through `navigationDestination` goes stale. Reading this
/// object from the pushed view keeps it live.
@MainActor
@Observable
final class ActivityStore {
    /// Everything in scope. The open conversation always reads from here, so
    /// searching can't blank it out or stop it updating.
    var all: HistoryBundle?
    /// Search results; nil until the first results for a search arrive.
    var matches: HistoryBundle?
    var search = ""
    var query = ""
    /// Open conversation: empty or one thread id. It is the navigation path
    /// on narrow screens and the selection on wide ones, so resizing keeps
    /// the same conversation open.
    var path: [String] = []

    var listed: HistoryBundle? { query.isEmpty ? all : matches ?? all }
    var openThreadId: String? { path.first }

    func thread(_ id: String) -> HistoryThread? {
        all?.threads.first { $0.id == id }
    }
}

/// Below this width the list and conversation are separate screens.
///
/// Measured rather than read from `horizontalSizeClass`, which
/// `NavigationSplitView` relies on: iPhone Duo reports compact, and a split
/// view would stay a single column there.
private let sidebarMinScreenWidth: CGFloat = 600

/// Conversations for one pebble: a sidebar beside the open conversation when
/// there's room, otherwise a list that pushes it.
///
/// The Convex subscriptions must stay out here, above the `NavigationStack`.
/// A `.task` on the list is cancelled when a conversation is pushed over it,
/// which silently stops all live updates until the user goes back.
struct ActivityView<PebbleMenu: ToolbarContent>: View {
    let pebble: Pebble
    @ToolbarContentBuilder let pebbleMenu: () -> PebbleMenu
    @Environment(AppSession.self) private var session
    @State private var store = ActivityStore()

    var body: some View {
        @Bindable var store = store
        GeometryReader { geometry in
            if geometry.size.width >= sidebarMinScreenWidth {
                HStack(spacing: 0) {
                    NavigationStack { list(selectsInPlace: true) }
                        .frame(width: min(max(geometry.size.width * 0.34, 280), 380))
                    Divider().ignoresSafeArea()
                    NavigationStack { openConversation }
                }
            } else {
                NavigationStack(path: $store.path) {
                    list(selectsInPlace: false)
                        .navigationDestination(for: String.self) { threadId in
                            ThreadView(threadId: threadId, store: store)
                        }
                }
            }
        }
        .task {
            for await value in session.feed(
                "messages:listHistory", ["deviceId": pebble.id], as: HistoryBundle.self
            ) {
                store.all = value
            }
        }
        .task(id: store.search) {
            // Debounce typing before re-subscribing with the new query.
            try? await Task.sleep(for: .milliseconds(300))
            if !Task.isCancelled { store.query = store.search.trimmingCharacters(in: .whitespaces) }
        }
        .task(id: store.query) {
            let query = store.query
            guard !query.isEmpty else {
                store.matches = nil
                return
            }
            for await value in session.feed(
                "messages:listHistory", ["deviceId": pebble.id, "q": query], as: HistoryBundle.self
            ) {
                store.matches = value
            }
        }
    }

    private func list(selectsInPlace: Bool) -> some View {
        HistoryView(pebble: pebble, store: store, selectsInPlace: selectsInPlace)
            .toolbar { pebbleMenu() }
    }

    @ViewBuilder
    private var openConversation: some View {
        if let threadId = store.openThreadId {
            // New identity per conversation so each one opens at its latest message.
            ThreadView(threadId: threadId, store: store)
                .id(threadId)
        } else {
            ContentUnavailableView(
                "No conversation selected",
                systemImage: "bubble.left.and.bubble.right",
                description: Text("Choose one from the list.")
            )
        }
    }
}
