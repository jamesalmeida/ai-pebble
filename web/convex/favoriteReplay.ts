"use node";

import { v } from "convex/values";
import { action } from "./_generated/server";
import { internal } from "./_generated/api";

/**
 * Parent-desk replay (#67). Re-TTS the stored assistant text with the
 * device voice. Desk-only — not on /v1/utter, no device heartbeat.
 */
export const replay = action({
  args: { messageId: v.id("messages") },
  returns: v.bytes(),
  handler: async (ctx, args): Promise<ArrayBuffer> => {
    const source: { text: string; voiceId: string } | null =
      await ctx.runQuery(internal.favorites.replaySource, {
        messageId: args.messageId,
      });
    if (!source) {
      throw new Error("Message not found");
    }
    const wav: ArrayBuffer = await ctx.runAction(internal.xai.speak, {
      text: source.text,
      voiceId: source.voiceId,
    });
    return wav;
  },
});
