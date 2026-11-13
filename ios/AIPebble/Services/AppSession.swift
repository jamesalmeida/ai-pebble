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
    let link = PebbleLink()
    let themes = ThemeStore()
    @ObservationIgnored let client: ConvexClientWithAuth<PebbleCredentials>
    @ObservationIgnored private var authWatch: AnyCancellable?
    @ObservationIgnored private var themeSend: Task<Void, Never>?
    /// The pebble picked in the app (set by `HomeView`), for `sendTheme`.
    @ObservationIgnored var selectedPebbleId: String?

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
        link.onApplied = { [weak self] pebbleId, applied in
            await self?.recordApplied(pebbleId, applied)
        }
    }

    /// The puck has it, so the account list should say so without waiting for
    /// its next firmware check. Best effort: that check corrects any miss.
    private func recordApplied(_ pebbleId: String, _ applied: PebbleLink.Applied) async {
        switch applied {
        case .order(let revision):
            try? await mutate("wifi:confirmApplied", ["deviceId": pebbleId, "revision": Double(revision)])
        case .forgot(let ssid):
            try? await mutate("wifi:forget", ["deviceId": pebbleId, "ssid": ssid])
        }
    }

    /// Firmware 59: put the theme in use on the selected pebble. Called only
    /// when the parent picks or edits a theme (Settings → Orb theme), so a
    /// second phone or iPad opening the app never overrides the choice. Waits
    /// for a pause in slider drags, then goes straight over Bluetooth if the
    /// puck is awake and nearby, and into Convex so its next reply carries it
    /// (META `rib`) if not.
    func sendTheme() {
        themeSend?.cancel()
        guard let pebbleId = selectedPebbleId, let bytes = themes.current.wireBytes else { return }
        themeSend = Task { [weak self] in
            try? await Task.sleep(for: .milliseconds(600))
            guard let self, !Task.isCancelled else { return }
            self.link.send(theme: bytes)
            try? await self.mutate("settings:setRibbonTheme",
                                   ["deviceId": pebbleId, "theme": bytes.base64EncodedString()])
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

    /// Run a mutation and ignore its return value.
    ///
    /// Never use ConvexMobile's non-generic `mutation(_:with:)`: it decodes
    /// the result as `String?`, so any mutation that returns an object (e.g.
    /// `settings:update`) throws *after the server already saved it*.
    ///
    /// Retries once only for transport failures (`InternalError`, e.g. the
    /// socket reconnecting). Server errors and decode problems are not retried,
    /// so a save that went through is never applied twice.
    func mutate(_ name: String, _ args: [String: ConvexEncodable?]) async throws {
        do {
            let _: AnyConvexValue = try await client.mutation(name, with: args)
        } catch ClientError.InternalError {
            try await Task.sleep(for: .milliseconds(1200))
            let _: AnyConvexValue = try await client.mutation(name, with: args)
        }
    }

    /// Live Convex query as an async sequence. Errors (e.g. a pebble that
    /// was just removed) end the stream quietly; views keep their last value.
    func feed<T: Decodable & Sendable>(
        _ name: String,
        _ args: [String: ConvexEncodable?]? = nil,
        as type: T.Type
    ) -> AsyncStream<T> {
        let publisher = client.subscribe(to: name, with: args, yielding: type)
        return AsyncStream { continuation in
            let cancellable = publisher.sink(
                receiveCompletion: { _ in continuation.finish() },
                receiveValue: { continuation.yield($0) }
            )
            continuation.onTermination = { _ in cancellable.cancel() }
        }
    }

    /// First value of a query (for one-off reads such as export).
    func once<T: Decodable & Sendable>(
        _ name: String,
        _ args: [String: ConvexEncodable?]? = nil,
        as type: T.Type
    ) async -> T? {
        for await value in feed(name, args, as: type) { return value }
        return nil
    }

    func signOut() async {
        link.use(pebbleId: nil)
        await client.logout()
        phase = .signedOut
    }
}
