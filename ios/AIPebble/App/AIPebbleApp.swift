import SwiftUI

@main
struct AIPebbleApp: App {
    @State private var session = AppSession()

    var body: some Scene {
        WindowGroup {
            RootView()
                .environment(session)
                .tint(.accentColor)
                .task { await session.restore() }
        }
    }
}
