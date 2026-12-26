import { getAuthUserId } from "@convex-dev/auth/server";
import { v } from "convex/values";
import { mutation, query } from "./_generated/server";
import { normalizeStoredAssistantName } from "./assistantName";
import { normalizeStoredChildName } from "./childName";
import { clampBrightness, clampVolume } from "./deviceLevels";
import { normalizeQuietHoursInput } from "./quietHours";
import { normalizeRibbonTheme } from "./utterStream";
import { resolveVoiceChoice, VOICE_PROVIDERS } from "./voiceCatalog";

const settingsDoc = v.object({
  _id: v.id("settings"),
  _creationTime: v.number(),
  deviceId: v.id("devices"),
  childName: v.string(),
  assistantName: v.optional(v.string()),
  systemPrompt: v.string(),
  voiceId: v.string(),
  voiceProvider: v.optional(v.string()),
  voiceModel: v.optional(v.string()),
  paused: v.boolean(),
  autoPauseOnFlag: v.optional(v.boolean()),
  quietHoursEnabled: v.optional(v.boolean()),
  quietHoursStart: v.optional(v.string()),
  quietHoursEnd: v.optional(v.string()),
  quietHoursTimeZone: v.optional(v.string()),
  brightness: v.optional(v.number()),
  volume: v.optional(v.number()),
  responseTimer: v.optional(v.boolean()),
  idlePreconnect: v.optional(v.boolean()),
  ribbonTheme: v.optional(v.string()),
});

export const getForDevice = query({
  args: { deviceId: v.id("devices") },
  returns: v.union(settingsDoc, v.null()),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return null;
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) return null;
    return await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
  },
});

export const update = mutation({
  args: {
    deviceId: v.id("devices"),
    childName: v.string(),
    assistantName: v.optional(v.string()),
    systemPrompt: v.string(),
    voiceId: v.string(),
    voiceProvider: v.optional(v.string()),
    voiceModel: v.optional(v.string()),
    paused: v.boolean(),
    autoPauseOnFlag: v.optional(v.boolean()),
    quietHoursEnabled: v.optional(v.boolean()),
    quietHoursStart: v.optional(v.string()),
    quietHoursEnd: v.optional(v.string()),
    quietHoursTimeZone: v.optional(v.string()),
    brightness: v.optional(v.number()),
    volume: v.optional(v.number()),
    responseTimer: v.optional(v.boolean()),
    idlePreconnect: v.optional(v.boolean()),
  },
  returns: v.object({
    childName: v.string(),
    assistantName: v.string(),
    brightness: v.number(),
    volume: v.number(),
    voiceProvider: v.string(),
    voiceModel: v.string(),
    voiceId: v.string(),
  }),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const existing = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!existing) throw new Error("Settings missing");
    // Whitespace-only is a real clear — persist "" so the next utter
    // does not keep injecting the previous name.
    const childName = normalizeStoredChildName(args.childName);
    const assistantName = normalizeStoredAssistantName(args.assistantName ?? "");
    const brightness = clampBrightness(
      args.brightness !== undefined ? args.brightness : existing.brightness,
    );
    const volume = clampVolume(
      args.volume !== undefined ? args.volume : existing.volume,
    );
    // #106: keep provider / model / voice consistent with the catalog.
    const voice = resolveVoiceChoice({
      provider: args.voiceProvider ?? existing.voiceProvider,
      model: args.voiceModel ?? existing.voiceModel,
      voiceId: args.voiceId,
    });
    const quietHours = normalizeQuietHoursInput({
      enabled:
        args.quietHoursEnabled !== undefined
          ? args.quietHoursEnabled
          : existing.quietHoursEnabled === true,
      start:
        args.quietHoursStart !== undefined
          ? args.quietHoursStart
          : existing.quietHoursStart,
      end:
        args.quietHoursEnd !== undefined
          ? args.quietHoursEnd
          : existing.quietHoursEnd,
      timeZone:
        args.quietHoursTimeZone !== undefined
          ? args.quietHoursTimeZone
          : existing.quietHoursTimeZone,
    });
    await ctx.db.patch(existing._id, {
      childName,
      assistantName,
      systemPrompt: args.systemPrompt,
      voiceId: voice.voiceId,
      voiceProvider: voice.provider,
      voiceModel: voice.model,
      paused: args.paused,
      autoPauseOnFlag: args.autoPauseOnFlag ?? existing.autoPauseOnFlag ?? false,
      quietHoursEnabled: quietHours.quietHoursEnabled,
      quietHoursStart: quietHours.quietHoursStart,
      quietHoursEnd: quietHours.quietHoursEnd,
      quietHoursTimeZone: quietHours.quietHoursTimeZone,
      brightness,
      volume,
      // #89 locked: boolean, default false. META uses `rtt` only — never this name.
      responseTimer: args.responseTimer ?? existing.responseTimer ?? false,
      // #148 experimental admin toggle, default false. META uses `ipc: 1|0`.
      idlePreconnect: args.idlePreconnect ?? existing.idlePreconnect ?? false,
    });
    return {
      childName,
      assistantName,
      brightness,
      volume,
      voiceProvider: voice.provider,
      voiceModel: voice.model,
      voiceId: voice.voiceId,
    };
  },
});

