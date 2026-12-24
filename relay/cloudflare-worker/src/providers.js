/**
 * Multi-provider Japanese 3DS screenshot OCR + English translation backends.
 *
 * Supported providers:
 *   - gemini   : Google Gemini Vision (gemini-2.5-flash default; fast, generous free tier)
 *   - openai   : OpenAI Vision (gpt-4.1-mini default)
 *   - claude   : Anthropic Claude Vision (claude-haiku-4-5 default)
 *   - ocrspace : Free OCR.space Japanese OCR + DeepL or MyMemory translation (no LLM required)
 */

import { parseModelJson, normalizeTranslation, sanitizeFor3DS } from "./protocol.js";

function uint8ToBase64(bytes) {
  let binary = "";
  const chunk = 0x8000;
  for (let i = 0; i < bytes.length; i += chunk) {
    const sub = bytes.subarray(i, i + chunk);
    binary += String.fromCharCode.apply(null, sub);
  }
  return btoa(binary);
}

export function buildVisionPrompt(screenW, screenH, targetLang = "en", titleId = "") {
  const titleHint = titleId ? ` (3DS Title ID: ${titleId})` : "";
  return [
    `You are an instant in-game translator for a Japanese Nintendo 3DS screenshot${titleHint}.`,
    `Image dimensions: ${screenW}x${screenH} pixels.`,
    `Read EVERY visible Japanese text block (dialogue boxes, speaker names, menus, HUD labels, buttons, tutorials, furigana) and translate them into natural, concise ${targetLang === "en" ? "English" : targetLang} suitable for a video game.`,
    `Respond ONLY with valid JSON (no markdown, no extra commentary) using this exact schema:`,
    `{"boxes":[{"x":0,"y":0,"w":100,"h":40,"text":"Translated English text"}],"summary":"Full reading-order English translation"}`,
    `Rules:`,
    `- Coordinates x, y, w, h MUST be integers in pixels within 0..${screenW} and 0..${screenH}, tightly covering each Japanese text region.`,
    `- Keep each box text concise so it fits cleanly inside the 3DS screen overlay.`,
    `- Use standard ASCII quotes and punctuation (no fancy unicode quotes).`,
    `- Ignore watermarks, FPS counters, or pure graphics with no text.`,
    `- If there is no Japanese text on screen, return {"boxes":[],"summary":""}.`,
  ].join("\n");
}

async function translateWithGemini(imageBytes, mimeType, opts, env) {
  const apiKey = env.GEMINI_API_KEY;
  if (!apiKey) throw new Error("GEMINI_API_KEY is not configured on the relay");

  const model = env.GEMINI_MODEL || "gemini-2.5-flash";
  const url = `https://generativelanguage.googleapis.com/v1beta/models/${encodeURIComponent(model)}:generateContent?key=${encodeURIComponent(apiKey)}`;
  const b64 = uint8ToBase64(imageBytes);
  const prompt = buildVisionPrompt(opts.width, opts.height, opts.targetLang, opts.titleId);

  const body = {
    contents: [
      {
        parts: [
          { text: prompt },
          { inlineData: { mimeType, data: b64 } },
        ],
      },
    ],
    generationConfig: {
      temperature: 0.1,
      maxOutputTokens: 700,
      responseMimeType: "application/json",
    },
  };

  const res = await fetch(url, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  });

  if (!res.ok) {
    const errText = await res.text().catch(() => "");
    throw new Error(`Gemini HTTP ${res.status}: ${errText.slice(0, 160)}`);
  }

  const data = await res.json();
  const text =
    data?.candidates?.[0]?.content?.parts
      ?.map((p) => p.text || "")
      .join("\n")
      .trim() || "";

  return parseModelJson(text, opts.width, opts.height);
}

async function translateWithOpenAI(imageBytes, mimeType, opts, env) {
  const apiKey = env.OPENAI_API_KEY;
  if (!apiKey) throw new Error("OPENAI_API_KEY is not configured on the relay");

  const model = env.OPENAI_MODEL || "gpt-4.1-mini";
  const baseUrl = (env.OPENAI_BASE_URL || "https://api.openai.com/v1").replace(/\/$/, "");
  const b64 = uint8ToBase64(imageBytes);
  const prompt = buildVisionPrompt(opts.width, opts.height, opts.targetLang, opts.titleId);

  const res = await fetch(`${baseUrl}/chat/completions`, {
    method: "POST",
    headers: {
      "Content-Type": "application/json",
      Authorization: `Bearer ${apiKey}`,
    },
    body: JSON.stringify({
      model,
      temperature: 0.1,
      max_tokens: 700,
      response_format: { type: "json_object" },
      messages: [
        {
          role: "user",
          content: [
            { type: "text", text: prompt },
            {
              type: "image_url",
              image_url: { url: `data:${mimeType};base64,${b64}`, detail: "high" },
            },
          ],
        },
      ],
    }),
  });

  if (!res.ok) {
    const errText = await res.text().catch(() => "");
    throw new Error(`OpenAI HTTP ${res.status}: ${errText.slice(0, 160)}`);
  }

  const data = await res.json();
  const text = data?.choices?.[0]?.message?.content || "";
  return parseModelJson(text, opts.width, opts.height);
}

