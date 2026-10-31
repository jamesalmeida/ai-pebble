import SwiftUI

struct VoiceChoice: Equatable {
    var provider: String
    var model: String
    var voice: String
}

/// Provider → model → voice, from `settings:voiceEngines` (#106).
struct VoiceEngineSection: View {
    let settings: PebbleSettings
    let engines: [VoiceEngine]
    let onChange: (VoiceChoice) -> Void

    private var current: VoiceChoice {
        let provider = settings.voiceProvider ?? "xai"
        let engine = engines.first { $0.id == provider }
        return VoiceChoice(
            provider: provider,
            model: settings.voiceModel ?? engine?.defaultModel ?? "grok-voice-latest",
            voice: settings.voiceId
        )
    }

    var body: some View {
        let choice = current
        let engine = engines.first { $0.id == choice.provider }
        Section {
            if engines.isEmpty {
                LabeledContent("Engine", value: choice.provider)
            } else {
                Picker("Provider", selection: Binding(
                    get: { choice.provider },
                    set: { id in
                        guard let e = engines.first(where: { $0.id == id }) else { return }
                        onChange(VoiceChoice(provider: e.id, model: e.defaultModel, voice: e.defaultVoice))
                    }
                )) {
                    ForEach(engines) { Text($0.label).tag($0.id) }
                }
                if let engine {
                    Picker("Model", selection: Binding(
                        get: { choice.model },
                        set: { var c = choice; c.model = $0; onChange(c) }
                    )) {
                        ForEach(engine.models, id: \.id) { Text($0.label).tag($0.id) }
                    }
                    Picker("Voice", selection: Binding(
                        get: { choice.voice },
                        set: { var c = choice; c.voice = $0; onChange(c) }
                    )) {
                        ForEach(engine.voices, id: \.id) { Text($0.label).tag($0.id) }
                    }
                }
            }
        } header: {
            Text("Voice engine")
        } footer: {
            Text(engine?.models.first { $0.id == choice.model }?.note.appending(" ") ?? "")
                + Text("Applies from the pebble's next question.")
        }
    }
}
