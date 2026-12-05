import {
  app,
  BaseWindow,
  WebContentsView,
  dialog,
  ipcMain,
  Menu,
  clipboard,
  session,
  shell
} from "electron";
import type { IpcMainInvokeEvent, MenuItemConstructorOptions } from "electron";
import fs from "node:fs";
import path from "node:path";
import { randomUUID } from "node:crypto";
import { fileURLToPath } from "node:url";
import { normalizeNavigationInput, isAllowedPageUrl, isAllowedPopupUrl } from "../shared/navigation";
import { getDownloadOrigin, sanitizeDownloadFilename } from "../shared/download-utils";
import { buildPageContextMenuModel } from "../shared/page-context-menu";
import {
  nextZoomFactor,
  normalizeFindQuery,
  normalizeZoomFactor
} from "../shared/browser-controls";
import { parseBrowserState } from "../shared/state";
import {
  BROWSER_STATE_SCHEMA,
  HEADER_HEIGHT,
  MAX_TABS,
  SESSION_COLORS
} from "../shared/types";
import type {
  BrowserDownload,
  BrowserDownloadAction,
  BrowserDownloadState,
  BrowserPermissionRequest,
  BrowserSession,
  BrowserSnapshot,
  BrowserTab,
  FindInPageOptions,
  MediaPermissionType,
  SessionDetails
} from "../shared/types";
import {
  isMediaPermissionType,
  mediaPermissionDecisionKey,
  normalizeMediaPermissionRequest
} from "../shared/media-permissions";

interface TabRecord extends BrowserTab {
  view?: WebContentsView;
  hasLoadedUrl: boolean;
  isCrashed: boolean;
  findRequestId?: number;
}

const appRoot = app.isPackaged
  ? path.dirname(process.execPath)
  : process.cwd();
const storageRoot = app.isPackaged
  ? path.join(appRoot, "data")
  : path.join(appRoot, ".local-data");
const userDataPath = path.join(storageRoot, "user-data");
const sessionDataPath = path.join(storageRoot, "session-data");

let storageError: string | null = null;

try {
  fs.mkdirSync(userDataPath, { recursive: true });
  fs.mkdirSync(sessionDataPath, { recursive: true });
  const testFile = path.join(userDataPath, ".write-test-" + process.pid);
  fs.writeFileSync(testFile, "ok", "utf8");
  fs.unlinkSync(testFile);
  app.setPath("userData", userDataPath);
  app.setPath("sessionData", sessionDataPath);
} catch (error) {
  storageError = error instanceof Error ? error.message : String(error);
}

const stateFile = path.join(userDataPath, "browser-state.json");
const currentDirectory = path.dirname(fileURLToPath(import.meta.url));
const preloadPath = path.join(currentDirectory, "../preload/index.cjs");
const rendererPath = path.join(currentDirectory, "../renderer/index.html");

let mainWindow: BaseWindow | null = null;
let chromeView: WebContentsView | null = null;
let activeAttachedTabId: string | null = null;
let activeTabId = "";
let tabs: TabRecord[] = [];
let browserSessions: BrowserSession[] = [];
let saveTimer: NodeJS.Timeout | null = null;

interface PendingMediaPermission {
  request: BrowserPermissionRequest;
  callback: (permissionGranted: boolean) => void;
}

const pendingMediaPermissions = new Map<string, PendingMediaPermission>();
const mediaPermissionDecisions = new Map<string, boolean>();

const downloads: BrowserDownload[] = [];
const MAX_DOWNLOAD_HISTORY = 50;
const downloadSessions = new WeakSet<object>();
const activeDownloadControls = new Map<string, {
  cancel: () => void;
  pause: () => void;
  resume: () => void;
}>(); 
let downloadPublishTimer: NodeJS.Timeout | null = null;

function createTabRecord(
  sessionId: string = randomUUID(),
  sessionName?: string,
  initialUrl = "",
  sessionDescription = "",
  sessionColor?: string
): TabRecord {
  const nextNumber = browserSessions.length + 1;
  return {
    id: randomUUID(),
    sessionId,
    sessionName: sessionName || ("Аккаунт " + nextNumber),
    sessionDescription,
    sessionColor: sessionColor || SESSION_COLORS[(nextNumber - 1) % SESSION_COLORS.length],
    title: "Новая вкладка",
    url: initialUrl,
    zoomFactor: 1,
    isLoading: false,
    canGoBack: false,
    canGoForward: false,
    errorMessage: "",
    hasLoadedUrl: false,
    isCrashed: false
  };
}

function createSessionRecord(): BrowserSession {
  const index = browserSessions.length;
  const account: BrowserSession = {
    id: randomUUID(),
    name: "Аккаунт " + (index + 1),
    description: "",
    color: SESSION_COLORS[index % SESSION_COLORS.length]
  };
  browserSessions.push(account);
  return account;
}

function getSession(sessionId: string): BrowserSession | undefined {
  return browserSessions.find((account) => account.id === sessionId);
}

function createBlankTabForSession(account: BrowserSession): TabRecord {
  return createTabRecord(
    account.id,
    account.name,
    "",
    account.description,
    account.color
  );
}

function getTab(tabId: string): TabRecord | undefined {
  return tabs.find((tab) => tab.id === tabId);
}

function getActiveTab(): TabRecord | undefined {
  return getTab(activeTabId);
}