async function translateWithClaude(imageBytes, mimeType, opts, env) {
  const apiKey = env.ANTHROPIC_API_KEY;
  if (!apiKey) throw new Error("ANTHROPIC_API_KEY is not configured on the relay");

  const model = env.CLAUDE_MODEL || "claude-haiku-4-5";
  const b64 = uint8ToBase64(imageBytes);
  const prompt = buildVisionPrompt(opts.width, opts.height, opts.targetLang, opts.titleId);

  const res = await fetch("https://api.anthropic.com/v1/messages", {
    method: "POST",
    headers: {
      "Content-Type": "application/json",
      "x-api-key": apiKey,
      "anthropic-version": "2023-06-01",
    },
    body: JSON.stringify({
      model,
      max_tokens: 700,
      temperature: 0.1,
      messages: [
        {
          role: "user",
          content: [
            {
              type: "image",
              source: { type: "base64", media_type: mimeType, data: b64 },
            },
            { type: "text", text: prompt },
          ],
        },
      ],
    }),
  });

  if (!res.ok) {
    const errText = await res.text().catch(() => "");
    throw new Error(`Claude HTTP ${res.status}: ${errText.slice(0, 160)}`);
  }

  const data = await res.json();
  const text =
    (data?.content || [])
      .filter((c) => c.type === "text")
      .map((c) => c.text)
      .join("\n") || "";
  return parseModelJson(text, opts.width, opts.height);
}

async function translatePlainText(jpText, targetLang, env) {
  if (!jpText.trim()) return "";

  // Prefer DeepL if DEEPL_API_KEY is configured
  if (env.DEEPL_API_KEY) {
    const endpoint = env.DEEPL_API_KEY.endsWith(":fx")
      ? "https://api-free.deepl.com/v2/translate"
      : "https://api.deepl.com/v2/translate";
    const res = await fetch(endpoint, {
      method: "POST",
      headers: {
        Authorization: `DeepL-Auth-Key ${env.DEEPL_API_KEY}`,
        "Content-Type": "application/json",
      },
      body: JSON.stringify({
        text: [jpText],
        source_lang: "JA",
        target_lang: (targetLang || "EN").toUpperCase(),
      }),
    });
    if (res.ok) {
      const data = await res.json();
      const out = data?.translations?.[0]?.text;
      if (out) return sanitizeFor3DS(out);
    }
  }

  // Free MyMemory fallback (no API key needed)
  const q = encodeURIComponent(jpText.slice(0, 480));
  const langPair = encodeURIComponent(`ja|${targetLang || "en"}`);
  const res = await fetch(`https://api.mymemory.translated.net/get?q=${q}&langpair=${langPair}`);
  if (!res.ok) throw new Error(`MyMemory HTTP ${res.status}`);
  const data = await res.json();
  return sanitizeFor3DS(data?.responseData?.translatedText || jpText);
}

async function translateWithOcrSpace(imageBytes, mimeType, opts, env) {
  const apiKey = env.OCRSPACE_API_KEY || "helloworld";
  const b64 = uint8ToBase64(imageBytes);

  const form = new URLSearchParams();
  form.set("apikey", apiKey);
  form.set("language", "jpn");
  form.set("isOverlayRequired", "true");
  form.set("OCREngine", "2");
  form.set("scale", "true");
  form.set("base64Image", `data:${mimeType};base64,${b64}`);

  const res = await fetch("https://api.ocr.space/parse/image", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: form.toString(),
  });
  if (!res.ok) throw new Error(`OCR.space HTTP ${res.status}`);
  const data = await res.json();
  const parsed = data?.ParsedResults?.[0];
  const jpText = (parsed?.ParsedText || "").trim();
  if (!jpText) return { boxes: [], summary: "" };

  const enText = await translatePlainText(jpText, opts.targetLang, env);
  if (!enText) return { boxes: [], summary: "" };

  // Compute bounding box from OCR overlay lines when available
  const lines = parsed?.TextOverlay?.Lines || [];
  if (lines.length > 0) {
    let minX = opts.width,
      minY = opts.height,
      maxX = 0,
      maxY = 0;
    for (const ln of lines) {
      for (const w of ln.Words || []) {
        minX = Math.min(minX, Number(w.Left) || 0);
        minY = Math.min(minY, Number(w.Top) || 0);
        maxX = Math.max(maxX, (Number(w.Left) || 0) + (Number(w.Width) || 0));
        maxY = Math.max(maxY, (Number(w.Top) || 0) + (Number(w.Height) || 0));
      }
    }
    if (maxX > minX && maxY > minY) {
      return normalizeTranslation(
        {
          boxes: [{ x: minX, y: minY, w: maxX - minX, h: maxY - minY, text: enText }],
          summary: enText,
        },
        opts.width,
        opts.height
      );
    }
  }

  return normalizeTranslation(
    {
      boxes: [{ x: 8, y: Math.max(8, opts.height - 76), w: opts.width - 16, h: 68, text: enText }],
      summary: enText,
    },
    opts.width,
    opts.height
  );
}

export function resolveProvider(env, requested) {
  const pick = (requested || env.PROVIDER || "auto").toLowerCase();
  if (pick !== "auto") return pick;
  if (env.GEMINI_API_KEY) return "gemini";
  if (env.OPENAI_API_KEY) return "openai";
  if (env.ANTHROPIC_API_KEY) return "claude";
  return "ocrspace";
}

export async function translateScreenshot(imageBytes, mimeType, opts, env) {
  const provider = resolveProvider(env, opts.provider);
  let result;
  switch (provider) {
    case "gemini":
      result = await translateWithGemini(imageBytes, mimeType, opts, env);
      break;
    case "openai":
      result = await translateWithOpenAI(imageBytes, mimeType, opts, env);
      break;
    case "claude":
      result = await translateWithClaude(imageBytes, mimeType, opts, env);
      break;
    case "ocrspace":
      result = await translateWithOcrSpace(imageBytes, mimeType, opts, env);
      break;
    default:
      throw new Error(`Unsupported provider: ${provider}`);
  }
  return { provider, result };
}
