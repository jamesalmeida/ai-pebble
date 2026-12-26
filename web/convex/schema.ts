import { defineSchema, defineTable } from "convex/server";
import { authTables } from "@convex-dev/auth/server";
import { v } from "convex/values";

export default defineSchema({
  ...authTables,

  devices: defineTable({
    ownerUserId: v.id("users"),
    name: v.string(),
    tokenHash: v.string(),
    createdAt: v.number(),
    // Last `X-Pebble-Firmware` on `/v1/utter` (fw 28+) or `GET /v1/firmware`.
    firmwareVersion: v.optional(v.number()),
    firmwareSeenAt: v.optional(v.number()),
  })
    .index("by_owner", ["ownerUserId"])
    .index("by_tokenHash", ["tokenHash"]),

  // Bounded names-only snapshot from firmware checks, not live presence.
  deviceWifi: defineTable({
    deviceId: v.id("devices"),
    ssids: v.array(v.string()),
    connected: v.union(v.string(), v.null()),
    reportedAt: v.number(),
    appliedRevision: v.optional(v.number()),
    priority: v.optional(v.array(v.string())),
    priorityRevision: v.optional(v.number()),
  }).index("by_deviceId", ["deviceId"]),

  settings: defineTable({
    deviceId: v.id("devices"),
    childName: v.string(),
    // Unset or "" → spoken default Ara. Per device, not account-wide.
    assistantName: v.optional(v.string()),
    systemPrompt: v.string(),
    voiceId: v.string(),
    // #106 voice engine. Unset → xAI / grok-voice-latest (voiceCatalog.ts).
    voiceProvider: v.optional(v.string()),
    voiceModel: v.optional(v.string()),
    paused: v.boolean(),
    autoPauseOnFlag: v.optional(v.boolean()),
    // #54 quiet hours / bedtime. Wall-clock HH:MM in quietHoursTimeZone (IANA).
    // Unset / enabled≠true → off. Does not write `paused`. Convex 423 only.
    quietHoursEnabled: v.optional(v.boolean()),
    quietHoursStart: v.optional(v.string()),
    quietHoursEnd: v.optional(v.string()),
    quietHoursTimeZone: v.optional(v.string()),
    // #58 parent desk + META. Unset → firmware NVS defaults (70 / 80).
    brightness: v.optional(v.number()),
    volume: v.optional(v.number()),
    // #89 locked: admin/debug response timer. Unset / false → omit META `rtt`
    // (or `rtt: 0`); never log. Never put `responseTimer` in META — use `rtt`.
    responseTimer: v.optional(v.boolean()),
    // #148 experimental admin toggle: keep a warm idle TLS connection to Convex
    // while the puck is awake (retiring/refreshing every 10 s). Rides `/v1/utter`
    // META as `ipc: 1|0` and Bluetooth command 5. Unset / false → off.
    idlePreconnect: v.optional(v.boolean()),
    // fw 59 ribbon orb theme picked in the iOS app: base64 bytes
    // (`utterStream.normalizeRibbonTheme`). Rides the next `/v1/utter` META as `rib`. Unset → the
    // puck keeps its own (default Prism).
    ribbonTheme: v.optional(v.string()),
  }).index("by_device", ["deviceId"]),

  threads: defineTable({
    deviceId: v.id("devices"),
    startedAt: v.number(),
    // Optional 3–6 word parent History label (#38). Unset → timestamp only.
    title: v.optional(v.string()),
  }).index("by_device", ["deviceId"]),

  // Per-device spoken facts (#7 / #56). Cap is ~2000 chars of `text`, not row count.
  memories: defineTable({
    deviceId: v.id("devices"),
    text: v.string(),
    source: v.union(v.literal("model"), v.literal("parent")),
    createdAt: v.number(),
  }).index("by_device", ["deviceId"]),

  messages: defineTable({
    deviceId: v.id("devices"),
    threadId: v.optional(v.id("threads")),
    role: v.union(
      v.literal("user"),
      v.literal("assistant"),
      v.literal("system"),
    ),
    text: v.string(),
    createdAt: v.number(),
    flagged: v.optional(v.boolean()),
    flagReason: v.optional(v.string()),
    flagSeverity: v.optional(
      v.union(v.literal("low"), v.literal("medium"), v.literal("high")),
    ),
    flaggedAt: v.optional(v.number()),
    flagSeenAt: v.optional(v.number()),
    // #67 parent-desk favorites. Assistant replies only. Unset / false = not starred.
    favorited: v.optional(v.boolean()),
    favoritedAt: v.optional(v.number()),
    // Turns spoken in the iOS app (POST /v1/app/utter) instead of on the puck.
    // Unset = the puck. Same pebble, same thread, same memories.
    via: v.optional(v.literal("app")),
  })
    .index("by_device", ["deviceId"])
    .index("by_thread", ["threadId"])
    .index("by_device_and_flagged", ["deviceId", "flagged"])
    .index("by_device_and_favorited", ["deviceId", "favorited"]),

  // Singleton-ish: publish replaces prior rows. Pebble OTA reads latest.
  firmware: defineTable({
    version: v.number(),
    sha256: v.string(),
    size: v.number(),
    storageId: v.id("_storage"),
    publishedAt: v.number(),
  }),

  // Ephemeral /v1/utter stream glue (#21). HTTP action polls; Node S2S pushes.
  // Cleaned up when the stream ends. Not parent History.
  utterStreams: defineTable({
    requestId: v.string(),
    status: v.union(
      v.literal("open"),
      v.literal("done"),
      v.literal("error"),
    ),
    errorMessage: v.optional(v.string()),
  }).index("by_requestId", ["requestId"]),

  utterStreamFrames: defineTable({
    requestId: v.string(),
    seq: v.number(),
    type: v.number(),
    payload: v.bytes(),
  }).index("by_request_seq", ["requestId", "seq"]),

  // #55 parent flag email debounce. One row per notified thread until
  // markFlagsSeen. Not parent History. Not firmware.
  flagNotifies: defineTable({
    deviceId: v.id("devices"),
    threadId: v.id("threads"),
    notifiedAt: v.number(),
  })
    .index("by_device", ["deviceId"])
    .index("by_thread", ["threadId"]),

  // #89 admin response-timer samples. Written only when settings.responseTimer
  // is on. Device source is POST /v1/latency (header and/or JSON tFirstAudioMs);
  // /v1/utter header is legacy. Server is Convex request-start → first AUDIO.
  // Optional turnId joins device + server (META `tid` echo; opaque ≤32).
  // Optional unused stage fields are leftover.
  latencySamples: defineTable({
    deviceId: v.id("devices"),
    createdAt: v.number(),
    source: v.union(v.literal("device"), v.literal("server")),
    tFirstAudioMs: v.optional(v.number()),
    tMetaMs: v.optional(v.number()),
    tFirstDeltaMs: v.optional(v.number()),
    tRecordMs: v.optional(v.number()),
    firmwareVersion: v.optional(v.number()),
    turnId: v.optional(v.string()),
    // #106 server rows: "provider/model" that answered this turn.
    voiceEngine: v.optional(v.string()),
    // fw 54 device rows: per-stage timings (ms) for this turn.
    stages: v.optional(
      v.object({
        tWifiMs: v.optional(v.number()),
        tTlsMs: v.optional(v.number()),
        tUploadMs: v.optional(v.number()),
        tHeadersMs: v.optional(v.number()),
        tFirstFrameMs: v.optional(v.number()),
        rssiDbm: v.optional(v.number()),
        failedAttempts: v.optional(v.number()),
        lastFailStage: v.optional(v.string()),
      }),
    ),
  }).index("by_device", ["deviceId"]),

  // #66 optional parent-desk PIN. Per signed-in user, not per device.
  // hash is PBKDF2-SHA256 (salt + iterations). Never store the PIN.
  deskPins: defineTable({
    userId: v.id("users"),
    salt: v.string(),
    hash: v.string(),
    iterations: v.number(),
    failedAttempts: v.number(),
    lockedUntil: v.optional(v.number()),
    createdAt: v.number(),
  }).index("by_user", ["userId"]),
});
