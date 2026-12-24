/**
 * 3DS Instant Translate — Standalone Node.js / Docker Cloud Relay
 *
 * Zero npm dependencies (Node 20+ built-in http, crypto, fetch).
 * Supports both HTTP (fast on Old 3DS) and HTTPS (behind Fly.io / Render / Railway / Caddy).
 * Includes an in-memory LRU cache so repeated game menus translate in <50ms at $0 API cost.
 */

import http from "node:http";
import crypto from "node:crypto";
import { encode3DST1, encode3DST1Error } from "../../cloudflare-worker/src/protocol.js";
import { resolveProvider, translateScreenshot } from "../../cloudflare-worker/src/providers.js";
import { renderSetupPage } from "../../cloudflare-worker/src/web_ui.js";

const MAX_IMAGE_BYTES = 1024 * 1024;
const CACHE_LIMIT = Number(process.env.CACHE_SIZE || 500);

export class LruCache {
  constructor(limit = 500) {
    this.limit = Math.max(1, limit);
    this.map = new Map();
  }
  get(key) {
    if (!this.map.has(key)) return undefined;
    const val = this.map.get(key);
    this.map.delete(key);
    this.map.set(key, val);
    return val;
  }
  set(key, val) {
    if (this.map.has(key)) this.map.delete(key);
    this.map.set(key, val);
    if (this.map.size > this.limit) {
      const oldest = this.map.keys().next().value;
      this.map.delete(oldest);
    }
  }
}

function constantTimeEqual(a, b) {
  if (typeof a !== "string" || typeof b !== "string") return false;
  const ba = Buffer.from(a);
  const bb = Buffer.from(b);
  if (ba.length !== bb.length) return false;
  return crypto.timingSafeEqual(ba, bb);
}

function readBody(req, maxBytes) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let total = 0;
    req.on("data", (chunk) => {
      total += chunk.length;
      if (total > maxBytes) {
        reject(Object.assign(new Error("Payload too large"), { statusCode: 413 }));
        req.destroy();
        return;
      }
      chunks.push(chunk);
    });
    req.on("end", () => resolve(Buffer.concat(chunks)));
    req.on("error", reject);
  });
}

