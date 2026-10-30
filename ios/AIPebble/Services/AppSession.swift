import Combine
import ConvexMobile
import Foundation
import Observation

/// App-wide Convex client + sign-in state.
@MainActor
@Observable
final class AppSession {
    enum Phase: Equatable {
        case starting
        case signedOut
        case signedIn
    }

    private(set) var phase: Phase = .starting
    private(set) var signInError: String?
    private(set) var signingIn = false

    @ObservationIgnored let auth = PebbleAuthProvider()
    @ObservationIgnored let client: ConvexClientWithAuth<PebbleCredentials>
    @ObservationIgnored private var authWatch: AnyCancellable?

    init() {
        client = ConvexClientWithAuth(deploymentUrl: ConvexConfig.cloudURL, authProvider: auth)
        authWatch = client.authState
            .receive(on: DispatchQueue.main)
            .sink { [weak self] state in
                guard let self else { return }
                switch state {
                case .authenticated: self.phase = .signedIn
                case .unauthenticated: if self.phase != .starting { self.phase = .signedOut }
                case .loading: break
                }
            }
    }

    /// Silent sign-in with the Keychain refresh token, if any.
    func restore() async {
        guard auth.hasCachedSession else {
            phase = .signedOut
            return
        }
        if case .failure = await client.loginFromCache() {
            phase = .signedOut
        }
    }

    func signIn(email: String, password: String) async {
        signingIn = true
        signInError = nil
        auth.pendingEmail = email
        auth.pendingPassword = password
        let result = await client.login()
        signingIn = false
        if case .failure(let error) = result {
            signInError = (error as? LocalizedError)?.errorDescription ?? "Sign-in failed."
            phase = .signedOut
        }
    }

    func signOut() async {
        await client.logout()
        phase = .signedOut
    }
}
