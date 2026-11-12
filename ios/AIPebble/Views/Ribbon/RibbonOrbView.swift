import SwiftUI

/// What the orb is doing. Matches the pebble's faces.
enum RibbonState: String, CaseIterable, Identifiable, Sendable {
    case idle, listening, thinking, talking
    var id: String { rawValue }
    var label: String { rawValue.capitalized }
    var voiced: Bool { self == .listening || self == .talking }
}

/// Motion state that carries across frames: eased speed/height/brightness and
/// phases that only ever move forward, so a state change never jumps.
/// A port of `Ribbon.advance` in docs/ui-preview/ribbon-model.js.
final class RibbonMotion {
    private struct Targets { var speed, amp, bright, spread: Float }
    private static let targets: [RibbonState: Targets] = [
        .idle: Targets(speed: 1, amp: 0.55, bright: 0.82, spread: 1),
        .listening: Targets(speed: 0.75, amp: 0.38, bright: 0.8, spread: 1.1),
        .thinking: Targets(speed: 2.4, amp: 0.85, bright: 0.95, spread: 0.3),
        .talking: Targets(speed: 0.9, amp: 0.42, bright: 0.86, spread: 1.1),
    ]

    private var live = Targets(speed: 1, amp: 0.55, bright: 0.82, spread: 1)
    private var phase: Float = 0
    private var ripplePhase: Float = 0
    private var level: Float = 0
    private var lastTime: Date?

    /// `voice` is the 0…1 loudness target for this frame (mic while listening,
    /// reply audio while talking); it is smoothed here like a VU meter.
    func advance(to now: Date, state: RibbonState, theme: RibbonTheme, voice: Float) {
        let dt = Float(min(0.1, max(0, lastTime.map { now.timeIntervalSince($0) } ?? 1.0 / 60)))
        lastTime = now
        let target = Self.targets[state]!
        let k = 1 - exp(-dt / 0.28)
        live.speed += (target.speed - live.speed) * k
        live.amp += (target.amp - live.amp) * k
        live.bright += (target.bright - live.bright) * k
        live.spread += (target.spread - live.spread) * k
        let goal = state.voiced ? min(1, max(0, voice)) : 0
        level += (goal - level) * (1 - exp(-dt / (goal > level ? 0.03 : 0.18)))
        let w = 0.35 + Float(theme.speed / 100) * 2.6
        phase += w * live.speed * dt
        ripplePhase += (2.2 + 2 * level * Float(theme.react / 100)) * dt * 2.7
    }

    /// Restart timing (after the view was hidden), without resetting phases.
    func pause() { lastTime = nil }

    /// Values the renderer needs this frame.
    var frame: RibbonFrame {
        RibbonFrame(phase: phase, ripplePhase: ripplePhase, amp: live.amp, bright: live.bright,
                    spread: live.spread, level: level)
    }
}

struct RibbonFrame {
    var phase, ripplePhase, amp, bright, spread, level: Float
}

/// Draws the ribbon into a small RGBA buffer, the way the gallery and the puck
/// would: per column, Gaussian strands from a lookup table, only inside the
/// band of rows the ribbon can reach. A port of `Ribbon.center` / `render` in
/// docs/ui-preview/ribbon-model.js, in the puck's 466 px space, sampled at
/// half resolution (233 px) and scaled up smoothly by SwiftUI.
final class RibbonRenderer {
    static let side = 233
    private static let scale: Float = 2 // 466 / 233
    private static let lutStep: Float = 32
    private static let lut: [Float] = (0..<(6 * 32 + 2)).map { i in
        let z = Float(i) / 32
        return exp(-z * z)
    }

    private var pixels = [UInt8](repeating: 0, count: side * side * 4)
    private var top = side / 2, bottom = side / 2

    init() {
        for i in stride(from: 3, to: pixels.count, by: 4) { pixels[i] = 255 }
    }

    @inline(__always) private static func gauss(_ z: Float) -> Float {
        z >= 6 ? 0 : lut[Int(z * lutStep)]
    }

