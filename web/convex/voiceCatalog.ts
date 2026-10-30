/**
 * Voice engine catalog (#106 / #107). Pure data + helpers — imported by
 * Convex (utter path) and the parent desk (pickers). No I/O.
 *
 * Settings keep the existing `voiceId` and add optional `voiceProvider` /
 * `voiceModel`. Unset → xAI `grok-voice-latest`, so old rows behave as before.
 */

export type VoiceProvider = "xai" | "openai";

export type VoiceOption = { id: string; label: string };
export type ModelOption = { id: string; label: string; note: string };

export type ProviderInfo = {
  id: VoiceProvider;
  label: string;
  /** Convex env var that must be set for this provider to be offered. */
  envKey: string;
  models: ModelOption[];
  defaultModel: string;
  voices: VoiceOption[];
  defaultVoice: string;
};

const XAI_VOICES: VoiceOption[] = [
  ["eve", "Eve (female)"],
  ["ara", "Ara (female)"],
  ["aurora", "Aurora (female)"],
  ["carina", "Carina (female)"],
  ["celeste", "Celeste (female)"],
  ["iris", "Iris (female)"],
  ["liora", "Liora (female)"],
  ["luna", "Luna (female)"],
  ["ursa", "Ursa (female)"],
  ["leo", "Leo (male)"],
  ["rex", "Rex (male)"],
  ["sal", "Sal (male)"],
  ["altair", "Altair (male)"],
  ["atlas", "Atlas (male)"],
  ["castor", "Castor (male)"],
  ["cosmo", "Cosmo (male)"],
  ["helios", "Helios (male)"],
  ["helix", "Helix (male)"],
  ["kepler", "Kepler (male)"],
  ["lumen", "Lumen (male)"],
  ["lux", "Lux (male)"],
  ["naksh", "Naksh (male)"],
  ["orion", "Orion (male)"],
  ["perseus", "Perseus (male)"],
  ["rigel", "Rigel (male)"],
  ["sirius", "Sirius (male)"],
  ["zagan", "Zagan (male)"],
  ["zenith", "Zenith (male)"],
].map(([id, label]) => ({ id, label }));

const OPENAI_VOICES: VoiceOption[] = [
  ["marin", "Marin"],
  ["cedar", "Cedar"],
  ["coral", "Coral"],
  ["sage", "Sage"],
  ["shimmer", "Shimmer"],
  ["ballad", "Ballad"],
  ["verse", "Verse"],
  ["alloy", "Alloy"],
  ["ash", "Ash"],
  ["echo", "Echo"],
].map(([id, label]) => ({ id, label }));

export const VOICE_PROVIDERS: ProviderInfo[] = [
  {
    id: "xai",
    label: "Grok (xAI)",
    envKey: "XAI_API_KEY",
    models: [
      {
        id: "grok-voice-latest",
        label: "Grok Voice (latest)",
        note: "Follows xAI's newest voice model.",
      },
      {
        id: "grok-voice-3.0",
        label: "Grok Voice 3.0 (pinned)",
        note: "Stays on 3.0 even when xAI ships a new model.",
      },
    ],
    defaultModel: "grok-voice-latest",
    voices: XAI_VOICES,
    defaultVoice: "eve",
  },
  {
    id: "openai",
    label: "OpenAI",
    envKey: "OPENAI_API_KEY",
    models: [
      {
        id: "gpt-realtime-2.1-mini",
        label: "GPT Realtime 2.1 mini",
        note: "Smaller and cheaper; usually the quickest OpenAI option.",
      },
      {
        id: "gpt-realtime-2.1",
        label: "GPT Realtime 2.1",
        note: "OpenAI's flagship voice model.",
      },
      {
        id: "gpt-realtime-mini",
        label: "GPT Realtime mini (older)",
        note: "Previous generation small model.",
      },
      {
        id: "gpt-realtime",
        label: "GPT Realtime (older)",
        note: "Previous generation flagship.",
      },
    ],
    defaultModel: "gpt-realtime-2.1-mini",
    voices: OPENAI_VOICES,
    defaultVoice: "marin",
  },
];

export const DEFAULT_VOICE_PROVIDER: VoiceProvider = "xai";

export function providerInfo(id: string | undefined): ProviderInfo {
  return (
    VOICE_PROVIDERS.find((p) => p.id === id) ??
    VOICE_PROVIDERS.find((p) => p.id === DEFAULT_VOICE_PROVIDER)!
  );
}

export function isVoiceProvider(id: unknown): id is VoiceProvider {
  return VOICE_PROVIDERS.some((p) => p.id === id);
}

export type VoiceChoice = {
  provider: VoiceProvider;
  model: string;
  voiceId: string;
};

/**
 * Clamp a stored or submitted choice to the catalog: unknown provider →
 * xAI, unknown model / voice → that provider's default.
 */
export function resolveVoiceChoice(input: {
  provider?: string;
  model?: string;
  voiceId?: string;
}): VoiceChoice {
  const info = providerInfo(input.provider);
  const model = info.models.some((m) => m.id === input.model)
    ? input.model!
    : info.defaultModel;
  const voiceId = info.voices.some((v) => v.id === input.voiceId)
    ? input.voiceId!
    : info.defaultVoice;
  return { provider: info.id, model, voiceId };
}

/**
 * xAI voice for the STT → chat → TTS fallback and favorites replay, which
 * use xAI TTS even when the live engine is OpenAI.
 */
export function xaiVoiceFor(voiceId: string | undefined): string {
  const xai = providerInfo("xai");
  return xai.voices.some((v) => v.id === voiceId) ? voiceId! : xai.defaultVoice;
}
