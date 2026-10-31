import Foundation

/// Same plain-text / JSON layout as the web desk download (`historyExport.ts`).
enum HistoryExportFormat {
    private static let iso: ISO8601DateFormatter = {
        let f = ISO8601DateFormatter()
        f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        return f
    }()

    private static func isoString(_ ms: Double) -> String {
        iso.string(from: Date(timeIntervalSince1970: ms / 1000))
    }

    private static func role(_ role: String, friend: String) -> String {
        switch role {
        case "user": "Kid"
        case "system": "Note"
        default: friend.trimmingCharacters(in: .whitespaces).isEmpty ? "Ara" : friend
        }
    }

    private static func slug(_ name: String) -> String {
        let s = name.trimmingCharacters(in: .whitespaces)
            .replacingOccurrences(of: "[^a-zA-Z0-9]+", with: "-", options: .regularExpression)
            .trimmingCharacters(in: CharacterSet(charactersIn: "-"))
        return s.isEmpty ? "pebble" : s
    }

    static func filename(_ export: HistoryExport, ext: String, now: Date = .now) -> String {
        let day = String(iso.string(from: now).prefix(10))
        return "pebble-history-\(slug(export.deviceName))-\(day).\(ext)"
    }

    static func text(_ e: HistoryExport, now: Date = .now) -> String {
        var lines = [
            "Pebble History — \(e.deviceName)",
            "Friend: \(e.friendName.isEmpty ? "Ara" : e.friendName)",
            "Exported: \(iso.string(from: now))",
            "Range: recent History (same as the parent desk list)",
            "",
        ]
        if e.threads.isEmpty && e.earlier.isEmpty {
            lines += ["No conversations in this export.", ""]
            return lines.joined(separator: "\n")
        }
        func line(_ m: HistoryMessage) -> String {
            let flag = m.flagged == true ? " [flagged\(m.flagReason.map { ": \($0)" } ?? "")]" : ""
            return "\(role(m.role, friend: e.friendName)) · \(isoString(m.createdAt))\(flag)\n\(m.text)"
        }
        for t in e.threads {
            lines.append("=== \(t.title?.isEmpty == false ? t.title! : "Untitled")\(t.flagged ? " (flagged)" : "") ===")
            lines.append(isoString(t.startedAt))
            lines.append("")
            for m in t.messages { lines += [line(m), ""] }
        }
        if !e.earlier.isEmpty {
            lines += ["=== Earlier ===", ""]
            for m in e.earlier { lines += [line(m), ""] }
        }
        return lines.joined(separator: "\n")
    }

    static func json(_ e: HistoryExport, now: Date = .now) -> String {
        func msg(_ m: HistoryMessage) -> [String: Any] {
            [
                "role": m.role, "text": m.text, "createdAt": isoString(m.createdAt),
                "flagged": m.flagged == true, "flagReason": m.flagReason ?? NSNull(),
            ]
        }
        let body: [String: Any] = [
            "deviceName": e.deviceName,
            "friendName": e.friendName,
            "exportedAt": iso.string(from: now),
            "from": NSNull(), "to": NSNull(),
            "threads": e.threads.map { t in
                [
                    "title": t.title ?? NSNull(), "startedAt": isoString(t.startedAt),
                    "flagged": t.flagged, "messages": t.messages.map(msg),
                ] as [String: Any]
            },
            "earlier": e.earlier.map(msg),
        ]
        let data = (try? JSONSerialization.data(withJSONObject: body, options: [.prettyPrinted, .sortedKeys])) ?? Data()
        return (String(data: data, encoding: .utf8) ?? "{}") + "\n"
    }
}
