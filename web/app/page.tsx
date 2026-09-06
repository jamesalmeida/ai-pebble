"use client";

import { useAuthActions } from "@convex-dev/auth/react";
import { useMutation, useQuery } from "convex/react";
import { useEffect, useMemo, useState } from "react";
import { api } from "../convex/_generated/api";
import { Id } from "../convex/_generated/dataModel";

type SettingsDraft = {
  childName: string;
  assistantName: string;
  systemPrompt: string;
  voiceId: string;
  paused: boolean;
  autoPauseOnFlag: boolean;
};

type SaveState = "idle" | "saving" | "saved" | "error";

export default function Home() {
  const { signOut } = useAuthActions();
  const devices = useQuery(api.devices.list);
  const createDevice = useMutation(api.devices.create);
  const [selected, setSelected] = useState<Id<"devices"> | null>(null);
  const [newName, setNewName] = useState("Kitchen pebble");
  const [shownToken, setShownToken] = useState<string | null>(null);

  const deviceId = selected ?? devices?.[0]?._id ?? null;
  const unreadFlags = useQuery(
    api.messages.unreadFlagCount,
    deviceId ? { deviceId } : "skip",
  );

  return (
    <main className="mx-auto flex w-full max-w-5xl flex-col gap-8 px-6 py-10">
      <header className="flex items-start justify-between gap-4">
        <div>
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
            Transcripts, pause, and the voice your kid hears.
          </p>
        </div>
        <button
          onClick={() => void signOut()}
          className="rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300"
        >
          Sign out
        </button>
      </header>

      <section className="rounded-3xl border border-zinc-800 bg-zinc-950/60 p-5">
        <h2 className="text-lg font-medium">Devices</h2>
        <div className="mt-4 flex flex-wrap gap-2">
          {devices?.map((d) => (
            <button
              key={d._id}
              onClick={() => {
                setSelected(d._id);
                setShownToken(null);
              }}
              className={`rounded-full px-4 py-2 text-sm ${
                d._id === deviceId
                  ? "bg-amber-300 text-zinc-950"
                  : "border border-zinc-700 text-zinc-300"
              }`}
            >
              {d.name}
            </button>
          ))}
        </div>
        <form
          className="mt-4 flex flex-wrap gap-2"
          onSubmit={async (e) => {
            e.preventDefault();
            const result = await createDevice({ name: newName });
            setSelected(result.deviceId);
            setShownToken(result.token);
          }}
        >
          <input
            value={newName}
            onChange={(e) => setNewName(e.target.value)}
            className="min-w-48 flex-1 rounded-full border border-zinc-700 bg-zinc-900 px-4 py-2"
            placeholder="Device name"
          />
          <button className="rounded-full bg-zinc-100 px-4 py-2 text-sm font-medium text-zinc-950">
            Add pebble
          </button>
        </form>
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
          </div>
        ) : null}
      </section>

      {deviceId ? <DevicePanel deviceId={deviceId} /> : null}
    </main>
  );
}

