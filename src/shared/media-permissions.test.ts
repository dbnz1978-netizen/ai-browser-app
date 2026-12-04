import { describe, expect, it } from "vitest";
import {
  isMediaPermissionType,
  mediaPermissionDecisionKey,
  normalizeMediaPermissionRequest,
  normalizeMediaTypes
} from "./media-permissions";

describe("normalizeMediaPermissionRequest", () => {
  it("accepts HTTPS main-frame microphone and camera requests", () => {
    expect(normalizeMediaPermissionRequest(
      "https://chatgpt.com/",
      "https://chatgpt.com/voice",
      true,
      ["audio", "video"]
    )).toEqual({
      origin: "https://chatgpt.com",
      mediaTypes: ["audio", "video"]
    });
  });

  it("accepts HTTP localhost requests for local development tools", () => {
    expect(normalizeMediaPermissionRequest(
      "http://localhost:3000",
      "http://localhost:3000/voice",
      true,
      ["audio"]
    )).toEqual({
      origin: "http://localhost:3000",
      mediaTypes: ["audio"]
    });
  });

  it("rejects subframes, opaque schemes and mismatched origins", () => {
    expect(normalizeMediaPermissionRequest(
      "https://accounts.example.com",
      "https://example.com/",
      true,
      ["audio"]
    )).toBeNull();
    expect(normalizeMediaPermissionRequest(
      "https://chatgpt.com",
      "https://chatgpt.com/",
      false,
      ["audio"]
    )).toBeNull();
    expect(normalizeMediaPermissionRequest(
      "file:///C:/test.html",
      "file:///C:/test.html",
      true,
      ["audio"]
    )).toBeNull();
  });

  it("rejects an empty, unknown or mixed unsupported media type list", () => {
    expect(normalizeMediaTypes([])).toBeNull();
    expect(normalizeMediaTypes(["screen"])).toBeNull();
    expect(normalizeMediaTypes(["audio", "unknown"])).toBeNull();
    expect(normalizeMediaTypes(null)).toBeNull();
  });

  it("deduplicates media types and keeps a stable order", () => {
    expect(normalizeMediaTypes(["video", "audio", "video"])).toEqual(["audio", "video"]);
  });
});

describe("media permission keys", () => {
  it("separates decisions by account, origin and media type", () => {
    const first = mediaPermissionDecisionKey("account-1", "https://example.com", "audio");
    expect(first).not.toBe(mediaPermissionDecisionKey("account-2", "https://example.com", "audio"));
    expect(first).not.toBe(mediaPermissionDecisionKey("account-1", "https://other.example", "audio"));
    expect(first).not.toBe(mediaPermissionDecisionKey("account-1", "https://example.com", "video"));
  });

  it("recognizes only microphone and camera permission types", () => {
    expect(isMediaPermissionType("audio")).toBe(true);
    expect(isMediaPermissionType("video")).toBe(true);
    expect(isMediaPermissionType("display-capture")).toBe(false);
  });
});
