import Foundation

/// Same Convex deployment as the parent web app and the puck (dev for now).
enum ConvexConfig {
    static let cloudURL = "https://industrious-peacock-158.convex.cloud"
    /// HTTP actions (the puck's `/v1/utter`, the app's `/v1/app/utter`).
    static let siteURL = URL(string: "https://industrious-peacock-158.convex.site")!
}
