# AI Pebble — TestFlight

Scripted path, same as Konteks / Memex / Sidney / Relay. Run from `ios/`.

## One-time setup

1. **App ID**: `com.gsv.aipebble` (team `WZRRA4NFBY`), registered 2026-10-30 via the ASC API as "AI Pebble" (bundle id resource `MFD58KWBDT`). The `--archive-only` rehearsal did **not** register it, so it was missing from the New App dropdown. No extra capabilities yet (push comes in phase 2).
2. **App Store Connect app** (must be done in the ASC website): Apps → + → New App → iOS, name **AI Pebble**, bundle id `com.gsv.aipebble`, SKU `aipebble-ios`, primary language English (U.S.).
3. Copy the numeric **Apple ID** (App Information) into `APPLE_APP_ID` in `scripts/archive-testflight.sh` and below, so each upload prints the TestFlight link.
4. **API key**: `ios/.env.local` with `AIPEBBLE_ASC_KEY_ID` / `AIPEBBLE_ASC_ISSUER_ID` (Admin team key, `.p8` in `~/.appstoreconnect/private_keys/`). If this checkout has no `ios/.env.local` (a worktree does not), the script reads the main checkout's `ios/.env.local`, then a Konteks key in `konteks-ios/.env.local` next to that main checkout. `AIPEBBLE_ASC_*` in the environment still wins.
5. TestFlight → Internal Testing: add yourself to a group so builds show up on your phone.

Apple ID: **6829080121** (App Store Connect record created 2026-10-30; the store name "AI Pebble" was taken, so the ASC name differs, while the home-screen name stays AI Pebble) → TestFlight link https://testflight.apple.com/v1/app/6829080121

## Each release

1. Bump `CURRENT_PROJECT_VERSION` (`YYYY.MM.DD.N`, both places in `project.yml`), `xcodegen generate`, update `AIPebble/Resources/RELEASE-NOTES.md`, commit.
2. Rehearse: `bash scripts/archive-testflight.sh --archive-only`.
3. Upload (announce first; uses up the build number): `bash scripts/archive-testflight.sh --confirm`.
4. Apple processing takes ~5–15 min; then the build appears in TestFlight.

Never let export manage the version/build number; the committed build number is the truth.