function toSavedSnapshot(): Omit<BrowserSnapshot, "permissionRequests" | "downloads"> {
  return {
    sessions: browserSessions.map((account) => ({ ...account })),
    tabs: tabs.map((tab) => ({
      id: tab.id,
      sessionId: tab.sessionId,
      sessionName: tab.sessionName,
      sessionDescription: tab.sessionDescription,
      sessionColor: tab.sessionColor,
      title: tab.title,
      url: tab.url,
      zoomFactor: tab.zoomFactor,
      isLoading: tab.isLoading,
      canGoBack: tab.canGoBack,
      canGoForward: tab.canGoForward,
      errorMessage: tab.errorMessage
    })),
    activeTabId
  };
}

function toSnapshot(): BrowserSnapshot {
  return {
    ...toSavedSnapshot(),
    permissionRequests: Array.from(pendingMediaPermissions.values(), ({ request }) => ({
      ...request,
      mediaTypes: [...request.mediaTypes]
    })),
    downloads: downloads.map((download) => ({ ...download }))
  };
}

function writeStateNow(): void {
  if (!stateFile || (tabs.length === 0 && browserSessions.length === 0)) {
    return;
  }

  if (saveTimer) {
    clearTimeout(saveTimer);
    saveTimer = null;
  }

  const document = {
    schema: BROWSER_STATE_SCHEMA,
    ...toSavedSnapshot()
  };
  const temporaryFile = stateFile + ".tmp";

  try {
    fs.mkdirSync(userDataPath, { recursive: true });
    fs.writeFileSync(temporaryFile, JSON.stringify(document, null, 2), "utf8");
    fs.renameSync(temporaryFile, stateFile);
  } catch (error) {
    console.error("Could not save browser state:", error);
    try {
      if (fs.existsSync(temporaryFile)) {
        fs.unlinkSync(temporaryFile);
      }
    } catch {
      // A leftover temporary file is harmless and can be removed next launch.
    }
  }
}

function scheduleStateSave(): void {
  if (saveTimer) {
    clearTimeout(saveTimer);
  }

  saveTimer = setTimeout(writeStateNow, 350);
}

function loadSavedState(): BrowserSnapshot | null {
  if (!fs.existsSync(stateFile)) {
    return null;
  }

  try {
    const raw = JSON.parse(fs.readFileSync(stateFile, "utf8")) as unknown;
    return parseBrowserState(raw);
  } catch (error) {
    console.error("Saved browser state is unreadable:", error);
    const backupPath = stateFile + ".corrupt-" + Date.now();
    try {
      fs.renameSync(stateFile, backupPath);
    } catch (renameError) {
      console.error("Could not preserve the damaged state file:", renameError);
    }
    return null;
  }
}

function publishState(): void {
  if (chromeView && !chromeView.webContents.isDestroyed()) {
    chromeView.webContents.send("browser:state", toSnapshot());
  }
}

function cancelPendingMediaPermissionsForTab(tabId: string): void {
  let changed = false;
  for (const [requestId, pending] of pendingMediaPermissions) {
    if (pending.request.tabId !== tabId) {
      continue;
    }

    pendingMediaPermissions.delete(requestId);
    try {
      pending.callback(false);
    } catch (error) {
      console.warn("Could not reject a stale media permission request:", error);
    }
    changed = true;
  }

  if (changed) {
    publishState();
  }
}

function cancelAllPendingMediaPermissions(): void {
  const pending = Array.from(pendingMediaPermissions.values());
  pendingMediaPermissions.clear();
  for (const item of pending) {
    try {
      item.callback(false);
    } catch (error) {
      console.warn("Could not reject a pending media permission during shutdown:", error);
    }
  }
}

function respondToPermission(requestId: string, granted: boolean): void {
  const pending = pendingMediaPermissions.get(requestId);
  if (!pending) {
    return;
  }

  pendingMediaPermissions.delete(requestId);
  const request = pending.request;
  const tab = getTab(request.tabId);
  const currentOrigin = tab?.view && !tab.view.webContents.isDestroyed()
    ? (() => {
        try {
          const currentUrl = new URL(tab.view.webContents.getURL());
          return currentUrl.protocol === "http:" || currentUrl.protocol === "https:"
            ? currentUrl.origin
            : null;
        } catch {
          return null;
        }
      })()
    : null;

  const canGrant = granted &&
    Boolean(tab) &&
    tab?.sessionId === request.sessionId &&
    currentOrigin === request.origin;

  for (const mediaType of request.mediaTypes) {
    mediaPermissionDecisions.set(
      mediaPermissionDecisionKey(request.sessionId, request.origin, mediaType),
      canGrant
    );
  }

  try {
    pending.callback(canGrant);
  } catch (error) {
    console.warn("Could not resolve a media permission request:", error);
  }
  publishState();
}

function scheduleDownloadPublish(): void {
  if (downloadPublishTimer) {
    return;
  }
  downloadPublishTimer = setTimeout(() => {
    downloadPublishTimer = null;
    publishState();
  }, 160);
}

function pruneDownloadHistory(): void {
  while (downloads.length > MAX_DOWNLOAD_HISTORY) {
    let removableIndex = -1;
    for (let index = downloads.length - 1; index >= 0; index -= 1) {
      if (!activeDownloadControls.has(downloads[index].id)) {
        removableIndex = index;
        break;
      }
    }
    if (removableIndex < 0) {
      break;
    }
    downloads.splice(removableIndex, 1);
  }
}

