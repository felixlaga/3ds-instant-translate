# 3DS Instant Translate

Universal, instant in-game Japanese-to-English translator for modded **Nintendo 3DS / 3DS XL / New 3DS XL / 2DS XL** consoles running **Luma3DS**.

**No Mac or PC required while playing.** Your 3DS captures its own game screen on a button press (or in Auto-Translate mode), compresses it to a tiny ~15–30 KB crisp JPEG, sends it over the 3DS's Wi-Fi to your deployed **Cloud Relay** (or directly to Google Gemini over HTTPS), and renders the English translation directly over the game.

---

## Features

- **Works on BOTH Old 3DS XL & New 3DS XL**: Default button combos (`L+R+Y`, `L+R+X`, `L+R+A`) don't require New 3DS `ZL`/`ZR` triggers, and memory usage is strictly bounded with early heap reservation.
- **Built-in Modern HTTPS (TLS 1.2 via mbedTLS)** + HTTP support right inside the `.3gx` plugin, with bundled Root CAs for Cloudflare Workers, Google Gemini, OpenAI, Anthropic, Fly.io, Render, and Let's Encrypt.
- **3 In-Game Overlay Styles** (cycle anytime with `Y`):
  1. **In-Place Boxes** — draws dark high-contrast English cards directly over Japanese dialogue boxes and menus.
  2. **Bottom Subtitle Card** — keeps the top game screen completely unobstructed while showing scrollable English on the touchscreen.
  3. **Full-Screen Reader** — large scrollable English reader for text-heavy JRPGs and visual novels.
- **Original Peek (`X`)**: Toggle the overlay on/off to inspect the untouched original Japanese frame.
- **Optional Auto-Translate Mode**: Lightweight framebuffer hashing detects when a new dialogue box finishes rendering and translates automatically.
- **In-Game Settings Menu (`Select` or `L+R+Start`)**: Edit your Relay URL, Auth Token, Gemini API key, layout, and hotkeys directly on the 3DS touchscreen keyboard—plus a built-in Wi-Fi connection test and diagnostics screen.
- **Two Zero-Computer Backends**:
  1. **Cloud Relay (Recommended)** — deploy once to **Cloudflare Workers** (free tier: 100k req/day), **Fly.io**, **Render**, or **Docker**. Supports **Gemini**, **OpenAI**, **Claude**, or free **OCR.space + DeepL/MyMemory**, includes automatic response caching for repeated menus, and serves a web setup page + `config.txt` generator at `/`.
  2. **Direct Gemini Mode** — zero server deployment! Paste a free Gemini API key into `config.txt` and the 3DS talks straight to Google Gemini over HTTPS.

---

## Requirements on Your Modded 3DS XL

1. **Luma3DS v13.2 or newer** (`boot.firm` on SD root).
   > *Why v13.2+?* Luma3DS v13.2 added `UsePrivateMemory: true` for `.3gx` plugins, which allows in-game plugins to open Wi-Fi sockets (`socInit`) cleanly in any game (including offline single-player Japanese games).
2. **Wi-Fi configured** in 3DS System Settings and wireless switch enabled.

---

## Step 1 — Deploy Your Cloud Relay (No Mac Needed While Playing)

