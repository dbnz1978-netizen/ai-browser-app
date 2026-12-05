import {
  BROWSER_STATE_SCHEMA,
  MAX_TABS,
  SESSION_COLORS
} from "./types";
import type { BrowserSession, BrowserSnapshot, BrowserTab } from "./types";
import { normalizeZoomFactor } from "./browser-controls";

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

function parseSession(value: unknown): BrowserSession | null {
  if (!value || typeof value !== "object") {
    return null;
  }

  const raw = value as Record<string, unknown>;
  const id = typeof raw.id === "string" ? raw.id : "";
  if (!UUID_PATTERN.test(id)) {
    return null;
  }

  const proposedColor = typeof raw.color === "string" ? raw.color : "";
  return {
    id,
    name: safeText(raw.name, "Аккаунт", 48),
    description: typeof raw.description === "string"
      ? raw.description.slice(0, 200)
      : "",
    color: COLOR_PATTERN.test(proposedColor) ? proposedColor : SESSION_COLORS[0]
  };
}

export function parseBrowserState(value: unknown): BrowserSnapshot | null {
  if (!value || typeof value !== "object") {
    return null;
  }

  const document = value as Record<string, unknown>;
  if (document.schema !== BROWSER_STATE_SCHEMA || !Array.isArray(document.tabs)) {
    return null;
  }

  const sessions: BrowserSession[] = [];
  const sessionsById = new Map<string, BrowserSession>();

  // Read the persistent session registry first. Sessions remain available even
  // when their last tab was closed.
  if (Array.isArray(document.sessions)) {
    for (const candidate of document.sessions) {
      const session = parseSession(candidate);
      if (session && !sessionsById.has(session.id)) {
        sessions.push(session);
        sessionsById.set(session.id, session);
      }
    }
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

    let account = sessionsById.get(sessionId);

    // Backward compatibility: older state files stored session metadata only
    // inside tabs. Promote those records into the persistent session registry.
    if (!account) {
      const proposedColor = typeof raw.sessionColor === "string" ? raw.sessionColor : "";
      account = {
        id: sessionId,
        name: safeText(raw.sessionName, "Аккаунт", 48),
        description: typeof raw.sessionDescription === "string"
          ? raw.sessionDescription.slice(0, 200)
          : "",
        color: COLOR_PATTERN.test(proposedColor) ? proposedColor : SESSION_COLORS[0]
      };
      sessions.push(account);
      sessionsById.set(sessionId, account);
    }

    tabs.push({
      id,
      sessionId,
      sessionName: account.name,
      sessionDescription: account.description,
      sessionColor: account.color,
      title: safeText(raw.title, "Новая вкладка", 120),
      url: safeStoredUrl(raw.url),
      zoomFactor: normalizeZoomFactor(raw.zoomFactor),
      isLoading: false,
      canGoBack: false,
      canGoForward: false,
      errorMessage: ""
    });
  }

  // An empty tab strip is valid when saved account sessions still exist.
  if (tabs.length === 0 && sessions.length === 0) {
    return null;
  }

  const storedActiveId = typeof document.activeTabId === "string"
    ? document.activeTabId
    : "";

  return {
    tabs,
    sessions,
    activeTabId: tabs.some((tab) => tab.id === storedActiveId)
      ? storedActiveId
      : (tabs[0]?.id ?? ""),
    permissionRequests: [],
    downloads: []
  };
}