function registerDownloadHandlers(browserSession: ReturnType<typeof session.fromPartition>): void {
  if (downloadSessions.has(browserSession)) {
    return;
  }
  downloadSessions.add(browserSession);

  browserSession.on("will-download", (event, item, contents) => {
    const sourceTab = contents
      ? tabs.find((candidate) =>
          candidate.view &&
          !candidate.view.webContents.isDestroyed() &&
          candidate.view.webContents.id === contents.id
        )
      : undefined;

    if (!sourceTab) {
      event.preventDefault();
      return;
    }

    const account = getSession(sourceTab.sessionId);
    if (!account) {
      event.preventDefault();
      return;
    }

    const filename = sanitizeDownloadFilename(item.getFilename());
    let suggestedFolder = app.getPath("downloads");
    try {
      suggestedFolder = path.join(suggestedFolder, "AI Browser");
      fs.mkdirSync(suggestedFolder, { recursive: true });
    } catch (error) {
      console.warn("Could not prepare the AI Browser download folder:", error);
      suggestedFolder = app.getPath("downloads");
    }

    try {
      item.setSaveDialogOptions({
        title: "Сохранить файл",
        buttonLabel: "Сохранить",
        defaultPath: path.join(suggestedFolder, filename)
      });
    } catch (error) {
      console.warn("Could not customize the native download dialog:", error);
    }

    const record: BrowserDownload = {
      id: randomUUID(),
      tabId: sourceTab.id,
      sessionName: account.name,
      filename,
      origin: getDownloadOrigin(item.getURL()),
      mimeType: item.getMimeType(),
      state: "progressing",
      isActive: true,
      receivedBytes: Math.max(0, item.getReceivedBytes()),
      totalBytes: Math.max(0, item.getTotalBytes()),
      savePath: "",
      startedAt: new Date().toISOString(),
      errorMessage: ""
    };
    downloads.unshift(record);

    const refreshRecord = (): void => {
      record.filename = sanitizeDownloadFilename(item.getFilename());
      record.receivedBytes = Math.max(0, item.getReceivedBytes());
      record.totalBytes = Math.max(0, item.getTotalBytes());
      record.savePath = item.getSavePath() || record.savePath;
    };

    activeDownloadControls.set(record.id, {
      cancel: () => item.cancel(),
      pause: () => item.pause(),
      resume: () => item.resume()
    });

    item.on("updated", (_updateEvent, state) => {
      refreshRecord();
      if (state === "interrupted") {
        record.state = "interrupted";
        record.errorMessage = "Загрузка прервана. Её можно попробовать продолжить.";
      } else {
        record.state = item.isPaused() ? "paused" : "progressing";
      }
      scheduleDownloadPublish();
    });

    item.once("done", (_doneEvent, state) => {
      refreshRecord();
      record.state = state as BrowserDownloadState;
      record.isActive = false;
      if (state === "interrupted") {
        record.errorMessage = "Не удалось завершить загрузку.";
      } else {
        record.errorMessage = "";
      }
      if (record.savePath) {
        record.filename = sanitizeDownloadFilename(path.basename(record.savePath));
      }
      activeDownloadControls.delete(record.id);
      pruneDownloadHistory();
      publishState();
    });

    pruneDownloadHistory();
    publishState();
  });
}

async function performDownloadAction(
  downloadId: string,
  action: BrowserDownloadAction
): Promise<void> {
  const download = downloads.find((item) => item.id === downloadId);
  if (!download) {
    return;
  }

  const controls = activeDownloadControls.get(downloadId);
  if (action === "cancel") {
    controls?.cancel();
    return;
  }
  if (action === "pause") {
    controls?.pause();
    return;
  }
  if (action === "resume") {
    controls?.resume();
    return;
  }
  if (action === "remove") {
    if (!controls) {
      const index = downloads.findIndex((item) => item.id === downloadId);
      if (index >= 0) {
        downloads.splice(index, 1);
        publishState();
      }
    }
    return;
  }

  if (download.state !== "completed" || !download.savePath || !fs.existsSync(download.savePath)) {
    throw new Error("Файл загрузки пока недоступен.");
  }

  if (action === "show") {
    shell.showItemInFolder(download.savePath);
    return;
  }

  if (action === "open") {
    const error = await shell.openPath(download.savePath);
    if (error) {
      throw new Error("Не удалось открыть файл: " + error);
    }
  }
}

function clearDownloadHistory(): void {
  for (let index = downloads.length - 1; index >= 0; index -= 1) {
    if (!activeDownloadControls.has(downloads[index].id)) {
      downloads.splice(index, 1);
    }
  }
  publishState();
}

function safePageNavigation(event: Electron.Event, url: string): void {
  if (url === "about:blank" || isAllowedPageUrl(url)) {
    return;
  }

  event.preventDefault();

  try {
    const parsed = new URL(url);
    if (parsed.protocol === "mailto:" || parsed.protocol === "tel:") {
      void shell.openExternal(url);
    }
  } catch {
    // Invalid or unsupported navigation is blocked.
  }
}

function openContextTarget(tab: TabRecord, url: string): void {
  try {
    openTabInSession(tab.sessionId, url);
  } catch (error) {
    tab.errorMessage = error instanceof Error ? error.message : String(error);
    publishState();
  }
}

