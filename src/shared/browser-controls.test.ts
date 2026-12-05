import { describe, expect, it } from "vitest";
import {
  formatZoomPercent,
  nextZoomFactor,
  normalizeFindQuery,
  normalizeZoomFactor
} from "./browser-controls";

describe("normalizeZoomFactor", () => {
  it("uses 100 percent for invalid values", () => {
    expect(normalizeZoomFactor(undefined)).toBe(1);
    expect(normalizeZoomFactor(Number.NaN)).toBe(1);
    expect(normalizeZoomFactor("2")).toBe(1);
  });

  it("clamps zoom to Chromium-supported limits", () => {
    expect(normalizeZoomFactor(0.1)).toBe(0.25);
    expect(normalizeZoomFactor(8)).toBe(5);
  });

  it("keeps a valid factor with stable precision", () => {
    expect(normalizeZoomFactor(1.249999)).toBe(1.25);
    expect(formatZoomPercent(1.25)).toBe("125%");
  });
});

describe("nextZoomFactor", () => {
  it("moves through common browser zoom steps", () => {
    expect(nextZoomFactor(1, 1)).toBe(1.1);
    expect(nextZoomFactor(1, -1)).toBe(0.9);
    expect(nextZoomFactor(1.5, 1)).toBe(1.75);
    expect(nextZoomFactor(1.5, -1)).toBe(1.25);
  });

  it("does not move beyond supported bounds", () => {
    expect(nextZoomFactor(5, 1)).toBe(5);
    expect(nextZoomFactor(0.25, -1)).toBe(0.25);
  });
});

describe("normalizeFindQuery", () => {
  it("trims text and rejects non-string or empty values", () => {
    expect(normalizeFindQuery("  hello  ")).toBe("hello");
    expect(normalizeFindQuery("   ")).toBe("");
    expect(normalizeFindQuery(null)).toBe("");
  });

  it("limits the query to 200 characters", () => {
    expect(normalizeFindQuery("x".repeat(250))).toHaveLength(200);
  });
});