### Option A: Cloudflare Workers (Free Tier, Recommended)
1. Get a free Google Gemini API key from [Google AI Studio](https://aistudio.google.com/apikey) (or use OpenAI / Anthropic / free OCR.space).
2. Deploy once from `relay/cloudflare-worker/`:
   ```bash
   cd relay/cloudflare-worker
   npm install
   npx wrangler login
   npx wrangler secret put GEMINI_API_KEY
   npx wrangler secret put AUTH_TOKEN   # optional password so only your 3DS can use it
   npx wrangler deploy
   ```
3. Open your printed `https://3ds-instant-translate-relay.<you>.workers.dev` URL in any phone or browser to test screenshots and click **Download `config.txt`**.

### Option B: Fly.io / Render / Docker
- **Fly.io** (supports both `http://` for ultra-fast Old 3DS requests and `https://`):
  ```bash
  cd relay
  fly launch --copy-config --no-deploy
  fly secrets set GEMINI_API_KEY="AIza..." AUTH_TOKEN="choose-a-secret"
  fly deploy
  ```
- **Render**: Connect your repo using `relay/render.yaml` and set `GEMINI_API_KEY` in the dashboard.
- **Any VPS / Docker**:
  ```bash
  docker build -t 3ds-translate-relay -f relay/Dockerfile relay
  docker run -p 8080:8080 -e GEMINI_API_KEY="AIza..." -e AUTH_TOKEN="secret" 3ds-translate-relay
  ```

### Option C: Skip Deployment Completely (Direct Gemini Mode)
Edit `sd-card-template/3ds/3ds-translate/config.txt`:
```ini
mode=gemini_direct
api_key=AIzaYourFreeGeminiKeyHere
```
The 3DS will connect directly to `generativelanguage.googleapis.com` over HTTPS.

---

## Step 2 — Build `default.3gx` for Your 3DS SD Card

### Option A: Zero Local Install (GitHub Actions — Automatic!)
1. Push this repository to GitHub (private or public).
2. Open the **Actions** tab → **Build 3DS Plugin (.3gx) & Tests** (runs automatically on push, or click **Run workflow**).
3. Download the **`3DS-Instant-Translate-SD`** artifact (`3DS-Instant-Translate-SD.zip`), which already contains `luma/plugins/default.3gx` and `3ds/3ds-translate/config.txt`.

### Option B: Build Locally (requires `devkitPro`)
1. Install `devkitPro` (`devkitARM`, `libctru`, `3ds-mbedtls`), `libctrpf`, and `3gxtool`:
   - macOS: install `devkitpro-pacman-installer.pkg` from [devkitPro/pacman releases](https://github.com/devkitPro/pacman/releases), then run:
     ```bash
     sudo dkp-pacman -Syu 3ds-dev 3ds-mbedtls
     ```
   - Add the `[thepixellizeross-lib]` pacman repo and install `libctrpf` + `3gxtool`.
2. Compile and package:
   ```bash
   ./scripts/build-3gx.sh
   ```
   Output: `dist/sd-card/luma/plugins/default.3gx` and `dist/3DS-Instant-Translate-SD.zip`.

---

## Step 3 — Install onto Your Nintendo 3DS XL SD Card

1. Copy these two files to your 3DS SD card:
   ```
   SD:/luma/plugins/default.3gx
   SD:/3ds/3ds-translate/config.txt
   ```
2. Put the SD card back in your 3DS and turn it on.
3. Press **`L + D-Pad Down + Select`** to open the **Rosalina Menu**.
4. Highlight **`Enable plugin loader`** and press `A` so it says **(Enabled)**.
5. Select **`Save settings`**, then press `B` to exit Rosalina.
6. Launch your Japanese game! You will see a brief blue screen flash followed by the `3DS Instant Translate` ready notice.

---

## In-Game Controls

### While Playing
| Buttons | Action |
|---|---|
| **`L + R + Y`** | Translate **Top Screen** |
| **`L + R + X`** | Translate **Bottom Screen** (touchscreen) |
| **`L + R + A`** | Translate **Both Screens** |
| **`Select`** or **`L + R + Start`** | Open **Settings & Diagnostics Menu** |

*(New 3DS XL users can switch to `ZL + ZR` triggers anytime inside `Settings -> Hotkey Preset`.)*

### While Viewing a Translation Overlay
| Button | Action |
|---|---|
| **`B`** or **`A`** | Close overlay & resume game |
| **`Y`** | Cycle layout: **In-Place Boxes → Bottom Subtitle → Full Reader** |
| **`X`** | Toggle **Original Japanese** peek |
| **`D-Pad / C-Pad Up & Down`** | Scroll long RPG dialogue |
| **`L`** | Switch to the other screen (Top ↔ Bottom) and translate |
| **`R`** | Re-translate current screen |

---

## Project Structure

- `plugin/` — Nintendo 3DS C++ `.3gx` plugin (`CTRPluginFramework` + `libctru` + `mbedTLS` + custom streaming Baseline JPEG encoder + `3DST1` & Direct Gemini parsers + overlay renderer)
- `relay/cloudflare-worker/` — Free-tier Cloudflare Worker cloud relay + web config generator
- `relay/docker-server/` — Zero-dependency Node.js/Docker cloud relay (`Fly.io`, `Render`, `Railway`, VPS) with LRU cache
- `sd-card-template/` — Ready-to-copy 3DS SD card directory structure and commented `config.txt`
- `scripts/` — Local build (`build-3gx.sh`) and SD ZIP packager (`package-sd.sh`)
- `.github/workflows/build-3gx.yml` — Automated `.3gx` compiler & test CI
- `tests/` — Host C++ test suite (`578` assertions) + Node.js relay & live C++-to-relay E2E test suite

---

## Running Tests Locally

```bash
make -C tests run
node --test tests/test_relay.mjs
```
