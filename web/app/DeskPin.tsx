"use client";

import { useMutation, useQuery } from "convex/react";
import {
  Component,
  FormEvent,
  ReactNode,
  useEffect,
  useRef,
  useState,
} from "react";
import { api } from "../convex/_generated/api";

/** Matches `DESK_PIN_IDLE_MS` in `convex/deskPinLib.ts`. */
const DESK_PIN_IDLE_MS = 2 * 60 * 1000;

type PinReason = "invalid" | "wrong" | "locked" | "need_current" | "not_set";

function pinHint(reason: PinReason | string | undefined): string {
  if (reason === "invalid") return "Use 4 to 6 digits.";
  if (reason === "wrong") return "That PIN doesn’t match.";
  if (reason === "locked") return "Too many tries — wait a moment.";
  if (reason === "need_current") return "Enter your current PIN.";
  if (reason === "not_set") return "No PIN is set.";
  return "Couldn’t do that — try again.";
}

const pinFieldClass =
  "mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base tracking-[0.3em] text-zinc-100";

/** If `deskPin.status` is missing (Convex not pushed yet), show the desk unlocked. */
export class DeskPinErrorBoundary extends Component<
  { children: ReactNode; fallback: ReactNode },
  { failed: boolean }
> {
  state = { failed: false };
  static getDerivedStateFromError() {
    return { failed: true };
  }
  render() {
    return this.state.failed ? this.props.fallback : this.props.children;
  }
}

export function useDeskAutoLock({
  enabled,
  unlocked,
  onLock,
}: {
  enabled: boolean;
  unlocked: boolean;
  onLock: () => void;
}) {
  const onLockRef = useRef(onLock);
  onLockRef.current = onLock;

  useEffect(() => {
    if (!enabled || !unlocked) return;

    let idleTimer: number | undefined;
    let blurTimer: number | undefined;

    const bump = () => {
      if (idleTimer !== undefined) window.clearTimeout(idleTimer);
      idleTimer = window.setTimeout(() => onLockRef.current(), DESK_PIN_IDLE_MS);
    };
    bump();

    const lockNow = () => onLockRef.current();
    const onHidden = () => {
      if (document.visibilityState === "hidden") lockNow();
    };
    const onBlur = () => {
      if (blurTimer !== undefined) window.clearTimeout(blurTimer);
      blurTimer = window.setTimeout(lockNow, 400);
    };
    const onFocus = () => {
      if (blurTimer !== undefined) window.clearTimeout(blurTimer);
    };

    document.addEventListener("visibilitychange", onHidden);
    window.addEventListener("pagehide", lockNow);
    window.addEventListener("blur", onBlur);
    window.addEventListener("focus", onFocus);
    window.addEventListener("pointerdown", bump);
    window.addEventListener("keydown", bump);
    window.addEventListener("touchstart", bump);

    return () => {
      if (idleTimer !== undefined) window.clearTimeout(idleTimer);
      if (blurTimer !== undefined) window.clearTimeout(blurTimer);
      document.removeEventListener("visibilitychange", onHidden);
      window.removeEventListener("pagehide", lockNow);
      window.removeEventListener("blur", onBlur);
      window.removeEventListener("focus", onFocus);
      window.removeEventListener("pointerdown", bump);
      window.removeEventListener("keydown", bump);
      window.removeEventListener("touchstart", bump);
    };
  }, [enabled, unlocked]);
}

export function DeskLock({
  onUnlocked,
  onSignOut,
}: {
  onUnlocked: () => void;
  onSignOut: () => void;
}) {
  const verify = useMutation(api.deskPin.verify);
  const [pin, setPin] = useState("");
  const [pending, setPending] = useState(false);
  const [hint, setHint] = useState("");

  async function onSubmit(e: FormEvent) {
    e.preventDefault();
    if (pending) return;
    setPending(true);
    setHint("");
    try {
      const result = await verify({ pin });
      if (!result.ok) {
        setHint(pinHint(result.reason));
        return;
      }
      setPin("");
      onUnlocked();
    } catch {
      setHint(pinHint(undefined));
    } finally {
      setPending(false);
    }
  }

  return (
    <main className="desk-gutter mx-auto flex min-h-full w-full max-w-md flex-col justify-center">
      <p className="text-sm tracking-[0.2em] text-amber-200/80">GROK PEBBLE</p>
      <h1 className="mt-3 text-3xl font-semibold tracking-tight">
        Parent desk is locked
      </h1>
      <p className="mt-2 text-zinc-400">
        Enter your PIN to see History and settings. Sign out is still available.
      </p>
      <form onSubmit={(e) => void onSubmit(e)} className="mt-8 flex flex-col gap-4">
        <label className="text-sm text-zinc-300">
          PIN
          <input
            value={pin}
            onChange={(e) => {
              setPin(e.target.value.replace(/\D/g, "").slice(0, 6));
              if (hint) setHint("");
            }}
            type="password"
            inputMode="numeric"
            autoComplete="off"
            autoFocus
            maxLength={6}
            className={pinFieldClass}
            aria-label="Desk PIN"
          />
        </label>
        {hint ? (
          <p className="text-sm text-red-400" role="status">
            {hint}
          </p>
        ) : null}
        <button
          type="submit"
          disabled={pending || pin.length < 4}
          className="min-h-11 rounded-full bg-amber-300 px-4 py-2 font-medium text-zinc-950 disabled:opacity-60"
        >
          {pending ? "Checking…" : "Unlock"}
        </button>
      </form>
      <button
        type="button"
        onClick={onSignOut}
        className="mt-6 min-h-11 self-start rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300"
      >
        Sign out
      </button>
    </main>
  );
}

