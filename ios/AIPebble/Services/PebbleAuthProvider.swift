import ConvexMobile
import Foundation

/// Tokens returned by Convex Auth (`auth:signIn`). `token` is the JWT Convex
/// checks; `refreshToken` rotates on every refresh and lives in the Keychain.
struct PebbleCredentials: Decodable, Sendable {
    let token: String
    let refreshToken: String
}

private struct SignInResult: Decodable {
    let tokens: PebbleCredentials?
}

enum PebbleAuthError: LocalizedError {
    case missingCredentials
    case noSession
    case rejected

    var errorDescription: String? {
        switch self {
        case .missingCredentials: "Enter your email and password."
        case .noSession: "Please sign in."
        case .rejected: "That email and password didn't work."
        }
    }
}

/// Serializes refreshes: Convex Auth refresh tokens are single-use, so two
/// concurrent refreshes with the same token would sign the user out.
private actor RefreshGate {
    private var inFlight: Task<PebbleCredentials, Error>?

    func run(_ work: @escaping @Sendable () async throws -> PebbleCredentials) async throws
        -> PebbleCredentials
    {
        if let inFlight { return try await inFlight.value }
        let task = Task { try await work() }
        inFlight = task
        defer { inFlight = nil }
        return try await task.value
    }
}

/// Email + password sign-in against the same `@convex-dev/auth` Password
/// provider the parent web app uses (#111). The parent account is shared.
final class PebbleAuthProvider: AuthProvider, @unchecked Sendable {
    typealias T = PebbleCredentials

    private static let refreshAccount = "convexAuthRefreshToken"
    /// Unauthenticated client used only for `auth:signIn` calls.
    private let authClient = ConvexClient(deploymentUrl: ConvexConfig.cloudURL)
    private let gate = RefreshGate()

    /// Set by the sign-in form right before `ConvexClientWithAuth.login()`.
    var pendingEmail = ""
    var pendingPassword = ""

    func login(onIdToken: @Sendable @escaping (String?) -> Void) async throws -> PebbleCredentials {
        let email = pendingEmail.trimmingCharacters(in: .whitespacesAndNewlines)
        let password = pendingPassword
        pendingPassword = ""
        guard !email.isEmpty, !password.isEmpty else { throw PebbleAuthError.missingCredentials }
        let params: [String: ConvexEncodable?] = [
            "email": email,
            "password": password,
            "flow": "signIn",
        ]
        let result: SignInResult
        do {
            result = try await authClient.action(
                "auth:signIn",
                with: ["provider": "password", "params": params]
            )
        } catch {
            throw PebbleAuthError.rejected
        }
        guard let tokens = result.tokens else { throw PebbleAuthError.rejected }
        Keychain.write(tokens.refreshToken, for: Self.refreshAccount)
        // The client takes the token from the return value. Calling `onIdToken`
        // here as well re-registers auth and reconnects the socket, which can
        // drop an in-flight mutation (seen as "Couldn't save" right after a
        // session refresh).
        return tokens
    }

    func loginFromCache(onIdToken: @Sendable @escaping (String?) -> Void) async throws
        -> PebbleCredentials
    {
        let tokens = try await gate.run { [authClient] in
            guard let refresh = Keychain.read(Self.refreshAccount) else {
                throw PebbleAuthError.noSession
            }
            let result: SignInResult = try await authClient.action(
                "auth:signIn",
                with: ["refreshToken": refresh]
            )
            guard let tokens = result.tokens else {
                Keychain.delete(Self.refreshAccount)
                throw PebbleAuthError.noSession
            }
            Keychain.write(tokens.refreshToken, for: Self.refreshAccount)
            return tokens
        }
        // See `login`: no `onIdToken` push; this also runs as the client's
        // pull-based refresh when the server rejects an expired token.
        return tokens
    }

    func logout() async throws {
        Keychain.delete(Self.refreshAccount)
    }

    func extractIdToken(from authResult: PebbleCredentials) -> String {
        authResult.token
    }

    var hasCachedSession: Bool { Keychain.read(Self.refreshAccount) != nil }
}
