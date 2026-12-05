export interface BrowserTab {
  id: string;
  sessionId: string;
  sessionName: string;
  sessionDescription: string;
  sessionColor: string;
  title: string;
  url: string;
  zoomFactor: number;
  isLoading: boolean;
  canGoBack: boolean;
  canGoForward: boolean;
  errorMessage: string;
}

export interface BrowserSession {
  id: string;
  name: string;
  description: string;
  color: string;
}

export type MediaPermissionType = "audio" | "video";

export interface BrowserPermissionRequest {
  id: string;
  tabId: string;
  sessionId: string;
  sessionName: string;
  origin: string;
  mediaTypes: MediaPermissionType[];
}

export type BrowserDownloadState = "progressing" | "paused" | "completed" | "cancelled" | "interrupted";

export interface BrowserDownload {
  id: string;
  tabId: string;
  sessionName: string;
  filename: string;
  origin: string;
  mimeType: string;
  state: BrowserDownloadState;
  isActive: boolean;
  receivedBytes: number;
  totalBytes: number;
  savePath: string;
  startedAt: string;
  errorMessage: string;
}

export type BrowserDownloadAction = "pause" | "resume" | "cancel" | "open" | "show" | "remove";

export interface BrowserSnapshot {
  tabs: BrowserTab[];
  sessions: BrowserSession[];
  activeTabId: string;
  permissionRequests: BrowserPermissionRequest[];
  downloads: BrowserDownload[];
}

export interface SessionDetails {
  sessionName: string;
  sessionDescription: string;
  sessionColor: string;
}

export interface FindInPageOptions {
  forward?: boolean;
  findNext?: boolean;
  matchCase?: boolean;
}

export interface FindInPageResult {
  tabId: string;
  requestId: number;
  activeMatchOrdinal: number;
  matches: number;
  finalUpdate: boolean;
}

export interface BrowserApi {
  getState(): Promise<BrowserSnapshot>;
  createTab(): Promise<void>;
  openSessionTab(sessionId: string): Promise<void>;
  selectTab(tabId: string): Promise<void>;
  closeTab(tabId: string): Promise<void>;
  navigate(tabId: string, value: string): Promise<void>;
  goBack(tabId: string): Promise<void>;
  goForward(tabId: string): Promise<void>;
  reload(tabId: string): Promise<void>;
  findInPage(tabId: string, text: string, options?: FindInPageOptions): Promise<void>;
  stopFindInPage(tabId: string): Promise<void>;
  setZoomFactor(tabId: string, factor: number): Promise<void>;
  updateSession(tabId: string, details: SessionDetails): Promise<void>;
  respondToPermission(requestId: string, granted: boolean): Promise<void>;
  downloadAction(downloadId: string, action: BrowserDownloadAction): Promise<void>;
  clearDownloadHistory(): Promise<void>;
  onStateChanged(callback: (snapshot: BrowserSnapshot) => void): () => void;
  onFindInPageResult(callback: (result: FindInPageResult) => void): () => void;
  onFindRequested(callback: (tabId: string) => void): () => void;
}

export const BROWSER_STATE_SCHEMA = "ai-browser-state/v1";
export const MAX_TABS = 50;
export const HEADER_HEIGHT = 112;

export const SESSION_COLORS = [
  "#4f72d8",
  "#0f9f8f",
  "#b66ad5",
  "#cf8742",
  "#d15f78",
  "#64748b"
] as const;
