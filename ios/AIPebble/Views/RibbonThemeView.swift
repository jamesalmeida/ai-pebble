import SwiftUI

/// Settings → Orb theme: try the example themes, edit colours and motion
/// with a live preview, and save your own. Kept on this phone or iPad.
struct RibbonThemeView: View {
    @Environment(AppSession.self) private var session
    @State private var previewState: RibbonState = .talking
    @State private var naming = false
    @State private var newName = ""

    private var store: ThemeStore { session.themes }

    var body: some View {
        @Bindable var store = store
        Form {
            Section {
                GlassOrb(tint: store.current.swiftUIColors, state: previewState) {
                    RibbonOrbView(theme: store.current, state: previewState) {
                        previewState.voiced ? VoiceLevel.simulated(Date.now.timeIntervalSinceReferenceDate) : 0
                    }
                }
                .frame(maxWidth: 300)
                .padding(.vertical, 12)
                .frame(maxWidth: .infinity)
                .listRowBackground(Color.black)
                Picker("Preview", selection: $previewState) {
                    ForEach(RibbonState.allCases) { Text($0.label).tag($0) }
                }
                .pickerStyle(.segmented)
            } footer: {
                Text("Listening and Talking use a pretend voice here. On the Talk tab the orb follows your voice and the reply.")
            }

            Section("Example themes") {
                ForEach(RibbonTheme.presets) { themeRow($0) }
            }

            if !store.saved.isEmpty {
                Section("Your themes") {
                    ForEach(store.saved) { theme in
                        themeRow(theme)
                            .swipeActions(edge: .trailing, allowsFullSwipe: false) {
                                Button("Delete", systemImage: "trash", role: .destructive) {
                                    store.deleteSaved(theme.id)
                                }
                            }
                    }
                }
            }

            Section {
                ForEach(Array(store.current.colors.enumerated()), id: \.offset) { index, hex in
                    ColorPicker(selection: Binding(
                        get: { RibbonTheme.color(hex) },
                        set: { store.current.colors[index] = RibbonTheme.hex($0) }
                    ), supportsOpacity: false) {
                        Text(position(index, of: store.current.colors.count))
                    }
                    .deleteDisabled(store.current.colors.count <= RibbonTheme.minStrands)
                }
                .onMove { from, to in store.current.colors.move(fromOffsets: from, toOffset: to) }
                .onDelete { offsets in
                    guard store.current.colors.count - offsets.count >= RibbonTheme.minStrands else { return }
                    store.current.colors.remove(atOffsets: offsets)
                }
                if store.current.colors.count < RibbonTheme.maxStrands {
                    Button("Add colour", systemImage: "plus.circle") {
                        let spare = ["#ffffff", "#5bff9d", "#ff5cd6", "#ffd25a", "#38d6ff", "#8a5cff"]
                            .first { !store.current.colors.contains($0) } ?? "#ffffff"
                        store.current.colors.append(spare)
                    }
                }
            } header: {
                Text("Colours · top to bottom")
            } footer: {
                Text("Touch and hold a colour, then drag to change the order. Swipe left to remove one (2 to 6 colours).")
            }

            Section("Motion") {
                slider("Wave height", \.wave, $store.current.wave)
                slider("Speed", \.speed, $store.current.speed)
                slider("Timing between colours", \.stagger, $store.current.stagger,
                       note: "0 moves every strand together; higher makes each colour trail the one above, so they weave.")
                slider("Spread at the edges", \.spread, $store.current.spread,
                       note: "How far the strands fan apart toward the rim.")
                slider("Strand thickness", \.thickness, $store.current.thickness)
                slider("Glow", \.glow, $store.current.glow)
                slider("Voice sensitivity", \.react, $store.current.react,
                       note: "How much your voice and the reply swell the ribbon.")
            }

            Section {
                Button("Save as a theme…", systemImage: "square.and.arrow.down") {
                    newName = isPreset(store.current) ? "" : store.current.name
                    naming = true
                }
            } footer: {
                Text("Picking or changing a theme puts it on your pebble: straight away if it's awake and nearby, otherwise with its next reply. Saved themes stay on this device.")
            }
        }
        .navigationTitle("Orb theme")
        .onChange(of: store.current) { session.sendTheme() }
        .alert("Save theme", isPresented: $naming) {
            TextField("Name", text: $newName)
            Button("Save") {
                let name = newName.trimmingCharacters(in: .whitespacesAndNewlines)
                if !name.isEmpty { store.saveCurrent(as: name) }
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("A theme with the same name is replaced.")
        }
    }

    private func themeRow(_ theme: RibbonTheme) -> some View {
        let edited = store.hasUnsavedChanges(to: theme)
        // Two buttons in one row: borderless, or a tap anywhere fires both.
        return HStack(spacing: 12) {
            Button {
                store.use(theme)
                session.sendTheme()  // Also when it's already ticked, to put it on the pebble.
            } label: {
                HStack(spacing: 12) {
                    HStack(spacing: 3) {
                        ForEach(Array(theme.colors.enumerated()), id: \.offset) { _, hex in
                            Capsule().fill(RibbonTheme.color(hex)).frame(width: 8, height: 22)
                        }
                    }
                    Text(theme.name).foregroundStyle(.primary)
                    Spacer()
                    if store.current.looksLike(theme) {
                        Image(systemName: "checkmark").foregroundStyle(Color.accentColor)
                    }
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.borderless)
            .accessibilityLabel(theme.name)
            .accessibilityHint(edited ? "Discards your changes and goes back to the saved version." : "")
            .accessibilityAddTraits(store.current.looksLike(theme) ? .isSelected : [])
            if edited {
                Button("Save changes") { store.updateSaved(theme.id) }
                    .buttonStyle(.borderless)
                    .font(.subheadline)
                    .accessibilityLabel("Save changes to \(theme.name)")
            }
        }
    }

    private func slider(_ title: String, _ key: KeyPath<RibbonTheme, Double>, _ value: Binding<Double>,
                        note: String? = nil) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            LabeledContent(title, value: "\(Int(store.current[keyPath: key]))")
            Slider(value: value, in: 0...100, step: 1)
            if let note {
                Text(note).font(.caption).foregroundStyle(.secondary)
            }
        }
    }

    private func position(_ index: Int, of count: Int) -> String {
        index == 0 ? "Top" : index == count - 1 ? "Bottom" : "Colour \(index + 1)"
    }

    private func isPreset(_ theme: RibbonTheme) -> Bool {
        RibbonTheme.presets.contains { $0.looksLike(theme) }
    }
}
