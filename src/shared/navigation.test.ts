import { describe, expect, it } from "vitest";
import { isAllowedPageUrl, normalizeNavigationInput } from "./navigation";

describe("normalizeNavigationInput", () => {
  it("adds HTTPS to a normal domain", () => {
    expect(normalizeNavigationInput("example.com")).toBe("https://example.com/");
  });

  it("keeps an explicit HTTP address", () => {
    expect(normalizeNavigationInput("http://localhost:3000")).toBe("http://localhost:3000/");
  });

  it("turns ordinary words into a search request", () => {
    expect(normalizeNavigationInput("weather in Amsterdam")).toBe(
      "https://www.google.com/search?q=weather%20in%20Amsterdam"
    );
  });

  it("rejects script and local-file schemes", () => {
    expect(() => normalizeNavigationInput("javascript:alert(1)")).toThrow();
    expect(() => normalizeNavigationInput("file:///C:/Windows/win.ini")).toThrow();
  });

  it("rejects an empty input", () => {
    expect(() => normalizeNavigationInput("  ")).toThrow();
  });
});

describe("isAllowedPageUrl", () => {
  it("allows only HTTP and HTTPS documents", () => {
    expect(isAllowedPageUrl("https://example.com")).toBe(true);
    expect(isAllowedPageUrl("http://localhost")).toBe(true);
    expect(isAllowedPageUrl("file:///C:/test.html")).toBe(false);
    expect(isAllowedPageUrl("javascript:alert(1)")).toBe(false);
  });
});
