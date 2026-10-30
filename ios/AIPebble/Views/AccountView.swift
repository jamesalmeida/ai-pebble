import GSVAbout
import SwiftUI

/// Settings tab. Pebble controls (voice engine, quiet hours, Wi-Fi…) come in
/// the next phases of #111; the web app still has them.
struct AccountView: View {
    let pebble: Pebble?
    @Environment(AppSession.self) private var session

    var body: some View {
        Form {
            if let pebble {
                Section("Pebble") {
                    LabeledContent("Name", value: pebble.name)
                    LabeledContent(
                        "Firmware",
                        value: pebble.firmwareVersion.map { String(Int($0)) } ?? "unknown"
                    )
                }
            }
            Section {
                Text("Voice engine, names, quiet hours and Wi-Fi are still in the parent web app for now.")
                    .font(.footnote)
                    .foregroundStyle(.secondary)
            }
            GSVBuildSection()
            Section {
                Button("Sign out", role: .destructive) {
                    Task { await session.signOut() }
                }
            }
        }
        .navigationTitle("Settings")
    }
}
