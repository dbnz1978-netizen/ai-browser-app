import { contextBridge, ipcRenderer } from "electron";
import type { IpcRendererEvent } from "electron";
import type { BrowserApi, BrowserSnapshot, SessionDetails } from "../shared/types";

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
  }
};

contextBridge.exposeInMainWorld("browser", browserApi);
