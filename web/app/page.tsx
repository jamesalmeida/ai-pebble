"use client";

import { VoiceEnginePicker } from "./VoiceEnginePicker";
import { WifiPriorityList } from "./WifiPriorityList";
import { useAuthActions } from "@convex-dev/auth/react";
import { useConvex, useMutation, useQuery } from "convex/react";
import { FormEvent, useEffect, useMemo, useRef, useState } from "react";
import { api } from "../convex/_generated/api";
import { Id } from "../convex/_generated/dataModel";
import {
  formatHistoryJson,
  formatHistoryText,
  historyExportFilename,
  type HistoryExportPayload,
} from "../convex/historyExport";
import {
  BRT_MAX,
  BRT_MIN,
  LEVEL_STEP,
  VOL_MAX,
  VOL_MIN,
  clampBrightness,
  clampVolume,
  stepBrightness,
  stepVolume,
} from "../convex/deviceLevels";
import {
  DEFAULT_QUIET_HOURS_END,
  DEFAULT_QUIET_HOURS_START,
  browserTimeZone,
} from "../convex/quietHours";
import { pairLatencyTurns, type DeviceStages } from "../convex/latencyLib";
import { resolveVoiceChoice, type VoiceChoice } from "../convex/voiceCatalog";
import {
  DeskLock,
  DeskPinErrorBoundary,
  DeskPinSettings,
  useDeskAutoLock,
} from "./DeskPin";

/** Stored settings → catalog-valid choice (unset provider = xAI). */
function storedVoice(settings: {
  voiceProvider?: string;
  voiceModel?: string;
  voiceId: string;
}): VoiceChoice {
  return resolveVoiceChoice({
    provider: settings.voiceProvider,
    model: settings.voiceModel,
    voiceId: settings.voiceId,
  });
}

type SettingsDraft = {
  childName: string;
  assistantName: string;
  systemPrompt: string;
  voiceId: string;
  voiceProvider: string;
  voiceModel: string;
  paused: boolean;
  autoPauseOnFlag: boolean;
  quietHoursEnabled: boolean;
  quietHoursStart: string;
  quietHoursEnd: string;
  quietHoursTimeZone: string;
  brightness: number;
  volume: number;
  responseTimer: boolean;
  idlePreconnect: boolean;
};

type SaveState = "idle" | "saving" | "saved" | "error";

function readDeskDeviceParam(): string | null {
  if (typeof window === "undefined") return null;
  return new URLSearchParams(window.location.search).get("device");
}

function writeDeskDeviceParam(deviceId: Id<"devices">) {
  if (typeof window === "undefined") return;
  const url = new URL(window.location.href);
  url.searchParams.set("device", deviceId);
  window.history.replaceState(
    null,
    "",
    `${url.pathname}${url.search}${url.hash}`,
  );
}

export default function Home() {
  return (
    <DeskPinErrorBoundary fallback={<Desk skipPin />}>
      <Desk />
    </DeskPinErrorBoundary>
  );
}

function Desk({ skipPin = false }: { skipPin?: boolean }) {
  const { signOut } = useAuthActions();
  const pinStatus = useQuery(api.deskPin.status, skipPin ? "skip" : {});
  const [unlocked, setUnlocked] = useState(false);
  const pinEnabled = pinStatus?.enabled === true;
  const locked = pinEnabled && !unlocked;

  useDeskAutoLock({
    enabled: pinEnabled,
    unlocked,
    onLock: () => setUnlocked(false),
  });

  const skipDesk = (!skipPin && pinStatus === undefined) || locked;
  const devices = useQuery(api.devices.list, skipDesk ? "skip" : {});
  const [selected, setSelected] = useState<Id<"devices"> | null>(null);
  const [urlDevice, setUrlDevice] = useState<string | null>(null);
  const [shownToken, setShownToken] = useState<string | null>(null);

  useEffect(() => {
    setUrlDevice(readDeskDeviceParam());
  }, []);

  const fromUrl =
    urlDevice && devices?.some((d: DeviceRow) => d._id === urlDevice)
      ? (urlDevice as Id<"devices">)
      : null;
  // A deleted pebble can still be in `selected` until the list catches up.
  const selectedLive =
    selected && devices?.some((d: DeviceRow) => d._id === selected)
      ? selected
      : null;
  const deviceId = selectedLive ?? fromUrl ?? devices?.[0]?._id ?? null;
  const unreadFlags = useQuery(
    api.messages.unreadFlagCount,
    !skipDesk && deviceId ? { deviceId } : "skip",
  );

  if (!skipPin && pinStatus === undefined) {
    return (
      <main className="desk-gutter mx-auto flex w-full max-w-5xl flex-col gap-8">
        <p className="text-zinc-500">Loading…</p>
      </main>
    );
  }

  if (locked) {
    return (
      <DeskLock
        onUnlocked={() => setUnlocked(true)}
        onSignOut={() => void signOut()}
      />
    );
  }

  return (
    <main className="desk-gutter mx-auto flex w-full max-w-5xl flex-col gap-8">
      <header className="flex flex-wrap items-start justify-between gap-4">
        <div className="min-w-0 flex-1">
          <p className="text-sm tracking-[0.2em] text-amber-200/80">GROK PEBBLE</p>
          <h1 className="mt-2 flex flex-wrap items-center gap-3 text-3xl font-semibold">
            Parent desk
            {unreadFlags ? (
              <span className="rounded-full bg-rose-500/20 px-3 py-1 text-sm font-medium text-rose-100">
                {unreadFlags} unread flag{unreadFlags === 1 ? "" : "s"}
              </span>
            ) : null}
          </h1>
          <p className="mt-1 text-zinc-400">
            Transcripts, favorites, pause, bedtime, memories, and the voice your
            kid hears.
          </p>
        </div>
        <button
          onClick={() => void signOut()}
          className="min-h-11 shrink-0 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300"
        >
          Sign out
        </button>
      </header>

      {skipPin ? null : <DeskPinSettings />}

      <DevicesSection
        devices={devices}
        deviceId={deviceId}
        shownToken={shownToken}
        onSelect={(id) => {
          setSelected(id);
          setShownToken(null);
          writeDeskDeviceParam(id);
        }}
        onCreated={(id, token) => {
          setSelected(id);
          setShownToken(token);
          writeDeskDeviceParam(id);
        }}
        onDeleted={() => {
          setSelected(null);
          setShownToken(null);
        }}
      />

      {deviceId ? <DevicePanel deviceId={deviceId} /> : null}
    </main>
  );
}

type DeviceRow = {
  _id: Id<"devices">;
  name: string;
  firmwareVersion?: number;
};

function FirmwareLine({
  onDevice,
  latest,
}: {
  onDevice?: number;
  latest?: number | null;
}) {
  const deviceLabel = onDevice != null ? String(onDevice) : "unknown";
  const latestLabel = latest != null ? String(latest) : "none";
  return (
    <p className="text-sm text-zinc-500">
      On device: {deviceLabel} · Latest: {latestLabel}
    </p>
  );
}

function PencilIcon() {
  return (
    <svg
      viewBox="0 0 16 16"
      className="h-3.5 w-3.5"
      fill="currentColor"
      aria-hidden
    >
      <path d="M11.53 1.47a1.75 1.75 0 0 1 2.47 2.48l-.22.22-2.47-2.48.22-.22Zm-1.16 1.16 2.48 2.47-7.4 7.4a.75.75 0 0 1-.31.18l-2.72.73a.4.4 0 0 1-.49-.49l.73-2.72a.75.75 0 0 1 .18-.31l7.53-7.26Z" />
    </svg>
  );
}