function registerPageContextMenu(tab: TabRecord, contents: Electron.WebContents): void {
  contents.on("context-menu", (event, params) => {
    if (!mainWindow || mainWindow.isDestroyed()) {
      return;
    }

    event.preventDefault();
    const model = buildPageContextMenuModel({
      linkUrl: params.linkURL,
      sourceUrl: params.srcURL,
      mediaType: params.mediaType,
      isEditable: params.isEditable,
      selectionText: params.selectionText,
      editFlags: params.editFlags,
      canGoBack: contents.canGoBack(),
      canGoForward: contents.canGoForward()
    });

    const roleByCommand = {
      undo: "undo",
      redo: "redo",
      cut: "cut",
      copy: "copy",
      paste: "paste",
      delete: "delete",
      "select-all": "selectAll"
    } as const;

    const items: MenuItemConstructorOptions[] = model.map((entry) => {
      if (entry.kind === "separator") {
        return { type: "separator" };
      }

      const menuItem: MenuItemConstructorOptions = {
        label: entry.label,
        ...(entry.enabled === undefined ? {} : { enabled: entry.enabled })
      };

      switch (entry.id) {
        case "open-link":
        case "open-image":
          menuItem.click = () => {
            if (entry.target) {
              openContextTarget(tab, entry.target);
            }
          };
          break;
        case "copy-link":
        case "copy-image-url":
          menuItem.click = () => {
            if (entry.target) {
              clipboard.writeText(entry.target);
            }
          };
          break;
        case "save-link":
        case "save-image":
          menuItem.click = () => {
            if (!contents.isDestroyed() && entry.target) {
              contents.downloadURL(entry.target);
            }
          };
          break;
        case "copy-image":
          menuItem.click = () => {
            if (!contents.isDestroyed()) {
              contents.copyImageAt(params.x, params.y);
            }
          };
          break;
        case "undo":
        case "redo":
        case "cut":
        case "copy":
        case "paste":
        case "delete":
        case "select-all":
          menuItem.role = roleByCommand[entry.id];
          break;
        case "search-selection":
          menuItem.click = () => {
            if (entry.target) {
              openContextTarget(
                tab,
                "https://www.google.com/search?q=" + encodeURIComponent(entry.target)
              );
            }
          };
          break;
        case "back":
          menuItem.click = () => {
            if (!contents.isDestroyed() && contents.canGoBack()) {
              contents.goBack();
            }
          };
          break;
        case "forward":
          menuItem.click = () => {
            if (!contents.isDestroyed() && contents.canGoForward()) {
              contents.goForward();
            }
          };
          break;
        case "reload":
          menuItem.click = () => {
            if (!contents.isDestroyed()) {
              contents.reload();
            }
          };
          break;
      }

      return menuItem;
    });

    const menu = Menu.buildFromTemplate(items);
    menu.popup({
      window: mainWindow,
      frame: params.frame ?? undefined,
      sourceType: params.menuSourceType,
      x: Math.max(0, params.x),
      y: Math.max(HEADER_HEIGHT, params.y + HEADER_HEIGHT)
    });
  });
}

