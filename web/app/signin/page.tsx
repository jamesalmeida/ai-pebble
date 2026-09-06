"use client";

import { useAuthActions } from "@convex-dev/auth/react";
import { FormEvent, useState } from "react";

export default function SignInPage() {
  const { signIn } = useAuthActions();
  const [flow, setFlow] = useState<"signIn" | "signUp">("signIn");
  const [error, setError] = useState<string | null>(null);
  const [pending, setPending] = useState(false);

  async function onSubmit(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    setError(null);
    setPending(true);
    const form = new FormData(event.currentTarget);
    form.set("flow", flow);
    try {
      await signIn("password", form);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not sign in");
    } finally {
      setPending(false);
    }
  }

  return (
    <main className="desk-gutter mx-auto flex min-h-full w-full max-w-md flex-col justify-center">
      <p className="text-sm tracking-[0.2em] text-amber-200/80">GROK PEBBLE</p>
      <h1 className="mt-3 text-3xl font-semibold tracking-tight">
        Parent sign in
      </h1>
      <p className="mt-2 text-zinc-400">
        Chat history and pebble settings live here. The toy never holds the API
        key.
      </p>
      <form onSubmit={onSubmit} className="mt-8 flex flex-col gap-4">
        <label className="text-sm text-zinc-300">
          Email
          <input
            name="email"
            type="email"
            required
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100 outline-none focus:border-amber-300"
          />
        </label>
        <label className="text-sm text-zinc-300">
          Password
          <input
            name="password"
            type="password"
            required
            minLength={8}
            className="mt-1 min-h-11 w-full rounded-xl border border-zinc-700 bg-zinc-900 px-3 py-2 text-base text-zinc-100 outline-none focus:border-amber-300"
          />
        </label>
        {error ? <p className="text-sm text-red-400">{error}</p> : null}
        <button
          type="submit"
          disabled={pending}
          className="min-h-11 rounded-full bg-amber-300 px-4 py-2 font-medium text-zinc-950 disabled:opacity-60"
        >
          {pending
            ? "Working…"
            : flow === "signIn"
              ? "Sign in"
              : "Create account"}
        </button>
      </form>
      <button
        type="button"
        className="mt-4 text-left text-sm text-zinc-400 underline"
        onClick={() => setFlow(flow === "signIn" ? "signUp" : "signIn")}
      >
        {flow === "signIn"
          ? "Need an account? Sign up"
          : "Have an account? Sign in"}
      </button>
    </main>
  );
}
