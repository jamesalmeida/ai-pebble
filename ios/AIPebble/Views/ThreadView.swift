import SwiftUI

/// One conversation, read from the live store so new messages, stars and
/// flags update in place. Kid on the right, the friend on the left.
struct ThreadView: View {
    let threadId: String
    let store: ActivityStore
    @State private var position = ScrollPosition(edge: .bottom)
    /// Whether new messages scroll into view. Off while someone is reading
    /// further up, so they aren't pulled away from what they're reading.
    @State private var followsLatest = true

    private var thread: HistoryThread? { store.thread(threadId) }

    var body: some View {
        ScrollView {
            VStack(spacing: 10) {
                ForEach(thread?.messages ?? []) { message in
                    MessageBubble(message: message, canStar: true)
                }
            }
            .padding()
        }
        .scrollPosition($position)
        .defaultScrollAnchor(.bottom, for: .initialOffset)
        // Read from the scroll phase, not the offset: a new message also
        // moves the bottom edge, which would look like scrolling away.
        .onScrollPhaseChange { _, phase, context in
            if phase == .idle {
                let geometry = context.geometry
                followsLatest = geometry.visibleRect.maxY >= geometry.contentSize.height - 40
            } else if phase != .animating {
                followsLatest = false
            }
        }
        .onChange(of: thread?.messages.last?.id) {
            if followsLatest {
                withAnimation { position.scrollTo(edge: .bottom) }
            }
        }
        .navigationTitle(thread?.title ?? "Conversation")
        .navigationBarTitleDisplayMode(.inline)
    }
}

struct MessageBubble: View {
    let message: HistoryMessage
    var canStar = false
    @Environment(AppSession.self) private var session

    var body: some View {
        switch message.role {
        case "system":
            Text(message.text)
                .font(.footnote)
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity)
        default:
            let isKid = message.role == "user"
            HStack(alignment: .top) {
                if isKid { Spacer(minLength: 40) }
                VStack(alignment: isKid ? .trailing : .leading, spacing: 4) {
                    Text(message.text)
                        .padding(.horizontal, 12)
                        .padding(.vertical, 8)
                        .background(
                            isKid ? Color.accentColor.opacity(0.25) : Color.white.opacity(0.08),
                            in: .rect(cornerRadius: 16)
                        )
                    if isKid, message.via == "app" {
                        Label("In the app", systemImage: "iphone")
                            .font(.caption2)
                            .foregroundStyle(.secondary)
                    }
                    if message.flagged == true {
                        Label(message.flagReason ?? "Flagged", systemImage: "flag.fill")
                            .font(.caption)
                            .foregroundStyle(.pink)
                    }
                }
                if !isKid {
                    if canStar {
                        let starred = message.favorited == true
                        Button {
                            Task {
                                try? await session.mutate(
                                    "favorites:setFavorite",
                                    ["messageId": message.id, "favorited": !starred]
                                )
                            }
                        } label: {
                            Image(systemName: starred ? "star.fill" : "star")
                                .foregroundStyle(starred ? .yellow : .secondary)
                        }
                        .buttonStyle(.borderless)
                        .accessibilityLabel(starred ? "Unstar" : "Star")
                    }
                    Spacer(minLength: 40)
                }
            }
        }
    }
}