function createPageView(tab: TabRecord): WebContentsView {
  if (tab.view && !tab.view.webContents.isDestroyed()) {
    return tab.view;
  }

  const partition = "persist:ai-browser-" + tab.sessionId;
  const browserSession = session.fromPartition(partition);
  registerDownloadHandlers(browserSession);

  browserSession.setPermissionRequestHandler((requestingContents, permission, callback, details) => {
    if (permission !== "media" || !requestingContents || !details) {
      callback(false);
      return;
    }

    const mediaDetails = details as {
      securityOrigin?: string;
      requestingUrl?: string;
      isMainFrame?: boolean;
      mediaTypes?: string[];
    };
    const normalized = normalizeMediaPermissionRequest(
      mediaDetails.securityOrigin,
      mediaDetails.requestingUrl,
      mediaDetails.isMainFrame,
      mediaDetails.mediaTypes
    );
    const requestingTab = tabs.find((candidate) =>
      candidate.view &&
      !candidate.view.webContents.isDestroyed() &&
      candidate.view.webContents.id === requestingContents.id
    );

    if (!normalized || !requestingTab) {
      callback(false);
      return;
    }

    const decisions = normalized.mediaTypes.map((mediaType) =>
      mediaPermissionDecisions.get(
        mediaPermissionDecisionKey(requestingTab.sessionId, normalized.origin, mediaType)
      )
    );
    if (decisions.every((decision) => decision === true)) {
      callback(true);
      return;
    }
    if (decisions.some((decision) => decision === false)) {
      callback(false);
      return;
    }

    const account = getSession(requestingTab.sessionId);
    if (!account) {
      callback(false);
      return;
    }

    const request: BrowserPermissionRequest = {
      id: randomUUID(),
      tabId: requestingTab.id,
      sessionId: account.id,
      sessionName: account.name,
      origin: normalized.origin,
      mediaTypes: normalized.mediaTypes
    };
    pendingMediaPermissions.set(request.id, { request, callback });
    publishState();
  });

  browserSession.setPermissionCheckHandler((requestingContents, permission, _requestingOrigin, details) => {
    if (permission !== "media" || !requestingContents || !details) {
      return false;
    }

    const mediaDetails = details as {
      securityOrigin?: string;
      requestingUrl?: string;
      isMainFrame?: boolean;
      mediaType?: string;
    };
    if (!isMediaPermissionType(mediaDetails.mediaType)) {
      return false;
    }

    const normalized = normalizeMediaPermissionRequest(
      mediaDetails.securityOrigin,
      mediaDetails.requestingUrl,
      mediaDetails.isMainFrame,
      [mediaDetails.mediaType]
    );
    if (!normalized) {
      return false;
    }

    const requestingTab = tabs.find((candidate) =>
      candidate.view &&
      !candidate.view.webContents.isDestroyed() &&
      candidate.view.webContents.id === requestingContents.id
    );
    if (!requestingTab) {
      return false;
    }

    return mediaPermissionDecisions.get(
      mediaPermissionDecisionKey(requestingTab.sessionId, normalized.origin, mediaDetails.mediaType)
    ) === true;
  });

  const view = new WebContentsView({
    webPreferences: {
      session: browserSession,
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webSecurity: true,
      allowRunningInsecureContent: false
    }
  });

  tab.view = view;

  const contents = view.webContents;
  contents.setZoomMode("isolated");
  contents.setZoomFactor(tab.zoomFactor);
  registerPageContextMenu(tab, contents);

  contents.on("found-in-page", (_event, result) => {
    if (tab.findRequestId !== result.requestId || !chromeView || chromeView.webContents.isDestroyed()) {
      return;
    }
    chromeView.webContents.send("browser:find-result", {
      tabId: tab.id,
      requestId: result.requestId,
      activeMatchOrdinal: result.activeMatchOrdinal,
      matches: result.matches,
      finalUpdate: result.finalUpdate
    });
  });

  contents.on("before-input-event", (event, input) => {
    if (input.type !== "keyDown" || !input.control || input.alt || input.meta) {
      return;
    }

    const key = input.key.toLowerCase();
    if (key === "f") {
      event.preventDefault();
      if (tab.id === activeTabId && chromeView && !chromeView.webContents.isDestroyed()) {
        chromeView.webContents.send("browser:find-request", tab.id);
      }
      return;
    }

    if (tab.id !== activeTabId) {
      return;
    }
    if (key === "0") {
      event.preventDefault();
      setTabZoomFactor(tab.id, 1);
    } else if (key === "+" || (key === "=" && input.shift)) {
      event.preventDefault();
      adjustTabZoom(tab, 1);
    } else if (key === "-" || key === "_") {
      event.preventDefault();
      adjustTabZoom(tab, -1);
    }
  });

  contents.setWindowOpenHandler((details) => {
    const popupUrl = details.url;

    if (isAllowedPopupUrl(popupUrl)) {
      if (tabs.length >= MAX_TABS) {
        tab.errorMessage = "Достигнут предел открытых вкладок (" + MAX_TABS + "). Закройте одну из вкладок, чтобы открыть всплывающее окно.";
        publishState();
        return { action: "deny" };
      }

      if (!getSession(tab.sessionId)) {
        tab.errorMessage = "Не найдена сессия для всплывающего окна.";
        publishState();
        return { action: "deny" };
      }

      return {
        action: "allow",
        // Returning a WebContents created by createWindow preserves the
        // native window.opener relationship while rendering the popup as a
        // normal tab in the same persistent account session.
        createWindow: () => {
          const account = getSession(tab.sessionId);
          if (!account) {
            throw new Error("Сохранённая сессия для popup больше не существует.");
          }

          const popupTab = createTabRecord(
            account.id,
            account.name,
            popupUrl === "about:blank" ? "" : popupUrl,
            account.description,
            account.color
          );
          const popupView = createPageView(popupTab);

          // Electron navigates the returned WebContents to the requested URL.
          // Mark it as already scheduled to avoid a second loadURL call.
          popupTab.hasLoadedUrl = true;
          tabs.push(popupTab);

          if (details.disposition !== "background-tab") {
            activateTab(popupTab.id);
          } else {
            scheduleStateSave();
            publishState();
          }

          return popupView.webContents;
        }
      };
    }

    try {
      const parsed = new URL(popupUrl);
      if (parsed.protocol === "mailto:" || parsed.protocol === "tel:") {
        void shell.openExternal(popupUrl);
      }
    } catch {
      // Unsupported popup schemes are ignored.
    }

    return { action: "deny" };
  });

  contents.on("did-start-navigation", (_event, _navigationUrl, _isInPlace, isMainFrame) => {
    if (isMainFrame) {
      stopTabFind(tab);
      cancelPendingMediaPermissionsForTab(tab.id);
    }
  });

  contents.on("will-navigate", safePageNavigation);
  contents.on("will-redirect", safePageNavigation);

  contents.on("did-start-loading", () => {
    tab.isLoading = true;
    tab.errorMessage = "";
    publishState();
  });

  contents.on("did-stop-loading", () => {
    tab.isLoading = false;
    tab.canGoBack = contents.canGoBack();
    tab.canGoForward = contents.canGoForward();
    if (!contents.isDestroyed()) {
      const currentUrl = contents.getURL();
      if (isAllowedPageUrl(currentUrl)) {
        tab.url = currentUrl;
      }
    }
    scheduleStateSave();
    publishState();
  });

  contents.on("page-title-updated", (event, title) => {
    event.preventDefault();
    tab.title = String(title || "Новая вкладка").slice(0, 120);
    publishState();
    scheduleStateSave();
  });

  contents.on("did-navigate", (_event, navigationUrl) => {
    if (isAllowedPageUrl(navigationUrl)) {
      tab.url = navigationUrl;
    }
    tab.canGoBack = contents.canGoBack();
    tab.canGoForward = contents.canGoForward();
    publishState();
    scheduleStateSave();
  });

  contents.on("did-navigate-in-page", (_event, navigationUrl) => {
    if (isAllowedPageUrl(navigationUrl)) {
      tab.url = navigationUrl;
    }
    tab.canGoBack = contents.canGoBack();
    tab.canGoForward = contents.canGoForward();
    publishState();
    scheduleStateSave();
  });

  contents.on("did-fail-load", (_event, errorCode, errorDescription, validatedURL, isMainFrame) => {
    if (isMainFrame && errorCode !== -3) {
      tab.isLoading = false;
      tab.errorMessage = "Не удалось открыть страницу: " + errorDescription;
      tab.url = isAllowedPageUrl(validatedURL) ? validatedURL : tab.url;
      publishState();
    }
  });

  contents.on("render-process-gone", (_event, details) => {
    tab.isLoading = false;
    tab.isCrashed = true;
    tab.errorMessage = "Страница аварийно завершилась. Нажмите «Обновить», чтобы восстановить её.";
    console.error("A page renderer exited:", details.reason, details.exitCode);
    publishState();
  });

  contents.on("destroyed", () => {
    if (tab.view === view) {
      tab.view = undefined;
      tab.findRequestId = undefined;
      tab.hasLoadedUrl = false;
    }
  });

  return view;
}