    func render(_ f: RibbonFrame, theme: RibbonTheme) -> CGImage? {
        let side = Self.side
        let colors = theme.colors.map(RibbonTheme.rgb)
        let n = colors.count
        let react = Float(theme.react / 100)
        let level = f.level * react
        let stagger = Float(theme.stagger / 100) * 1.2
        let wave = Float(theme.wave / 100) * 72 * (f.amp + level * 1.3)
        let spread = Float(theme.spread / 100) * f.spread * 18
        let sigma = 1.6 + Float(theme.thickness / 100) * 6
        let glowWidth = sigma * 4.5
        let glow = Float(theme.glow / 100) * 0.45
        let reach = 2.4 * (glow > 0.005 ? glowWidth : sigma)
        let strandWeight = 0.8 + 0.4 * f.level * react
        let bright = f.bright + level * 0.35
        var centers = [Float](repeating: 0, count: n)
        var newTop = side, newBottom = 0

        pixels.withUnsafeMutableBufferPointer { px in
            for y in top..<bottom {
                for x in 0..<side {
                    let p = (y * side + x) * 4
                    px[p] = 0; px[p + 1] = 0; px[p + 2] = 0
                }
            }
            for x in 0..<side {
                let qx = (Float(x) + 0.5) * Self.scale
                let dx = qx - 233
                let u = dx / 233
                let half = (max(0, 233 * 233 - dx * dx)).squareRoot()
                let env = 0.4 + 0.6 * cos(u * .pi / 2)
                let fanBase = 1.5 + spread * pow(abs(u), 1.5)
                var lo = Float.infinity, hi = -Float.infinity
                for i in 0..<n {
                    let fi = Float(i)
                    let w = 0.72 * sin(.pi * 1.1 * u + f.phase + fi * stagger)
                        + 0.28 * sin(.pi * 2.3 * u - 0.63 * f.phase + 0.5 * fi * stagger)
                    let ripple = level * 20 * env * sin(.pi * 5.2 * u + f.ripplePhase + 1.7 * fi)
                    let fan = (fi - Float(n - 1) / 2) * fanBase
                    let c = 233 + wave * env * w + ripple + fan
                    centers[i] = c
                    lo = min(lo, c); hi = max(hi, c)
                }
                let y0 = max(Int(((lo - reach) / Self.scale).rounded(.down)),
                             Int(((233 - half) / Self.scale).rounded(.up)), 0)
                let y1 = min(Int(((hi + reach) / Self.scale).rounded(.up)),
                             Int(((233 + half) / Self.scale).rounded(.down)), side - 1)
                if y1 < y0 { continue }
                newTop = min(newTop, y0); newBottom = max(newBottom, y1 + 1)
                for y in y0...y1 {
                    let qy = (Float(y) + 0.5) * Self.scale
                    var r: Float = 0, g: Float = 0, b: Float = 0, core: Float = 0
                    for i in 0..<n {
                        let d = abs(qy - centers[i])
                        let k = Self.gauss(d / sigma)
                        let w = (k + glow * Self.gauss(d / glowWidth)) * strandWeight
                        r += colors[i].x * w; g += colors[i].y * w; b += colors[i].z * w
                        core += k
                    }
                    let white = max(0, core - 1) * 0.7
                    let p = (y * side + x) * 4
                    px[p] = UInt8(255 * (1 - exp(-1.6 * (r + white) * bright)))
                    px[p + 1] = UInt8(255 * (1 - exp(-1.6 * (g + white) * bright)))
                    px[p + 2] = UInt8(255 * (1 - exp(-1.6 * (b + white) * bright)))
                }
            }
        }
        if newTop >= newBottom { newTop = side / 2; newBottom = side / 2 }
        top = newTop; bottom = newBottom
        guard let provider = CGDataProvider(data: Data(pixels) as CFData) else { return nil }
        return CGImage(width: side, height: side, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: side * 4,
                       space: CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent)
    }
}

/// Converts microphone or speaker RMS (0…1 full scale) to a 0…1 level:
/// −60 dBFS is silent, −18 dBFS is full. Same mapping as the gallery.
enum VoiceLevel {
    static func fromRMS(_ rms: Float) -> Float {
        guard rms > 0 else { return 0 }
        return min(1, max(0, (20 * log10(rms) + 60) / 42))
    }

    /// A stand-in voice for previews: syllable bursts grouped into phrases.
    static func simulated(_ t: Double) -> Float {
        let syllable = max(0, sin(2 * .pi * 4.3 * t + 1.3 * sin(2 * .pi * 0.7 * t)))
        let phrase = sin(2 * .pi * 0.23 * t) > -0.55 ? 1.0 : 0.08
        return Float(min(1, pow(syllable, 1.5) * phrase * (0.62 + 0.3 * sin(2 * .pi * 1.7 * t))))
    }
}

/// The round ribbon orb. `voice` is read every frame, so pass something cheap
/// (a lock-protected meter), not an observed property.
struct RibbonOrbView: View {
    let theme: RibbonTheme
    var state: RibbonState = .idle
    var voice: () -> Float = { 0 }

    @State private var motion = RibbonMotion()
    @State private var renderer = RibbonRenderer()
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase

    var body: some View {
        let paused = reduceMotion || scenePhase != .active
        TimelineView(.animation(minimumInterval: nil, paused: paused)) { context in
            let _ = paused ? motion.pause() : motion.advance(
                to: context.date, state: state, theme: theme, voice: voice())
            if let image = renderer.render(motion.frame, theme: theme) {
                Image(decorative: image, scale: 1)
                    .resizable()
                    .interpolation(.high)
            } else {
                Color.black
            }
        }
        .aspectRatio(1, contentMode: .fit)
        .clipShape(Circle())
        .accessibilityElement()
        .accessibilityLabel("Ribbon orb, \(state.label)")
    }
}

#Preview {
    RibbonOrbView(theme: .prism)
        .padding()
        .background(.black)
}
