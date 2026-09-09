"use client";

import { useRef, useState } from "react";

export function WifiPriorityList({ ssids, connected, disabled, onReorder }: {
  ssids: string[];
  connected: string | null;
  disabled: boolean;
  onReorder: (names: string[]) => void;
}) {
  const list = useRef<HTMLOListElement>(null);
  const drag = useRef<{ name: string; names: string[] } | null>(null);
  const [preview, setPreview] = useState<string[] | null>(null);
  const names = preview ?? ssids;
  function move(from: number, to: number, source: string[]) {
    const next = [...source];
    next.splice(to, 0, next.splice(from, 1)[0]);
    return next;
  }
  function cancel() { drag.current = null; setPreview(null); }
  function finish() {
    const next = drag.current?.names;
    cancel();
    if (next && next.some((s, i) => s !== ssids[i])) onReorder(next);
  }
  return <ol ref={list} className="mt-3 divide-y divide-zinc-800" aria-label="Wi-Fi priority, highest first">
    {names.map((ssid, index) => <li key={ssid} data-wifi-index={index}
      className={`flex items-center gap-3 py-3 ${preview ? "rounded-xl bg-zinc-800" : ""}`}>
      <button type="button" disabled={disabled || names.length < 2}
        className="shrink-0 cursor-grab rounded-lg p-3 text-zinc-400 focus-visible:outline-2 focus-visible:outline-cyan-300 disabled:opacity-30"
        style={{ touchAction: "none" }} aria-label={`Drag ${ssid} to change priority`}
        onPointerDown={e => {
          if (e.button !== 0 || disabled) return;
          e.currentTarget.setPointerCapture(e.pointerId);
          drag.current = { name: ssid, names: [...ssids] };
          setPreview([...ssids]);
        }}
        onPointerMove={e => {
          const current = drag.current;
          if (!current) return;
          const row = document.elementFromPoint(e.clientX, e.clientY)?.closest<HTMLElement>("[data-wifi-index]");
          if (!row || !list.current?.contains(row)) return;
          const to = Number(row.dataset.wifiIndex);
          const from = current.names.indexOf(current.name);
          if (from === to) return;
          current.names = move(from, to, current.names);
          setPreview(current.names);
        }}
        onPointerUp={finish} onPointerCancel={cancel} onLostPointerCapture={cancel}
        onKeyDown={e => { if (e.key === "Escape") { e.preventDefault(); cancel(); } }}
      >⠿</button>
      <span className="w-4 shrink-0 text-sm text-zinc-500">{index + 1}</span>
      <div className="min-w-0 flex-1">
        <span className="break-all">{ssid}</span>
        {ssid === connected ? <p className="text-xs text-cyan-300">Connected at last report</p> : null}
      </div>
      <div className="flex shrink-0">
        <button type="button" aria-label={`Move ${ssid} up`} disabled={disabled || !!preview || index === 0}
          className="rounded-lg p-3 text-zinc-300 disabled:opacity-20" onClick={() => onReorder(move(index, index - 1, ssids))}>↑</button>
        <button type="button" aria-label={`Move ${ssid} down`} disabled={disabled || !!preview || index === names.length - 1}
          className="rounded-lg p-3 text-zinc-300 disabled:opacity-20" onClick={() => onReorder(move(index, index + 1, ssids))}>↓</button>
      </div>
    </li>)}
  </ol>;
}
