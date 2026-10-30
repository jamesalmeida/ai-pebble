import SwiftUI

/// Same parent account as the web app (Convex Auth email + password).
struct SignInView: View {
    @Environment(AppSession.self) private var session
    @State private var email = ""
    @State private var password = ""

    var body: some View {
        VStack(spacing: 24) {
            Spacer()
            Image(systemName: "circle.circle.fill")
                .font(.system(size: 64))
                .foregroundStyle(.tint)
            VStack(spacing: 6) {
                Text("AI Pebble")
                    .font(.largeTitle.bold())
                Text("Sign in with your parent account.")
                    .foregroundStyle(.secondary)
            }
            VStack(spacing: 12) {
                TextField("Email", text: $email)
                    .textContentType(.username)
                    .keyboardType(.emailAddress)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                SecureField("Password", text: $password)
                    .textContentType(.password)
                    .onSubmit(submit)
            }
            .textFieldStyle(.roundedBorder)
            if let error = session.signInError {
                Text(error)
                    .font(.footnote)
                    .foregroundStyle(.red)
            }
            Button(action: submit) {
                if session.signingIn {
                    ProgressView()
                        .frame(maxWidth: .infinity)
                } else {
                    Text("Sign in")
                        .frame(maxWidth: .infinity)
                }
            }
            .buttonStyle(.borderedProminent)
            .controlSize(.large)
            .disabled(session.signingIn || email.isEmpty || password.isEmpty)
            Spacer()
        }
        .padding(32)
        .frame(maxWidth: 480)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(Color.black)
    }

    private func submit() {
        guard !session.signingIn else { return }
        Task { await session.signIn(email: email, password: password) }
    }
}
