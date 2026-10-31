import SwiftUI

/// Starred replies (`favorites:listFavorites`) with Replay (re-spoken from
/// the saved text; original audio isn't kept).
struct FavoritesView: View {
    let pebble: Pebble
    @Environment(AppSession.self) private var session
    @State private var list: FavoriteList?
    private let player = ReplayPlayer.shared

    var body: some View {
        List {
            if let list {
                if list.favorites.isEmpty {
                    Text("No favorites yet. Tap the star next to a reply in a conversation.")
                        .foregroundStyle(.secondary)
                }
                ForEach(list.favorites) { fav in
                    HStack(alignment: .top, spacing: 12) {
                        VStack(alignment: .leading, spacing: 4) {
                            Text(fav.text)
                            Text(fav.threadTitle ?? Date(timeIntervalSince1970: fav.createdAt / 1000).formatted(date: .abbreviated, time: .shortened))
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer()
                        Button {
                            Task { await player.play(fav.id, using: session) }
                        } label: {
                            if player.loadingId == fav.id {
                                ProgressView()
                            } else {
                                Image(systemName: player.playingId == fav.id ? "stop.circle.fill" : "play.circle.fill")
                                    .font(.title2)
                            }
                        }
                        .buttonStyle(.borderless)
                        .accessibilityLabel(player.playingId == fav.id ? "Stop" : "Replay")
                    }
                    .swipeActions {
                        Button("Unstar", role: .destructive) {
                            Task {
                                try? await session.client.mutation(
                                    "favorites:setFavorite", with: ["messageId": fav.id, "favorited": false]
                                )
                            }
                        }
                    }
                }
            } else {
                ProgressView()
            }
        }
        .navigationTitle("Favorites")
        .onDisappear { player.stop() }
        .task(id: pebble.id) {
            for await value in session.feed("favorites:listFavorites", ["deviceId": pebble.id], as: FavoriteList.self) {
                list = value
            }
        }
    }
}