/**
 * fw 59: the ribbon theme the parent picked in the iOS app, for the next
 * `/v1/utter` META `rib` (the app also sends it straight over Bluetooth when
 * the puck is awake). Owner only; malformed bytes are refused.
 */
export const setRibbonTheme = mutation({
  args: { deviceId: v.id("devices"), theme: v.string() },
  returns: v.null(),
  handler: async (ctx, args) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) throw new Error("Not signed in");
    const device = await ctx.db.get(args.deviceId);
    if (!device || device.ownerUserId !== userId) {
      throw new Error("Device not found");
    }
    const theme = normalizeRibbonTheme(args.theme);
    if (!theme) throw new Error("Invalid theme");
    const existing = await ctx.db
      .query("settings")
      .withIndex("by_device", (q) => q.eq("deviceId", args.deviceId))
      .unique();
    if (!existing) throw new Error("Settings missing");
    if (existing.ribbonTheme !== theme) {
      await ctx.db.patch(existing._id, { ribbonTheme: theme });
    }
    return null;
  },
});

/** #106: voice providers whose API key is configured on this deployment. */
export const availableVoiceProviders = query({
  args: {},
  returns: v.array(v.string()),
  handler: async (ctx) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return [];
    return VOICE_PROVIDERS.filter((p) => Boolean(process.env[p.envKey])).map(
      (p) => p.id,
    );
  },
});

const voiceOption = v.object({ id: v.string(), label: v.string() });

/**
 * #106 / #111: the voice catalog for native clients, limited to providers
 * whose key is set (same rule as `availableVoiceProviders`). The web desk
 * imports `voiceCatalog.ts` directly; iOS reads this so it never keeps its
 * own copy of the model / voice lists.
 */
export const voiceEngines = query({
  args: {},
  returns: v.array(
    v.object({
      id: v.string(),
      label: v.string(),
      models: v.array(
        v.object({ id: v.string(), label: v.string(), note: v.string() }),
      ),
      defaultModel: v.string(),
      voices: v.array(voiceOption),
      defaultVoice: v.string(),
    }),
  ),
  handler: async (ctx) => {
    const userId = await getAuthUserId(ctx);
    if (!userId) return [];
    return VOICE_PROVIDERS.filter((p) => Boolean(process.env[p.envKey])).map(
      (p) => ({
        id: p.id,
        label: p.label,
        models: p.models,
        defaultModel: p.defaultModel,
        voices: p.voices,
        defaultVoice: p.defaultVoice,
      }),
    );
  },
});
