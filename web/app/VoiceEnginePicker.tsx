"use client";

import {
  providerInfo,
  resolveVoiceChoice,
  VOICE_PROVIDERS,
  type VoiceChoice,
} from "../convex/voiceCatalog";

const selectClass =
  "mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100";

/**
 * #106 voice engine: provider → model → voice. Only providers whose API key
 * is set on the deployment are offered (plus the current one, so a saved
 * choice never silently disappears from the form).
 */
export function VoiceEnginePicker({
  value,
  available,
  onChange,
}: {
  value: VoiceChoice;
  available: string[] | undefined;
  onChange: (next: VoiceChoice) => void;
}) {
  const info = providerInfo(value.provider);
  const model = info.models.find((m) => m.id === value.model);
  const providers = VOICE_PROVIDERS.filter(
    (p) => p.id === value.provider || (available ?? []).includes(p.id),
  );

  return (
    <fieldset className="mt-4 rounded-2xl border border-zinc-800 p-4">
      <legend className="px-1 text-sm text-zinc-300">Voice engine</legend>
      <label className="block text-sm text-zinc-400">
        Provider
        <select
          value={value.provider}
          onChange={(e) =>
            onChange(resolveVoiceChoice({ provider: e.target.value }))
          }
          className={selectClass}
        >
          {providers.map((p) => (
            <option key={p.id} value={p.id}>
              {p.label}
            </option>
          ))}
        </select>
      </label>
      <label className="mt-3 block text-sm text-zinc-400">
        Model
        <select
          value={value.model}
          onChange={(e) => onChange({ ...value, model: e.target.value })}
          className={selectClass}
        >
          {info.models.map((m) => (
            <option key={m.id} value={m.id}>
              {m.label}
            </option>
          ))}
        </select>
        {model ? (
          <span className="mt-1 block text-xs text-zinc-500">{model.note}</span>
        ) : null}
      </label>
      <label className="mt-3 block text-sm text-zinc-400">
        Voice
        <select
          value={value.voiceId}
          onChange={(e) => onChange({ ...value, voiceId: e.target.value })}
          className={selectClass}
        >
          {info.voices.map((v) => (
            <option key={v.id} value={v.id}>
              {v.label}
            </option>
          ))}
        </select>
      </label>
      <p className="mt-2 text-xs text-zinc-500">
        Applies from the pebble&apos;s next question. Turn on the response
        timer (Admin) to compare speed in the latency log.
      </p>
    </fieldset>
  );
}
