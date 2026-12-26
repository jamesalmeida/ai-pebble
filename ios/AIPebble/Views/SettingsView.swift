import ConvexMobile
import GSVAbout
import SwiftUI

/// Pebble settings with the same fields as the web desk (#111 phase 3).
/// Every control saves immediately through `settings:update`; both apps
/// subscribe to the same Convex row, so changes show up live on the other.
struct SettingsView: View {
    let pebble: Pebble?
    let pebbles: [Pebble]
    @Environment(AppSession.self) private var session
    @State private var settings: PebbleSettings?
    @State private var engines: [VoiceEngine] = []
    @State private var latest: Double?
    @State private var saveError: String?
    @State private var addingPebble = false

    var body: some View {
        Form {
            if let pebble, let settings {
                pebbleSection(pebble, settings)
                childSection(pebble, settings)
                VoiceEngineSection(settings: settings, engines: engines) { next in
                    save { $0.voiceProvider = next.provider; $0.voiceModel = next.model; $0.voiceId = next.voice }
                }
                deviceSection(pebble, settings)
                quietHoursSection(settings)
                safetySection(settings)
                adminSection(pebble, settings)
            } else if pebble != nil {
                ProgressView()
            }
            Section {
                NavigationLink {
                    RibbonThemeView()
                } label: {
                    Label("Orb theme", systemImage: "paintpalette")
                }
            } footer: {
                Text("The ribbon on the Talk tab. Try the example themes or make your own.")
            }
            Section {
                NavigationLink {
                    PebblesView(pebbles: pebbles)
                } label: {
                    Label("Manage pebbles", systemImage: "circle.grid.2x1")
                }
                Button("Add pebble", systemImage: "plus.circle") { addingPebble = true }
            }
            GSVBuildSection()
            Section {
                Button("Sign out", role: .destructive) {
                    Task { await session.signOut() }
                }
            }
        }
        .navigationTitle("Settings")
        .sheet(isPresented: $addingPebble) { AddPebbleView() }
        .alert(
            "Couldn't save",
            isPresented: Binding(get: { saveError != nil }, set: { if !$0 { saveError = nil } }),
            actions: { Button("OK") { saveError = nil } },
            message: { Text(saveError ?? "") }
        )
        .task(id: pebble?.id) {
            settings = nil
            guard let id = pebble?.id else { return }
            for await value in session.feed("settings:getForDevice", ["deviceId": id], as: PebbleSettings?.self) {
                settings = value
            }
        }
        .task {
            for await value in session.feed("settings:voiceEngines", as: [VoiceEngine].self) {
                engines = value
            }
        }
        .task {
            for await value in session.feed("firmware:publishedVersion", as: PublishedFirmware?.self) {
                latest = value?.version
            }
        }
    }

    // MARK: Sections

    private func pebbleSection(_ pebble: Pebble, _ s: PebbleSettings) -> some View {
        Section {
            CommitField(title: "Name", value: pebble.name, prompt: "Pebble") { name in
                Task { await rename(pebble, name) }
            }
            LabeledContent("Firmware") {
                Text("On device \(pebble.firmwareVersion.map { String(Int($0)) } ?? "unknown") · Latest \(latest.map { String(Int($0)) } ?? "–")")
            }
            Toggle("Pause the pebble", isOn: binding(s.paused) { $0.paused = $1 })
        } header: {
            Text("Pebble")
        } footer: {
            Text("While paused the pebble won't answer new questions.")
        }
    }

    private func childSection(_ pebble: Pebble, _ s: PebbleSettings) -> some View {
        Section {
            CommitField(title: "Child's name", value: s.childName, prompt: "Optional") { v in
                save { $0.childName = v }
            }
            CommitField(title: "Friend's name", value: s.assistantName ?? "", prompt: "Ara") { v in
                save { $0.assistantName = v }
            }
            NavigationLink("Memories") { MemoriesView(pebble: pebble) }
        } header: {
            Text("Child & friend")
        } footer: {
            Text("The pebble says this name only when your child asks who it is. It should not introduce itself. Blank is Ara.")
        }
    }

    private func deviceSection(_ pebble: Pebble, _ s: PebbleSettings) -> some View {
        Section {
            LevelRow(title: "Brightness", value: Int(s.brightness ?? 70), range: 10...100) { v in
                save { $0.brightness = Double(v) }
                session.link.send(brightness: v)
            }
            LevelRow(title: "Volume", value: Int(s.volume ?? 80), range: 0...100) { v in
                save { $0.volume = Double(v) }
                session.link.send(volume: v)
            }
            NavigationLink("Saved Wi-Fi networks") { WifiView(pebble: pebble) }
            PebbleLinkRow(pebbleId: pebble.id)
        } header: {
            Text("Device")
        } footer: {
            Text(levelsFooter)
        }
    }

