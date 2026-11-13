import Foundation
import Observation
import SwiftUI
import UIKit

/// The ribbon orb's look: 2–6 strand colours (top to bottom) and seven
/// 0–100 motion values. Same fields and ranges as the gallery concept
/// (`docs/ui-preview/ribbon-model.js`), so a theme can move to the puck later.
struct RibbonTheme: Codable, Hashable, Identifiable, Sendable {
    static let minStrands = 2
    static let maxStrands = 6

    var id: UUID
    var name: String
    var colors: [String]
    var wave: Double
    var speed: Double
    var stagger: Double
    var spread: Double
    var thickness: Double
    var glow: Double
    var react: Double

    /// Clamps every value and drops malformed colours (a theme read back from
    /// storage, or edited down to one strand, can never break the drawing).
    func normalized() -> RibbonTheme {
        var t = self
        var valid = colors.compactMap(Self.normalizeHex)
        if valid.count < Self.minStrands { valid = RibbonTheme.prism.colors }
        t.colors = Array(valid.prefix(Self.maxStrands))
        for key in [\RibbonTheme.wave, \.speed, \.stagger, \.spread, \.thickness, \.glow, \.react] {
            t[keyPath: key] = min(100, max(0, t[keyPath: key].isFinite ? t[keyPath: key] : 50)).rounded()
        }
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        t.name = trimmed.isEmpty ? "Untitled" : String(trimmed.prefix(40))
        return t
    }

    /// What the puck stores (firmware 59): colours plus the seven values,
    /// via Bluetooth or Convex `settings.ribbonTheme` (base64).
    var wireBytes: Data? {
        let t = normalized()
        return PebbleWifiProtocol.theme(
            colors: t.colors,
            values: [t.wave, t.speed, t.stagger, t.spread, t.thickness, t.glow, t.react].map { Int($0) }
        )
    }

    /// Same look, ignoring id and name (used to tick the matching theme).
    func looksLike(_ other: RibbonTheme) -> Bool {
        colors == other.colors && wave == other.wave && speed == other.speed && stagger == other.stagger
            && spread == other.spread && thickness == other.thickness && glow == other.glow && react == other.react
    }

    static func normalizeHex(_ hex: String) -> String? {
        let s = hex.trimmingCharacters(in: .whitespaces).lowercased()
        guard s.count == 7, s.first == "#", s.dropFirst().allSatisfy(\.isHexDigit) else { return nil }
        return s
    }

    static func rgb(_ hex: String) -> SIMD3<Float> {
        let v = UInt32(hex.dropFirst(), radix: 16) ?? 0xFFFFFF
        return SIMD3(Float((v >> 16) & 0xFF), Float((v >> 8) & 0xFF), Float(v & 0xFF)) / 255
    }

    static func color(_ hex: String) -> Color {
        let c = rgb(hex)
        return Color(red: Double(c.x), green: Double(c.y), blue: Double(c.z))
    }

    static func hex(_ color: Color) -> String {
        var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0, a: CGFloat = 0
        UIColor(color).getRed(&r, green: &g, blue: &b, alpha: &a)
        let c = [r, g, b].map { Int((min(1, max(0, $0)) * 255).rounded()) }
        return String(format: "#%02x%02x%02x", c[0], c[1], c[2])
    }
}

// MARK: Built-in themes

extension RibbonTheme {
    private static func preset(_ uuid: String, _ name: String, _ colors: [String],
                               _ v: (Double, Double, Double, Double, Double, Double, Double)) -> RibbonTheme {
        RibbonTheme(id: UUID(uuidString: uuid)!, name: name, colors: colors, wave: v.0, speed: v.1,
                    stagger: v.2, spread: v.3, thickness: v.4, glow: v.5, react: v.6)
    }

    /// The look from the reference video ("Like the clip" in the gallery).
    static let prism = preset("6A1D3A50-0000-4000-8000-000000000001", "Prism",
                              ["#2f6bff", "#38d6ff", "#fff1b8", "#ff9a2e", "#ff3b4e"], (55, 35, 30, 55, 25, 55, 70))

