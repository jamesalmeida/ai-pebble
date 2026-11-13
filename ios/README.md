# AI Pebble (iOS)

Native iOS companion for the pebble (#111): parent portal now, kid mode later. Same Convex backend and parent account as the web app (`web/`), currently dev `industrious-peacock-158`.

- Bundle id `com.gsv.aipebble`, team `WZRRA4NFBY`, iOS 26+, iPhone + iPad.
- XcodeGen: edit `project.yml`, then `xcodegen generate` (the generated `AIPebble.xcodeproj` is committed so Xcode opens it directly).
- Mutations: always `session.mutate(...)` (or the generic `client.mutation` with a typed result). ConvexMobile's non-generic `mutation(_:with:)` decodes the result as `String?` and throws on object results even though the server saved.
- Convex encoding gotchas: send numbers as `Double` (Swift integers encode as Convex int64, which `v.number` rejects) and omit nil optionals (`null` fails `v.optional`). Voice models/voices come from `settings:voiceEngines`, not a Swift copy.
- Packages: `ConvexMobile` (convex-swift 0.8.1), `GSVAbout` (gsv-ios-kit 0.2.26).
- Build number `YYYY.MM.DD.N` in `project.yml` (both the global and target `CURRENT_PROJECT_VERSION`); bump `.N` per upload.

## Run

```bash
cd ios
xcodegen generate
open AIPebble.xcodeproj   # run on an Apple-silicon simulator or a device
```

ConvexMobile ships arm64-only simulator binaries, so x86_64 simulators are excluded.

## Structure

| Path | What |
| --- | --- |
| `AIPebble/Services/PebbleAuthProvider.swift` | Email + password sign-in via Convex Auth `auth:signIn` (same Password provider as the web desk). Refresh token in the Keychain; refreshes are serialized because Convex Auth refresh tokens are single-use. |
| `AIPebble/Services/AppSession.swift` | `ConvexClientWithAuth` + signed-in state. |
| `AIPebble/Models/Models.swift` | Decodable mirrors of `devices:list` / `messages:listHistory`. |
| `AIPebble/Views/` | Sign in, pebble picker, Activity (sidebar on wide screens, live conversations, search, flags, export, favorites + replay, stars), Settings (all desk settings, memories, Wi-Fi order and delete, Bluetooth link, add Wi-Fi over Bluetooth, latency log, system prompt, add pebble). |
| `AIPebble/Services/TalkSession.swift` | Talk tab: hold to talk as the selected pebble. Records 16 kHz PCM16 (AVAudioEngine), POSTs `/v1/app/utter` with the Convex Auth JWT, plays the framed stream as it arrives, and meters mic/speaker loudness for the orb. |
| `AIPebble/Services/UtterStream.swift` | `/v1/utter` frame parser, WAV header, delegate-based streaming request. Checked by `scripts/utter-stream-check` (`swiftc ios/AIPebble/Services/UtterStream.swift ios/scripts/utter-stream-check/main.swift -o /tmp/usc && /tmp/usc`). |
| `AIPebble/Views/Ribbon/RibbonOrbView.swift` | Ribbon orb: CPU port of `docs/ui-preview/ribbon-model.js` at 233 px (no Metal toolchain needed). |
| `AIPebble/Models/RibbonTheme.swift` | Orb themes: 8 examples, current + saved themes in UserDefaults (this device only). Settings → Orb theme. |
| `scripts/archive-testflight.sh` | Archive + upload (template from `template-ios-docs`). |
| `docs/TESTFLIGHT-RELEASE.md` | One-time App Store Connect setup and release steps. |

## Phases (#111)

1. ✅ Sign in, pebble picker, read-only History + flags (this build).
2. APNs push for new flags (replaces email for #55).
3. ✅ Parent settings parity (2026.10.31.1): every desk setting saves instantly via `settings:update` and syncs live both ways; memories, Wi-Fi order, favorites + replay, search, export, latency log, add/rename pebble.
4. ✅ Talk tab (2026.11.12.1): hold to talk as the selected pebble over the same framed stream (`/v1/app/utter`), with the ribbon orb and orb themes.
5. ✅ Glass orb + theme sync (2026.11.12.2): the orb sits in a glass sphere (`GlassOrb`); picking or editing a theme sends it to the selected pebble (Bluetooth command 4 when awake, Convex `settings:setRibbonTheme` → META `rib` otherwise). Needs firmware 59.
6. Streaming upload / latency tuning (#104).