function DevicesSection({
  devices,
  deviceId,
  shownToken,
  onSelect,
  onCreated,
  onDeleted,
}: {
  devices: DeviceRow[] | undefined;
  deviceId: Id<"devices"> | null;
  shownToken: string | null;
  onSelect: (id: Id<"devices">) => void;
  onCreated: (id: Id<"devices">, token: string) => void;
  onDeleted: () => void;
}) {
  const createDevice = useMutation(api.devices.create);
  const removeDevice = useMutation(api.devices.remove);
  const [deleting, setDeleting] = useState(false);
  const [deleteError, setDeleteError] = useState(false);
  const renameDevice = useMutation(api.devices.rename);
  const published = useQuery(api.firmware.publishedVersion);
  const selected = devices?.find((d) => d._id === deviceId);
  const [adding, setAdding] = useState(false);
  const [newName, setNewName] = useState("");
  const [creating, setCreating] = useState(false);
  const [createError, setCreateError] = useState(false);
  const [renamingId, setRenamingId] = useState<Id<"devices"> | null>(null);
  const [renameDraft, setRenameDraft] = useState("");
  const [renameState, setRenameState] = useState<SaveState>("idle");
  const renameSkipBlur = useRef(false);
  const addNameRef = useRef<HTMLInputElement>(null);
  const renameInputRef = useRef<HTMLInputElement>(null);

  useEffect(() => {
    if (adding) addNameRef.current?.focus();
  }, [adding]);

  useEffect(() => {
    if (renamingId) renameInputRef.current?.focus();
  }, [renamingId]);

  useEffect(() => {
    if (renameState !== "saved") return;
    const t = window.setTimeout(() => setRenameState("idle"), 2000);
    return () => window.clearTimeout(t);
  }, [renameState]);

  function startRename(id: Id<"devices">, currentName: string) {
    renameSkipBlur.current = false;
    setRenamingId(id);
    setRenameDraft(currentName);
    setRenameState("idle");
    onSelect(id);
  }

  function cancelRename() {
    renameSkipBlur.current = true;
    setRenamingId(null);
    setRenameDraft("");
    setRenameState((s) => (s === "saving" ? s : "idle"));
  }

  async function commitRename() {
    if (!renamingId || renameState === "saving") return;
    setRenameState("saving");
    try {
      await renameDevice({ deviceId: renamingId, name: renameDraft });
      setRenamingId(null);
      setRenameDraft("");
      setRenameState("saved");
    } catch {
      setRenameState("error");
    }
  }

  /** Delete the selected pebble (also used to cancel a just-created one). */
  async function deleteSelected(confirmText: string) {
    if (!selected || deleting) return;
    if (!window.confirm(confirmText)) return;
    setDeleting(true);
    setDeleteError(false);
    try {
      await removeDevice({ deviceId: selected._id });
      onDeleted();
    } catch {
      setDeleteError(true);
    } finally {
      setDeleting(false);
    }
  }

  function collapseAdd() {
    setAdding(false);
    setNewName("");
    setCreateError(false);
    setCreating(false);
  }

  async function onCreate(e: FormEvent) {
    e.preventDefault();
    if (creating) return;
    setCreating(true);
    setCreateError(false);
    try {
      const result = await createDevice({ name: newName });
      onCreated(result.deviceId, result.token);
      collapseAdd();
    } catch {
      setCreateError(true);
      setCreating(false);
    }
  }

  return (
    <section className="rounded-3xl border border-zinc-800 bg-zinc-950/60 p-5">
      <h2 className="text-lg font-medium">Devices</h2>
      <div className="mt-4 flex flex-wrap items-center gap-2">
        {devices === undefined ? (
          <p className="text-sm text-zinc-500">Loading devices…</p>
        ) : devices.length === 0 ? (
          <p className="text-sm text-zinc-500">No pebbles yet.</p>
        ) : (
          devices.map((d) =>
            renamingId === d._id ? (
              <form
                key={d._id}
                className="flex flex-wrap items-center gap-2"
                onSubmit={(e) => {
                  e.preventDefault();
                  void commitRename();
                }}
              >
                <input
                  ref={renameInputRef}
                  value={renameDraft}
                  onChange={(e) => {
                    setRenameDraft(e.target.value);
                    setRenameState((s) =>
                      s === "saved" || s === "error" ? "idle" : s,
                    );
                  }}
                  onBlur={() => {
                    if (renameSkipBlur.current) return;
                    void commitRename();
                  }}
                  onKeyDown={(e) => {
                    if (e.key === "Escape") {
                      e.preventDefault();
                      cancelRename();
                    }
                  }}
                  aria-label="Pebble name"
                  className="min-h-11 min-w-40 rounded-full border border-amber-300/70 bg-zinc-900 px-4 py-2 text-base text-zinc-100"
                />
                <button
                  type="submit"
                  disabled={renameState === "saving"}
                  className="rounded-full bg-amber-300 px-4 py-2 text-sm font-medium text-zinc-950 disabled:cursor-not-allowed disabled:opacity-50"
                >
                  {renameState === "saving" ? "Saving…" : "Save"}
                </button>
              </form>
            ) : (
              <span
                key={d._id}
                className={`inline-flex items-center rounded-full ${
                  d._id === deviceId
                    ? "bg-amber-300 text-zinc-950"
                    : "border border-zinc-700 text-zinc-300"
                }`}
              >
                <button
                  type="button"
                  onClick={() => {
                    if (d._id === deviceId) {
                      startRename(d._id, d.name);
                      return;
                    }
                    onSelect(d._id);
                  }}
                  className="rounded-full px-4 py-2 text-sm"
                >
                  {d.name}
                </button>
                <button
                  type="button"
                  onClick={() => startRename(d._id, d.name)}
                  aria-label={`Rename ${d.name}`}
                  title="Rename"
                  className={`-ml-1 mr-1 rounded-full p-2 ${
                    d._id === deviceId
                      ? "text-zinc-950/80 hover:bg-amber-200/80"
                      : "text-zinc-400 hover:bg-zinc-800 hover:text-zinc-100"
                  }`}
                >
                  <PencilIcon />
                </button>
              </span>
            ),
          )
        )}
      </div>
      {renameState === "error" ? (
        <p className="mt-2 text-sm text-red-400" role="status">
          Couldn’t rename — try again.
        </p>
      ) : renameState === "saved" ? (
        <p className="mt-2 text-sm text-zinc-500" role="status">
          Saved.
        </p>
      ) : null}
      {selected ? (
        <div className="mt-3 flex flex-wrap items-center justify-between gap-2">
          <FirmwareLine
            onDevice={selected.firmwareVersion}
            latest={published?.version ?? null}
          />
          {shownToken ? null : (
            <button
              type="button"
              disabled={deleting}
              onClick={() =>
                void deleteSelected(
                  `Delete ${selected.name}? Its conversations, memories and settings are deleted, and the device stops working until you add it again.`,
                )
              }
              className="min-h-11 rounded-full border border-red-400/40 px-4 py-2 text-sm text-red-300 disabled:opacity-50"
            >
              {deleting ? "Deleting…" : "Delete this pebble"}
            </button>
          )}
        </div>
      ) : null}
      {deleteError ? (
        <p className="mt-2 text-sm text-red-400" role="status">
          Couldn’t delete — try again.
        </p>
      ) : null}

      {adding ? (
        <form className="mt-4 flex flex-wrap gap-2" onSubmit={(e) => void onCreate(e)}>
          <input
            ref={addNameRef}
            value={newName}
            onChange={(e) => setNewName(e.target.value)}
            className="min-h-11 min-w-48 flex-1 rounded-full border border-zinc-700 bg-zinc-900 px-4 py-2 text-base"
            placeholder="Name this pebble"
            aria-label="Name this pebble"
          />
          <button
            type="submit"
            disabled={creating}
            className="rounded-full bg-zinc-100 px-4 py-2 text-sm font-medium text-zinc-950 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {creating ? "Adding…" : "Add"}
          </button>
          <button
            type="button"
            onClick={collapseAdd}
            className="rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300"
          >
            Cancel
          </button>
        </form>
      ) : (
        <button
          type="button"
          onClick={() => {
            setNewName("");
            setCreateError(false);
            setAdding(true);
          }}
          className="mt-4 rounded-full bg-zinc-100 px-4 py-2 text-sm font-medium text-zinc-950"
        >
          Add pebble
        </button>
      )}
      {createError ? (
        <p className="mt-2 text-sm text-red-400" role="status">
          Couldn’t add this pebble — try again.
        </p>
      ) : null}

      {shownToken ? (
        <div className="mt-4 space-y-3 rounded-2xl bg-zinc-900 p-4 text-sm text-amber-50">
          <p className="font-medium text-amber-200">
            Do not type this on the pebble. After we flash firmware, you
            paste it in a laptop terminal and USB sends it over.
          </p>
          <ol className="list-decimal space-y-1 pl-5 text-zinc-300">
            <li>Keep this page open (the token is shown once)</li>
            <li>We flash the pebble over USB</li>
            <li>
              On this computer run{" "}
              <code className="text-amber-100">
                python3 scripts/provision-pebble.py
              </code>{" "}
              and paste the token when asked
            </li>
          </ol>
          <p className="break-all font-mono text-xs text-amber-100">{shownToken}</p>
          <button
            type="button"
            disabled={deleting}
            onClick={() =>
              void deleteSelected(
                "Cancel adding this pebble? It is deleted and this token stops working, even if a device already used it.",
              )
            }
            className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:opacity-50"
          >
            {deleting ? "Canceling…" : "Cancel — don’t add this pebble"}
          </button>
        </div>
      ) : null}
    </section>
  );
}

