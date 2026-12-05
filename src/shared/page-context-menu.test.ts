import { describe, expect, it } from "vitest";
import { buildPageContextMenuModel } from "./page-context-menu";

const emptyEditFlags = {
  canUndo: false,
  canRedo: false,
  canCut: false,
  canCopy: false,
  canPaste: false,
  canDelete: false,
  canSelectAll: false
};

function getCommandIds(entries: ReturnType<typeof buildPageContextMenuModel>): string[] {
  return entries.filter(entry => entry.kind === "command").map(entry => entry.id);
}

describe("buildPageContextMenuModel", () => {
  it("offers safe link actions and keeps navigation controls", () => {
    const entries = buildPageContextMenuModel({
      linkUrl: "https://example.com/article",
      isEditable: false,
      editFlags: emptyEditFlags,
      canGoBack: true,
      canGoForward: false
    });

    expect(getCommandIds(entries)).toEqual([
      "open-link", "copy-link", "save-link", "back", "forward", "reload"
    ]);
    expect(entries.find(entry => entry.kind === "command" && entry.id === "open-link"))
      .toMatchObject({ target: "https://example.com/article" });
  });

  it("offers image actions only for image elements with HTTP(S) sources", () => {
    const entries = buildPageContextMenuModel({
      mediaType: "image",
      sourceUrl: "https://cdn.example.com/photo.png",
      isEditable: false,
      editFlags: emptyEditFlags,
      canGoBack: false,
      canGoForward: false
    });

    expect(getCommandIds(entries)).toContain("save-image");
    expect(getCommandIds(entries)).toContain("copy-image");
  });

  it("blocks script and file URLs from link and image actions", () => {
    const entries = buildPageContextMenuModel({
      linkUrl: "javascript:alert(1)",
      mediaType: "image",
      sourceUrl: "file:///C:/Windows/win.ini",
      isEditable: false,
      editFlags: emptyEditFlags,
      canGoBack: false,
      canGoForward: false
    });

    expect(getCommandIds(entries)).toEqual(["back", "forward", "reload"]);
  });

  it("shows only editing commands supported by the active field", () => {
    const entries = buildPageContextMenuModel({
      isEditable: true,
      editFlags: {
        ...emptyEditFlags,
        canUndo: true,
        canPaste: true,
        canSelectAll: true
      },
      canGoBack: false,
      canGoForward: false
    });

    expect(getCommandIds(entries)).toEqual([
      "undo", "paste", "select-all", "back", "forward", "reload"
    ]);
  });

  it("offers copy and search for selected text, trims it, and caps its length", () => {
    const text = "  " + "x".repeat(700) + "  ";
    const entries = buildPageContextMenuModel({
      isEditable: false,
      selectionText: text,
      editFlags: { ...emptyEditFlags, canCopy: true },
      canGoBack: false,
      canGoForward: false
    });
    const search = entries.find(entry => entry.kind === "command" && entry.id === "search-selection");

    expect(getCommandIds(entries)).toEqual(["copy", "search-selection", "back", "forward", "reload"]);
    expect(search).toMatchObject({ target: "x".repeat(500) });
  });

  it("does not show edit or search actions without editable content or a selection", () => {
    const entries = buildPageContextMenuModel({
      isEditable: false,
      selectionText: "   ",
      editFlags: { ...emptyEditFlags, canCopy: true },
      canGoBack: false,
      canGoForward: false
    });

    expect(getCommandIds(entries)).toEqual(["back", "forward", "reload"]);
    expect(entries[0]).toMatchObject({ id: "back" });
  });
});
