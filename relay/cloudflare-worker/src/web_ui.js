/**
 * Interactive Web Setup & Test Console served at GET / on the Cloud Relay.
 * Lets you test screenshots in any phone/browser and download a ready config.txt
 * for your Nintendo 3DS SD card (/3ds/3ds-translate/config.txt).
 */

export function renderSetupPage(origin, activeProvider, authRequired) {
  const safeOrigin = String(origin || "").replace(/[<>"'&]/g, "");
  const endpoint = `${safeOrigin}/translate`;
  return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width,initial-scale=1" />
<title>3DS Instant Translate — Cloud Relay</title>
<style>
  :root { color-scheme: dark; --bg:#0d1117; --card:#161b22; --edge:#30363d; --ink:#e6edf3; --muted:#8b949e; --accent:#58a6ff; --ok:#3fb950; }
  * { box-sizing:border-box; }
  body { margin:0; font-family:system-ui,-apple-system,sans-serif; background:var(--bg); color:var(--ink); padding:24px; line-height:1.5; }
  main { max-width:760px; margin:0 auto; display:grid; gap:18px; }
  .card { background:var(--card); border:1px solid var(--edge); border-radius:12px; padding:18px 20px; }
  h1 { margin:0 0 6px; font-size:1.45rem; }
  h2 { margin:0 0 10px; font-size:1.05rem; }
  p, li { color:var(--muted); margin:6px 0; }
  .pill { display:inline-block; font-size:.82rem; padding:3px 10px; border-radius:999px; background:#1f2937; color:var(--ok); border:1px solid #2ea04355; margin-right:6px; }
  code, pre { font-family:ui-monospace,SFMono-Regular,Menlo,monospace; background:#090d13; border:1px solid var(--edge); border-radius:8px; }
  code { padding:2px 6px; font-size:.9em; color:#d2a8ff; }
  pre { padding:12px; overflow:auto; font-size:.86rem; color:#c9d1d9; }
  label { display:block; font-size:.88rem; color:var(--muted); margin:10px 0 4px; }
  input, select, button { font:inherit; border-radius:8px; border:1px solid var(--edge); padding:9px 12px; background:#090d13; color:var(--ink); }
  input, select { width:100%; }
  button { background:var(--accent); color:#04101f; font-weight:600; border:none; cursor:pointer; margin-top:12px; }
  button:hover { filter:brightness(1.08); }
  .row { display:grid; grid-template-columns:1fr 1fr; gap:12px; }
  @media (max-width:600px) { .row { grid-template-columns:1fr; } }
</style>
</head>
<body>
<main>
  <section class="card">
    <h1>3DS Instant Translate — Cloud Relay</h1>
    <div>
      <span class="pill">Status: Online</span>
      <span class="pill">Provider: ${activeProvider}</span>
      <span class="pill">Auth: ${authRequired ? "Token Required" : "Open"}</span>
    </div>
    <p>Point your Nintendo 3DS <code>default.3gx</code> plugin to this cloud relay so you can translate Japanese 3DS games live over Wi-Fi with no computer required.</p>
  </section>

  <section class="card">
    <h2>1. Generate <code>config.txt</code> for your 3DS SD Card</h2>
    <p>Copy the downloaded file to <code>SD:/3ds/3ds-translate/config.txt</code>.</p>
    <div class="row">
      <div>
        <label for="token">Auth Token (if configured on relay)</label>
        <input id="token" type="password" placeholder="Optional AUTH_TOKEN" />
      </div>
      <div>
        <label for="layout">Default Overlay Style</label>
        <select id="layout">
          <option value="0">In-Place Boxes (over Japanese text)</option>
          <option value="1">Bottom Subtitle Card</option>
          <option value="2">Full-Screen Reader</option>
        </select>
      </div>
    </div>
    <pre id="cfg"></pre>
    <button id="dlBtn" type="button">Download config.txt</button>
  </section>

  <section class="card">
    <h2>2. Live Screenshot Translation Test</h2>
    <p>Upload any Japanese 3DS screenshot (JPEG or PNG) to verify your provider and inspect the <code>3DST1</code> payload.</p>
    <input id="file" type="file" accept="image/jpeg,image/png" />
    <button id="testBtn" type="button">Test Translate</button>
    <pre id="out">Upload an image and click "Test Translate".</pre>
  </section>
</main>
<script>
const endpoint = ${JSON.stringify(endpoint)};
const tokenEl = document.getElementById("token");
const layoutEl = document.getElementById("layout");
const cfgEl = document.getElementById("cfg");

function makeConfig() {
  return [
    "# 3DS Instant Translate configuration",
    "# Place at SD:/3ds/3ds-translate/config.txt",
    "mode=relay",
    "relay_url=" + endpoint,
    "auth_token=" + tokenEl.value.trim(),
    "target_lang=en",
    "layout=" + layoutEl.value,
    "auto_translate=0",
    "jpeg_quality=78",
    ""
  ].join("\\n");
}
function refreshCfg() { cfgEl.textContent = makeConfig(); }
tokenEl.addEventListener("input", refreshCfg);
layoutEl.addEventListener("change", refreshCfg);
refreshCfg();

document.getElementById("dlBtn").addEventListener("click", () => {
  const blob = new Blob([makeConfig()], { type: "text/plain" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = "config.txt";
  a.click();
});

document.getElementById("testBtn").addEventListener("click", async () => {
  const f = document.getElementById("file").files[0];
  const out = document.getElementById("out");
  if (!f) { out.textContent = "Please choose an image first."; return; }
  out.textContent = "Translating...";
  try {
    const headers = {
      "Content-Type": f.type || "image/jpeg",
      "X-3DS-Width": "400",
      "X-3DS-Height": "240",
      "X-3DS-Target-Lang": "en"
    };
    if (tokenEl.value.trim()) headers["Authorization"] = "Bearer " + tokenEl.value.trim();
    const res = await fetch("/translate", { method: "POST", headers, body: await f.arrayBuffer() });
    out.textContent = "HTTP " + res.status + "\\n\\n" + (await res.text());
  } catch (e) {
    out.textContent = "Error: " + e.message;
  }
});
</script>
</body>
</html>`;
}