function LevelRow({
  label,
  hint,
  value,
  min,
  max,
  step,
  onStep,
  onChange,
  decLabel,
  incLabel,
}: {
  label: string;
  hint: string;
  value: number;
  min: number;
  max: number;
  step: number;
  onStep: (dir: -1 | 1) => void;
  onChange: (n: number) => void;
  decLabel: string;
  incLabel: string;
}) {
  const id = `desk-${label.toLowerCase()}`;
  return (
    <div className="mt-4">
      <label htmlFor={id} className="block text-sm text-zinc-400">
        {label}
      </label>
      <div className="mt-1 flex items-center gap-2">
        <button
          type="button"
          aria-label={decLabel}
          disabled={value <= min}
          onClick={() => onStep(-1)}
          className="min-h-11 min-w-11 shrink-0 rounded-xl border border-zinc-700 text-base text-zinc-100 disabled:cursor-not-allowed disabled:opacity-40"
        >
          −
        </button>
        <input
          id={id}
          type="range"
          min={min}
          max={max}
          step={step}
          value={value}
          aria-valuemin={min}
          aria-valuemax={max}
          aria-valuenow={value}
          aria-valuetext={`${value} percent`}
          onChange={(e) => onChange(Number(e.target.value))}
          className="desk-slider min-h-11 min-w-0 flex-1"
        />
        <button
          type="button"
          aria-label={incLabel}
          disabled={value >= max}
          onClick={() => onStep(1)}
          className="min-h-11 min-w-11 shrink-0 rounded-xl border border-zinc-700 text-base text-zinc-100 disabled:cursor-not-allowed disabled:opacity-40"
        >
          +
        </button>
        <span className="w-12 shrink-0 text-right text-base tabular-nums text-zinc-100">
          {value}%
        </span>
      </div>
      <p className="mt-1 text-xs text-zinc-500">{hint}</p>
    </div>
  );
}

