# AI Pebble (iOS)

Native iOS companion for the pebble (#111): parent portal now, kid mode later. Same Convex backend and parent account as the web app (`web/`), currently dev `industrious-peacock-158`.

- Bundle id `com.gsv.aipebble`, team `WZRRA4NFBY`, iOS 26+, iPhone + iPad.
- XcodeGen: edit `project.yml`, then `xcodegen generate` (the generated `AIPebble.xcodeproj` is committed so Xcode opens it directly).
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
| `AIPebble/Views/` | Sign in, pebble picker, Activity (History, unread flags, mark seen), thread view, Settings (Build section, sign out). |
| `scripts/archive-testflight.sh` | Archive + upload (template from `template-ios-docs`). |
| `docs/TESTFLIGHT-RELEASE.md` | One-time App Store Connect setup and release steps. |

## Phases (#111)

1. ✅ Sign in, pebble picker, read-only History + flags (this build).
2. APNs push for new flags (replaces email for #55).
3. Parent settings parity (voice engine, names, memories, quiet hours, Wi-Fi), following the web cleanup in #109.
4. Kid mode: hold-to-talk over the same `/v1/utter` framed stream.
5. Streaming upload / latency tuning (#104).