export function createRelayServer(env = process.env, cache = new LruCache(CACHE_LIMIT)) {
  return http.createServer(async (req, res) => {
    const host = req.headers.host || "localhost:8080";
    const proto = req.headers["x-forwarded-proto"] || "http";
    const origin = `${proto}://${host}`;
    const url = new URL(req.url || "/", origin);
    const path = url.pathname.replace(/\/+$/, "") || "/";
    const activeProvider = resolveProvider(env);

    res.setHeader("Access-Control-Allow-Origin", "*");
    res.setHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    res.setHeader(
      "Access-Control-Allow-Headers",
      "Content-Type, Authorization, X-3DS-Token, X-3DS-Screen, X-3DS-Width, X-3DS-Height, X-3DS-Title, X-3DS-Target-Lang, X-3DS-Protocol"
    );

    if (req.method === "OPTIONS") {
      res.writeHead(204);
      res.end();
      return;
    }

    if (req.method === "GET" && path === "/") {
      res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
      res.end(renderSetupPage(origin, activeProvider, Boolean(env.AUTH_TOKEN)));
      return;
    }

    if (req.method === "GET" && path === "/health") {
      res.writeHead(200, { "Content-Type": "application/json; charset=utf-8" });
      res.end(
        JSON.stringify({
          ok: true,
          service: "3ds-instant-translate-relay",
          protocol: "3DST1",
          provider: activeProvider,
          authRequired: Boolean(env.AUTH_TOKEN),
          cachedItems: cache.map.size,
        })
      );
      return;
    }

    if (req.method === "POST" && path === "/translate") {
      const wantsJson =
        (req.headers.accept || "").includes("application/json") ||
        url.searchParams.get("format") === "json";

      if (env.AUTH_TOKEN) {
        const auth = String(req.headers.authorization || "");
        const token = auth.startsWith("Bearer ") ? auth.slice(7).trim() : auth.trim();
        const alt = String(req.headers["x-3ds-token"] || "");
        if (!constantTimeEqual(token, env.AUTH_TOKEN) && !constantTimeEqual(alt, env.AUTH_TOKEN)) {
          res.writeHead(401, {
            "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
          });
          res.end(
            wantsJson
              ? JSON.stringify({ ok: false, error: "Unauthorized" })
              : encode3DST1Error("Unauthorized: check auth_token in config.txt")
          );
          return;
        }
      }

      const started = Date.now();
      let buf;
      try {
        buf = await readBody(req, MAX_IMAGE_BYTES);
      } catch (err) {
        const code = err.statusCode || 400;
        res.writeHead(code, { "Content-Type": "text/plain; charset=utf-8" });
        res.end(encode3DST1Error(err.message));
        return;
      }

      if (!buf || buf.length === 0) {
        res.writeHead(400, { "Content-Type": "text/plain; charset=utf-8" });
        res.end(encode3DST1Error("Empty screenshot payload"));
        return;
      }

      const contentType = String(req.headers["content-type"] || "image/jpeg").split(";")[0].trim();
      const mimeType = contentType === "image/png" ? "image/png" : "image/jpeg";
      const width = Math.max(1, Math.min(800, Number(req.headers["x-3ds-width"]) || 400));
      const height = Math.max(1, Math.min(480, Number(req.headers["x-3ds-height"]) || 240));
      const targetLang = String(req.headers["x-3ds-target-lang"] || "en").slice(0, 10);
      const titleId = String(req.headers["x-3ds-title"] || "").replace(/[^0-9A-Fa-f]/g, "").slice(0, 16);
      const requestedProvider = url.searchParams.get("provider") || "";

      const hash = crypto.createHash("sha256").update(buf).digest("hex");
      const cacheKey = `${hash}:${targetLang}:${requestedProvider || activeProvider}`;
      const hit = cache.get(cacheKey);
      if (hit) {
        const payload = wantsJson
          ? JSON.stringify({ ok: true, provider: hit.provider, cached: true, ms: 0, ...hit.result })
          : encode3DST1(hit.result, { provider: hit.provider, cached: true, ms: 0 });
        res.writeHead(200, {
          "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
          "X-3DS-Cache": "HIT",
        });
        res.end(payload);
        return;
      }

      try {
        const { provider, result } = await translateScreenshot(
          new Uint8Array(buf),
          mimeType,
          { width, height, targetLang, titleId, provider: requestedProvider },
          env
        );
        const elapsed = Date.now() - started;

        if (result && (result.summary || (result.boxes && result.boxes.length > 0))) {
          cache.set(cacheKey, { provider, result });
        }

        const payload = wantsJson
          ? JSON.stringify({ ok: true, provider, cached: false, ms: elapsed, ...result })
          : encode3DST1(result, { provider, cached: false, ms: elapsed });

        res.writeHead(200, {
          "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
          "X-3DS-Cache": "MISS",
        });
        res.end(payload);
      } catch (err) {
        const msg = err instanceof Error ? err.message : String(err);
        res.writeHead(502, {
          "Content-Type": wantsJson ? "application/json; charset=utf-8" : "text/plain; charset=utf-8",
        });
        res.end(wantsJson ? JSON.stringify({ ok: false, error: msg }) : encode3DST1Error(msg));
      }
      return;
    }

    res.writeHead(404, { "Content-Type": "text/plain; charset=utf-8" });
    res.end(encode3DST1Error("Not found"));
  });
}

// Run when invoked directly
const isMain = process.argv[1] && new URL(import.meta.url).pathname === process.argv[1];
if (isMain) {
  const port = Number(process.env.PORT || 8080);
  const host = process.env.HOST || "0.0.0.0";
  const server = createRelayServer();
  server.listen(port, host, () => {
    console.log(
      `[3DS Instant Translate Relay] listening on http://${host}:${port} (provider=${resolveProvider(process.env)})`
    );
  });
}