function detachActivePageView(): void {
  if (!mainWindow || mainWindow.isDestroyed() || !activeAttachedTabId) {
    activeAttachedTabId = null;
    return;
  }

  const previous = getTab(activeAttachedTabId);
  if (previous?.view) {
    mainWindow.contentView.removeChildView(previous.view);
  }

  activeAttachedTabId = null;
}

function layoutViews(): void {
  if (!mainWindow || mainWindow.isDestroyed()) {
    return;
  }

  const bounds = mainWindow.getContentBounds();

  if (chromeView) {
    chromeView.setBounds({
      x: 0,
      y: 0,
      width: bounds.width,
      height: bounds.height
    });
  }

  const active = getActiveTab();
  if (active?.view && activeAttachedTabId === active.id) {
    active.view.setBounds({
      x: 0,
      y: HEADER_HEIGHT,
      width: bounds.width,
      height: Math.max(0, bounds.height - HEADER_HEIGHT)
    });
  }
}

function loadTabUrl(tab: TabRecord): void {
  if (!tab.url) {
    return;
  }

  const view = createPageView(tab);
  tab.hasLoadedUrl = true;
  tab.isCrashed = false;

  void view.webContents.loadURL(tab.url).catch((error: unknown) => {
    tab.isLoading = false;
    tab.errorMessage = "Не удалось открыть страницу: " +
      (error instanceof Error ? error.message : String(error));
    publishState();
  });
}

function activateTab(tabId: string): void {
  const next = getTab(tabId);
  if (!next) {
    return;
  }

  detachActivePageView();
  activeTabId = next.id;

  if (next.url || next.view) {
    const view = createPageView(next);
    mainWindow?.contentView.addChildView(view);
    activeAttachedTabId = next.id;
    layoutViews();

    if (next.isCrashed) {
      destroyTabView(next);
      const replacement = createPageView(next);
      mainWindow?.contentView.addChildView(replacement);
      activeAttachedTabId = next.id;
      layoutViews();
      if (next.url) {
        loadTabUrl(next);
      }
    } else if (next.url && !next.hasLoadedUrl) {
      loadTabUrl(next);
    }
  } else {
    layoutViews();
  }

  scheduleStateSave();
  publishState();
}

function destroyTabView(tab: TabRecord): void {
  cancelPendingMediaPermissionsForTab(tab.id);
  if (!tab.view) {
    return;
  }

  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.contentView.removeChildView(tab.view);
  }

  if (!tab.view.webContents.isDestroyed()) {
    stopTabFind(tab);
    tab.view.webContents.close();
  }

  tab.view = undefined;
  tab.hasLoadedUrl = false;
  tab.isCrashed = false;
  if (activeAttachedTabId === tab.id) {
    activeAttachedTabId = null;
  }
}

function openTabInSession(sessionId: string, url: string): void {
  if (tabs.length >= MAX_TABS) {
    throw new Error("Достигнут предел открытых вкладок (" + MAX_TABS + ").");
  }

  const account = getSession(sessionId);
  if (!account) {
    throw new Error("Сохранённая сессия не найдена.");
  }

  const tab = createTabRecord(
    account.id,
    account.name,
    url,
    account.description,
    account.color
  );
  tabs.push(tab);
  activateTab(tab.id);
}

function createNewTab(): void {
  if (tabs.length >= MAX_TABS) {
    throw new Error("Достигнут предел открытых вкладок (" + MAX_TABS + ").");
  }

  const account = createSessionRecord();
  const tab = createBlankTabForSession(account);
  tabs.push(tab);
  activateTab(tab.id);
}

function closeTab(tabId: string): void {
  const index = tabs.findIndex((tab) => tab.id === tabId);
  if (index < 0) {
    return;
  }

  const [removed] = tabs.splice(index, 1);
  if (removed) {
    destroyTabView(removed);
  }

  if (tabs.length === 0) {
    // Closing the final tab keeps the account session and opens a blank tab
    // inside that same session, so its authorization remains available.
    const account = getSession(removed?.sessionId || "") ?? browserSessions[0] ?? createSessionRecord();
    const replacement = createBlankTabForSession(account);
    tabs.push(replacement);
    activeTabId = replacement.id;
  } else if (activeTabId === tabId) {
    const next = tabs[Math.min(index, tabs.length - 1)];
    activeTabId = next.id;
  }

  activateTab(activeTabId);
}

function navigateTab(tabId: string, input: string): void {
  const tab = getTab(tabId);
  if (!tab) {
    return;
  }

  cancelPendingMediaPermissionsForTab(tabId);
  const url = normalizeNavigationInput(input);
  tab.url = url;
  tab.title = new URL(url).hostname;
  tab.errorMessage = "";
  tab.canGoBack = false;
  tab.canGoForward = false;

  if (tab.view && tab.isCrashed) {
    destroyTabView(tab);
  }

  if (tabId === activeTabId) {
    const view = createPageView(tab);
    if (activeAttachedTabId !== tabId) {
      detachActivePageView();
      mainWindow?.contentView.addChildView(view);
      activeAttachedTabId = tabId;
      layoutViews();
    }

    tab.hasLoadedUrl = true;
    void view.webContents.loadURL(url).catch((error: unknown) => {
      tab.isLoading = false;
      tab.errorMessage = "Не удалось открыть страницу: " +
        (error instanceof Error ? error.message : String(error));
      publishState();
    });
  } else {
    tab.hasLoadedUrl = false;
  }

  scheduleStateSave();
  publishState();
}

