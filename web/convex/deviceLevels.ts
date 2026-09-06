/** Parent-desk + META brightness/volume (#58). Same ranges as firmware NVS. */

export const BRT_MIN = 10;
export const BRT_MAX = 100;
export const BRT_DEFAULT = 70;
export const VOL_MIN = 0;
export const VOL_MAX = 100;
export const VOL_DEFAULT = 80;
export const LEVEL_STEP = 10;

function clampInt(
  n: number | undefined | null,
  min: number,
  max: number,
  fallback: number,
): number {
  if (typeof n !== "number" || !Number.isFinite(n)) return fallback;
  return Math.min(max, Math.max(min, Math.round(n)));
}

/** Awake AMOLED percent. Matches NVS `brt` / META `brt` (10–100, default 70). */
export function clampBrightness(n: number | undefined | null): number {
  return clampInt(n, BRT_MIN, BRT_MAX, BRT_DEFAULT);
}

/** ES8311 DAC percent. Matches NVS `vol` / META `vol` (0–100, default 80). */
export function clampVolume(n: number | undefined | null): number {
  return clampInt(n, VOL_MIN, VOL_MAX, VOL_DEFAULT);
}

export function stepBrightness(
  current: number,
  dir: -1 | 1,
): number {
  return clampBrightness(current + dir * LEVEL_STEP);
}

export function stepVolume(current: number, dir: -1 | 1): number {
  return clampVolume(current + dir * LEVEL_STEP);
}