function DevicePanel({ deviceId }: { deviceId: Id<"devices"> }) {
  const settings = useQuery(api.settings.getForDevice, { deviceId });
  const devices = useQuery(api.devices.list);
  const published = useQuery(api.firmware.publishedVersion);
  const update = useMutation(api.settings.update);
  const voiceProviders = useQuery(api.settings.availableVoiceProviders);
  const deviceRow = devices?.find((d) => d._id === deviceId);
  const [draft, setDraft] = useState<SettingsDraft | null>(null);
  const [saveState, setSaveState] = useState<SaveState>("idle");
  const [deskTimeZone, setDeskTimeZone] = useState("");

  useEffect(() => {
    setDeskTimeZone(browserTimeZone());
  }, []);

  useEffect(() => {
    setDraft(null);
    setSaveState("idle");
  }, [deviceId]);

  useEffect(() => {
    if (saveState !== "saved") return;
    const t = window.setTimeout(() => setSaveState("idle"), 2000);
    return () => window.clearTimeout(t);
  }, [saveState]);

  const form = useMemo(() => {
    if (draft) return draft;
    if (!settings) return null;
    const voice = storedVoice(settings);
    return {
      childName: settings.childName,
      assistantName: settings.assistantName ?? "",
      systemPrompt: settings.systemPrompt,
      voiceId: voice.voiceId,
      voiceProvider: voice.provider,
      voiceModel: voice.model,
      paused: settings.paused,
      autoPauseOnFlag: settings.autoPauseOnFlag === true,
      quietHoursEnabled: settings.quietHoursEnabled === true,
      quietHoursStart: settings.quietHoursStart ?? "",
      quietHoursEnd: settings.quietHoursEnd ?? "",
      quietHoursTimeZone: settings.quietHoursTimeZone ?? "",
      brightness: clampBrightness(settings.brightness),
      volume: clampVolume(settings.volume),
      responseTimer: settings.responseTimer === true,
      idlePreconnect: settings.idlePreconnect === true,
    };
  }, [draft, settings]);

  const dirty = useMemo(() => {
    if (!draft || !settings) return false;
    const voice = storedVoice(settings);
    return (
      draft.childName !== settings.childName ||
      draft.assistantName !== (settings.assistantName ?? "") ||
      draft.systemPrompt !== settings.systemPrompt ||
      draft.voiceId !== voice.voiceId ||
      draft.voiceProvider !== voice.provider ||
      draft.voiceModel !== voice.model ||
      draft.paused !== settings.paused ||
      draft.autoPauseOnFlag !== (settings.autoPauseOnFlag === true) ||
      draft.quietHoursEnabled !== (settings.quietHoursEnabled === true) ||
      draft.quietHoursStart !== (settings.quietHoursStart ?? "") ||
      draft.quietHoursEnd !== (settings.quietHoursEnd ?? "") ||
      draft.quietHoursTimeZone !== (settings.quietHoursTimeZone ?? "") ||
      draft.brightness !== clampBrightness(settings.brightness) ||
      draft.volume !== clampVolume(settings.volume) ||
      draft.responseTimer !== (settings.responseTimer === true) ||
      draft.idlePreconnect !== (settings.idlePreconnect === true)
    );
  }, [draft, settings]);

  function edit(next: SettingsDraft) {
    setDraft(next);
    setSaveState((s) => (s === "saved" || s === "error" ? "idle" : s));
  }

  async function onSave() {
    if (!form || !dirty || saveState === "saving") return;
    setSaveState("saving");
    try {
      await update({
        deviceId,
        ...form,
        childName: form.childName.trim(),
        assistantName: form.assistantName.trim(),
      });
      setDraft(null);
      setSaveState("saved");
    } catch {
      setSaveState("error");
    }
  }

  if (!form || !settings) {
    return <p className="text-zinc-500">Loading device…</p>;
  }

  const saveLabel =
    saveState === "saving"
      ? "Saving…"
      : saveState === "saved"
        ? "Saved"
        : "Save";
  const saveDisabled =
    saveState === "saving" || (saveState !== "saved" && !dirty);

  return (
    <div className="grid gap-6 lg:grid-cols-2">
      <section className="rounded-3xl border border-zinc-800 p-5">
        <h2 className="text-lg font-medium">Settings</h2>
        <div className="mt-2">
          <FirmwareLine
            onDevice={deviceRow?.firmwareVersion}
            latest={published?.version ?? null}
          />
        </div>
        <form
          onSubmit={(e) => {
            e.preventDefault();
            void onSave();
          }}
        >
        <label className="mt-4 block text-sm text-zinc-400">
          Child&apos;s name
          <input
            value={form.childName}
            onChange={(e) => edit({ ...form, childName: e.target.value })}
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
            placeholder="Optional — leave blank to not use a name"
          />
        </label>
        <label className="mt-4 block text-sm text-zinc-400">
          Friend&apos;s name
          <input
            value={form.assistantName}
            onChange={(e) => edit({ ...form, assistantName: e.target.value })}
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
            placeholder="Ara"
          />
          <span className="mt-1 block text-xs text-zinc-500">
            Said only when your child asks who it is. The pebble does not
            introduce itself. Blank is Ara. This is not the child&apos;s name.
          </span>
        </label>
        <VoiceEnginePicker
          value={{
            provider: form.voiceProvider as VoiceChoice["provider"],
            model: form.voiceModel,
            voiceId: form.voiceId,
          }}
          available={voiceProviders}
          onChange={(next) =>
            edit({
              ...form,
              voiceProvider: next.provider,
              voiceModel: next.model,
              voiceId: next.voiceId,
            })
          }
        />
        <LevelRow
          label="Brightness"
          hint="Glass brightness. The pebble applies this the next time it talks — no always-on sync."
          value={form.brightness}
          min={BRT_MIN}
          max={BRT_MAX}
          step={LEVEL_STEP}
          onStep={(dir) =>
            edit({ ...form, brightness: stepBrightness(form.brightness, dir) })
          }
          onChange={(n) =>
            edit({ ...form, brightness: clampBrightness(n) })
          }
          decLabel="Dimmer"
          incLabel="Brighter"
        />
        <LevelRow
          label="Volume"
          hint="Speaker gain. 0 is silent (not the same as Mute on the puck). Applies on the next utterance."
          value={form.volume}
          min={VOL_MIN}
          max={VOL_MAX}
          step={LEVEL_STEP}
          onStep={(dir) =>
            edit({ ...form, volume: stepVolume(form.volume, dir) })
          }
          onChange={(n) => edit({ ...form, volume: clampVolume(n) })}
          decLabel="Quieter"
          incLabel="Louder"
        />
        <label className="mt-4 flex items-center gap-2 text-sm text-zinc-300">
          <input
            type="checkbox"
            checked={form.paused}
            onChange={(e) => edit({ ...form, paused: e.target.checked })}
          />
          Pause the pebble
        </label>
        <label className="mt-3 flex items-start gap-2 text-sm text-zinc-300">
          <input
            type="checkbox"
            className="mt-0.5"
            checked={form.autoPauseOnFlag}
            onChange={(e) =>
              edit({ ...form, autoPauseOnFlag: e.target.checked })
            }
          />
          <span>
            Auto-pause on flag
            <span className="mt-0.5 block text-xs text-zinc-500">
              Off by default. When on, a flagged turn also pauses the pebble
              and tells the kid to ask a parent to unpause.
            </span>
          </span>
        </label>
        <label className="mt-4 block text-sm text-zinc-400">
          Time zone
          <input
            value={form.quietHoursTimeZone}
            onChange={(e) =>
              edit({ ...form, quietHoursTimeZone: e.target.value })
            }
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
            placeholder="America/Los_Angeles"
            autoComplete="off"
            spellCheck={false}
          />
          <span className="mt-1 block text-xs text-zinc-500">
            IANA zone for “what day is it” and quiet hours. Unset uses
            America/Los_Angeles.
            {deskTimeZone ? (
              <>
                {" "}
                <button
                  type="button"
                  onClick={() =>
                    edit({ ...form, quietHoursTimeZone: deskTimeZone })
                  }
                  className="text-amber-200/90 underline-offset-2 hover:underline"
                >
                  Use this browser&apos;s timezone ({deskTimeZone})
                </button>
              </>
            ) : null}
          </span>
        </label>
        <div className="mt-4">
          <label className="flex items-start gap-2 text-sm text-zinc-300">
            <input
              type="checkbox"
              className="mt-0.5"
              checked={form.quietHoursEnabled}
              onChange={(e) => {
                const on = e.target.checked;
                edit({
                  ...form,
                  quietHoursEnabled: on,
                  quietHoursStart:
                    form.quietHoursStart || DEFAULT_QUIET_HOURS_START,
                  quietHoursEnd: form.quietHoursEnd || DEFAULT_QUIET_HOURS_END,
                  quietHoursTimeZone:
                    form.quietHoursTimeZone ||
                    deskTimeZone ||
                    browserTimeZone(),
                });
              }}
            />
            <span>
              Quiet hours
              <span className="mt-0.5 block text-xs text-zinc-500">
                One daily bedtime window. The pebble refuses new questions
                during it (same as pause). Manual pause still works anytime.
              </span>
            </span>
          </label>
          {form.quietHoursEnabled ? (
            <div className="mt-3 space-y-3 pl-6">
              <div className="grid grid-cols-2 gap-3">
                <label className="block text-sm text-zinc-400">
                  Start
                  <input
                    type="time"
                    step={60}
                    value={form.quietHoursStart}
                    onChange={(e) =>
                      edit({ ...form, quietHoursStart: e.target.value })
                    }
                    className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
                  />
                </label>
                <label className="block text-sm text-zinc-400">
                  End
                  <input
                    type="time"
                    step={60}
                    value={form.quietHoursEnd}
                    onChange={(e) =>
                      edit({ ...form, quietHoursEnd: e.target.value })
                    }
                    className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
                  />
                </label>
              </div>
              <p className="text-xs text-zinc-500">
                {form.quietHoursStart || DEFAULT_QUIET_HOURS_START}–
                {form.quietHoursEnd || DEFAULT_QUIET_HOURS_END} every day, in{" "}
                <span className="text-zinc-400">
                  {form.quietHoursTimeZone || "America/Los_Angeles"}
                </span>
                . Wraps midnight if start is later than end.
              </p>
            </div>
          ) : null}
        </div>
        <label className="mt-4 flex items-start gap-2 text-sm text-zinc-300">
          <input
            type="checkbox"
            className="mt-0.5"
            checked={form.responseTimer}
            onChange={(e) =>
              edit({ ...form, responseTimer: e.target.checked })
            }
          />
          <span>
            Admin: response timer (debug)
            <span className="mt-0.5 block text-xs text-zinc-500">
              Off by default. When on, the next talk ships META{" "}
              <span className="font-mono text-zinc-400">rtt: 1</span> so the
              puck can show PTT release → first I2S (what the kid hears).
              The Latency log pairs{" "}
              <span className="text-zinc-400">Device (to ear)</span> (that
              release→ear mark from{" "}
              <span className="font-mono text-zinc-400">POST /v1/latency</span>
              ) with{" "}
              <span className="text-zinc-400">Server (first-byte)</span>{" "}
              (Convex request start → first AUDIO on the wire) on one card.
              Off omits <span className="font-mono text-zinc-400">rtt</span>{" "}
              and never logs. Not a parent feature.
            </span>
          </span>
        </label>
        <label className="mt-4 flex items-start gap-2 text-sm text-zinc-300">
          <input
            type="checkbox"
            className="mt-0.5"
            checked={form.idlePreconnect}
            onChange={(e) =>
              edit({ ...form, idlePreconnect: e.target.checked })
            }
          />
          <span>
            Admin: always-on idle TLS preconnect (experimental)
            <span className="mt-0.5 block text-xs text-zinc-500">
              Off by default. When on (fw 61+), the puck keeps a warm TLS
              connection to Convex while awake and idle (refreshing every 10 s),
              in addition to preconnecting when you hold BOOT. Uses more awake
              battery; turns off in sleep. Syncs on the next talk via META{" "}
              <span className="font-mono text-zinc-400">ipc</span>.
            </span>
          </span>
        </label>
        <label className="mt-4 block text-sm text-zinc-400">
          System prompt
          <textarea
            value={form.systemPrompt}
            onChange={(e) => edit({ ...form, systemPrompt: e.target.value })}
            rows={8}
            className="mt-1 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 font-mono text-base text-zinc-100"
          />
        </label>
        <div className="mt-4 flex flex-wrap items-center gap-3">
          <button
            type="submit"
            disabled={saveDisabled}
            className="rounded-full bg-amber-300 px-4 py-2 text-sm font-medium text-zinc-950 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {saveLabel}
          </button>
          <p
            className={`text-sm ${
              saveState === "error" ? "text-red-400" : "text-zinc-500"
            }`}
            aria-live="polite"
            role="status"
          >
            {saveState === "saving"
              ? "Saving your changes…"
              : saveState === "saved"
                ? "Saved."
                : saveState === "error"
                  ? "Couldn’t save — try again."
                  : dirty
                    ? "Unsaved changes."
                    : ""}
          </p>
        </div>
        </form>
      </section>

      <WifiSection key={deviceId} deviceId={deviceId} />

      <HistorySection
        deviceId={deviceId}
        friendName={settings.assistantName}
      />

      <FavoritesSection
        deviceId={deviceId}
        friendName={settings.assistantName}
      />

      <MemoriesSection deviceId={deviceId} />
      {settings.responseTimer === true ? (
        <LatencySection deviceId={deviceId} />
      ) : null}
    </div>
  );
}

