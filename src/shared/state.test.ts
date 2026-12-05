import { describe, expect, it } from "vitest";
import { BROWSER_STATE_SCHEMA } from "./types";
import { parseBrowserState } from "./state";

const validId = "59f88d4c-9b42-4fc6-9b7c-a0eb8fd51e84";
const validSessionId = "baf3baca-662d-4c07-8d55-94fb5fbed53d";

describe("parseBrowserState", () => {
  it("restores valid saved tabs and active tab", () => {
    const result = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      activeTabId: validId,
      sessions: [{
        id: validSessionId,
        name: "ChatGPT — основной",
        description: "Рабочая учётная запись",
        color: "#4f72d8"
      }],
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        title: "ChatGPT",
        url: "https://chatgpt.com/"
      }]
    });

    expect(result?.activeTabId).toBe(validId);
    expect(result?.tabs[0].sessionName).toBe("ChatGPT — основной");
    expect(result?.tabs[0].url).toBe("https://chatgpt.com/");
    expect(result?.sessions[0].id).toBe(validSessionId);
  });

  it("keeps a saved account session even when it has no open tabs", () => {
    const result = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      activeTabId: "",
      sessions: [{
        id: validSessionId,
        name: "ChatGPT — второй аккаунт",
        description: "Личный профиль",
        color: "#0f9f8f"
      }],
      tabs: []
    });

    expect(result?.tabs).toHaveLength(0);
    expect(result?.sessions).toHaveLength(1);
    expect(result?.sessions[0].name).toBe("ChatGPT — второй аккаунт");
  });

  it("upgrades legacy tab-only state into a persistent session registry", () => {
    const result = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      activeTabId: validId,
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        sessionName: "Старая сессия",
        sessionDescription: "Из прежнего формата",
        sessionColor: "#4f72d8",
        title: "ChatGPT",
        url: "https://chatgpt.com/"
      }]
    });

    expect(result?.sessions).toHaveLength(1);
    expect(result?.sessions[0].id).toBe(validSessionId);
    expect(result?.sessions[0].name).toBe("Старая сессия");
  });

  it("does not restore unsafe schemes", () => {
    const result = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      activeTabId: validId,
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        sessionName: "Тест",
        sessionColor: "#4f72d8",
        title: "Небезопасный адрес",
        url: "file:///C:/Windows/win.ini"
      }]
    });

    expect(result?.tabs[0].url).toBe("");
  });

  it("restores a saved zoom factor and defaults older state to 100 percent", () => {
    const saved = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        title: "Zoomed",
        url: "https://example.com/",
        zoomFactor: 1.5
      }]
    });
    const legacy = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        title: "Legacy",
        url: "https://example.com/"
      }]
    });
    const clamped = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        title: "Clamped",
        url: "https://example.com/",
        zoomFactor: 9
      }]
    });

    expect(saved?.tabs[0].zoomFactor).toBe(1.5);
    expect(legacy?.tabs[0].zoomFactor).toBe(1);
    expect(clamped?.tabs[0].zoomFactor).toBe(5);
  });

  it("rejects an unknown schema", () => {
    expect(parseBrowserState({ schema: "old", tabs: [] })).toBeNull();
  });

  it("discards duplicate tab identifiers", () => {
    const tab = {
      id: validId,
      sessionId: validSessionId,
      sessionName: "Один",
      sessionColor: "#4f72d8",
      title: "Вкладка",
      url: ""
    };

    const result = parseBrowserState({
      schema: BROWSER_STATE_SCHEMA,
      activeTabId: validId,
      tabs: [tab, { ...tab, title: "Дубликат" }]
    });

    expect(result?.tabs).toHaveLength(1);
    expect(result?.sessions).toHaveLength(1);
  });
});