export function DeskPinSettings() {
  const status = useQuery(api.deskPin.status);
  const setPin = useMutation(api.deskPin.set);
  const clearPin = useMutation(api.deskPin.clear);
  const [current, setCurrent] = useState("");
  const [next, setNext] = useState("");
  const [confirm, setConfirm] = useState("");
  const [pending, setPending] = useState(false);
  const [hint, setHint] = useState("");
  const [saved, setSaved] = useState(false);

  const enabled = status?.enabled === true;

  useEffect(() => {
    if (!saved) return;
    const t = window.setTimeout(() => setSaved(false), 2000);
    return () => window.clearTimeout(t);
  }, [saved]);

  function resetFields() {
    setCurrent("");
    setNext("");
    setConfirm("");
  }

  async function onSet(e: FormEvent) {
    e.preventDefault();
    if (pending) return;
    if (next !== confirm) {
      setHint("PINs don’t match.");
      setSaved(false);
      return;
    }
    setPending(true);
    setHint("");
    setSaved(false);
    try {
      const result = await setPin({
        pin: next,
        currentPin: enabled ? current : undefined,
      });
      if (!result.ok) {
        setHint(pinHint(result.reason));
        return;
      }
      resetFields();
      setSaved(true);
    } catch {
      setHint(pinHint(undefined));
    } finally {
      setPending(false);
    }
  }

  async function onClear() {
    if (pending) return;
    setPending(true);
    setHint("");
    setSaved(false);
    try {
      const result = await clearPin({ currentPin: current });
      if (!result.ok) {
        setHint(pinHint(result.reason));
        return;
      }
      resetFields();
      setSaved(true);
    } catch {
      setHint(pinHint(undefined));
    } finally {
      setPending(false);
    }
  }

  if (status === undefined) {
    return (
      <section className="rounded-3xl border border-zinc-800 p-5">
        <h2 className="text-lg font-medium">Desk PIN</h2>
        <p className="mt-2 text-sm text-zinc-500">Loading…</p>
      </section>
    );
  }

  return (
    <section className="rounded-3xl border border-zinc-800 p-5">
      <h2 className="text-lg font-medium">Desk PIN</h2>
      <p className="mt-1 text-sm text-zinc-500">
        Optional 4–6 digit lock if this phone is left unlocked. Locks when you
        leave the tab or after 2 minutes idle. Sign out still works.
      </p>
      <form onSubmit={(e) => void onSet(e)} className="mt-4 grid gap-3 sm:grid-cols-3">
        {enabled ? (
          <label className="text-sm text-zinc-400">
            Current PIN
            <input
              value={current}
              onChange={(e) => {
                setCurrent(e.target.value.replace(/\D/g, "").slice(0, 6));
                if (hint) setHint("");
                if (saved) setSaved(false);
              }}
              type="password"
              inputMode="numeric"
              autoComplete="off"
              maxLength={6}
              className={pinFieldClass}
            />
          </label>
        ) : null}
        <label className="text-sm text-zinc-400">
          {enabled ? "New PIN" : "PIN"}
          <input
            value={next}
            onChange={(e) => {
              setNext(e.target.value.replace(/\D/g, "").slice(0, 6));
              if (hint) setHint("");
              if (saved) setSaved(false);
            }}
            type="password"
            inputMode="numeric"
            autoComplete="off"
            maxLength={6}
            className={pinFieldClass}
          />
        </label>
        <label className="text-sm text-zinc-400">
          Confirm
          <input
            value={confirm}
            onChange={(e) => {
              setConfirm(e.target.value.replace(/\D/g, "").slice(0, 6));
              if (hint) setHint("");
              if (saved) setSaved(false);
            }}
            type="password"
            inputMode="numeric"
            autoComplete="off"
            maxLength={6}
            className={pinFieldClass}
          />
        </label>
        <div className="flex flex-wrap items-center gap-3 sm:col-span-3">
          <button
            type="submit"
            disabled={pending || next.length < 4 || confirm.length < 4}
            className="rounded-full bg-amber-300 px-4 py-2 text-sm font-medium text-zinc-950 disabled:cursor-not-allowed disabled:opacity-50"
          >
            {pending ? "Saving…" : enabled ? "Change PIN" : "Set PIN"}
          </button>
          {enabled ? (
            <button
              type="button"
              onClick={() => void onClear()}
              disabled={pending || current.length < 4}
              className="rounded-full border border-zinc-700 px-4 py-2 text-sm text-zinc-300 disabled:cursor-not-allowed disabled:opacity-50"
            >
              Turn off
            </button>
          ) : null}
          <p
            className={`text-sm ${hint ? "text-red-400" : "text-zinc-500"}`}
            aria-live="polite"
            role="status"
          >
            {hint ? hint : saved ? (enabled ? "Saved." : "PIN off.") : ""}
          </p>
        </div>
      </form>
    </section>
  );
}