function WifiSection({ deviceId }: { deviceId: Id<"devices"> }) {
  const report = useQuery(api.wifi.getForDevice, { deviceId });
  const reorder = useMutation(api.wifi.reorder);
  const [draft, setDraft] = useState<string[] | null>(null);
  const [error, setError] = useState<string | null>(null);
  async function saveOrder(ssids: string[]) {
    if (!report || draft) return;
    setDraft(ssids);
    setError(null);
    try { await reorder({ deviceId, ssids, expectedRevision: report.revision }); }
    catch { setError("Couldn’t save priority. Check the latest list and try again."); }
    finally { setDraft(null); }
  }
  return (
    <section className="rounded-3xl border border-zinc-800 p-5" aria-labelledby="wifi-title">
      <h2 id="wifi-title" className="text-lg font-medium">Saved Wi-Fi networks</h2>
      {report === undefined ? <p className="mt-3 text-sm text-zinc-400">Loading networks…</p> : report === null ? (
        <p className="mt-3 text-sm text-zinc-400">The puck hasn’t shared its saved networks yet. Check for updates on the puck to share them.</p>
      ) : (
        <>
          <p className="mt-2 text-sm text-zinc-400">Drag the handles or use the arrows. The top available network is tried first when connecting; a working connection stays connected.</p>
          {report.ssids.length === 0 ? <p className="mt-3 text-sm text-zinc-400">No saved networks were reported.</p> : (
            <WifiPriorityList ssids={draft ?? report.priority} connected={report.connected} disabled={draft !== null} onReorder={saveOrder} />
          )}
          <p role="status" className="mt-2 text-sm text-cyan-300">{draft ? "Saving priority…" : report.revision > (report.appliedRevision ?? 0) ? "Saved — waiting for the puck to apply this order." : report.revision > 0 && report.revision === report.appliedRevision ? "Priority confirmed on the puck." : (report.appliedRevision ?? 0) > report.revision ? "The puck has a newer saved order. Reorder this list to update it." : "Set an order to keep your preferred networks first."}</p>
          <p className="mt-2 text-xs text-zinc-500">Last reported {new Date(report.reportedAt).toLocaleString()}</p>
        </>
      )}
      {error ? <p role="alert" className="mt-2 text-sm text-red-300">{error}</p> : null}
      <p className="mt-4 text-sm text-zinc-400">Priority requires firmware 50 or later. To apply changes, open BOOT+PWR → Device → Firmware → Check for updates on the puck while connected to Wi-Fi. Check once more to confirm the order here. The iOS app can also send the order straight to a linked puck.</p>
      <p className="mt-2 text-sm text-zinc-400">This list is a snapshot. Up to 16 networks can be saved. Add a network from the AI Pebble iOS app over Bluetooth, or through USB setup; passwords stay on the puck.</p>
    </section>
  );
}

function localDayStartMs(ymd: string): number | undefined {
  if (!/^\d{4}-\d{2}-\d{2}$/.test(ymd)) return undefined;
  const [y, m, d] = ymd.split("-").map(Number);
  if (y === undefined || m === undefined || d === undefined) return undefined;
  return new Date(y, m - 1, d, 0, 0, 0, 0).getTime();
}

function localDayEndMs(ymd: string): number | undefined {
  if (!/^\d{4}-\d{2}-\d{2}$/.test(ymd)) return undefined;
  const [y, m, d] = ymd.split("-").map(Number);
  if (y === undefined || m === undefined || d === undefined) return undefined;
  return new Date(y, m - 1, d, 23, 59, 59, 999).getTime();
}

