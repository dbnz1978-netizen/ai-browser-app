import { describe, expect, it } from "vitest";
import { getDownloadOrigin, sanitizeDownloadFilename } from "./download-utils";

describe("sanitizeDownloadFilename", () => {
  it("keeps only the final filename, never a path", () => {
    expect(sanitizeDownloadFilename("../../private/report.pdf")).toBe("report.pdf");
    expect(sanitizeDownloadFilename("C:\\Users\\Public\\file.txt")).toBe("file.txt");
  });

  it("replaces characters that are invalid in Windows filenames", () => {
    expect(sanitizeDownloadFilename('report<>:"/\\|?*.pdf')).toBe("report_________.pdf");
  });

  it("protects reserved Windows device names and empty names", () => {
    expect(sanitizeDownloadFilename("CON")).toBe("_CON");
    expect(sanitizeDownloadFilename("NUL.txt")).toBe("_NUL.txt");
    expect(sanitizeDownloadFilename("...   ")).toBe("download");
    expect(sanitizeDownloadFilename(null)).toBe("download");
  });

  it("limits the filename length", () => {
    expect(sanitizeDownloadFilename("a".repeat(240))).toHaveLength(180);
  });
});

describe("getDownloadOrigin", () => {
  it("shows only the origin, not query strings or credentials", () => {
    expect(getDownloadOrigin("https://user:pass@example.com/file.zip?token=secret"))
      .toBe("https://example.com");
  });

  it("rejects opaque and malformed origins", () => {
    expect(getDownloadOrigin("file:///C:/Users/Public/file.pdf"))
      .toBe("Неизвестный источник");
    expect(getDownloadOrigin("not a url")).toBe("Неизвестный источник");
  });
});