function reloadTab(tabId: string): void {
  const tab = getTab(tabId);
  if (!tab || !tab.url || tabId !== activeTabId) {
    return;
  }

  if (tab.isCrashed || !tab.view || tab.view.webContents.isDestroyed()) {
    destroyTabView(tab);
    const view = createPageView(tab);
    mainWindow?.contentView.addChildView(view);
    activeAttachedTabId = tab.id;
    layoutViews();
    loadTabUrl(tab);
    return;
  }

  tab.errorMessage = "";
  tab.view.webContents.reload();
}

function updateSession(tabId: string, details: SessionDetails): void {
  const selected = getTab(tabId);
  if (!selected) {
    return;
  }

  const name = String(details.sessionName || "").trim().slice(0, 48) || "Аккаунт";
  const description = String(details.sessionDescription || "").slice(0, 200);
  const proposedColor = String(details.sessionColor || "");
  const color = /^#[0-9a-f]{6}$/i.test(proposedColor)
    ? proposedColor
    : SESSION_COLORS[0];

  const account = getSession(selected.sessionId);
  if (account) {
    account.name = name;
    account.description = description;
    account.color = color;
  }

  for (const tab of tabs) {
    if (tab.sessionId === selected.sessionId) {
      tab.sessionName = name;
      tab.sessionDescription = description;
      tab.sessionColor = color;
    }
  }

  scheduleStateSave();
  publishState();
}

function stopTabFind(tab: TabRecord, restoreFocus = false): void {
  if (tab.view && !tab.view.webContents.isDestroyed()) {
    if (tab.findRequestId !== undefined) {
      try {
        tab.view.webContents.stopFindInPage("clearSelection");
      } catch (error) {
        console.warn("Could not stop the page search:", error);
      }
    }
    if (restoreFocus) {
      tab.view.webContents.focus();
    }
  }
  tab.findRequestId = undefined;
}

function beginTabFind(
  tabId: string,
  value: string,
  options: FindInPageOptions = {}
): void {
  const tab = getTab(tabId);
  if (!tab || tab.id !== activeTabId || !tab.view || tab.view.webContents.isDestroyed()) {
    return;
  }

  const query = normalizeFindQuery(value);
  if (!query) {
    stopTabFind(tab);
    return;
  }

  tab.findRequestId = tab.view.webContents.findInPage(query, {
    forward: options.forward !== false,
    findNext: options.findNext !== false,
    matchCase: options.matchCase === true
  });
}

function setTabZoomFactor(tabId: string, proposedFactor: unknown): void {
  const tab = getTab(tabId);
  if (!tab) {
    return;
  }

  const factor = normalizeZoomFactor(proposedFactor);
  tab.zoomFactor = factor;
  if (tab.view && !tab.view.webContents.isDestroyed()) {
    tab.view.webContents.setZoomMode("isolated");
    tab.view.webContents.setZoomFactor(factor);
    tab.view.webContents.focus();
  }

  scheduleStateSave();
  publishState();
}

function adjustTabZoom(tab: TabRecord, direction: -1 | 1): void {
  setTabZoomFactor(tab.id, nextZoomFactor(tab.zoomFactor, direction));
}

function assertTrustedUi(event: IpcMainInvokeEvent): void {
  if (!chromeView || event.sender.id !== chromeView.webContents.id) {
    throw new Error("Недоверенный источник IPC-запроса.");
  }
}