    /// Read-only examples. The first four match the gallery presets.
    static let presets: [RibbonTheme] = [
        prism,
        preset("6A1D3A50-0000-4000-8000-000000000002", "Ocean",
               ["#1f3cff", "#00a8ff", "#3ff2d0", "#b9fff4"], (45, 25, 45, 40, 30, 65, 65)),
        preset("6A1D3A50-0000-4000-8000-000000000003", "Sunset",
               ["#ffd25a", "#ff8a3d", "#ff3d6e", "#b23dff"], (60, 30, 35, 60, 25, 50, 70)),
        preset("6A1D3A50-0000-4000-8000-000000000004", "Aurora",
               ["#5bff9d", "#2fd2ff", "#8a5cff", "#ff5cd6"], (70, 40, 60, 70, 20, 60, 75)),
        preset("6A1D3A50-0000-4000-8000-000000000005", "Ember",
               ["#ffe08a", "#ff9b2f", "#ff4b1f", "#c4161c"], (40, 20, 25, 35, 35, 70, 60)),
        preset("6A1D3A50-0000-4000-8000-000000000006", "Candy",
               ["#ff8ad8", "#c58aff", "#8ab4ff", "#8affe1", "#fff38a"], (65, 45, 70, 80, 18, 45, 80)),
        preset("6A1D3A50-0000-4000-8000-000000000007", "Moonlight",
               ["#9fb4ff", "#e8eeff", "#7b8cbf"], (30, 15, 20, 30, 40, 75, 55)),
        preset("6A1D3A50-0000-4000-8000-000000000008", "Jungle",
               ["#d7ff5b", "#46e37a", "#11b59a", "#1f6f8b"], (55, 30, 50, 60, 25, 55, 70)),
    ]
}

/// The theme in use plus the parent's saved themes. Kept on this phone or
/// iPad (UserDefaults). Picking or editing one in Settings → Orb theme puts
/// it on the selected pebble (`AppSession.sendTheme`).
@MainActor
@Observable
final class ThemeStore {
    private static let currentKey = "ribbonTheme.current"
    private static let savedKey = "ribbonTheme.saved"
    @ObservationIgnored private let defaults: UserDefaults

    var current: RibbonTheme {
        didSet { persist(current, Self.currentKey) }
    }
    private(set) var saved: [RibbonTheme] {
        didSet { persist(saved, Self.savedKey) }
    }

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        current = (Self.load(RibbonTheme.self, Self.currentKey, defaults) ?? .prism).normalized()
        saved = (Self.load([RibbonTheme].self, Self.savedKey, defaults) ?? []).map { $0.normalized() }
    }

    func use(_ theme: RibbonTheme) {
        current = theme.normalized()
    }

    /// Saves the current look under a new name. A saved theme with the same
    /// name is replaced, so "Save" twice doesn't pile up copies.
    @discardableResult
    func saveCurrent(as name: String) -> RibbonTheme {
        var copy = current
        copy.id = UUID()
        copy.name = name
        copy = copy.normalized()
        if let i = saved.firstIndex(where: { $0.name.caseInsensitiveCompare(copy.name) == .orderedSame }) {
            copy.id = saved[i].id
            saved[i] = copy
        } else {
            saved.append(copy)
        }
        current.name = copy.name
        current.id = copy.id  // Linked, so later edits can "Save changes" into it.
        return copy
    }

    /// The saved theme the current look was picked from (or last saved as),
    /// when it has been edited since. Its row offers "Save changes".
    func hasUnsavedChanges(to theme: RibbonTheme) -> Bool {
        current.id == theme.id && saved.contains { $0.id == theme.id } && !current.looksLike(theme)
    }

    /// Overwrites that saved theme with the current look, keeping its name.
    func updateSaved(_ id: UUID) {
        guard let i = saved.firstIndex(where: { $0.id == id }) else { return }
        var copy = current
        copy.id = id
        copy.name = saved[i].name
        saved[i] = copy.normalized()
        current.name = saved[i].name
    }

    func deleteSaved(_ id: UUID) {
        saved.removeAll { $0.id == id }
    }

    private func persist<T: Encodable>(_ value: T, _ key: String) {
        if let data = try? JSONEncoder().encode(value) { defaults.set(data, forKey: key) }
    }

    private static func load<T: Decodable>(_ type: T.Type, _ key: String, _ defaults: UserDefaults) -> T? {
        guard let data = defaults.data(forKey: key) else { return nil }
        return try? JSONDecoder().decode(type, from: data)
    }
}
