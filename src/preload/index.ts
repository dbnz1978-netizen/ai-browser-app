import { contextBridge, ipcRenderer } from "electron";
import type { IpcRendererEvent } from "electron";
import type {
  BrowserApi,
  BrowserSnapshot,
  FindInPageOptions,
  FindInPageResult,
  SessionDetails
} from "../shared/types";

const browserApi: BrowserApi = {
  getState: () => ipcRenderer.invoke("browser:get-state"),

  createTab: () => ipcRenderer.invoke("browser:create-tab"),

  openSessionTab: (sessionId: string) =>
    ipcRenderer.invoke("browser:open-session-tab", sessionId),

  selectTab: (tabId: string) => ipcRenderer.invoke("browser:select-tab", tabId),

  closeTab: (tabId: string) => ipcRenderer.invoke("browser:close-tab", tabId),

  navigate: (tabId: string, value: string) =>
    ipcRenderer.invoke("browser:navigate", tabId, value),

  goBack: (tabId: string) => ipcRenderer.invoke("browser:back", tabId),

  goForward: (tabId: string) => ipcRenderer.invoke("browser:forward", tabId),

  reload: (tabId: string) => ipcRenderer.invoke("browser:reload", tabId),

  findInPage: (tabId: string, text: string, options?: FindInPageOptions) =>
    ipcRenderer.invoke("browser:find-in-page", tabId, text, options),

  stopFindInPage: (tabId: string) =>
    ipcRenderer.invoke("browser:stop-find-in-page", tabId),

  setZoomFactor: (tabId: string, factor: number) =>
    ipcRenderer.invoke("browser:set-zoom-factor", tabId, factor),

  updateSession: (tabId: string, details: SessionDetails) =>
    ipcRenderer.invoke("browser:update-session", tabId, details),

  respondToPermission: (requestId: string, granted: boolean) =>
    ipcRenderer.invoke("browser:respond-permission", requestId, granted),

  downloadAction: (downloadId, action) =>
    ipcRenderer.invoke("browser:download-action", downloadId, action),

  clearDownloadHistory: () =>
    ipcRenderer.invoke("browser:clear-download-history"),

  onStateChanged: (callback: (snapshot: BrowserSnapshot) => void) => {
    const listener = (_event: IpcRendererEvent, snapshot: BrowserSnapshot) => {
      callback(snapshot);
    };

    ipcRenderer.on("browser:state", listener);
    return () => {
      ipcRenderer.removeListener("browser:state", listener);
    };
  },

  onFindInPageResult: (callback: (result: FindInPageResult) => void) => {
    const listener = (_event: IpcRendererEvent, result: FindInPageResult) => {
      callback(result);
    };

    ipcRenderer.on("browser:find-result", listener);
    return () => {
      ipcRenderer.removeListener("browser:find-result", listener);
    };
  },

  onFindRequested: (callback: (tabId: string) => void) => {
    const listener = (_event: IpcRendererEvent, tabId: string) => {
      callback(tabId);
    };

    ipcRenderer.on("browser:find-request", listener);
    return () => {
      ipcRenderer.removeListener("browser:find-request", listener);
    };
  }
};

contextBridge.exposeInMainWorld("browser", browserApi);
