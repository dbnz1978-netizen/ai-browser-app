const MAX_ADDRESS_LENGTH = 2048;
const HOST_LIKE_PATTERN =
  /^(localhost|(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+[a-z]{2,}|(?:\d{1,3}\.){3}\d{1,3})(:\d{1,5})?(\/[^\s]*)?$/i;

export function normalizeNavigationInput(input: string): string {
  const value = String(input ?? "").trim();

  if (!value) {
    throw new Error("Введите адрес сайта или поисковый запрос.");
  }

  if (value.length > MAX_ADDRESS_LENGTH) {
    throw new Error("Адрес слишком длинный.");
  }

  if (/^[a-z][a-z0-9+.-]*:/i.test(value)) {
    let parsed: URL;

    try {
      parsed = new URL(value);
    } catch {
      throw new Error("Адрес введён некорректно.");
    }

    if (parsed.protocol !== "http:" && parsed.protocol !== "https:") {
      throw new Error("Разрешены только HTTP- и HTTPS-адреса.");
    }

    return parsed.href;
  }

  if (!/\s/.test(value) && HOST_LIKE_PATTERN.test(value)) {
    try {
      return new URL("https://" + value).href;
    } catch {
      throw new Error("Адрес введён некорректно.");
    }
  }

  return "https://www.google.com/search?q=" + encodeURIComponent(value);
}

export function isAllowedPageUrl(value: string): boolean {
  try {
    const url = new URL(value);
    return url.protocol === "http:" || url.protocol === "https:";
  } catch {
    return false;
  }
}

export function isAllowedPopupUrl(value: string): boolean {
  return value === "about:blank" || isAllowedPageUrl(value);
}
