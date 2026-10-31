import SwiftUI

/// One conversation, read from the live History bundle so stars and flags
/// update in place. Kid on the right, the friend on the left.
struct ThreadView: View {
    let threadId: String
    let bundle: HistoryBundle?

    private var thread: HistoryThread? {
        bundle?.threads.first { $0.id == threadId }
    }

    var body: some View {
        ScrollView {
            LazyVStack(spacing: 10) {
                ForEach(thread?.messages ?? []) { message in
                    MessageBubble(message: message, canStar: true)
                }
            }
            .padding()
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
                                try? await session.client.mutation(
                                    "favorites:setFavorite",
                                    with: ["messageId": message.id, "favorited": !starred]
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
