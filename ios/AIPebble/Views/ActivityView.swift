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

    /// The iPhone Duo is partly folded: split at the fold, list on one half.
    @State private var folded = false

    var body: some View {
        @Bindable var store = store
        GeometryReader { geometry in
            let split = splitsAtFold(geometry)
            if split || geometry.size.width >= sidebarMinScreenWidth {
                HStack(spacing: 0) {
                    NavigationStack {
                        list(selectsInPlace: true, showsActions: false)
                            // The navigation stack hands the list the whole screen's
                            // trailing inset (the floating tab bar on the far right,
                            // 84 pt on the Duo), so the list stopped well short of
                            // the divider (James, iPhone Duo). It must be ignored on
                            // the list itself: on the stack it has no effect.
                            .ignoresSafeArea(.container, edges: .trailing)
                            .contentMargins(.trailing, 16, for: .scrollContent)
                    }
                    .frame(width: sidebarWidth(geometry, split: split))
                    Divider().ignoresSafeArea()
                    NavigationStack {
                        openConversation
                            .modifier(HistoryActions(pebble: pebble, store: store))
                    }
                }
                .animation(.smooth, value: folded)
            } else {
                NavigationStack(path: $store.path) {
                    list(selectsInPlace: false, showsActions: true)
                        .navigationDestination(for: String.self) { threadId in
                            ThreadView(threadId: threadId, store: store)
                        }
                }
            }
        }
        .background { HingeObserver(folded: $folded) }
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

    private func list(selectsInPlace: Bool, showsActions: Bool) -> some View {
        HistoryView(pebble: pebble, store: store, selectsInPlace: selectsInPlace, showsActions: showsActions)
            .toolbar { pebbleMenu() }
    }

    /// Split at the fold only in book posture: hinge partly open and running
    /// top to bottom (wider than tall), on the big inner screen.
    private func splitsAtFold(_ geometry: GeometryProxy) -> Bool {
        let insets = geometry.safeAreaInsets
        let width = geometry.size.width + insets.leading + insets.trailing
        let height = geometry.size.height + insets.top + insets.bottom
        return folded && width > height && width >= 500
    }

    /// Book posture: the list fills the half left of the fold (the middle of
    /// the screen, safe areas included). Otherwise about a third, 280–380 pt.
    private func sidebarWidth(_ geometry: GeometryProxy, split: Bool) -> CGFloat {
        let insets = geometry.safeAreaInsets
        if split {
            let screen = geometry.size.width + insets.leading + insets.trailing
            return max(0, screen / 2 - insets.leading)
        }
        return min(max(geometry.size.width * 0.34, 280), 380)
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

/// Reports whether a foldable's hinge is partly open (iOS 27.1
/// `UIHingeInteraction`). Always false on devices without a hinge and on
/// older systems.
private struct HingeObserver: UIViewRepresentable {
    @Binding var folded: Bool

    func makeUIView(context: Context) -> UIView {
        let view = UIView()
        view.isUserInteractionEnabled = false
        if #available(iOS 27.1, *) {
            let binding = $folded
            view.addInteraction(UIHingeInteraction { _, update in
                let partly = update.hinge.map(Self.isPartlyOpen) ?? false
                if binding.wrappedValue != partly { binding.wrappedValue = partly }
            })
        }
        return view
    }

    func updateUIView(_ view: UIView, context: Context) {}

    /// The status, or an angle well away from both closed and flat (20°–160°),
    /// in case a book-posture fold reports its angle without the status. The
    /// range is the same whichever end the angle counts from. The simulator
    /// reports closed at 0 and cannot fold, so this is untested on hardware.
    @available(iOS 27.1, *)
    private static func isPartlyOpen(_ hinge: UIHinge) -> Bool {
        if hinge.status == .partiallyOpen { return true }
        let degrees = hinge.angle * 180 / .pi
        return hinge.status != .unknown && degrees > 20 && degrees < 160
    }
}
