/**
 * 3DS Instant Translate — Cloudflare Worker Cloud Relay
 *
 * Deploy once (free tier: 100,000 requests/day) and play directly on your
 * Nintendo 3DS XL over Wi-Fi with no Mac or PC needed.
 *
 * Endpoints:
 *   GET  /           -> Interactive setup page, config.txt generator & test UI
 *   GET  /health     -> JSON health check & active provider info
 *   POST /translate  -> Accepts raw image/jpeg (or image/png) from the 3DS,
 *                       returns compact 3DST1 translation payload (or JSON if
 *                       Accept: application/json)
 */

import { encode3DST1, encode3DST1Error } from "./protocol.js";
import { resolveProvider, translateScreenshot } from "./providers.js";
import { renderSetupPage } from "./web_ui.js";

const MAX_IMAGE_BYTES = 1024 * 1024; // 1 MiB safety limit (3DS JPEG is ~15-35 KB)

async function sha256Hex(bytes) {
  const digest = await crypto.subtle.digest("SHA-256", bytes);
  return Array.from(new Uint8Array(digest))
    .map((b) => b.toString(16).padStart(2, "0"))
    .join("");
}

function constantTimeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  if (a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) {
    diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  }
  return diff === 0;
}

function checkAuth(request, env) {
  const expected = env.AUTH_TOKEN;
  if (!expected) return true;
  const auth = request.headers.get("Authorization") || "";
  const token = auth.startsWith("Bearer ") ? auth.slice(7).trim() : auth.trim();
  const alt = request.headers.get("X-3DS-Token") || "";
  return constantTimeEqual(token, expected) || constantTimeEqual(alt, expected);
}

export async function handleRequest(request, env = {}, ctx = null) {
  const url = new URL(request.url);
  const path = url.pathname.replace(/\/+$/, "") || "/";
  const activeProvider = resolveProvider(env);

  if (request.method === "OPTIONS") {
    return new Response(null, {
      status: 204,
      headers: {
        "Access-Control-Allow-Origin": "*",
        "Access-Control-Allow-Methods": "GET, POST, OPTIONS",
        "Access-Control-Allow-Headers": "Content-Type, Authorization, X-3DS-Token, X-3DS-Screen, X-3DS-Width, X-3DS-Height, X-3DS-Title, X-3DS-Target-Lang, X-3DS-Protocol",
      },
    });
  }

  if (request.method === "GET" && path === "/") {
    return new Response(renderSetupPage(url.origin, activeProvider, Boolean(env.AUTH_TOKEN)), {
      status: 200,
      headers: { "Content-Type": "text/html; charset=utf-8" },
    });
  }

  if (request.method === "GET" && path === "/health") {
    return new Response(
      JSON.stringify({
        ok: true,
        service: "3ds-instant-translate-relay",
        protocol: "3DST1",
        provider: activeProvider,
        authRequired: Boolean(env.AUTH_TOKEN),
      }),
      {
        status: 200,
        headers: { "Content-Type": "application/json; charset=utf-8" },
      }
    );
  }

  if (request.method === "POST" && path === "/translate") {
    const wantsJson = (request.headers.get("Accept") || "").includes("application/json") ||
      url.searchParams.get("format") === "json";

    if (!checkAuth(request, env)) {
      const body = wantsJson
        ? JSON.stringify({ error: "Unauthorized: invalid auth_token" })
        : encode3DST1Error("Unauthorized: check auth_token in config.txt");
      return new Response(body, {
        status: 401,
        headers: { "Content-Type": wantsJson ? "application/json" : "text/plain; charset=utf-8" },
      });
    }

    const started = Date.now();
    const rawBuf = await request.arrayBuffer();
    if (!rawBuf || rawBuf.byteLength === 0) {
      return new Response(encode3DST1Error("Empty screenshot payload"), {
        status: 400,
        headers: { "Content-Type": "text/plain; charset=utf-8" },
      });
    }
    if (rawBuf.byteLength > MAX_IMAGE_BYTES) {
      return new Response(encode3DST1Error("Image too large (max 1 MiB)"), {
        status: 413,
        headers: { "Content-Type": "text/plain; charset=utf-8" },
      });
    }

    const imageBytes = new Uint8Array(rawBuf);
    const contentType = (request.headers.get("Content-Type") || "image/jpeg").split(";")[0].trim();
    const mimeType = contentType === "image/png" ? "image/png" : "image/jpeg";
    const width = Math.max(1, Math.min(800, Number(request.headers.get("X-3DS-Width")) || 400));
    const height = Math.max(1, Math.min(480, Number(request.headers.get("X-3DS-Height")) || 240));
    const targetLang = (request.headers.get("X-3DS-Target-Lang") || "en").slice(0, 10);
    const titleId = (request.headers.get("X-3DS-Title") || "").replace(/[^0-9A-Fa-f]/g, "").slice(0, 16);
    const requestedProvider = url.searchParams.get("provider") || "";

    // Edge cache lookup (repeated RPG menus/shops translate in ~100ms at $0 cost)
    const cache = typeof caches !== "undefined" ? caches.default : null;
    const hash = await sha256Hex(imageBytes);
    const cacheKey = new Request(`https://cache.3ds-translate.internal/${hash}/${targetLang}/${activeProvider}/${wantsJson ? "json" : "3dst1"}`);

    if (cache) {
      const hit = await cache.match(cacheKey);
      if (hit) {
        const hitText = await hit.text();
        return new Response(hitText, {
          status: 200,
          headers: {
            "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
            "X-3DS-Cache": "HIT",
          },
        });
      }
    }

    try {
      const { provider, result } = await translateScreenshot(
        imageBytes,
        mimeType,
        { width, height, targetLang, titleId, provider: requestedProvider },
        env
      );
      const elapsed = Date.now() - started;

      const payload = wantsJson
        ? JSON.stringify({ ok: true, provider, cached: false, ms: elapsed, ...result })
        : encode3DST1(result, { provider, cached: false, ms: elapsed });

      const response = new Response(payload, {
        status: 200,
        headers: {
          "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
          "Cache-Control": "public, max-age=86400",
          "X-3DS-Cache": "MISS",
        },
      });

      if (cache && result && (result.summary || (result.boxes && result.boxes.length > 0))) {
        const cachedPayload = wantsJson
          ? JSON.stringify({ ok: true, provider, cached: true, ms: 0, ...result })
          : encode3DST1(result, { provider, cached: true, ms: 0 });
        const cacheResp = new Response(cachedPayload, {
          status: 200,
          headers: {
            "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
            "Cache-Control": "public, max-age=86400",
          },
        });
        if (ctx && typeof ctx.waitUntil === "function") {
          ctx.waitUntil(cache.put(cacheKey, cacheResp));
        } else {
          await cache.put(cacheKey, cacheResp);
        }
      }

      return response;
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      const body = wantsJson
        ? JSON.stringify({ ok: false, error: msg })
        : encode3DST1Error(msg);
      return new Response(body, {
        status: 502,
        headers: { "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8" },
      });
    }
  }

  return new Response(encode3DST1Error("Not found (use POST /translate or GET /health)"), {
    status: 404,
    headers: { "Content-Type": "text/plain; charset=utf-8" },
  });
}

export default {
  fetch(request, env, ctx) {
    return handleRequest(request, env, ctx);
  },
};
