import SwiftUI

/// A glass sphere around the ribbon, so it reads as an object on the app's
/// black background (James: "make it look like a 3-D orb", after the glass
/// dome in the reference video). Pure decoration: layered gradients over the
/// ribbon, no extra rendering work for the ribbon itself.
struct GlassOrb<Content: View>: View {
    /// Theme colours, top to bottom; tint the light pooling in the glass.
    let tint: [Color]
    @ViewBuilder var content: Content

    var body: some View {
        GeometryReader { geo in
            let d = min(geo.size.width, geo.size.height)
            ZStack {
                // The glass body: very dark, a little lighter where the light enters.
                Circle().fill(RadialGradient(
                    colors: [Color(red: 0.07, green: 0.08, blue: 0.12), Color(red: 0.01, green: 0.01, blue: 0.02)],
                    center: UnitPoint(x: 0.42, y: 0.36), startRadius: 0, endRadius: d * 0.62))
                // The ribbon's black becomes the glass behind it.
                content.blendMode(.screen)
                // Depth: the sphere darkens toward its edge.
                Circle().fill(RadialGradient(stops: [
                    .init(color: .clear, location: 0.58),
                    .init(color: .black.opacity(0.6), location: 1),
                ], center: .center, startRadius: 0, endRadius: d / 2))
                // Light from the ribbon pooling in the bottom of the glass.
                Ellipse()
                    .fill(LinearGradient(colors: tint, startPoint: .leading, endPoint: .trailing))
                    .frame(width: d * 0.6, height: d * 0.11)
                    .offset(y: d * 0.37)
                    .blur(radius: d * 0.05)
                    .opacity(0.3)
                    .blendMode(.screen)
                // Window reflection across the top.
                Ellipse()
                    .fill(LinearGradient(colors: [.white.opacity(0.17), .white.opacity(0.03), .white.opacity(0)],
                                         startPoint: .top, endPoint: .bottom))
                    .frame(width: d * 0.6, height: d * 0.24)
                    .offset(x: -d * 0.03, y: -d * 0.32)
                    .blur(radius: d * 0.01)
                // A small bright glint.
                Circle()
                    .fill(.white.opacity(0.75))
                    .frame(width: d * 0.024, height: d * 0.024)
                    .offset(x: -d * 0.24, y: -d * 0.31)
                    .blur(radius: d * 0.005)
                // The rim, catching light at the top left.
                Circle().strokeBorder(LinearGradient(
                    colors: [.white.opacity(0.42), .white.opacity(0.05), .white.opacity(0.16)],
                    startPoint: .topLeading, endPoint: .bottomTrailing), lineWidth: max(1, d * 0.006))
            }
            .frame(width: d, height: d)
            .clipShape(Circle())
            .position(x: geo.size.width / 2, y: geo.size.height / 2)
        }
        .aspectRatio(1, contentMode: .fit)
        // A faint halo in the theme's colour lifts it off the background.
        .shadow(color: (tint.dropFirst(tint.count / 2).first ?? .white).opacity(0.22), radius: 36)
        .accessibilityElement(children: .combine)
    }
}

extension RibbonTheme {
    var swiftUIColors: [Color] { colors.map(RibbonTheme.color) }
}
