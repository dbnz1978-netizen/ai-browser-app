export const MIN_ZOOM_FACTOR = 0.25;
export const MAX_ZOOM_FACTOR = 5;

const ZOOM_STEPS = [
  0.25, 0.33, 0.5, 0.67, 0.75, 0.8, 0.9,
  1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3, 4, 5
] as const;

export function normalizeZoomFactor(value: unknown): number {
  if (typeof value !== "number" || !Number.isFinite(value)) {
    return 1;
  }
  return Math.min(MAX_ZOOM_FACTOR, Math.max(MIN_ZOOM_FACTOR, Number(value.toFixed(2))));
}

export function nextZoomFactor(value: unknown, direction: -1 | 1): number {
  const current = normalizeZoomFactor(value);
  if (direction > 0) {
    return ZOOM_STEPS.find((step) => step > current + 0.005) ?? MAX_ZOOM_FACTOR;
  }
  for (let index = ZOOM_STEPS.length - 1; index >= 0; index -= 1) {
    if (ZOOM_STEPS[index] < current - 0.005) {
      return ZOOM_STEPS[index];
    }
  }
  return MIN_ZOOM_FACTOR;
}

export function formatZoomPercent(value: unknown): string {
  return Math.round(normalizeZoomFactor(value) * 100) + "%";
}

export function normalizeFindQuery(value: unknown): string {
  return typeof value === "string" ? value.trim().slice(0, 200) : "";
}
