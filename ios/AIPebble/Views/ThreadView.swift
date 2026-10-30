import SwiftUI

/// One conversation: kid turns on the right, the friend's replies on the left.
struct ThreadView: View {
    let thread: HistoryThread

    var body: some View {
        ScrollView {
            LazyVStack(spacing: 10) {
                ForEach(thread.messages) { message in
                    MessageBubble(message: message)
                }
            }
            .padding()
        }
        .navigationTitle(thread.title ?? "Conversation")
        .navigationBarTitleDisplayMode(.inline)
    }
}

private struct MessageBubble: View {
    let message: HistoryMessage

    var body: some View {
        switch message.role {
        case "system":
            Text(message.text)
                .font(.footnote)
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity)
        default:
            let isKid = message.role == "user"
            HStack {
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
                if !isKid { Spacer(minLength: 40) }
            }
        }
    }
}