function DevicePanel({ deviceId }: { deviceId: Id<"devices"> }) {
  const settings = useQuery(api.settings.getForDevice, { deviceId });
  const history = useQuery(api.messages.listHistory, { deviceId });
  const update = useMutation(api.settings.update);
  const markFlagsSeen = useMutation(api.messages.markFlagsSeen);
  const [draft, setDraft] = useState<SettingsDraft | null>(null);
  const [saveState, setSaveState] = useState<SaveState>("idle");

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
    return {
      childName: settings.childName,
      assistantName: settings.assistantName ?? "",
      systemPrompt: settings.systemPrompt,
      voiceId: settings.voiceId,
      paused: settings.paused,
      autoPauseOnFlag: settings.autoPauseOnFlag === true,
    };
  }, [draft, settings]);

  const dirty = useMemo(() => {
    if (!draft || !settings) return false;
    return (
      draft.childName !== settings.childName ||
      draft.assistantName !== (settings.assistantName ?? "") ||
      draft.systemPrompt !== settings.systemPrompt ||
      draft.voiceId !== settings.voiceId ||
      draft.paused !== settings.paused ||
      draft.autoPauseOnFlag !== (settings.autoPauseOnFlag === true)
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
            className="mt-1 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-zinc-100"
            placeholder="Optional — leave blank to not use a name"
          />
        </label>
        <label className="mt-4 block text-sm text-zinc-400">
          Friend&apos;s name
          <input
            value={form.assistantName}
            onChange={(e) => edit({ ...form, assistantName: e.target.value })}
            className="mt-1 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-zinc-100"
            placeholder="Ara"
          />
          <span className="mt-1 block text-xs text-zinc-500">
            What the pebble answers to. Blank is Ara. This is not the child&apos;s
            name.
          </span>
        </label>
        <label className="mt-4 block text-sm text-zinc-400">
          Voice
          <select
            value={form.voiceId}
            onChange={(e) => edit({ ...form, voiceId: e.target.value })}
            className="mt-1 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-zinc-100"
          >
            <option value="eve">Eve</option>
            <option value="ara">Ara</option>
            <option value="leo">Leo</option>
            <option value="rex">Rex</option>
            <option value="sal">Sal</option>
          </select>
        </label>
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
          System prompt
          <textarea
            value={form.systemPrompt}
            onChange={(e) => edit({ ...form, systemPrompt: e.target.value })}
            rows={8}
            className="mt-1 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 font-mono text-xs text-zinc-100"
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
        <div className="mt-4 flex max-h-[32rem] flex-col gap-3 overflow-y-auto">
          {history?.threads.map((thread, i) => (
            <details
              key={thread._id}
              open={i === 0 || thread.flagged}
              className={`rounded-2xl border bg-zinc-950/40 ${
                thread.flagged
                  ? "border-rose-500/40"
                  : "border-zinc-800"
              }`}
            >
              <summary className="cursor-pointer list-none px-3 py-2 text-sm font-medium text-amber-100 marker:content-none [&::-webkit-details-marker]:hidden">
                {new Date(thread.startedAt).toLocaleString(undefined, {
                  weekday: "short",
                  month: "short",
                  day: "numeric",
                  hour: "numeric",
                  minute: "2-digit",
                })}
                {thread.flagged ? (
                  <span className="ml-2 text-xs font-medium uppercase tracking-wide text-rose-300">
                    Flagged
                  </span>
                ) : null}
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
                    friendName={settings.assistantName}
                  />
                ))}
              </ol>
            </details>
          ))}
          {history?.earlier.length ? (
            <details className="rounded-2xl border border-zinc-800 bg-zinc-950/40">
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
                    friendName={settings.assistantName}
                  />
                ))}
              </ol>
            </details>
          ) : null}
          {history &&
          history.threads.length === 0 &&
          history.earlier.length === 0 ? (
            <p className="text-zinc-500">No questions yet.</p>
          ) : null}
        </div>
      </section>
    </div>
  );
}

function HistoryLine({
  role,
  text,
  at,
  flagged,
  flagReason,
  flagSeenAt,
  friendName,
}: {
  role: "user" | "assistant" | "system";
  text: string;
  at: number;
  flagged?: boolean;
  flagReason?: string;
  flagSeenAt?: number;
  friendName?: string;
}) {
  const label =
    role === "user"
      ? "Kid"
      : role === "system"
        ? "Note"
        : friendName?.trim() || "Ara";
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
        {label} · {new Date(at).toLocaleString()}
        {flagged ? (
          <span className="ml-2 text-rose-300">
            Flagged{!flagSeenAt ? " · new" : ""}
            {flagReason ? ` · ${flagReason}` : ""}
          </span>
        ) : null}
      </p>
      <p className="mt-1 whitespace-pre-wrap">{text}</p>
    </li>
  );
}
