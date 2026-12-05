import { isAllowedPageUrl } from "./navigation";

export interface PageContextEditFlags {
  canUndo: boolean;
  canRedo: boolean;
  canCut: boolean;
  canCopy: boolean;
  canPaste: boolean;
  canDelete: boolean;
  canSelectAll: boolean;
}

export interface PageContextMenuContext {
  linkUrl?: string;
  sourceUrl?: string;
  mediaType?: string;
  isEditable: boolean;
  selectionText?: string;
  editFlags: PageContextEditFlags;
  canGoBack: boolean;
  canGoForward: boolean;
}

export type PageContextMenuCommandId =
  | "open-link"
  | "copy-link"
  | "save-link"
  | "open-image"
  | "save-image"
  | "copy-image-url"
  | "copy-image"
  | "undo"
  | "redo"
  | "cut"
  | "copy"
  | "paste"
  | "delete"
  | "select-all"
  | "search-selection"
  | "back"
  | "forward"
  | "reload";

export type PageContextMenuEntry =
  | { kind: "separator" }
  | {
      kind: "command";
      id: PageContextMenuCommandId;
      label: string;
      enabled?: boolean;
      target?: string;
    };

function appendGroup(
  entries: PageContextMenuEntry[],
  group: PageContextMenuEntry[]
): void {
  if (group.length === 0) {
    return;
  }
  if (entries.length > 0) {
    entries.push({ kind: "separator" });
  }
  entries.push(...group);
}

export function buildPageContextMenuModel(
  context: PageContextMenuContext
): PageContextMenuEntry[] {
  const entries: PageContextMenuEntry[] = [];
  const linkUrl = context.linkUrl && isAllowedPageUrl(context.linkUrl)
    ? context.linkUrl
    : "";
  const imageUrl = context.mediaType === "image" &&
      context.sourceUrl &&
      isAllowedPageUrl(context.sourceUrl)
    ? context.sourceUrl
    : "";

  const linkGroup: PageContextMenuEntry[] = [];
  if (linkUrl) {
    linkGroup.push(
      { kind: "command", id: "open-link", label: "Открыть ссылку в новой вкладке", target: linkUrl },
      { kind: "command", id: "copy-link", label: "Копировать адрес ссылки", target: linkUrl },
      { kind: "command", id: "save-link", label: "Сохранить ссылку как…", target: linkUrl }
    );
  }
  appendGroup(entries, linkGroup);

  const imageGroup: PageContextMenuEntry[] = [];
  if (imageUrl) {
    imageGroup.push(
      { kind: "command", id: "open-image", label: "Открыть изображение в новой вкладке", target: imageUrl },
      { kind: "command", id: "save-image", label: "Сохранить изображение как…", target: imageUrl },
      { kind: "command", id: "copy-image-url", label: "Копировать адрес изображения", target: imageUrl },
      { kind: "command", id: "copy-image", label: "Копировать изображение" }
    );
  }
  appendGroup(entries, imageGroup);

  const edit = context.editFlags;
  const editGroup: PageContextMenuEntry[] = [];
  if (context.isEditable) {
    const commands: Array<[keyof PageContextEditFlags, PageContextMenuCommandId, string]> = [
      ["canUndo", "undo", "Отменить"],
      ["canRedo", "redo", "Повторить"],
      ["canCut", "cut", "Вырезать"],
      ["canCopy", "copy", "Копировать"],
      ["canPaste", "paste", "Вставить"],
      ["canDelete", "delete", "Удалить"],
      ["canSelectAll", "select-all", "Выделить всё"]
    ];
    for (const [flag, id, label] of commands) {
      if (edit[flag]) {
        editGroup.push({ kind: "command", id, label, enabled: true });
      }
    }
  } else {
    const selectedText = String(context.selectionText ?? "").trim().slice(0, 500);
    if (selectedText && edit.canCopy) {
      editGroup.push({ kind: "command", id: "copy", label: "Копировать", enabled: true });
    }
    if (selectedText) {
      editGroup.push({
        kind: "command",
        id: "search-selection",
        label: "Искать выделенное в Google",
        target: selectedText
      });
    }
  }
  appendGroup(entries, editGroup);

  appendGroup(entries, [
    {
      kind: "command",
      id: "back",
      label: "Назад",
      enabled: context.canGoBack
    },
    {
      kind: "command",
      id: "forward",
      label: "Вперёд",
      enabled: context.canGoForward
    },
    { kind: "command", id: "reload", label: "Обновить страницу" }
  ]);

  return entries;
}
