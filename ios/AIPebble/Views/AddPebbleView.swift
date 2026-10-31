import SwiftUI

/// `devices:create`. The device token is shown once; the server only keeps a hash.
struct AddPebbleView: View {
    @Environment(AppSession.self) private var session
    @Environment(\.dismiss) private var dismiss
    @State private var name = ""
    @State private var created: CreatedPebble?
    @State private var error: String?
    @State private var working = false
    @AppStorage("selectedPebbleId") private var selectedId = ""

    var body: some View {
        NavigationStack {
            Form {
                if let created {
                    Section {
                        Text(created.token)
                            .font(.body.monospaced())
                            .textSelection(.enabled)
                        Button("Copy token", systemImage: "doc.on.doc") {
                            UIPasteboard.general.string = created.token
                        }
                    } header: {
                        Text("Device token")
                    } footer: {
                        Text("Shown once. Provision the pebble over USB with this token (scripts/provision-pebble.py). It can't be recovered later — add the pebble again if it's lost. Cancel deletes this pebble and its token, even if a device already used it.")
                    }
                    if let error {
                        Section { Text(error).foregroundStyle(.red) }
                    }
                } else {
                    Section {
                        TextField("Name this pebble", text: $name)
                    } footer: {
                        if let error { Text(error).foregroundStyle(.red) }
                    }
                }
            }
            // Once a token exists, leaving must be an explicit Done or Cancel.
            .interactiveDismissDisabled(created != nil)
            .navigationTitle("Add pebble")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Cancel") {
                        if created == nil { dismiss() } else { Task { await undo() } }
                    }
                    .disabled(working)
                }
                ToolbarItem(placement: .confirmationAction) {
                    if created == nil {
                        Button("Add") { Task { await create() } }
                            .disabled(working)
                    } else {
                        Button("Done") { dismiss() }
                    }
                }
            }
        }
    }

    /// Cancel after creating: delete the new pebble so the token stops working.
    private func undo() async {
        guard let created else { return }
        working = true
        defer { working = false }
        do {
            try await session.mutate("devices:remove", ["deviceId": created.deviceId])
            selectedId = ""
            dismiss()
        } catch {
            self.error = "Couldn't cancel. Check your connection and try again."
        }
    }

    private func create() async {
        working = true
        defer { working = false }
        do {
            let result: CreatedPebble = try await session.client.mutation(
                "devices:create", with: ["name": name.trimmingCharacters(in: .whitespacesAndNewlines)]
            )
            created = result
            selectedId = result.deviceId
        } catch {
            self.error = "Couldn't add the pebble."
        }
    }
}
