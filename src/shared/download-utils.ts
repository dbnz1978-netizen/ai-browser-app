const WINDOWS_RESERVED_NAME = /^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\..*)?$/i;

export function sanitizeDownloadFilename(value: unknown): string {
  if (typeof value !== "string") {
    return "download";
  }

  const leafName = value.split(/[\\/]/).pop() || "";
  const cleaned = leafName
    .replace(/[<>:"/\\|?*\u0000-\u001f]/g, "_")
    .replace(/[. ]+$/g, "")
    .trim()
    .slice(0, 180);

  if (!cleaned) {
    return "download";
  }

  return WINDOWS_RESERVED_NAME.test(cleaned) ? "_" + cleaned : cleaned;
}

export function getDownloadOrigin(value: unknown): string {
  if (typeof value !== "string") {
    return "Неизвестный источник";
  }

  try {
    const url = new URL(value);
    if (url.protocol === "http:" || url.protocol === "https:") {
      return url.origin;
    }
  } catch {
    // Invalid URLs are shown as an unknown source.
  }

  return "Неизвестный источник";
}
