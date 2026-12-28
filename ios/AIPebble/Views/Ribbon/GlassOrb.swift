import SwiftUI

/// Liquid-glass circular orb matching the pebble's firmware 62 renderer:
/// animated chromatic glass bezel ring synced to the user's `RibbonTheme`,
/// expanding RGB-dispersed shockwave ripple on transitions, and smooth
/// semantic emerald confirm / crimson cancel glows. Pure SwiftUI (no Metal).
struct GlassOrb<Content: View>: View {
    /// Theme colours, top to bottom; drive both the glass bezel and bottom pool.
    let tint: [Color]
    var state: RibbonState = .idle
    var rippleTrigger: Int = 0
    var confirmTrigger: Int = 0
    var cancelTrigger: Int = 0
    @ViewBuilder var content: Content

    @State private var rippleStart: Date?
    @State private var confirmStart: Date?
    @State private var cancelStart: Date?
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase

    var body: some View {
        let paused = reduceMotion || scenePhase != .active
        GeometryReader { geo in
            let d = min(geo.size.width, geo.size.height)
            TimelineView(.animation(minimumInterval: nil, paused: paused)) { ctx in
                let t = ctx.date.timeIntervalSinceReferenceDate
                let speed: Double = state == .thinking ? 2.4 : (state == .listening || state == .talking ? 1.15 : 0.75)
                let angle1 = Angle.radians(t * 0.95 * speed)
                let angle2 = Angle.radians(-t * 0.65 * speed + 1.2)
                let rippleU = progress(from: rippleStart, now: ctx.date, duration: 0.72)
                let confirmU = progress(from: confirmStart, now: ctx.date, duration: 0.75)
                let cancelU = progress(from: cancelStart, now: ctx.date, duration: 0.65)
                let confirmMix = confirmU.map { $0 < 0.22 ? $0 / 0.22 : 1.0 - ($0 - 0.22) / 0.78 } ?? 0
                let cancelMix = cancelU.map { $0 < 0.25 ? $0 / 0.25 : 1.0 - ($0 - 0.25) / 0.75 } ?? 0
                let rimImpact: Double = rippleU.map { u in
                    let eased = 1.0 - pow(1.0 - u, 3)
                    let dist = (eased - 0.92) / 0.14
                    return exp(-dist * dist) * 0.75
                } ?? 0

                ZStack {
                    // Pure OLED black interior with a subtle dark-glass center depth.
                    Circle().fill(RadialGradient(
                        colors: [Color(red: 0.04, green: 0.05, blue: 0.08), Color.black],
                        center: UnitPoint(x: 0.45, y: 0.40), startRadius: 0, endRadius: d * 0.56))

                    // Center voice ribbon blended additively into the glass.
                    content.blendMode(.screen)

                    // Rising crimson bottom glow on cancel.
                    if cancelMix > 0.005 {
                        RadialGradient(
                            colors: [
                                Color(red: 1.0, green: 0.22, blue: 0.12).opacity(0.65 * cancelMix),
                                Color(red: 0.85, green: 0.12, blue: 0.08).opacity(0.22 * cancelMix),
                                .clear,
                            ],
                            center: UnitPoint(x: 0.5, y: 1.05),
                            startRadius: 0,
                            endRadius: d * 0.52
                        )
                        .blendMode(.screen)
                    }

                    // Expanding RGB-dispersed refractive glass shockwave.
                    if let u = rippleU {
                        let eased = 1.0 - pow(1.0 - u, 3)
                        let fade = (1.0 - u * 0.65) * sin(min(1.0, u * 4.0) * .pi * 0.5)
                        let waveD = max(4, d * eased * 1.04)
                        ZStack {
                            // Outer cool cyan dispersion ridge
                            Circle()
                                .stroke(Color(red: 0.25, green: 0.82, blue: 1.0).opacity(0.55 * fade),
                                        lineWidth: max(2, d * 0.022))
                                .frame(width: waveD * 1.025, height: waveD * 1.025)
                                .blur(radius: d * 0.018)
                            // Center crisp glass specular crest
                            Circle()
                                .stroke(Color.white.opacity(0.70 * fade),
                                        lineWidth: max(1.5, d * 0.012))
                                .frame(width: waveD, height: waveD)
                                .blur(radius: d * 0.008)
                            // Inner warm amber dispersion ridge
                            Circle()
                                .stroke(Color(red: 1.0, green: 0.62, blue: 0.24).opacity(0.50 * fade),
                                        lineWidth: max(2, d * 0.020))
                                .frame(width: max(2, waveD * 0.975), height: max(2, waveD * 0.975))
                                .blur(radius: d * 0.018)
                        }
                        .blendMode(.screen)
                    }

                    // Chromatic glass bezel outer halo (theme-synced + semantic morph).
                    let ringColors = bezelPalette(confirmMix: confirmMix, cancelMix: cancelMix)
                    Circle()
                        .inset(by: d * 0.022)
                        .stroke(
                            AngularGradient(colors: ringColors, center: .center, angle: angle1),
                            lineWidth: d * (0.042 + 0.014 * rimImpact + 0.012 * confirmMix)
                        )
                        .blur(radius: d * 0.032)
                        .opacity(min(1.0, 0.82 + 0.35 * rimImpact + 0.25 * confirmMix))
                        .blendMode(.screen)

                    // Crisp luminous specular filament hugging the glass rim.
                    Circle()
                        .inset(by: d * 0.014)
                        .stroke(
                            AngularGradient(
                                colors: [
                                    .white.opacity(0.92),
                                    ringColors.first?.opacity(0.55) ?? .cyan.opacity(0.55),
                                    .white.opacity(0.28),
                                    ringColors[ringColors.count / 2].opacity(0.75),
                                    .white.opacity(0.92),
                                ],
                                center: .center,
                                angle: angle2
                            ),
                            lineWidth: max(1.5, d * (0.011 + 0.005 * rimImpact))
                        )
                        .blur(radius: d * 0.004)
                        .blendMode(.screen)

                    // Subtle top curved-glass reflection.
                    Ellipse()
                        .fill(LinearGradient(
                            colors: [.white.opacity(0.11), .white.opacity(0.02), .clear],
                            startPoint: .top, endPoint: .bottom))
                        .frame(width: d * 0.56, height: d * 0.18)
                        .offset(x: -d * 0.02, y: -d * 0.34)
                        .blur(radius: d * 0.012)

                    // Emerald confirm checkmark overlay.
                    if confirmMix > 0.02 {
                        Image(systemName: "checkmark")
                            .font(.system(size: d * 0.22, weight: .bold, design: .rounded))
                            .foregroundStyle(Color(red: 0.42, green: 1.0, blue: 0.74))
                            .shadow(color: Color(red: 0.05, green: 0.95, blue: 0.55).opacity(0.9), radius: d * 0.06)
                            .scaleEffect(0.86 + 0.14 * confirmMix)
                            .opacity(confirmMix)
                    }
                }
                .frame(width: d, height: d)
                .clipShape(Circle())
                .position(x: geo.size.width / 2, y: geo.size.height / 2)
            }
        }
        .aspectRatio(1, contentMode: .fit)
        .shadow(color: (tint.dropFirst(tint.count / 2).first ?? .cyan).opacity(0.24), radius: 28)
        .onChange(of: rippleTrigger) { if !reduceMotion { rippleStart = .now } }
        .onChange(of: confirmTrigger) { if !reduceMotion { confirmStart = .now } }
        .onChange(of: cancelTrigger) { if !reduceMotion { cancelStart = .now } }
        .accessibilityElement(children: .combine)
    }

    private func progress(from start: Date?, now: Date, duration: TimeInterval) -> Double? {
        guard let start else { return nil }
        let u = now.timeIntervalSince(start) / duration
        guard u >= 0, u < 1 else { return nil }
        return u
    }

    private func bezelPalette(confirmMix: Double, cancelMix: Double) -> [Color] {
        if confirmMix > 0.35 {
            let emerald = Color(red: 0.08, green: 0.98, blue: 0.58)
            let mint = Color(red: 0.55, green: 1.0, blue: 0.82)
            return [emerald, mint, emerald, Color(red: 0.04, green: 0.78, blue: 0.46), emerald]
        }
        if cancelMix > 0.35 {
            let crimson = Color(red: 1.0, green: 0.22, blue: 0.14)
            let ember = Color(red: 1.0, green: 0.48, blue: 0.20)
            return [crimson, ember, crimson.opacity(0.45), ember, crimson]
        }
        let base = tint.isEmpty ? [.blue, .cyan, .orange, .blue] : tint
        return base + [base[0]]
    }
}

extension RibbonTheme {
    var swiftUIColors: [Color] { colors.map(RibbonTheme.color) }
}
