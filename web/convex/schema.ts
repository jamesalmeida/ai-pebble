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
  })
    .index("by_owner", ["ownerUserId"])
    .index("by_tokenHash", ["tokenHash"]),

  settings: defineTable({
    deviceId: v.id("devices"),
    childName: v.string(),
    systemPrompt: v.string(),
    voiceId: v.string(),
    paused: v.boolean(),
    autoPauseOnFlag: v.optional(v.boolean()),
    quietHoursStart: v.optional(v.string()),
    quietHoursEnd: v.optional(v.string()),
  }).index("by_device", ["deviceId"]),

  threads: defineTable({
    deviceId: v.id("devices"),
    startedAt: v.number(),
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
  })
    .index("by_device", ["deviceId"])
    .index("by_thread", ["threadId"])
    .index("by_device_and_flagged", ["deviceId", "flagged"]),

  // Singleton-ish: publish replaces prior rows. Pebble OTA reads latest.
  firmware: defineTable({
    version: v.number(),
    sha256: v.string(),
    size: v.number(),
    storageId: v.id("_storage"),
    publishedAt: v.number(),
  }),
});
