#!/usr/bin/env bash
#
# Archive AI Pebble (ios/ in this repo) and upload to TestFlight (Konteks / Memex / Sidney model).
#
# ── One-time setup ──────────────────────────────────────────────────
#   1. ASC Team Key (ADMIN) → ~/.appstoreconnect/private_keys/AuthKey_<ID>.p8
#   2. .env.local:
#        AIPEBBLE_ASC_KEY_ID=<KEYID>
#        AIPEBBLE_ASC_ISSUER_ID=<issuer uuid>
#
# ── Usage ───────────────────────────────────────────────────────────
#   bash scripts/archive-testflight.sh --archive-only
#   bash scripts/archive-testflight.sh --confirm
#
# Announce + get approval before --confirm (burns build number at Apple).
set -euo pipefail
cd "$(dirname "$0")/.."

MODE="${1:-}"
if [[ "$MODE" != "--confirm" && "$MODE" != "--archive-only" ]]; then
  echo "Usage: bash scripts/archive-testflight.sh --confirm|--archive-only" >&2
  exit 1
fi

# ── Customize per repo ──────────────────────────────────────────────
PROJECT=AIPebble.xcodeproj
SCHEME=AIPebble
TEAM_ID=WZRRA4NFBY
BUILD_DIR=build/testflight
ARCHIVE="$BUILD_DIR/AIPebble.xcarchive"
DIRTY_PATHS=(AIPebble AIPebble.xcodeproj project.yml scripts)
ENV_KEY=AIPEBBLE_ASC_KEY_ID
ENV_ISSUER=AIPEBBLE_ASC_ISSUER_ID
APPLE_APP_ID=""   # numeric Apple ID from App Store Connect → App Information

if [[ "${ALLOW_DIRTY_DEPLOY:-}" != "1" ]]; then
  dirty="$(git status --porcelain -- "${DIRTY_PATHS[@]}" 2>/dev/null || true)"
  if [[ -n "$dirty" ]]; then
    echo "✗ Uncommitted changes — commit first, or ALLOW_DIRTY_DEPLOY=1:" >&2
    echo "$dirty" | sed 's/^/    /' >&2
    exit 1
  fi
fi

read_env_from_file() {
  local name="$1" file="$2" val=""
  [[ -f "$file" ]] || { printf '%s' ""; return; }
  val="$(grep -E "^[[:space:]]*(export[[:space:]]+)?${name}[[:space:]]*=" "$file" \
         | tail -n1 | cut -d= -f2- \
         | sed -E 's/^[[:space:]]*//; s/[[:space:]]*$//; s/^"(.*)"$/\1/; s/^'\''(.*)'\''$/\1/' || true)"
  printf '%s' "$val"
}

read_env() {
  local name="$1" val="${!name:-}"
  [[ -z "$val" ]] && val="$(read_env_from_file "$name" .env.local)"
  if [[ -z "$val" ]]; then
    case "$name" in
      "$ENV_KEY") val="$(read_env_from_file KONTEKS_ASC_KEY_ID .env.local)" ;;
      "$ENV_ISSUER") val="$(read_env_from_file KONTEKS_ASC_ISSUER_ID .env.local)" ;;
    esac
  fi
  if [[ -z "$val" && -f ../../konteks-ios/.env.local ]]; then
    case "$name" in
      "$ENV_KEY") val="$(read_env_from_file KONTEKS_ASC_KEY_ID ../../konteks-ios/.env.local)" ;;
      "$ENV_ISSUER") val="$(read_env_from_file KONTEKS_ASC_ISSUER_ID ../../konteks-ios/.env.local)" ;;
    esac
  fi
  printf '%s' "$val"
}

KEY_ID="$(read_env "$ENV_KEY")"
ISSUER_ID="$(read_env "$ENV_ISSUER")"
KEY_PATH="$HOME/.appstoreconnect/private_keys/AuthKey_${KEY_ID}.p8"

AUTH_ARGS=()
if [[ -n "$KEY_ID" && -n "$ISSUER_ID" && -f "$KEY_PATH" ]]; then
  AUTH_ARGS=(-allowProvisioningUpdates
             -authenticationKeyPath "$KEY_PATH"
             -authenticationKeyID "$KEY_ID"
             -authenticationKeyIssuerID "$ISSUER_ID")
elif [[ "$MODE" == "--confirm" ]]; then
  echo "✗ App Store Connect API key not configured." >&2
  echo "  See docs/TESTFLIGHT-RELEASE.md" >&2
  exit 1
else
  echo "! No ASC API key — archive will use local signing only."
fi

BUILD_NUM="$(grep -o 'CURRENT_PROJECT_VERSION = [^;]*' "$PROJECT/project.pbxproj" | head -1 | cut -d' ' -f3)"
MARKETING="$(grep -o 'MARKETING_VERSION = [^;]*' "$PROJECT/project.pbxproj" | head -1 | cut -d' ' -f3)"
SHA="$(git rev-parse --short HEAD)"
echo "→ AIPebble ${MARKETING} (${BUILD_NUM}) @ ${SHA} — mode: ${MODE#--}"

rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR"

echo "→ Archiving (Release, generic iOS device)…"
xcodebuild archive \
  -project "$PROJECT" -scheme "$SCHEME" -configuration Release \
  -destination 'generic/platform=iOS' \
  -archivePath "$ARCHIVE" \
  ${AUTH_ARGS[@]+"${AUTH_ARGS[@]}"} \
  DEVELOPMENT_TEAM="$TEAM_ID" \
  -quiet
echo "✓ Archived → $ARCHIVE"

if [[ "$MODE" == "--archive-only" ]]; then
  echo "✓ Archive-only mode: stopping before export/upload."
  exit 0
fi

cat > "$BUILD_DIR/ExportOptions.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>method</key><string>app-store-connect</string>
    <key>destination</key><string>upload</string>
    <key>teamID</key><string>${TEAM_ID}</string>
    <key>signingStyle</key><string>automatic</string>
    <key>manageAppVersionAndBuildNumber</key><false/>
    <key>uploadSymbols</key><true/>
</dict>
</plist>
PLIST

echo "→ Exporting + uploading to App Store Connect…"
xcodebuild -exportArchive \
  -archivePath "$ARCHIVE" \
  -exportOptionsPlist "$BUILD_DIR/ExportOptions.plist" \
  -exportPath "$BUILD_DIR/export" \
  "${AUTH_ARGS[@]}"

echo "✓ Uploaded AIPebble ${MARKETING} (${BUILD_NUM})."
echo "  Apple processing takes ~5–15 min, then it appears in TestFlight."
if [[ -n "$APPLE_APP_ID" ]]; then
  echo "  Open on phone: https://testflight.apple.com/v1/app/${APPLE_APP_ID}"
fi
