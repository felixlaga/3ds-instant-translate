import test from "node:test";
import assert from "node:assert/strict";
import { execFile } from "node:child_process";
import { promisify } from "node:util";
import path from "node:path";
import { fileURLToPath } from "node:url";

const execFileAsync = promisify(execFile);

import {
  sanitizeFor3DS,
  clampBox,
  encode3DST1,
  encode3DST1Error,
  parseModelJson,
} from "../relay/cloudflare-worker/src/protocol.js";
import { resolveProvider, translateScreenshot } from "../relay/cloudflare-worker/src/providers.js";
import { handleRequest } from "../relay/cloudflare-worker/src/index.js";
import { createRelayServer, LruCache } from "../relay/docker-server/src/server.js";

const __dirname = path.dirname(fileURLToPath(import.meta.url));

test("protocol: sanitizeFor3DS normalizes punctuation for 3DS fonts", () => {
  assert.equal(sanitizeFor3DS("「こんにちは」— test… ‘ok’"), '"こんにちは"- test... \'ok\'');
});

test("protocol: clampBox supports both pixel and normalized 0..1000 boxes", () => {
  assert.deepEqual(clampBox({ x: -10, y: 200, w: 500, h: 100 }, 400, 240), {
    x: 0,
    y: 200,
    w: 400,
    h: 40,
  });
  assert.deepEqual(clampBox({ x: 100, y: 500, w: 800, h: 250, normalized: true }, 400, 240), {
    x: 40,
    y: 120,
    w: 320,
    h: 60,
  });
});

test("protocol: parseModelJson parses fenced JSON and encodes 3DST1", () => {
  const parsed = parseModelJson(
    '```json\n{"boxes":[{"x":14,"y":166,"w":372,"h":60,"text":"Press A to attack!"}],"summary":"Press A to attack!"}\n```',
    400,
    240
  );
  assert.equal(parsed.boxes.length, 1);
  assert.equal(parsed.boxes[0].text, "Press A to attack!");

  const wire = encode3DST1(parsed, { provider: "gemini", cached: false, ms: 320 });
  assert.match(wire, /^3DST1 OK\nMETA provider=gemini cached=0 ms=320\n/);
  assert.match(wire, /BOX 14 166 372 60\nT Press A to attack!\nEND/);
  assert.match(wire, /SUMMARY\nPress A to attack!\nEND/);

  assert.equal(encode3DST1Error("Bad key\nline2"), "3DST1 ERR Bad key line2\n");
});

test("providers: resolveProvider auto-selects configured backend", () => {
  assert.equal(resolveProvider({ GEMINI_API_KEY: "k" }), "gemini");
  assert.equal(resolveProvider({ OPENAI_API_KEY: "k" }), "openai");
  assert.equal(resolveProvider({ ANTHROPIC_API_KEY: "k" }), "claude");
  assert.equal(resolveProvider({}), "ocrspace");
  assert.equal(resolveProvider({ GEMINI_API_KEY: "k", PROVIDER: "openai" }), "openai");
});

test("cloudflare worker: routes, auth, and Gemini provider integration", async () => {
  const origFetch = globalThis.fetch;
  globalThis.fetch = async (url) => {
    assert.ok(String(url).includes("generativelanguage.googleapis.com"));
    return new Response(
      JSON.stringify({
        candidates: [
          {
            content: {
              parts: [
                {
                  text: JSON.stringify({
                    boxes: [{ x: 20, y: 170, w: 360, h: 52, text: "HP fully restored!" }],
                    summary: "HP fully restored!",
                  }),
                },
              ],
            },
          },
        ],
      }),
      { status: 200, headers: { "Content-Type": "application/json" } }
    );
  };

  try {
    const env = { GEMINI_API_KEY: "test-key", AUTH_TOKEN: "top-secret" };

    // GET /setup UI
    const uiRes = await handleRequest(new Request("https://demo.workers.dev/"), env);
    assert.equal(uiRes.status, 200);
    const html = await uiRes.text();
    assert.match(html, /3DS Instant Translate/);
    assert.match(html, /Download config\.txt/);

    // GET /health
    const hRes = await handleRequest(new Request("https://demo.workers.dev/health"), env);
    assert.equal(hRes.status, 200);
    const health = await hRes.json();
    assert.equal(health.ok, true);
    assert.equal(health.provider, "gemini");
    assert.equal(health.authRequired, true);

    // POST /translate without token -> 401
    const unauth = await handleRequest(
      new Request("https://demo.workers.dev/translate", {
        method: "POST",
        body: new Uint8Array([0xff, 0xd8, 0xff, 0xd9]),
      }),
      env
    );
    assert.equal(unauth.status, 401);
    assert.match(await unauth.text(), /^3DST1 ERR Unauthorized/);

    // POST /translate with valid token -> 200 3DST1
    const okRes = await handleRequest(
      new Request("https://demo.workers.dev/translate", {
        method: "POST",
        headers: {
          "Content-Type": "image/jpeg",
          Authorization: "Bearer top-secret",
          "X-3DS-Width": "400",
          "X-3DS-Height": "240",
        },
        body: new Uint8Array([0xff, 0xd8, 0xff, 0xd9]),
      }),
      env
    );
    assert.equal(okRes.status, 200);
    const wire = await okRes.text();
    assert.match(wire, /^3DST1 OK/);
    assert.match(wire, /T HP fully restored!/);
  } finally {
    globalThis.fetch = origFetch;
  }
});

test("docker server + C++ plugin live end-to-end TCP/HTTP translation + LRU cache", async () => {
  let providerCalls = 0;
  const origFetch = globalThis.fetch;
  globalThis.fetch = async (url, init) => {
    if (String(url).includes("generativelanguage.googleapis.com")) {
      providerCalls++;
      return new Response(
        JSON.stringify({
          candidates: [
            {
              content: {
                parts: [
                  {
                    text: JSON.stringify({
                      boxes: [{ x: 16, y: 166, w: 368, h: 60, text: "Welcome to Hyrule!" }],
                      summary: "Welcome to Hyrule!",
                    }),
                  },
                ],
              },
            },
          ],
        }),
        { status: 200, headers: { "Content-Type": "application/json" } }
      );
    }
    return origFetch(url, init);
  };

  const server = createRelayServer(
    { GEMINI_API_KEY: "test-key", AUTH_TOKEN: "test-secret" },
    new LruCache(50)
  );

  await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
  const { port } = server.address();
  const baseUrl = `http://127.0.0.1:${port}`;

  try {
    // 1. Run the compiled C++ plugin HTTP client + JPEG encoder directly against this live server!
    const bin = path.join(__dirname, "test_plugin_core");
    const { stdout: out } = await execFileAsync(bin, [`${baseUrl}/translate`], { cwd: __dirname, encoding: "utf8" });
    assert.match(out, /Live C\+\+ plugin -> Node relay E2E HTTP test PASSED!/);
    assert.equal(providerCalls, 1);

    // 2. Run a second time with the exact same 3DS JPEG -> must hit LRU cache (providerCalls stays 1)!
    const { stdout: out2 } = await execFileAsync(bin, [`${baseUrl}/translate`], { cwd: __dirname, encoding: "utf8" });
    assert.match(out2, /Live C\+\+ plugin -> Node relay E2E HTTP test PASSED!/);
    assert.equal(providerCalls, 1);

    // 3. Verify /health reports cachedItems === 1
    const health = await (await origFetch(`${baseUrl}/health`)).json();
    assert.equal(health.cachedItems, 1);
  } finally {
    globalThis.fetch = origFetch;
    await new Promise((resolve) => server.close(resolve));
  }
});