function registerIpcHandlers(): void {
  ipcMain.handle("browser:get-state", (event) => {
    assertTrustedUi(event);
    return toSnapshot();
  });

  ipcMain.handle("browser:create-tab", (event) => {
    assertTrustedUi(event);
    createNewTab();
  });

  ipcMain.handle("browser:open-session-tab", (event, sessionId: string) => {
    assertTrustedUi(event);
    if (typeof sessionId === "string") {
      openTabInSession(sessionId, "");
    }
  });

  ipcMain.handle("browser:select-tab", (event, tabId: string) => {
    assertTrustedUi(event);
    if (typeof tabId === "string") {
      activateTab(tabId);
    }
  });

  ipcMain.handle("browser:close-tab", (event, tabId: string) => {
    assertTrustedUi(event);
    if (typeof tabId === "string") {
      closeTab(tabId);
    }
  });

  ipcMain.handle("browser:navigate", (event, tabId: string, value: string) => {
    assertTrustedUi(event);
    if (typeof tabId === "string" && typeof value === "string") {
      navigateTab(tabId, value);
    }
  });

  ipcMain.handle("browser:back", (event, tabId: string) => {
    assertTrustedUi(event);
    const tab = getTab(tabId);
    if (tab?.view && tabId === activeTabId && tab.view.webContents.canGoBack()) {
      tab.view.webContents.goBack();
    }
  });

  ipcMain.handle("browser:forward", (event, tabId: string) => {
    assertTrustedUi(event);
    const tab = getTab(tabId);
    if (tab?.view && tabId === activeTabId && tab.view.webContents.canGoForward()) {
      tab.view.webContents.goForward();
    }
  });

  ipcMain.handle("browser:reload", (event, tabId: string) => {
    assertTrustedUi(event);
    if (typeof tabId === "string") {
      reloadTab(tabId);
    }
  });

  ipcMain.handle("browser:find-in-page", (
    event,
    tabId: string,
    text: string,
    options: FindInPageOptions
  ) => {
    assertTrustedUi(event);
    if (typeof tabId === "string" && typeof text === "string") {
      beginTabFind(tabId, text, options && typeof options === "object" ? options : {});
    }
  });

  ipcMain.handle("browser:stop-find-in-page", (event, tabId: string) => {
    assertTrustedUi(event);
    const tab = typeof tabId === "string" ? getTab(tabId) : undefined;
    if (tab) {
      stopTabFind(tab, true);
    }
  });

  ipcMain.handle("browser:set-zoom-factor", (event, tabId: string, factor: number) => {
    assertTrustedUi(event);
    if (typeof tabId === "string" && typeof factor === "number") {
      setTabZoomFactor(tabId, factor);
    }
  });

  ipcMain.handle("browser:update-session", (
    event,
    tabId: string,
    details: SessionDetails
  ) => {
    assertTrustedUi(event);
    if (typeof tabId === "string" && details && typeof details === "object") {
      updateSession(tabId, details);
    }
  });

  ipcMain.handle("browser:respond-permission", (
    event,
    requestId: string,
    granted: boolean
  ) => {
    assertTrustedUi(event);
    if (typeof requestId === "string" && typeof granted === "boolean") {
      respondToPermission(requestId, granted);
    }
  });

  ipcMain.handle("browser:download-action", async (
    event,
    downloadId: string,
    action: BrowserDownloadAction
  ) => {
    assertTrustedUi(event);
    const allowedActions: BrowserDownloadAction[] = [
      "pause", "resume", "cancel", "open", "show", "remove"
    ];
    if (typeof downloadId === "string" && allowedActions.includes(action)) {
      await performDownloadAction(downloadId, action);
    }
  });

  ipcMain.handle("browser:clear-download-history", (event) => {
    assertTrustedUi(event);
    clearDownloadHistory();
  });
}

function disposeAllViews(): void {
  cancelAllPendingMediaPermissions();
  for (const tab of tabs) {
    if (tab.view && !tab.view.webContents.isDestroyed()) {
      tab.view.webContents.close();
    }
    tab.view = undefined;
  }

  if (chromeView && !chromeView.webContents.isDestroyed()) {
    chromeView.webContents.close();
  }
}

function createMainWindow(): void {
  mainWindow = new BaseWindow({
    width: 1360,
    height: 900,
    minWidth: 760,
    minHeight: 560,
    title: "AI Browser",
    backgroundColor: "#f4f6fa"
  });

  chromeView = new WebContentsView({
    webPreferences: {
      preload: preloadPath,
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webSecurity: true
    }
  });

  mainWindow.contentView.addChildView(chromeView);
  registerIpcHandlers();

  chromeView.webContents.on("did-finish-load", () => {
    publishState();
    layoutViews();
  });

  chromeView.webContents.on("will-navigate", (event, url) => {
    if (process.env.ELECTRON_RENDERER_URL && url.startsWith(process.env.ELECTRON_RENDERER_URL)) {
      return;
    }
    if (!app.isPackaged && url.startsWith("http://localhost:")) {
      return;
    }
    if (url.startsWith("file://")) {
      return;
    }
    event.preventDefault();
  });

  if (process.env.ELECTRON_RENDERER_URL) {
    void chromeView.webContents.loadURL(process.env.ELECTRON_RENDERER_URL);
  } else {
    void chromeView.webContents.loadFile(rendererPath);
  }

  mainWindow.on("resize", layoutViews);
  mainWindow.on("closed", () => {
    writeStateNow();
    disposeAllViews();
    mainWindow = null;
    chromeView = null;
    activeAttachedTabId = null;
  });

  activateTab(activeTabId);
}

app.setName("AI Browser");

if (!app.requestSingleInstanceLock()) {
  app.quit();
} else {
  app.on("second-instance", () => {
    if (mainWindow && !mainWindow.isDestroyed()) {
      mainWindow.show();
      mainWindow.focus();
    }
  });

  app.whenReady().then(() => {
    if (storageError) {
      dialog.showErrorBox(
        "AI Browser не может сохранить данные",
        "Не удалось подготовить переносимую папку данных рядом с приложением.\n\n" +
          storageError +
          "\n\nПереместите AI Browser в папку, доступную для записи, и запустите снова."
      );
      app.quit();
      return;
    }

    const saved = loadSavedState();
    if (saved) {
      browserSessions = saved.sessions.map((account) => ({ ...account }));
      tabs = saved.tabs.map((tab) => ({
        ...tab,
        view: undefined,
        hasLoadedUrl: false,
        isCrashed: false
      }));

      if (tabs.length === 0) {
        const account = browserSessions[0] ?? createSessionRecord();
        const firstTab = createBlankTabForSession(account);
        tabs = [firstTab];
        activeTabId = firstTab.id;
      } else {
        activeTabId = saved.activeTabId;
      }
    } else {
      browserSessions = [];
      const account = createSessionRecord();
      const firstTab = createBlankTabForSession(account);
      tabs = [firstTab];
      activeTabId = firstTab.id;
      scheduleStateSave();
    }

    createMainWindow();
    app.on("activate", () => {
      if (BaseWindow.getAllWindows().length === 0) {
        createMainWindow();
      }
    });
  });
}

app.on("before-quit", () => {
  writeStateNow();
  disposeAllViews();
});

app.on("window-all-closed", () => {
  app.quit();
});