    private var levelsFooter: String {
        switch session.link.status {
        case .connected:
            "Brightness and volume change on the pebble right away."
        case .waiting:
            "Brightness and volume reach the pebble when it next wakes nearby, or the next time it talks."
        case .notLinked, .unavailable, .needsLinking:
            "Brightness and volume apply the next time the pebble talks. Link it over Bluetooth to change them right away."
        }
    }

    private func quietHoursSection(_ s: PebbleSettings) -> some View {
        let enabled = s.quietHoursEnabled == true
        let zone = s.quietHoursTimeZone ?? ""
        return Section {
            Toggle("Quiet hours", isOn: binding(enabled) { s, on in
                s.quietHoursEnabled = on
                if s.quietHoursStart?.isEmpty ?? true { s.quietHoursStart = "20:00" }
                if s.quietHoursEnd?.isEmpty ?? true { s.quietHoursEnd = "07:00" }
                if s.quietHoursTimeZone?.isEmpty ?? true { s.quietHoursTimeZone = TimeZone.current.identifier }
            })
            if enabled {
                DatePicker(
                    "Start",
                    selection: binding(ClockText.date(s.quietHoursStart ?? "20:00")) { $0.quietHoursStart = ClockText.text($1) },
                    displayedComponents: .hourAndMinute
                )
                DatePicker(
                    "End",
                    selection: binding(ClockText.date(s.quietHoursEnd ?? "07:00")) { $0.quietHoursEnd = ClockText.text($1) },
                    displayedComponents: .hourAndMinute
                )
            }
            CommitField(title: "Time zone", value: zone, prompt: "America/Los_Angeles", autocapitalize: false) { v in
                save { $0.quietHoursTimeZone = v }
            }
            let here = TimeZone.current.identifier
            if zone != here {
                Button("Use this device's time zone (\(here))") {
                    save { $0.quietHoursTimeZone = here }
                }
            }
        } header: {
            Text("Bedtime & clock")
        } footer: {
            Text("Quiet hours: one daily window when the pebble refuses new questions (wraps midnight if start is later than end). The time zone is also what the pebble uses for “what day is it”.")
        }
    }

    private func safetySection(_ s: PebbleSettings) -> some View {
        Section {
            Toggle("Auto-pause on flag", isOn: binding(s.autoPauseOnFlag == true) { $0.autoPauseOnFlag = $1 })
        } header: {
            Text("Safety")
        } footer: {
            Text("When on, a flagged conversation also pauses the pebble and tells your child to ask a parent to unpause.")
        }
    }

    private func adminSection(_ pebble: Pebble, _ s: PebbleSettings) -> some View {
        Section {
            Toggle("Response timer (debug)", isOn: binding(s.responseTimer == true) { $0.responseTimer = $1 })
            Toggle("Idle TLS preconnect (experimental)", isOn: Binding(
                get: { s.idlePreconnect == true },
                set: { on in
                    save { $0.idlePreconnect = on }
                    session.link.send(idlePreconnect: on)
                }
            ))
            NavigationLink("Latency log") { LatencyView(pebble: pebble) }
            NavigationLink("System prompt") {
                SystemPromptView(value: s.systemPrompt) { v in save { $0.systemPrompt = v } }
            }
        } header: {
            Text("Admin")
        } footer: {
            Text("The response timer shows release-to-first-audio on the pebble and logs it here. Idle TLS preconnect (firmware 61+) keeps a warm connection while awake and idle so you can test latency vs battery; it turns off in sleep.")
        }
    }

    // MARK: Saving

    /// Binding whose setter applies a change to the latest server copy and saves it.
    private func binding<V>(_ value: V, _ apply: @escaping (inout PebbleSettings, V) -> Void) -> Binding<V> {
        Binding(get: { value }, set: { new in save { apply(&$0, new) } })
    }

    private func save(_ change: (inout PebbleSettings) -> Void) {
        guard let pebble, var next = settings else { return }
        change(&next)
        guard next != settings else { return }
        settings = next  // optimistic; the live query confirms or corrects it
        let args = next.updateArgs(deviceId: pebble.id)
        Task {
            do {
                try await session.mutate("settings:update", args)
            } catch {
                saveError = "Couldn't reach the AI Pebble server, so that change wasn't saved. Check your internet connection and try again."
            }
        }
    }

    private func rename(_ pebble: Pebble, _ name: String) async {
        do {
            try await session.mutate("devices:rename", ["deviceId": pebble.id, "name": name])
        } catch {
            saveError = "Couldn't rename the pebble."
        }
    }
}
