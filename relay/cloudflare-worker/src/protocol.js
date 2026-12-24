/**
 * 3DST1 wire protocol serializer & sanitizer.
 *
 * Designed to be trivially parseable on a Nintendo 3DS ARM11 with minimal RAM
 * and crisp rendering on both Japanese and Western 3DS system fonts.
 */

export function sanitizeFor3DS(text) {
  if (typeof text !== "string") return "";
  return text
    .replace(/\r\n?/g, "\n")
    .replace(/[\u2018\u2019\u201A\u201B\uFF07]/g, "'")
    .replace(/[\u201C\u201D\u201E\u201F\uFF02]/g, '"')
    .replace(/[\u2013\u2014\u2015\u2212]/g, "-")
    .replace(/\u2026/g, "...")
    .replace(/\u3000/g, " ")
    .replace(/[\u3001]/g, ", ")
    .replace(/[\u3002]/g, ". ")
    .replace(/[\u300C\u300E]/g, '"')
    .replace(/[\u300D\u300F]/g, '"')
    .replace(/[\uFF01]/g, "!")
    .replace(/[\uFF1F]/g, "?")
    .replace(/[\uFF1A]/g, ":")
    .replace(/[\uFF1B]/g, ";")
    .replace(/[\uFF08]/g, "(")
    .replace(/[\uFF09]/g, ")")
    .replace(/\u00A0/g, " ")
    // Strip control chars except newline
    .replace(/[\x00-\x09\x0B-\x1F\x7F]/g, "")
    .trim();
}

export function clampBox(box, screenW, screenH) {
  const wLimit = Math.max(1, Number(screenW) || 400);
  const hLimit = Math.max(1, Number(screenH) || 240);

  let x = Math.round(Number(box.x) || 0);
  let y = Math.round(Number(box.y) || 0);
  let w = Math.round(Number(box.w) || 0);
  let h = Math.round(Number(box.h) || 0);

  // Support normalized 0..1000 coordinates if the provider returns normalized values
  if (box.normalized) {
    x = Math.round((x / 1000) * wLimit);
    y = Math.round((y / 1000) * hLimit);
    w = Math.round((w / 1000) * wLimit);
    h = Math.round((h / 1000) * hLimit);
  }

  x = Math.max(0, Math.min(wLimit - 1, x));
  y = Math.max(0, Math.min(hLimit - 1, y));
  if (w <= 0) w = Math.max(40, wLimit - x);
  if (h <= 0) h = Math.max(20, Math.min(80, hLimit - y));
  if (x + w > wLimit) w = wLimit - x;
  if (y + h > hLimit) h = hLimit - y;

  return { x, y, w, h };
}

/**
 * Normalize structured translation output from a vision/translation provider.
 * Expected input shape:
 *   {
 *     boxes: [{ x, y, w, h, text, normalized? }],
 *     summary?: string
 *   }
 */
export function normalizeTranslation(raw, screenW = 400, screenH = 240) {
  const boxes = [];
  if (raw && Array.isArray(raw.boxes)) {
    for (const item of raw.boxes) {
      if (!item) continue;
      const text = sanitizeFor3DS(item.text || item.en || "");
      if (!text) continue;
      const rect = clampBox(item, screenW, screenH);
      boxes.push({ ...rect, text });
    }
  }

  let summary = sanitizeFor3DS(raw?.summary || "");
  if (!summary && boxes.length > 0) {
    summary = boxes.map((b) => b.text).join("\n");
  }

  return { boxes, summary };
}

/**
 * Serialize normalized translation into the compact 3DST1 text format.
 */
export function encode3DST1(result, meta = {}) {
  const lines = ["3DST1 OK"];
  const metaPairs = [];
  if (meta.provider) metaPairs.push(`provider=${String(meta.provider).replace(/\s+/g, "_")}`);
  if (meta.cached !== undefined) metaPairs.push(`cached=${meta.cached ? 1 : 0}`);
  if (meta.ms !== undefined) metaPairs.push(`ms=${Math.max(0, Math.round(meta.ms))}`);
  if (metaPairs.length > 0) {
    lines.push(`META ${metaPairs.join(" ")}`);
  }

  if (!result || (!result.summary && (!result.boxes || result.boxes.length === 0))) {
    lines.push("EMPTY");
    return lines.join("\n") + "\n";
  }

  for (const box of result.boxes || []) {
    lines.push(`BOX ${box.x} ${box.y} ${box.w} ${box.h}`);
    for (const textLine of box.text.split("\n")) {
      const cleaned = textLine.trim();
      if (cleaned) lines.push(`T ${cleaned}`);
    }
    lines.push("END");
  }

  if (result.summary) {
    lines.push("SUMMARY");
    for (const textLine of result.summary.split("\n")) {
      const cleaned = textLine.trim();
      if (cleaned) lines.push(cleaned);
    }
    lines.push("END");
  }

  return lines.join("\n") + "\n";
}

export function encode3DST1Error(message) {
  const safe = sanitizeFor3DS(String(message || "Translation failed")).replace(/\n+/g, " ");
  return `3DST1 ERR ${safe}\n`;
}

/**
 * Parse a JSON response returned by an LLM (handles markdown fences or raw text).
 */
export function parseModelJson(text, screenW = 400, screenH = 240) {
  const trimmed = String(text || "").trim();
  if (!trimmed) return { boxes: [], summary: "" };

  // Strip optional ```json ... ``` fences
  const fenceMatch = trimmed.match(/```(?:json)?\s*([\s\S]*?)```/i);
  const candidate = fenceMatch ? fenceMatch[1].trim() : trimmed;

  // Attempt JSON extraction from first { to last }
  const firstBrace = candidate.indexOf("{");
  const lastBrace = candidate.lastIndexOf("}");
  if (firstBrace !== -1 && lastBrace > firstBrace) {
    try {
      const parsed = JSON.parse(candidate.slice(firstBrace, lastBrace + 1));
      if (parsed && (Array.isArray(parsed.boxes) || typeof parsed.summary === "string")) {
        return normalizeTranslation(parsed, screenW, screenH);
      }
    } catch {
      // Fall through to plain-text fallback
    }
  }

  // Fallback: treat the model output as plain translated English text
  const clean = sanitizeFor3DS(candidate);
  if (!clean || /^NO[_\s-]?TEXT$/i.test(clean)) {
    return { boxes: [], summary: "" };
  }
  return {
    boxes: [
      {
        x: 8,
        y: Math.max(8, screenH - 76),
        w: Math.max(40, screenW - 16),
        h: Math.min(68, screenH - 16),
        text: clean,
      },
    ],
    summary: clean,
  };
}
