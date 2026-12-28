import SwiftUI

/// Talk to the pebble from the phone. Speaks as the selected pebble, so the
/// conversation carries on between the app and the puck (same thread for
/// the day, same memories, names and voice).
struct TalkView<Toolbar: ToolbarContent>: View {
    let pebble: Pebble?
    @ToolbarContentBuilder let pebbleMenu: () -> Toolbar
    @Environment(AppSession.self) private var session
    @State private var talk: TalkSession?
    @State private var holding = false
    @State private var rippleCount = 0
    @State private var confirmCount = 0
    @State private var cancelCount = 0
    @State private var lastPhase: TalkSession.Phase = .idle

    var body: some View {
        NavigationStack {
            Group {
                if let talk {
                    content(talk)
                } else {
                    Color.black
                }
            }
            .background(Color.black.ignoresSafeArea())
            .navigationTitle(pebble?.name ?? "Talk")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                pebbleMenu()
                if let talk {
                    ToolbarItem(placement: .topBarTrailing) {
                        Button {
                            talk.startNew.toggle()
                        } label: {
                            Label("New conversation",
                                  systemImage: talk.startNew ? "square.and.pencil.circle.fill" : "square.and.pencil")
                        }
                        .disabled(talk.phase != .idle)
                    }
                }
            }
        }
        .onAppear { if talk == nil { talk = TalkSession(session: session) } }
        .onDisappear { talk?.suspend() }
        .onChange(of: pebble?.id) { talk?.cancel() }
    }

    private func content(_ talk: TalkSession) -> some View {
        VStack(spacing: 16) {
            GlassOrb(
                tint: session.themes.current.swiftUIColors,
                state: ribbonState(talk.phase),
                rippleTrigger: rippleCount,
                confirmTrigger: confirmCount,
                cancelTrigger: cancelCount
            ) {
                RibbonOrbView(theme: session.themes.current, state: ribbonState(talk.phase)) {
                    talk.voiceLevel()
                }
            }
            .frame(maxWidth: 420)
            .padding(.horizontal, 24)
            .padding(.top, 8)
            .onChange(of: talk.phase) { oldPhase, newPhase in
                if oldPhase == .thinking && newPhase == .talking {
                    rippleCount += 1
                } else if oldPhase == .talking && newPhase == .idle && !talk.reply.isEmpty {
                    rippleCount += 1
                    confirmCount += 1
                } else if (oldPhase == .thinking || oldPhase == .talking) && newPhase == .idle && talk.reply.isEmpty {
                    cancelCount += 1
                }
                lastPhase = newPhase
            }

            ScrollViewReader { proxy in
                ScrollView {
                    Text(caption(talk))
                        .font(.title3)
                        .foregroundStyle(talk.reply.isEmpty ? .secondary : .primary)
                        .multilineTextAlignment(.center)
                        .frame(maxWidth: .infinity)
                        .padding(.horizontal, 24)
                        .id("end")
                }
                .onChange(of: talk.reply) { proxy.scrollTo("end", anchor: .bottom) }
            }
            .frame(maxHeight: .infinity)

            if let notice = talk.notice {
                Text(notice)
                    .font(.footnote)
                    .foregroundStyle(.orange)
                    .multilineTextAlignment(.center)
                    .padding(.horizontal, 24)
            } else if talk.startNew, talk.phase == .idle {
                Text("Your next question starts a new conversation.")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
            }

            holdButton(talk)
                .padding(.horizontal, 24)
                .padding(.bottom, 12)
        }
    }

    private func holdButton(_ talk: TalkSession) -> some View {
        let busy = talk.phase == .thinking || talk.phase == .talking
        let title = switch talk.phase {
        case .listening: "Release to send"
        case .thinking, .talking: "Tap to stop"
        case .idle: "Hold to talk"
        }
        return Text(title)
            .font(.title3.weight(.semibold))
            .frame(maxWidth: 420, minHeight: 72)
            .background(
                Capsule().fill(talk.phase == .listening ? Color.accentColor.opacity(0.45) : Color.white.opacity(0.1))
            )
            .overlay(Capsule().strokeBorder(Color.white.opacity(busy ? 0.4 : 0.15)))
            .contentShape(Capsule())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in
                        guard !holding else { return }
                        holding = true
                        talk.press()
                    }
                    .onEnded { _ in
                        holding = false
                        talk.release(pebbleId: pebble?.id)
                    }
            )
            .sensoryFeedback(.impact(weight: .medium), trigger: talk.phase == .listening)
            .accessibilityElement()
            .accessibilityLabel(title)
            .accessibilityAddTraits(.isButton)
            .accessibilityHint("Touch and hold, speak, then let go.")
    }

    private func caption(_ talk: TalkSession) -> String {
        switch talk.phase {
        case .listening: return "Listening…"
        case .thinking where talk.reply.isEmpty: return "Thinking…"
        default:
            if !talk.reply.isEmpty { return talk.reply }
            return pebble == nil
                ? "Add a pebble to start talking."
                : "Hold the button and ask anything. This carries on the same conversation as \(pebble!.name)."
        }
    }

    private func ribbonState(_ phase: TalkSession.Phase) -> RibbonState {
        switch phase {
        case .idle: .idle
        case .listening: .listening
        case .thinking: .thinking
        case .talking: .talking
        }
    }
}
