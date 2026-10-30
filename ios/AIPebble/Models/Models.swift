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
    var id: String { _id }
    var isUnreadFlag: Bool { flagged == true && role == "assistant" && flagSeenAt == nil }
}

/// `markFlagsSeen` result.
struct MarkedFlags: Decodable {
    let marked: Double
}
