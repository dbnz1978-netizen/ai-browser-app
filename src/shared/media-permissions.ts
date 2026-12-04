export type MediaPermissionType = "audio" | "video";

export interface NormalizedMediaPermissionRequest {
  origin: string;
  mediaTypes: MediaPermissionType[];
}

function normalizeHttpOrigin(value: unknown): string | null {
  if (typeof value !== "string" || value.length === 0) {
    return null;
  }

  try {
    const url = new URL(value);
    if (url.protocol !== "http:" && url.protocol !== "https:") {
      return null;
    }
    return url.origin;
  } catch {
    return null;
  }
}

export function normalizeMediaPermissionRequest(
  securityOrigin: unknown,
  requestingUrl: unknown,
  isMainFrame: unknown,
  mediaTypes: unknown
): NormalizedMediaPermissionRequest | null {
  if (isMainFrame !== true) {
    return null;
  }

  const origin = normalizeHttpOrigin(securityOrigin);
  const requestingOrigin = normalizeHttpOrigin(requestingUrl);
  if (!origin || !requestingOrigin || origin !== requestingOrigin) {
    return null;
  }

  const normalizedTypes = normalizeMediaTypes(mediaTypes);
  if (!normalizedTypes) {
    return null;
  }

  return { origin, mediaTypes: normalizedTypes };
}

export function normalizeMediaTypes(value: unknown): MediaPermissionType[] | null {
  if (!Array.isArray(value) || value.length === 0) {
    return null;
  }

  const requested = new Set<MediaPermissionType>();
  for (const candidate of value) {
    if (candidate !== "audio" && candidate !== "video") {
      return null;
    }
    requested.add(candidate);
  }

  return (["audio", "video"] as const).filter((type) => requested.has(type));
}

export function isMediaPermissionType(value: unknown): value is MediaPermissionType {
  return value === "audio" || value === "video";
}

export function mediaPermissionDecisionKey(
  sessionId: string,
  origin: string,
  mediaType: MediaPermissionType
): string {
  return sessionId + "\u0000" + origin + "\u0000" + mediaType;
}
