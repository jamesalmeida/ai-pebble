import SwiftUI

/// Links this phone to the puck, and sends it a Wi-Fi network straight over
/// Bluetooth, so the password never reaches Convex. Works with the puck
/// offline, which is the point.
struct BluetoothWifiView: View {
    enum Purpose {
        case addNetwork
        /// Stops once linked: the code is needed only this one time.
        case link
    }

    let pebbleId: String
    var purpose = Purpose.addNetwork
    @Environment(AppSession.self) private var session
    @Environment(\.dismiss) private var dismiss
    @State private var bluetooth = PebbleBluetooth()
    @State private var ssid = ""
    @State private var password = ""
    @State private var showPassword = false

    var body: some View {
        Form {
            switch bluetooth.phase {
            case .idle, .scanning:
                scanningSection
            case .unavailable(let message):
                Section { Text(message) }
            case .connecting(let name):
                progress("Connecting to \(name)…")
            case .pairing:
                progress("Enter the code shown on the pebble when your iPhone asks for it.")
            case .ready:
                networkForm
            case .linked:
                finished("Linked. Changes in the app now reach the pebble right away while its screen is on, and when it next wakes otherwise.")
            case .sending:
                progress("Sending…")
            case .joining(let name):
                progress("The pebble is joining \(name)…")
            case .connected(let name):
                finished("Connected to \(name).")
            case .saved(let current):
                finished("Saved. The pebble is staying on \(current) for now and will use the new network when it needs it.")
            case .failed(let message):
                Section {
                    Text(message)
                    Button("Try again") { bluetooth.scan() }
                }
            }
        }
        .navigationTitle(purpose == .link ? "Link pebble" : "Add a network")
        .navigationBarTitleDisplayMode(.inline)
        .onAppear {
            let link = session.link
            let pebbleId = pebbleId
            link.suspend()
            bluetooth.linkOnly = purpose == .link
            bluetooth.onLinked = { peripheral, key in
                link.store(pebbleId: pebbleId, peripheral: peripheral, key: key)
            }
            bluetooth.start()
        }
        .onDisappear {
            bluetooth.stop()
            session.link.resume()
        }
        .onChange(of: bluetooth.phase) { _, phase in
            switch phase {
            case .connected, .saved: password = ""
            default: break
            }
        }
    }

    private var scanningSection: some View {
        Section {
            if bluetooth.found.isEmpty {
                HStack(spacing: 12) {
                    ProgressView()
                    Text("Looking for a pebble…").foregroundStyle(.secondary)
                }
            }
            ForEach(bluetooth.found) { device in
                Button(device.name) { bluetooth.connect(device) }
            }
        } footer: {
            Text("On the pebble, press BOOT and PWR together, then tap Device → Add Wi-Fi.")
        }
    }

    private var networkForm: some View {
        Group {
            Section {
                TextField("Network name", text: $ssid)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                HStack {
                    Group {
                        if showPassword {
                            TextField("Password", text: $password)
                        } else {
                            SecureField("Password", text: $password)
                        }
                    }
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    Button(showPassword ? "Hide password" : "Show password",
                           systemImage: showPassword ? "eye.slash" : "eye") {
                        showPassword.toggle()
                    }
                    .labelStyle(.iconOnly)
                    .buttonStyle(.borderless)
                }
            } footer: {
                Text("The name must match exactly, including capitals and apostrophes. Leave the password empty for an open network. The password goes straight to the pebble and isn't stored in your account.")
            }
            Section {
                Button("Send to pebble") {
                    bluetooth.send(ssid: ssid, password: password)
                }
                .disabled(!PebbleWifiProtocol.isValidName(ssid) || !PebbleWifiProtocol.isValidPassword(password))
            } footer: {
                Text("For an iPhone hotspot, turn on Allow Others to Join and Maximize Compatibility, and keep the Personal Hotspot screen open.")
            }
            if let error = bluetooth.sendError {
                Section { Text(error).foregroundStyle(.red) }
            }
        }
    }

    private func progress(_ message: String) -> some View {
        Section {
            HStack(spacing: 12) {
                ProgressView()
                Text(message)
            }
        }
    }

    private func finished(_ message: String) -> some View {
        Section {
            Label(message, systemImage: "checkmark.circle.fill")
            Button("Done") { dismiss() }
        }
    }
}
