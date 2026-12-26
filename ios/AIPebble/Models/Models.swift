import ConvexMobile
import Foundation

/// Mirrors `devices.list` (fields the app uses).
struct Pebble: Decodable, Identifiable, Hashable {
    let _id: String
    let name: String
    let firmwareVersion: Double?
    var id: String { _id }
}

/// Mirrors `messages.listHistory`.
struct HistoryBundle: Decodable {
    let threads: [HistoryThread]
    let earlier: [HistoryMessage]
    let unreadFlagCount: Double
}

struct HistoryThread: Decodable, Identifiable, Hashable {
    let _id: String
    let startedAt: Double
    let title: String?
    let flagged: Bool
    let messages: [HistoryMessage]
    var id: String { _id }
    var startedDate: Date { Date(timeIntervalSince1970: startedAt / 1000) }
}

struct HistoryMessage: Decodable, Identifiable, Hashable {
    let _id: String
    let role: String
    let text: String
    let createdAt: Double
    let flagged: Bool?
    let flagReason: String?
    let flagSeverity: String?
    let flagSeenAt: Double?
    let favorited: Bool?
    /// "app" when the question was asked on the Talk tab instead of the puck.
    let via: String?
    var id: String { _id }
    var isUnreadFlag: Bool { flagged == true && role == "assistant" && flagSeenAt == nil }
}

/// `markFlagsSeen` result.
struct MarkedFlags: Decodable {
    let marked: Double
}

/// Mirrors `settings:getForDevice`. Mutable so a change can be applied
/// to the latest server copy and saved as a whole (`settings:update`).
struct PebbleSettings: Decodable, Equatable {
    var childName: String
    var assistantName: String?
    var systemPrompt: String
    var voiceId: String
    var voiceProvider: String?
    var voiceModel: String?
    var paused: Bool
    var autoPauseOnFlag: Bool?
    var quietHoursEnabled: Bool?
    var quietHoursStart: String?
    var quietHoursEnd: String?
    var quietHoursTimeZone: String?
    var brightness: Double?
    var volume: Double?
    var responseTimer: Bool?
    var idlePreconnect: Bool?

    /// Arguments for `settings:update`. Optional fields are omitted when nil
    /// (Convex `v.optional` rejects null) and numbers are sent as Double
    /// (Swift integers encode as Convex int64, which `v.number` rejects).
    func updateArgs(deviceId: String) -> [String: ConvexEncodable?] {
        var args: [String: ConvexEncodable?] = [
            "deviceId": deviceId,
            "childName": childName,
            "assistantName": assistantName ?? "",
            "systemPrompt": systemPrompt,
            "voiceId": voiceId,
            "paused": paused,
            "autoPauseOnFlag": autoPauseOnFlag ?? false,
            "quietHoursEnabled": quietHoursEnabled ?? false,
            "responseTimer": responseTimer ?? false,
            "idlePreconnect": idlePreconnect ?? false,
        ]
        if let voiceProvider { args["voiceProvider"] = voiceProvider }
        if let voiceModel { args["voiceModel"] = voiceModel }
        if let quietHoursStart { args["quietHoursStart"] = quietHoursStart }
        if let quietHoursEnd { args["quietHoursEnd"] = quietHoursEnd }
        if let quietHoursTimeZone { args["quietHoursTimeZone"] = quietHoursTimeZone }
        if let brightness { args["brightness"] = brightness }
        if let volume { args["volume"] = volume }
        return args
    }
}

/// `settings:voiceEngines` (providers with a key on this deployment).
struct VoiceEngine: Decodable, Identifiable, Hashable {
    struct Model: Decodable, Hashable { let id: String; let label: String; let note: String }
    struct Voice: Decodable, Hashable { let id: String; let label: String }
    let id: String
    let label: String
    let models: [Model]
    let defaultModel: String
    let voices: [Voice]
    let defaultVoice: String
}

struct PublishedFirmware: Decodable { let version: Double }

/// `memories:listForDevice`.
struct MemoryList: Decodable {
    struct Memory: Decodable, Identifiable, Hashable {
        let _id: String
        let text: String
        let source: String
        let createdAt: Double
        var id: String { _id }
    }
    let memories: [Memory]
    let usedChars: Double
}

struct MemoryAddResult: Decodable {
    let ok: Bool
    let reason: String?
    let already: Bool
}

/// `wifi:getForDevice` (names only; passwords never leave the puck).
struct WifiSnapshot: Decodable, Equatable {
    let ssids: [String]
    let connected: String?
    let reportedAt: Double
    let appliedRevision: Double?
    let priority: [String]
    let revision: Double
}

/// `favorites:listFavorites`.
struct FavoriteList: Decodable {
    struct Favorite: Decodable, Identifiable, Hashable {
        let _id: String
        let text: String
        let createdAt: Double
        let favoritedAt: Double
        let threadTitle: String?
        var id: String { _id }
    }
    let favorites: [Favorite]
}

/// `latency:listRecent` row.
struct LatencySample: Decodable, Identifiable, Hashable {
    let _id: String
    let createdAt: Double
    let source: String
    let tFirstAudioMs: Double?
    let firmwareVersion: Double?
    let turnId: String?
    let voiceEngine: String?
    var id: String { _id }
}

/// `devices:create` — the token is shown once and never stored here.
struct CreatedPebble: Decodable {
    let deviceId: String
    let token: String
}

/// Convex `v.bytes()` arrives as `{"$bytes": "<base64>"}`.
struct ConvexBytes: Decodable {
    let data: Data
    private enum CodingKeys: String, CodingKey { case bytes = "$bytes" }
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        data = Data(base64Encoded: try c.decode(String.self, forKey: .bytes)) ?? Data()
    }
}

/// `messages:exportHistory`.
struct HistoryExport: Decodable {
    let deviceName: String
    let friendName: String
    let threads: [HistoryThread]
    let earlier: [HistoryMessage]
}

/// Accepts any Convex return value (object, null, number…) and discards it.
struct AnyConvexValue: Decodable {
    init(from decoder: Decoder) throws {}
}
