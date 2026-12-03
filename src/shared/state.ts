import {
  BROWSER_STATE_SCHEMA,
  MAX_TABS,
  SESSION_COLORS
} from "./types";
import type { BrowserSnapshot, BrowserTab } from "./types";

const UUID_PATTERN =
  /^[0-9a-f]{8}-[0-9a-f]{4}-[1-8][0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i;
const COLOR_PATTERN = /^#[0-9a-f]{6}$/i;

function safeText(value: unknown, fallback: string, maxLength: number): string {
  if (typeof value !== "string") {
    return fallback;
  }

  const clean = value.trim().slice(0, maxLength);
  return clean || fallback;
}

function safeStoredUrl(value: unknown): string {
  if (typeof value !== "string" || !value || value === "about:blank") {
    return "";
  }

  try {
    const parsed = new URL(value);
    if (parsed.protocol === "http:" || parsed.protocol === "https:") {
      return parsed.href;
    }
  } catch {
    // Invalid saved addresses are not restored.
  }

  return "";
}

export function parseBrowserState(value: unknown): BrowserSnapshot | null {
  if (!value || typeof value !== "object") {
    return null;
  }

  const document = value as Record<string, unknown>;
  if (document.schema !== BROWSER_STATE_SCHEMA || !Array.isArray(document.tabs)) {
    return null;
  }

  const tabs: BrowserTab[] = [];
  const seenIds = new Set<string>();

  for (const candidate of document.tabs.slice(0, MAX_TABS)) {
    if (!candidate || typeof candidate !== "object") {
      continue;
    }

    const raw = candidate as Record<string, unknown>;
    const id = typeof raw.id === "string" ? raw.id : "";
    const sessionId = typeof raw.sessionId === "string" ? raw.sessionId : "";

    if (!UUID_PATTERN.test(id) || !UUID_PATTERN.test(sessionId) || seenIds.has(id)) {
      continue;
    }

    seenIds.add(id);

    const proposedColor = typeof raw.sessionColor === "string" ? raw.sessionColor : "";
    const color = COLOR_PATTERN.test(proposedColor) ? proposedColor : SESSION_COLORS[0];

    tabs.push({
      id,
      sessionId,
      sessionName: safeText(raw.sessionName, "Аккаунт", 48),
      sessionDescription: typeof raw.sessionDescription === "string"
        ? raw.sessionDescription.slice(0, 200)
        : "",
      sessionColor: color,
      title: safeText(raw.title, "Новая вкладка", 120),
      url: safeStoredUrl(raw.url),
      isLoading: false,
      canGoBack: false,
      canGoForward: false,
      errorMessage: ""
    });
  }

  if (tabs.length === 0) {
    return null;
  }

  const storedActiveId = typeof document.activeTabId === "string"
    ? document.activeTabId
    : "";

  return {
    tabs,
    activeTabId: tabs.some((tab) => tab.id === storedActiveId)
      ? storedActiveId
      : tabs[0].id
  };
}