function downloadTextFile(filename: string, mime: string, body: string) {
  const blob = new Blob([body], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  a.rel = "noopener";
  document.body.appendChild(a);
  a.click();
  a.remove();
  URL.revokeObjectURL(url);
}

function wavBytesToObjectUrl(wav: ArrayBuffer | Uint8Array): string {
  const bytes = wav instanceof Uint8Array ? wav : new Uint8Array(wav);
  const copy = new Uint8Array(bytes.byteLength);
  copy.set(bytes);
  return URL.createObjectURL(new Blob([copy], { type: "audio/wav" }));
}

function useDeskReplay() {
  const convex = useConvex();
  const audioRef = useRef<HTMLAudioElement | null>(null);
  const urlRef = useRef<string | null>(null);
  const [playingId, setPlayingId] = useState<Id<"messages"> | null>(null);
  const [pendingId, setPendingId] = useState<Id<"messages"> | null>(null);
  const [errorId, setErrorId] = useState<Id<"messages"> | null>(null);

  function stop() {
    if (audioRef.current) {
      audioRef.current.pause();
      audioRef.current.src = "";
      audioRef.current = null;
    }
    if (urlRef.current) {
      URL.revokeObjectURL(urlRef.current);
      urlRef.current = null;
    }
    setPlayingId(null);
  }

  useEffect(() => {
    return () => {
      if (audioRef.current) {
        audioRef.current.pause();
        audioRef.current.src = "";
        audioRef.current = null;
      }
      if (urlRef.current) {
        URL.revokeObjectURL(urlRef.current);
        urlRef.current = null;
      }
    };
  }, []);

  async function replay(messageId: Id<"messages">) {
    if (pendingId) return;
    if (playingId === messageId) {
      stop();
      return;
    }
    stop();
    setPendingId(messageId);
    setErrorId(null);
    try {
      const wav = await convex.action(api.favoriteReplay.replay, { messageId });
      const url = wavBytesToObjectUrl(wav);
      urlRef.current = url;
      const audio = new Audio(url);
      audioRef.current = audio;
      audio.onended = () => {
        if (audioRef.current === audio) stop();
      };
      audio.onerror = () => {
        if (audioRef.current === audio) {
          stop();
          setErrorId(messageId);
        }
      };
      await audio.play();
      setPlayingId(messageId);
    } catch {
      stop();
      setErrorId(messageId);
    } finally {
      setPendingId(null);
    }
  }

  return { replay, playingId, pendingId, errorId };
}

function HistorySection({
  deviceId,
  friendName,
}: {
  deviceId: Id<"devices">;
  friendName?: string;
}) {
  const convex = useConvex();
  const markFlagsSeen = useMutation(api.messages.markFlagsSeen);
  const setFavorite = useMutation(api.favorites.setFavorite);
  const deskReplay = useDeskReplay();
  const [search, setSearch] = useState("");
  const [q, setQ] = useState("");
  const [fromDay, setFromDay] = useState("");
  const [toDay, setToDay] = useState("");
  const [exportState, setExportState] = useState<"idle" | "working" | "error">(
    "idle",
  );

  useEffect(() => {
    const t = window.setTimeout(() => setQ(search.trim()), 250);
    return () => window.clearTimeout(t);
  }, [search]);

  useEffect(() => {
    setSearch("");
    setQ("");
    setFromDay("");
    setToDay("");
    setExportState("idle");
  }, [deviceId]);

  const history = useQuery(
    api.messages.listHistory,
    q ? { deviceId, q } : { deviceId },
  );

  async function onExport(format: "json" | "txt") {
    if (exportState === "working") return;
    setExportState("working");
    try {
      const fromMs = localDayStartMs(fromDay);
      const toMs = localDayEndMs(toDay);
      const data = await convex.query(api.messages.exportHistory, {
        deviceId,
        ...(fromMs !== undefined ? { fromMs } : {}),
        ...(toMs !== undefined ? { toMs } : {}),
      });
      const exportedAt = Date.now();
      const payload: HistoryExportPayload = {
        deviceName: data.deviceName || "Pebble",
        friendName: data.friendName,
        exportedAt,
        fromMs: data.fromMs,
        toMs: data.toMs,
        threads: data.threads.map((thread) => ({
          startedAt: thread.startedAt,
          title: thread.title,
          flagged: thread.flagged,
          messages: thread.messages.map((m) => ({
            role: m.role,
            text: m.text,
            createdAt: m.createdAt,
            flagged: m.flagged,
            flagReason: m.flagReason,
          })),
        })),
        earlier: data.earlier.map((m) => ({
          role: m.role,
          text: m.text,
          createdAt: m.createdAt,
          flagged: m.flagged,
          flagReason: m.flagReason,
        })),
      };
      const filename = historyExportFilename(
        payload.deviceName,
        exportedAt,
        format,
      );
      if (format === "json") {
        downloadTextFile(
          filename,
          "application/json;charset=utf-8",
          formatHistoryJson(payload),
        );
      } else {
        downloadTextFile(
          filename,
          "text/plain;charset=utf-8",
          formatHistoryText(payload),
        );
      }
      setExportState("idle");
    } catch {
      setExportState("error");
    }
  }

  const searching = q.length > 0;
  const empty =
    history && history.threads.length === 0 && history.earlier.length === 0;

  return (
    <section className="rounded-3xl border border-zinc-800 p-5">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <h2 className="flex items-center gap-2 text-lg font-medium">
          History
          {history?.unreadFlagCount ? (
            <span className="rounded-full bg-rose-500/20 px-2 py-0.5 text-xs font-medium text-rose-100">
              {history.unreadFlagCount} new
            </span>
          ) : null}
        </h2>
        {history?.unreadFlagCount ? (
          <button
            type="button"
            onClick={() => void markFlagsSeen({ deviceId })}
            className="rounded-full border border-zinc-700 px-3 py-1 text-xs text-zinc-300"
          >
            Mark flags seen
          </button>
        ) : null}
      </div>
      <label className="mt-4 block text-sm text-zinc-400">
        Search
        <input
          type="search"
          value={search}
          onChange={(e) => setSearch(e.target.value)}
          className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
          placeholder="Titles and messages"
          aria-label="Search history"
        />
      </label>
      <div className="mt-3 flex flex-wrap items-end gap-3">
        <label className="min-w-36 flex-1 text-sm text-zinc-400">
          From
          <input
            type="date"
            value={fromDay}
            onChange={(e) => setFromDay(e.target.value)}
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
          />
        </label>
        <label className="min-w-36 flex-1 text-sm text-zinc-400">
          To
          <input
            type="date"
            value={toDay}
            onChange={(e) => setToDay(e.target.value)}
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100"
          />
        </label>
        <div className="flex flex-wrap gap-2">
          <button
            type="button"
            disabled={exportState === "working"}
            onClick={() => void onExport("json")}
            className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {exportState === "working" ? "Exporting…" : "JSON"}
          </button>
          <button
            type="button"
            disabled={exportState === "working"}
            onClick={() => void onExport("txt")}
            className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {exportState === "working" ? "Exporting…" : "Text"}
          </button>
        </div>
      </div>
      <p className="mt-2 text-xs text-zinc-500">
        Search filters the list. Export downloads recent History for this
        pebble
        {fromDay || toDay ? " in the dates you picked" : ""} as JSON or plain
        text.
      </p>
      {exportState === "error" ? (
        <p className="mt-2 text-sm text-red-400" role="status">
          Couldn’t export — try again.
        </p>
      ) : null}
      <div className="mt-4 flex max-h-[32rem] flex-col gap-3 overflow-y-auto">
        {history?.threads.map((thread, i) => (
          <details
            key={thread._id}
            open={searching || i === 0 || thread.flagged}
            className={`rounded-2xl border bg-zinc-950/40 ${
              thread.flagged ? "border-rose-500/40" : "border-zinc-800"
            }`}
          >
            <summary className="cursor-pointer list-none px-3 py-2 text-sm font-medium text-amber-100 marker:content-none [&::-webkit-details-marker]:hidden">
              <ThreadHistoryLabel
                title={thread.title}
                startedAt={thread.startedAt}
                flagged={thread.flagged}
              />
            </summary>
            <ol className="flex flex-col gap-2 px-3 pb-3">
              {thread.messages.map((m) => (
                <HistoryLine
                  key={m._id}
                  role={m.role}
                  text={m.text}
                  at={m.createdAt}
                  flagged={m.flagged}
                  flagReason={m.flagReason}
                  flagSeenAt={m.flagSeenAt}
                  favorited={m.favorited}
                  via={m.via}
                  friendName={friendName}
                  onToggleFavorite={
                    m.role === "assistant"
                      ? () =>
                          void setFavorite({
                            messageId: m._id,
                            favorited: m.favorited !== true,
                          })
                      : undefined
                  }
                  onReplay={
                    m.role === "assistant"
                      ? () => void deskReplay.replay(m._id)
                      : undefined
                  }
                  replayPending={deskReplay.pendingId === m._id}
                  replayPlaying={deskReplay.playingId === m._id}
                  replayError={deskReplay.errorId === m._id}
                />
              ))}
            </ol>
          </details>
        ))}
        {history?.earlier.length ? (
          <details
            open={searching}
            className="rounded-2xl border border-zinc-800 bg-zinc-950/40"
          >
            <summary className="cursor-pointer list-none px-3 py-2 text-sm font-medium text-zinc-400 marker:content-none [&::-webkit-details-marker]:hidden">
              Earlier
            </summary>
            <ol className="flex flex-col gap-2 px-3 pb-3">
              {history.earlier.map((m) => (
                <HistoryLine
                  key={m._id}
                  role={m.role}
                  text={m.text}
                  at={m.createdAt}
                  flagged={m.flagged}
                  flagReason={m.flagReason}
                  flagSeenAt={m.flagSeenAt}
                  favorited={m.favorited}
                  via={m.via}
                  friendName={friendName}
                  onToggleFavorite={
                    m.role === "assistant"
                      ? () =>
                          void setFavorite({
                            messageId: m._id,
                            favorited: m.favorited !== true,
                          })
                      : undefined
                  }
                  onReplay={
                    m.role === "assistant"
                      ? () => void deskReplay.replay(m._id)
                      : undefined
                  }
                  replayPending={deskReplay.pendingId === m._id}
                  replayPlaying={deskReplay.playingId === m._id}
                  replayError={deskReplay.errorId === m._id}
                />
              ))}
            </ol>
          </details>
        ) : null}
        {empty ? (
          <p className="text-zinc-500">
            {searching ? "No matching conversations." : "No questions yet."}
          </p>
        ) : null}
      </div>
    </section>
  );
}

function FavoritesSection({
  deviceId,
  friendName,
}: {
  deviceId: Id<"devices">;
  friendName?: string;
}) {
  const listed = useQuery(api.favorites.listFavorites, { deviceId });
  const setFavorite = useMutation(api.favorites.setFavorite);
  const deskReplay = useDeskReplay();
  const [pendingId, setPendingId] = useState<Id<"messages"> | null>(null);
  const [error, setError] = useState(false);
  const friend = friendName?.trim() || "Ara";

  useEffect(() => {
    setPendingId(null);
    setError(false);
  }, [deviceId]);

  async function onUnstar(messageId: Id<"messages">) {
    if (pendingId) return;
    setPendingId(messageId);
    setError(false);
    try {
      await setFavorite({ messageId, favorited: false });
    } catch {
      setError(true);
    } finally {
      setPendingId(null);
    }
  }

  const favorites = listed?.favorites ?? [];

  return (
    <section className="rounded-3xl border border-zinc-800 p-5 lg:col-span-2">
      <div>
        <h2 className="text-lg font-medium">Favorites</h2>
        <p className="mt-1 text-xs text-zinc-500">
          Star a reply in History to keep it here. Replay speaks the saved text
          in this browser — it does not wake the pebble.
        </p>
      </div>
      {listed === undefined ? (
        <p className="mt-4 text-sm text-zinc-500">Loading favorites…</p>
      ) : favorites.length === 0 ? (
        <p className="mt-4 text-sm text-zinc-500">
          No favorites yet. Star an assistant reply in History.
        </p>
      ) : (
        <ul className="mt-4 flex flex-col gap-2">
          {favorites.map((row) => (
            <li
              key={row._id}
              className="flex flex-wrap items-start justify-between gap-3 rounded-2xl bg-amber-300/10 px-3 py-2"
            >
              <div className="min-w-0 flex-1">
                <p className="text-[11px] uppercase tracking-wide text-zinc-500">
                  {friend}
                  {row.threadTitle?.trim() ? ` · ${row.threadTitle.trim()}` : ""}{" "}
                  · {new Date(row.createdAt).toLocaleString()}
                </p>
                <p className="mt-1 whitespace-pre-wrap text-sm text-amber-50">
                  {row.text}
                </p>
                {deskReplay.errorId === row._id ? (
                  <p className="mt-1 text-sm text-red-400" role="status">
                    Couldn’t replay — try again.
                  </p>
                ) : null}
              </div>
              <div className="flex flex-wrap gap-2">
                <button
                  type="button"
                  onClick={() => void deskReplay.replay(row._id)}
                  disabled={deskReplay.pendingId !== null}
                  className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
                >
                  {deskReplay.pendingId === row._id
                    ? "Loading…"
                    : deskReplay.playingId === row._id
                      ? "Stop"
                      : "Replay"}
                </button>
                <button
                  type="button"
                  onClick={() => void onUnstar(row._id)}
                  disabled={pendingId !== null}
                  aria-label={`Remove favorite: ${row.text}`}
                  className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
                >
                  {pendingId === row._id ? "Removing…" : "Unstar"}
                </button>
              </div>
            </li>
          ))}
        </ul>
      )}
      {error ? (
        <p className="mt-2 text-sm text-red-400" role="status">
          Couldn’t update favorites — try again.
        </p>
      ) : null}
    </section>
  );
}

function addMemoryHint(reason: string | null): string {
  if (reason === "budget") {
    return "Memory is full — delete a fact to make room.";
  }
  if (reason === "blocked") {
    return "That fact isn’t allowed.";
  }
  if (reason === "child_name" || reason === "assistant_name") {
    return "Use the name fields in Settings.";
  }
  if (reason === "too_long" || reason === "too_short" || reason === "empty") {
    return "Couldn’t add that — try a shorter everyday fact.";
  }
  return "Couldn’t add that — try again.";
}

function formatLatencyMs(ms: number | undefined): string | null {
  if (ms === undefined) return null;
  if (ms >= 1000) return `${(ms / 1000).toFixed(2)}s`;
  return `${ms} ms`;
}

function latencySide(
  label: string,
  ms: number | undefined,
): { label: string; value: string } {
  return {
    label,
    value: formatLatencyMs(ms) ?? "—",
  };
}

function LatencySection({ deviceId }: { deviceId: Id<"devices"> }) {
  const samples = useQuery(api.latency.listRecent, { deviceId });
  const turns = samples ? pairLatencyTurns(samples) : undefined;

  return (
    <section className="rounded-3xl border border-dashed border-zinc-700 p-5 lg:col-span-2">
      <div>
        <h2 className="text-lg font-medium">Latency log (admin)</h2>
        <p className="mt-1 text-xs text-zinc-500">
          One card per talk.{" "}
          <span className="text-zinc-400">Device (to ear)</span> is{" "}
          <span className="font-mono">POST /v1/latency</span> after the first
          successful I2S write (release→ear).{" "}
          <span className="text-zinc-400">Server (first-byte)</span> is Convex
          request start → first AUDIO frame scheduled — not puck-to-ear if
          Wi-Fi stalled before play. Incomplete means only one side landed.
          Off the audio path — no poll.
        </p>
      </div>
      {turns === undefined ? (
        <p className="mt-4 text-sm text-zinc-500">Loading latency samples…</p>
      ) : turns.length === 0 ? (
        <p className="mt-4 text-sm text-zinc-500">
          No samples yet. Hold-to-talk once with the timer on.
        </p>
      ) : (
        <ul className="mt-4 flex flex-col gap-2">
          {turns.map((turn) => {
            const server = latencySide("Server (first-byte)", turn.serverMs);
            const device = latencySide("Device (to ear)", turn.deviceMs);
            return (
              <li
                key={turn.key}
                className="rounded-2xl bg-zinc-950/40 px-3 py-2 text-sm text-zinc-300"
              >
                <p className="text-[11px] tracking-wide text-zinc-500">
                  {turn.complete ? "Turn" : "Incomplete"}
                  {turn.firmwareVersion !== undefined
                    ? ` · fw ${turn.firmwareVersion}`
                    : ""}
                  {turn.voiceEngine ? ` · ${turn.voiceEngine}` : ""}{" "}
                  · {new Date(turn.createdAt).toLocaleString()}
                </p>
                <div className="mt-2 grid grid-cols-2 gap-3">
                  <div>
                    <p className="text-[11px] text-zinc-500">{server.label}</p>
                    <p className="font-mono text-xs text-zinc-200">
                      {server.value}
                    </p>
                  </div>
                  <div>
                    <p className="text-[11px] text-zinc-500">{device.label}</p>
                    <p className="font-mono text-xs text-zinc-200">
                      {device.value}
                    </p>
                  </div>
                </div>
                {turn.deviceStages ? (
                  <p className="mt-2 font-mono text-[11px] text-zinc-400">
                    {formatDeviceStages(turn.deviceStages)}
                  </p>
                ) : null}
              </li>
            );
          })}
        </ul>
      )}
    </section>
  );
}

/** fw 54: where the pebble spent the time before first audio. */
function formatDeviceStages(stages: DeviceStages): string {
  const parts: Array<[string, number | undefined]> = [
    ["Wi-Fi", stages.tWifiMs],
    ["TLS", stages.tTlsMs],
    ["upload", stages.tUploadMs],
    ["reply starts", stages.tHeadersMs],
    ["first audio in", stages.tFirstFrameMs],
  ];
  const line = parts
    .filter(([, ms]) => ms !== undefined)
    .map(([label, ms]) => `${label} ${((ms ?? 0) / 1000).toFixed(2)}s`);
  if (stages.rssiDbm !== undefined) line.push(`signal ${stages.rssiDbm} dBm`);
  if (stages.failedAttempts) {
    line.push(
      `${stages.failedAttempts} failed before this` +
        (stages.lastFailStage ? ` (last at ${stages.lastFailStage})` : ""),
    );
  }
  return line.join(" · ");
}

function MemoriesSection({ deviceId }: { deviceId: Id<"devices"> }) {
  const listed = useQuery(api.memories.listForDevice, { deviceId });
  const addMemory = useMutation(api.memories.add);
  const removeMemory = useMutation(api.memories.remove);
  const clearMemories = useMutation(api.memories.clear);
  const [pendingId, setPendingId] = useState<Id<"memories"> | null>(null);
  const [clearing, setClearing] = useState(false);
  const [confirmClear, setConfirmClear] = useState(false);
  const [error, setError] = useState(false);
  const [draft, setDraft] = useState("");
  const [addState, setAddState] = useState<SaveState>("idle");
  const [addHint, setAddHint] = useState("");

  useEffect(() => {
    setPendingId(null);
    setClearing(false);
    setConfirmClear(false);
    setError(false);
    setDraft("");
    setAddState("idle");
    setAddHint("");
  }, [deviceId]);

  useEffect(() => {
    if (addState !== "saved") return;
    const t = window.setTimeout(() => {
      setAddState("idle");
      setAddHint("");
    }, 2000);
    return () => window.clearTimeout(t);
  }, [addState]);

  async function onAdd(e: FormEvent) {
    e.preventDefault();
    if (pendingId || clearing || addState === "saving") return;
    const text = draft.trim();
    if (!text) return;
    setAddState("saving");
    setError(false);
    try {
      const result = await addMemory({ deviceId, text });
      if (!result.ok) {
        setAddState("error");
        setAddHint(addMemoryHint(result.reason));
        return;
      }
      setDraft("");
      setAddState("saved");
      setAddHint(result.already ? "Already saved." : "Saved.");
    } catch {
      setAddState("error");
      setAddHint("Couldn’t add that — try again.");
    }
  }

  async function onDelete(memoryId: Id<"memories">) {
    if (pendingId || clearing || addState === "saving") return;
    setPendingId(memoryId);
    setError(false);
    try {
      await removeMemory({ deviceId, memoryId });
    } catch {
      setError(true);
    } finally {
      setPendingId(null);
    }
  }

  async function onClear() {
    if (!confirmClear) {
      setConfirmClear(true);
      return;
    }
    if (pendingId || clearing || addState === "saving") return;
    setClearing(true);
    setError(false);
    try {
      await clearMemories({ deviceId });
      setConfirmClear(false);
    } catch {
      setError(true);
    } finally {
      setClearing(false);
    }
  }

  const memories = listed?.memories ?? [];
  const usedChars = listed?.usedChars ?? 0;
  const addBusy = addState === "saving" || pendingId !== null || clearing;

  return (
    <section className="rounded-3xl border border-zinc-800 p-5 lg:col-span-2">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div>
          <h2 className="text-lg font-medium">Memories</h2>
          <p className="mt-1 text-xs text-zinc-500">
            Facts the pebble keeps across chats. Add one here, or the kid can
            remember or forget a single fact out loud. Clear all stays here.
          </p>
        </div>
        {listed !== undefined ? (
          <p className="text-xs text-zinc-500" aria-live="polite">
            {usedChars} / 2000 characters
          </p>
        ) : null}
      </div>
      {listed === undefined ? (
        <p className="mt-4 text-sm text-zinc-500">Loading memories…</p>
      ) : (
        <form
          className="mt-4 flex flex-wrap gap-2"
          onSubmit={(e) => void onAdd(e)}
        >
          <input
            value={draft}
            onChange={(e) => {
              setDraft(e.target.value);
              setAddState((s) => (s === "saved" || s === "error" ? "idle" : s));
              if (addHint) setAddHint("");
            }}
            className="min-h-11 min-w-48 flex-1 rounded-full border border-zinc-700 bg-zinc-900 px-4 py-2 text-base text-zinc-100"
            placeholder="Sister's name is Ruby"
            aria-label="Add a memory"
            disabled={addBusy}
          />
          <button
            type="submit"
            disabled={addBusy || !draft.trim()}
            className="rounded-full bg-amber-300 px-4 py-2 text-sm font-medium text-zinc-950 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {addState === "saving" ? "Adding…" : "Add"}
          </button>
        </form>
      )}
      {addHint ? (
        <p
          className={`mt-2 text-sm ${
            addState === "error" ? "text-red-400" : "text-zinc-500"
          }`}
          aria-live="polite"
          role="status"
        >
          {addHint}
        </p>
      ) : null}
      {listed === undefined ? null : memories.length === 0 ? (
        <p className="mt-4 text-sm text-zinc-500">
          No memories yet. Add one here, or the pebble saves a fact when the
          kid asks it to remember something stable, like a sibling or pet name.
        </p>
      ) : (
        <ul className="mt-4 flex flex-col gap-2">
          {memories.map((row) => (
            <li
              key={row._id}
              className="flex flex-wrap items-start justify-between gap-3 rounded-2xl bg-zinc-950/40 px-3 py-2"
            >
              <div className="min-w-0 flex-1">
                <p className="text-sm text-zinc-100">{row.text}</p>
                <p className="mt-1 text-[11px] uppercase tracking-wide text-zinc-500">
                  {row.source === "model" ? "Spoken" : "Parent"} ·{" "}
                  {new Date(row.createdAt).toLocaleString()}
                </p>
              </div>
              <button
                type="button"
                onClick={() => void onDelete(row._id)}
                disabled={addBusy}
                aria-label={`Delete memory: ${row.text}`}
                className="rounded-full border border-zinc-700 px-3 py-1 text-xs text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
              >
                {pendingId === row._id ? "Deleting…" : "Delete"}
              </button>
            </li>
          ))}
        </ul>
      )}
      {memories.length > 0 ? (
        <div className="mt-4 flex flex-wrap items-center gap-3">
          <button
            type="button"
            onClick={() => void onClear()}
            disabled={addBusy}
            className="rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {clearing
              ? "Clearing…"
              : confirmClear
                ? "Confirm clear all"
                : "Clear all"}
          </button>
          {confirmClear && !clearing ? (
            <button
              type="button"
              onClick={() => setConfirmClear(false)}
              className="text-sm text-zinc-500"
            >
              Cancel
            </button>
          ) : null}
        </div>
      ) : null}
      {error ? (
        <p className="mt-2 text-sm text-red-400" role="status">
          Couldn’t update memories — try again.
        </p>
      ) : null}
    </section>
  );
}

