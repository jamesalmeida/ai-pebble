<!-- BEGIN:nextjs-agent-rules -->

# This is NOT the Next.js you know

This version has breaking changes — APIs, conventions, and file structure may all differ from your training data. Read the relevant guide in `node_modules/next/dist/docs/` (resolved from this file's directory; in monorepos the `next` package may not be visible from the repo root) before writing any code. Heed deprecation notices.

This block is written and re-added by `next dev` — verify at `node_modules/next/dist/server/lib/generate-agent-files.js`. Removing it from a diff only re-creates the uncommitted change; committing it with your work keeps the tree clean.

<!-- END:nextjs-agent-rules -->

<!-- convex-ai-start -->

This project uses [Convex](https://convex.dev) as its backend.

When working on Convex code, **always read
`convex/_generated/ai/guidelines.md` first** for important guidelines on
how to correctly use Convex APIs and patterns. The file contains rules that
override what you may have learned about Convex from training data.

Convex agent skills for common tasks can be installed by running
`npx convex ai-files install`.

<!-- convex-ai-end -->

## Latency (kid speech → reply audio)

**Speed is a top priority.** Do not add Convex or parent-desk work that slows `/v1/utter` stream frames (`META` / `AUDIO` / `REPLY_DELTA`). Parent History, titles, **flag notify (#55)**, memory bookkeeping, and **#89 latency samples** stay after History write or `ctx.scheduler.runAfter` — never await outbound mail/LLM or a latency insert on the audio path. Device first-audio is a separate `POST /v1/latency` after I2S starts, not a header on the open utter POST. A slow pebble will not get used. Details: root `AGENTS.md` **Latency**.

**#103:** `/v1/utter` intake is auth query → `Promise.all([request.arrayBuffer(), deviceInternal.utterContext])` (recap + memories in one query). `speechToSpeech` pipelines `session.update` + append + `commit` + `response.create` on socket open and logs per-stage `marks`. Keep pause/quiet refusal before the body read.

## App conversations (`/v1/app/utter`)

The iOS Talk tab posts here with the parent's Convex Auth JWT plus `X-Pebble-Device`. It runs the same `handleUtter` as `/v1/utter` for that pebble (thread, memories, names, voice, pause/quiet), always streams, never writes `firmwareVersion` or #89 latency rows, and marks History rows `via: "app"`. Keep the two routes on one code path; tests in `appUtter.convex.test.ts`.

## Ribbon theme (fw 59)

Optional `settings.ribbonTheme`: base64 theme bytes (`utterStream.normalizeRibbonTheme`: `[1][count 2–6][rgb × count][7 values 0–100]`). Owner-only `settings:setRibbonTheme` (the iOS app calls it when the parent picks or edits a theme); `settings.update` never touches it. `/v1/utter` META carries it as `rib` from the settings row already loaded — no extra query. Invalid or unset → omitted, and the puck keeps its own.

## Voice engine (#106 / #107)

`settings.voiceProvider` (`xai` | `openai`, unset = xAI) + `settings.voiceModel` + existing `voiceId`, clamped by `convex/voiceCatalog.ts` on every save. The provider choice rides the settings row already loaded for `/v1/utter` — no extra query. `speechToSpeech` / `realtimeTarget` in `xai.ts` builds the per-provider Realtime session; OpenAI is 24 kHz PCM only, so `pcmResample.ts` converts on the server and the puck stays 16 kHz. Keys are Convex env only (`XAI_API_KEY`, `OPENAI_API_KEY`); `settings.availableVoiceProviders` hides providers without a key. Fallback STT→chat→TTS and favorites replay stay on xAI (`xaiVoiceFor`). Server latency rows carry `voiceEngine`.

`settings.voiceEngines` (owner-auth query) returns the same catalog filtered by configured keys for the iOS app (#111); keep it in step with `voiceCatalog.ts` by deriving from it, never a second list.

## Battery life (small cell)

**Battery life is a top priority** (pair with **Latency**). The cell is small; pocket standby that stays warm is already too fast. Do **not** add Convex or parent-desk work that forces the pebble to stay awake — no device heartbeat, long-lived Wi-Fi keep-alive, or chatty poll loop so the desk feels live. The pebble POSTs on hold-to-talk; the desk reads Convex. If a feature needs the puck online while idle, redesign or drop it. Details: root `AGENTS.md` **Battery life**.

## Parent desk / mobile

iPhone Safari felt slightly zoomed (tight edges; pinch-out looked correct) because the default Next viewport allows scale > 1 and inputs under 16px trigger auto-zoom that can stick. Root `viewport` now locks `maximumScale: 1` / `userScalable: false` and sets `viewportFit: "cover"`. `.desk-gutter` is 32px plus `env(safe-area-inset-*)`. Text inputs / select / textarea are `text-base` (16px) with `min-h-11` tap targets. Do not ship a `<16px` form control. Firmware unchanged.

## Parent desk / PIN lock (#66)

Optional 4–6 digit PIN on the signed-in parent account (not per device, not on the puck). Convex `deskPins` stores PBKDF2-SHA256 (`salt` + `iterations` + `hash`) — never the PIN. `deskPin.status` returns `{ enabled }` only. Set / change / clear / verify are authenticated mutations; 5 failed tries lock for 30s. Desk locks on tab hide / window blur and after 2 minutes idle. Sign out stays on the lock screen. Skip History / device queries while locked. Firmware unchanged. Not on `/v1/utter`.

## Parent desk / quiet hours (#54)

Optional per-device daily bedtime window. `settings.quietHoursEnabled` + `quietHoursStart` / `quietHoursEnd` (`HH:MM` 24h wall-clock) + `quietHoursTimeZone` (IANA, e.g. `America/Los_Angeles`). That IANA field is **shared** with voice-clock injection (unset → `America/Los_Angeles`). Desk Settings always shows Time zone (browser can propose `Intl.DateTimeFormat().resolvedOptions().timeZone` + Save). Quiet-hours pickers stay under the enable checkbox; times are `HH:MM` in that zone (not UTC minutes). DST is the zone’s. One window; start later than end wraps midnight. `/v1/utter` 423 `quiet hours` **before** WAV / STT / TTS when now is inside the window — same settings row already loaded for pause, no extra query, no device heartbeat. Does not write `paused`. Manual pause still 423 `device paused` first. Both 423s carry `X-Pebble-Refused: paused|quiet`; fw 53 shows a calm `paused` / `quiet time` face instead of red `net?`.

Each `/v1/utter` also injects a **fresh** `Current local date/time: … (IANA)` line into S2S voice instructions (`## Local clock`) and chat fallback from that same settings zone — string format only, never a stale string in `systemPrompt`, no extra network.

## Parent desk / firmware versions

Devices + Settings show `On device: N · Latest: N`. Latest is `firmware.publishedVersion` (Convex `firmware` table, same as OTA). On device is `devices.firmwareVersion` from `X-Pebble-Firmware: <int>` on `/v1/utter` (fw 28 always sends compile-time `FW_VERSION`; written after History). Convex also accepts the header on `GET /v1/firmware` if sent. No other fw header exists. No poll. Absent → `unknown`.

## Parent desk / brightness + volume (#58)

Optional `settings.brightness` (10–100, default **70**) and `settings.volume` (0–100, default **80**) — same ranges as firmware NVS `brt` / `vol`. Parent Save clamps (`deviceLevels.ts`). Desk Settings: stepped sliders with −/+ (step 10, ≥16px). The next `/v1/utter` META JSON includes `brt` and `vol` (ints) from the settings row **already loaded** for that request — no extra Convex query, no device heartbeat, no poll loop. Hardware applies META `brt`/`vol` → NVS at **utter start (before first AUDIO)** — not after END, not a poll. Unset → META defaults 70/80.

## Parent desk / response timer (#89)

Optional `settings.responseTimer` (bool, default **false**). Desk Settings: **Admin: response timer (debug)** — clearly not a parent product control. Save writes the flag. The next `/v1/utter` META includes `"rtt": 1` from the settings row **already loaded** — no extra query, no heartbeat, no poll. Off: omit `rtt` or `"rtt": 0`. **Never** put `responseTimer` in META. **fw 35** paints `N.Ns` on think from **PTT release** until the first successful I2S write (`utter rtt N` = release→ear). **fw 31/33** `POST /v1/latency` after that I2S when this utter’s META had `rtt: 1` (header `X-Pebble-T-First-Audio` and/or JSON `tFirstAudioMs`; optional `X-Pebble-Firmware`; same Bearer). **fw 34** echoes META `tid` as `X-Pebble-Turn-Id` + JSON `turnId`. Off/absent `rtt` / mute / no I2S → no device POST. 401 if no/invalid token; 204 when stored or when the toggle is off / no marks. Store via `internal.latency.recordSample` `source: "device"` **only when the toggle is on**. `/v1/utter` still parses the header for legacy/non-stream — streaming clients must not put first-audio ms on the open utter POST. Do not invent other timing header names. Convex also records a **server** mark (request start → first AUDIO scheduled) via `runAfter` after the frame is written. **Server (first-byte) ≠ Device (to ear)** if Wi-Fi/TLS stalled before play. Both land in `latencySamples` only when the toggle is on. Desk debug list pairs **Device (to ear)** (release→ear / first I2S) with **Server (first-byte)** (Convex request start → first AUDIO on the wire) on one card (`latencySamples.turnId`). Locked wire: META `"rtt": 1` + `"tid":"<opaque ≤32 chars>"` when on (omit `tid` when off; never META `turn` / `requestId`); POST `/v1/latency` accepts `X-Pebble-Turn-Id` and/or JSON `turnId`. Missing `tid` may pair old samples by time. Unpaired cards stay visible and marked incomplete. **fw 54:** the device POST body may also carry `tWifiMs` / `tTlsMs` / `tUploadMs` / `tHeadersMs` / `tFirstFrameMs` (`parseDeviceStages`) → `latencySamples.stages` on device rows; the desk card prints them under the pair. **fw 55:** also `rssiDbm`, `failedAttempts`, `lastFailStage` (bounded/whitelisted in `parseDeviceStages`). **fw 56:** the puck uploads IMA ADPCM WAV (fmt 0x11, mono, 256-byte blocks); `/v1/utter` runs `imaAdpcm.toPcmWav` right after the body read so everything downstream still sees PCM16 (PCM uploads pass through). Reply text sent to the puck (REPLY_DELTA, END `reply`, legacy `X-Reply`) goes through `utterStream.puckText` (ASCII only; the puck font cannot draw curly quotes/accents); History keeps the original text.

On-device **idle auto-sleep** (#60 / fw 26 / presets fw 29) is NVS `idleSec` seconds only (30s/1m/2m/5m/10m/15m/off) — no desk field, no META, no heartbeat. **fw 35** calls `noteIdleActivity` when playback ends / last-reply lands so they get a full idle window to read; it does **not** `enterSleep` at END. Do not add a parent timeout sync unless a later issue asks for it.

## Parent desk / devices (#26)

`devices.rename` is owner-only; trim; empty → `"Pebble"` (same as create). Parent Devices: selected chip + inline rename (pencil / click-to-edit + Save). **Add pebble** expands a blank name form — no always-on input, no “Kitchen pebble” default. One-time token provision copy is unchanged. This is **not** the voice friend's name (`assistantName`).

`devices.remove` (owner-only) deletes the device + settings at once (token stops working) and schedules `devices.purgeDeviceData` to batch-delete History/memories/Wi-Fi/latency/flag-notify rows. Desk: **Delete this pebble** (confirm) and **Cancel — don’t add this pebble** on the one-time token panel. iOS: Settings → Manage pebbles, and Cancel on the Add pebble token sheet.

## Parent desk / child name

`settings.childName` is authoritative (empty string = no name). Parent Save trims and persists `""`. Speech tools live in Convex (`childName.ts`, `deviceInternal.applyChildNameFromSpeech`); do not put name logic on the ESP32. Successful kid set/clear is a `system` History note. See root `AGENTS.md`. This is **not** the voice friend's name.

## Parent desk / assistant name (#5)

Optional `settings.assistantName` (unset/`""` → spoken **Ara**). Per device. Parent Save trims and persists `""` (Ara again). Speech tool `set_assistant_name` in Convex (`assistantName.ts`, `deviceInternal.applyAssistantNameFromSpeech`) on both stream and chat fallback. Allowed rename: patch + spoken confirm + History note, **no** flag. Blocked name: refuse, no write, flag reason `inappropriate_assistant_name`. Never put the name on the ESP32. The model knows the name only to answer "who are you / what's your name" (`assistantNameInstruction`). It must not greet, introduce itself, or start a reply with the name (`assistantNameCritical` at the end of `voiceInstructions` and the chat fallback). `stripLeadingNameIntro` drops a leading "Hey, it's ${name}" from the prompt recap so earlier replies don't teach the opener. Stored History is not rewritten. No extra query.

## Parent desk / memories (#7 / #56)

`memories` is per device (`deviceId`, `text`, `source` model|parent, `createdAt`; `by_device`). Cap is **~2000 characters total** of `text`, not a row count; one fact max 200 chars. Speech tool `remember({ fact })` in Convex (`memory.ts`, `deviceInternal.applyRememberFromSpeech`) on stream + chat fallback. Over budget: refuse out loud, do not drop oldest. Do not store passwords/addresses/school/health/stranger-danger, or the child's / friend's name (those stay `set_child_name` / `set_assistant_name`). Parent desk: **Add** (same budget + safety; `source: parent`) + list + delete one / clear all. Speech `forget({ topic })` (`applyForgetFromSpeech`): empty/`that` = last fact; a topic matches one substring; **never delete-all**. Infer “forget that” / “don’t remember X” if the model skips the tool. Parent list stays authoritative. `/v1/utter` injects `Known facts:`. Firmware unchanged.

## Reply length (#1)

`voiceInstructions` / `DEFAULT_SYSTEM_PROMPT` allow a requested story past 1–2 sentences (still kid-safe, spoken-word). Numbers as **digits** (`5`, `20`) and math as **symbols** (`35 + 27 = 62`), not spelled-out words — firmware karaoke is a char/PCM prefix. The math rule is restated under **CRITICAL INSTRUCTIONS** (`VOICE_CRITICAL_MATH`) because grok-voice ignores it when it only lives under Voice & Communication Style. Convex also runs `normalizeSpokenMath` on assistant text (REPLY_DELTA / END / History / chat TTS) for `N plus M is K` → `N + M = K`; ordinary English is left alone. Stream AUDIO soft-caps at **~60 s** (`STREAM_PCM_SOFT_CAP_BYTES`); extra PCM is dropped. Full WAV / `v.bytes()` clamps to **~30 s / 1 MB** (`FULL_WAV_PCM_CAP_BYTES`) instead of 502. Firmware owns swipe-scroll and the repeat arrow.

## Parent desk / History titles (#38)

Optional `threads.title` (3–6 kid-safe words). Generated after `persistUtterTurn` / History write — never before AUDIO. First write wins (empty title only) so a later parent rename can stick. Fail soft → timestamp-only label. Parent desk: title primary, `startedAt` subtitle. Firmware unchanged.

## Parent desk / History search + export (#65)

Owner-only. Search box on parent History (`listHistory` optional `q`) matches thread titles and message text (case-insensitive substring; same 40-thread / 80-earlier scope as the list). Empty `q` is the unfiltered list. **Export** (`exportHistory`) downloads JSON or plain text for the selected pebble; optional from/to day timestamps. Date range does not change the on-screen list. Desk-only Convex queries — not on `/v1/utter`, not on the pebble. Firmware unchanged.

## Parent desk / favorites + replay (#67)

Owner-only. Star an assistant History reply (`messages.favorited` / `favoritedAt`; `favorites.setFavorite`). Favorites pane lists that pebble’s starred replies (`favorites.listFavorites`, newest star first). **Replay** re-TTS the stored text in the browser (`favoriteReplay.replay` → `xai.speak` + device `voiceId`) — original audio is not kept. Desk-only; not on `/v1/utter`; no device heartbeat. Firmware on-device favorites later.

## Parent desk / flags (#2 + #55 notify)

Sensitive turns call S2S/chat tool `flag_for_parent` in Convex (`flag.ts`). Persist optional `messages.flagged` / `flagReason` / `flagSeverity` / `flaggedAt` on the user + assistant rows. Heuristic fallback flags health / strangers / passwords / self-harm / adult — not dragons/stories. Badge is parent History (unread count + mark seen). `settings.autoPauseOnFlag` defaults off; when on, a flag also sets `paused` and the spoken reply asks the kid to have a parent unpause. Never tell the kid “I flagged this.” Product `/v1/utter` is framed PCM (#21) + mute skip. `X-Pebble-Stream: 1` is a soft flag; omitting it wraps the same turn as WAV. `streamWriter` must not serialize `REPLY_DELTA` behind AUDIO mutations (xAI deltas are pass-through). Flags queries are device-owner only.

**#55 notify:** `persistUtterTurn` still `runAfter(0)`s `flagNotify.notifyNewFlag` **after** History rows (not the stream). **Leave `RESEND_API_KEY` and `FLAG_NOTIFY_FROM` unset; do not provision Resend.** Unset → log, no-op. Parent alerts wait for **iOS push** via the future companion (Macs), not email/SMS. Keep the async plumbing. Debounce / desk `?device=` stay in code. Firmware unchanged.

## Saved Wi-Fi networks (firmware49)

Owner-only `wifi.getForDevice` reads a bounded16-name snapshot from `deviceWifi` (`by_deviceId`). Existing authenticated `GET /v1/firmware` parses optional base64 JSON `X-Pebble-Wifi` `{v:1,ssids,connected}` and schedules `wifi.record`; server receipt time orders reports, stale jobs cannot overwrite newer snapshots. Invalid/absent reports do not affect firmware checks. No passwords/BSSIDs, new endpoint, `/v1/utter` work or device heartbeat. Parent desk lists saved names, date/time and “Connected at last report”; unreported is distinct from empty. Refresh via a puck firmware check (also reported at boot). USB remains provisioning; fw50 adds the priority controls below.

## Saved Wi-Fi priority (firmware50)

`wifi.reorder` is owner-only, requires an exact permutation of the latest snapshot and `expectedRevision`. `deviceWifi.priority` / `priorityRevision` hold parent intent independently of reports; optional `appliedRevision` is the puck acknowledgement. New names append, deleted names are filtered for display. `WifiPriorityList` uses pointer capture for mouse/touch drag and accessible arrow buttons; only completed drops save. Pending vs confirmed status is explicit.

Existing `/v1/firmware` only: optional `wifiOrder` is base64 binary v1 / u32BE revision / u8 count / length-prefixed SSIDs, bounded16×32bytes; `wifiOrderHmac` signs `wifi-order-v1\n<device token>\n<payload>` with existing firmware key. Original manifest signature is unchanged; old firmware ignores the command. `X-Pebble-Wifi` now accepts optional `priorityRev`; the next check confirms application because metadata is sent before the command is received. No new env/routes, password storage, utter work or device polling. Test ownership, exact permutation, concurrency, stale report preservation, acknowledgements and both signatures in `wifi.convex.test.ts`.
