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
      tabs: [{
        id: validId,
        sessionId: validSessionId,
        sessionName: "ChatGPT — основной",
        sessionDescription: "Рабочая учётная запись",
        sessionColor: "#4f72d8",
        title: "ChatGPT",
        url: "https://chatgpt.com/"
      }]
    });

    expect(result?.activeTabId).toBe(validId);
    expect(result?.tabs[0].sessionName).toBe("ChatGPT — основной");
    expect(result?.tabs[0].url).toBe("https://chatgpt.com/");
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
  });
});