function formatThreadWhen(startedAt: number): string {
  return new Date(startedAt).toLocaleString(undefined, {
    weekday: "short",
    month: "short",
    day: "numeric",
    hour: "numeric",
    minute: "2-digit",
  });
}

function ThreadHistoryLabel({
  title,
  startedAt,
  flagged,
}: {
  title?: string;
  startedAt: number;
  flagged: boolean;
}) {
  const when = formatThreadWhen(startedAt);
  const flag = flagged ? (
    <span className="ml-2 text-xs font-medium uppercase tracking-wide text-rose-300">
      Flagged
    </span>
  ) : null;
  if (!title?.trim()) {
    return (
      <>
        {when}
        {flag}
      </>
    );
  }
  return (
    <span className="flex flex-col items-start gap-0.5">
      <span>
        {title.trim()}
        {flag}
      </span>
      <span className="text-xs font-normal text-zinc-400">{when}</span>
    </span>
  );
}

function HistoryLine({
  role,
  text,
  at,
  flagged,
  flagReason,
  flagSeenAt,
  favorited,
  via,
  friendName,
  onToggleFavorite,
  onReplay,
  replayPending,
  replayPlaying,
  replayError,
}: {
  role: "user" | "assistant" | "system";
  text: string;
  at: number;
  flagged?: boolean;
  flagReason?: string;
  flagSeenAt?: number;
  favorited?: boolean;
  via?: "app";
  friendName?: string;
  onToggleFavorite?: () => void;
  onReplay?: () => void;
  replayPending?: boolean;
  replayPlaying?: boolean;
  replayError?: boolean;
}) {
  const label =
    role === "user"
      ? "Kid"
      : role === "system"
        ? "Note"
        : friendName?.trim() || "Ara";
  const starred = favorited === true;
  const tone = flagged
    ? "border border-rose-500/40 bg-rose-950/40 text-rose-50"
    : role === "user"
      ? "bg-zinc-900 text-zinc-200"
      : role === "system"
        ? "bg-zinc-800/80 text-zinc-300"
        : "bg-amber-300/10 text-amber-50";
  return (
    <li className={`rounded-2xl px-3 py-2 text-sm ${tone}`}>
      <p className="text-[11px] uppercase tracking-wide text-zinc-500">
        {label}
        {via === "app" && role === "user" ? " · in the app" : ""} ·{" "}
        {new Date(at).toLocaleString()}
        {flagged ? (
          <span className="ml-2 text-rose-300">
            Flagged{!flagSeenAt ? " · new" : ""}
            {flagReason ? ` · ${flagReason}` : ""}
          </span>
        ) : null}
        {starred ? (
          <span className="ml-2 text-amber-200">Favorite</span>
        ) : null}
      </p>
      <p className="mt-1 whitespace-pre-wrap">{text}</p>
      {onToggleFavorite || onReplay ? (
        <div className="mt-2 flex flex-wrap gap-2">
          {onToggleFavorite ? (
            <button
              type="button"
              onClick={onToggleFavorite}
              aria-pressed={starred}
              aria-label={starred ? "Remove from favorites" : "Add to favorites"}
              className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300"
            >
              {starred ? "Unstar" : "Star"}
            </button>
          ) : null}
          {onReplay ? (
            <button
              type="button"
              onClick={onReplay}
              disabled={replayPending}
              className="min-h-11 rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
            >
              {replayPending ? "Loading…" : replayPlaying ? "Stop" : "Replay"}
            </button>
          ) : null}
        </div>
      ) : null}
      {replayError ? (
        <p className="mt-1 text-sm text-red-400" role="status">
          Couldn’t replay — try again.
        </p>
      ) : null}
    </li>
  );
}
