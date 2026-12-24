// 3DS Instant Translate — Luma3DS (.3gx) In-Game Japanese -> English Overlay Plugin
//
// Works on BOTH Old Nintendo 3DS XL and New Nintendo 3DS XL (Luma3DS v13.2+).
// No Mac or PC required while playing: talks directly over 3DS Wi-Fi via HTTPS/HTTP
// to your deployed Cloud Relay (Cloudflare Worker / Docker) OR directly to Google Gemini.

#include <3ds.h>
#include <CTRPluginFramework.hpp>
#include <malloc.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "config.hpp"
#include "framebuffer.hpp"
#include "hotkeys.hpp"
#include "http_client.hpp"
#include "jpeg_encoder.hpp"
#include "overlay.hpp"
#include "protocol.hpp"

namespace CTRPluginFramework {

// Internal CTRPF sleep detector (present in libctrpf, keeps lid-close sleep reliable while paused).
class SystemImpl {
public:
    static bool WantsToSleep(void);
    static void ReadyToSleep(void);
};

namespace {

static const char *kRootDir = "/3ds/3ds-translate";
static const char *kConfigPath = "/3ds/3ds-translate/config.txt";
static const char *kCustomCaPath = "/3ds/3ds-translate/cacert.pem";

enum class CaptureTarget : int {
    Top = 0,
    Bottom = 1,
    Both = 2,
};

// Leaky heap singletons avoid destructor crashes when the 3DS tears down plugin memory on game exit.
static tr::Config *g_cfgPtr = nullptr;
static std::string *g_customCaPtr = nullptr;
static std::string *g_lastErrorPtr = nullptr;
static tr::TranslationResult *g_lastResultPtr = nullptr;

static inline tr::Config &Cfg() {
    if (!g_cfgPtr) g_cfgPtr = new tr::Config();
    return *g_cfgPtr;
}
static inline std::string &CustomCa() {
    if (!g_customCaPtr) g_customCaPtr = new std::string();
    return *g_customCaPtr;
}
static inline std::string &LastError() {
    if (!g_lastErrorPtr) g_lastErrorPtr = new std::string();
    return *g_lastErrorPtr;
}
static inline tr::TranslationResult &LastResult() {
    if (!g_lastResultPtr) g_lastResultPtr = new tr::TranslationResult();
    return *g_lastResultPtr;
}

// Pre-allocated RGB565 background snapshot pool (reserved once at startup to prevent heap fragmentation).
// Top: 400*240 = 96,000 pixels (192 KB); Bottom: 320*240 = 76,800 pixels (153.6 KB).
static uint16_t *g_topSnap = nullptr;
static uint16_t *g_botSnap = nullptr;
static bool g_overlayActive = false;
static int g_pendingMenuCapture = -1;
static int g_pendingMenuDelayFrames = 0;
static volatile bool g_autoTriggerPending = false;
static uint64_t g_lastAutoCheckMs = 0;
static uint64_t g_lastStableHash = 0;
static uint64_t g_pendingHash = 0;
static int g_pendingStableTicks = 0;

static void ReserveSnapshotBuffers() {
    if (!g_topSnap) g_topSnap = static_cast<uint16_t *>(malloc(400u * 240u * sizeof(uint16_t)));
    if (!g_botSnap) g_botSnap = static_cast<uint16_t *>(malloc(320u * 240u * sizeof(uint16_t)));
}

static bool ReadSdFile(const std::string &path, std::string &out, u32 maxBytes = 64 * 1024) {
    File f;
    if (File::Open(f, path, File::READ) != File::SUCCESS) return false;
    u64 sz = f.GetSize();
    if (sz > maxBytes) sz = maxBytes;
    out.assign(static_cast<size_t>(sz), '\0');
    bool ok = (sz == 0) || (f.Read(&out[0], static_cast<u32>(sz)) == File::SUCCESS);
    f.Close();
    return ok;
}

static bool WriteSdFile(const std::string &path, const std::string &data) {
    File f;
    if (File::Open(f, path, File::WRITE | File::CREATE | File::TRUNCATE | File::SYNC) != File::SUCCESS)
        return false;
    bool ok = data.empty() || (f.Write(data.data(), data.size()) == File::SUCCESS);
    f.Close();
    return ok;
}

static void LoadConfigFromSd() {
    Directory::Create("/3ds");
    Directory::Create(kRootDir);
    std::string raw;
    if (ReadSdFile(kConfigPath, raw, 16 * 1024)) {
        Cfg() = tr::parseConfig(raw);
    } else {
        WriteSdFile(kConfigPath, tr::serializeConfig(Cfg()));
    }
    ReadSdFile(kCustomCaPath, CustomCa(), 64 * 1024);
}

static void SaveConfigToSd() {
    Directory::Create("/3ds");
    Directory::Create(kRootDir);
    WriteSdFile(kConfigPath, tr::serializeConfig(Cfg()));
}

static bool IsLidClosed() {
    static bool ptmuReady = false;
    if (!ptmuReady) ptmuReady = R_SUCCEEDED(ptmuInit());
    if (!ptmuReady) return false;
    u8 shell = 1;
    return R_SUCCEEDED(PTMU_GetShellState(&shell)) && shell == 0;
}

static bool WantsSleep() {
    return IsLidClosed() || SystemImpl::WantsToSleep();
}

static tr::FramebufferView ToFbView(const Screen &s) {
    tr::FramebufferView v;
    v.base = reinterpret_cast<uint8_t *>(s.LeftFramebuffer);
    v.width = s.IsTop ? 400 : 320;
    v.height = 240;
    v.stride = static_cast<int>(s.Stride);
    v.bpp = static_cast<int>(s.BytesPerPixel);
    v.format = static_cast<int>(s.Format);
    return v;
}

// Present drawn top & bottom screens across double buffers and stereoscopic 3D right buffer.
static void PresentScreens() {
    const Screen &t = OSD::GetTopScreen();
    const Screen &b = OSD::GetBottomScreen();
    u8 *top = reinterpret_cast<u8 *>(t.LeftFramebuffer);
    u8 *bot = reinterpret_cast<u8 *>(b.LeftFramebuffer);
    const u32 topBytes = 400u * t.Stride;
    const u32 botBytes = 320u * b.Stride;

    if (t.Is3DEnabled && t.RightFramebuffer && reinterpret_cast<u8 *>(t.RightFramebuffer) != top) {
        std::memcpy(reinterpret_cast<u8 *>(t.RightFramebuffer), top, topBytes);
    }
    OSD::SwapBuffers();

    const Screen &t2 = OSD::GetTopScreen();
    const Screen &b2 = OSD::GetBottomScreen();
    if (reinterpret_cast<u8 *>(t2.LeftFramebuffer) != top && 400u * t2.Stride == topBytes) {
        std::memcpy(reinterpret_cast<u8 *>(t2.LeftFramebuffer), top, topBytes);
    }
    if (t2.Is3DEnabled && t2.RightFramebuffer && reinterpret_cast<u8 *>(t2.RightFramebuffer) != top) {
        std::memcpy(reinterpret_cast<u8 *>(t2.RightFramebuffer), top, topBytes);
    }
    if (reinterpret_cast<u8 *>(b2.LeftFramebuffer) != bot && 320u * b2.Stride == botBytes) {
        std::memcpy(reinterpret_cast<u8 *>(b2.LeftFramebuffer), bot, botBytes);
    }
}

// Adapter connecting CTRPF::Screen directly to our portable tr::Canvas renderer.
class CtrpfCanvas final : public tr::Canvas {
public:
    explicit CtrpfCanvas(const Screen &screen) : screen_(screen) {}
    int width() const override { return screen_.IsTop ? 400 : 320; }
    int height() const override { return 240; }

    void fillRect(int x, int y, int w, int h, tr::Rgb c) override {
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > width()) w = width() - x;
        if (y + h > height()) h = height() - y;
        if (w <= 0 || h <= 0) return;
        screen_.DrawRect(static_cast<u32>(x), static_cast<u32>(y),
                         static_cast<u32>(w), static_cast<u32>(h),
                         Color(c.r, c.g, c.b), true);
    }

    void strokeRect(int x, int y, int w, int h, tr::Rgb c) override {
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > width()) w = width() - x;
        if (y + h > height()) h = height() - y;
        if (w <= 0 || h <= 0) return;
        screen_.DrawRect(static_cast<u32>(x), static_cast<u32>(y),
                         static_cast<u32>(w), static_cast<u32>(h),
                         Color(c.r, c.g, c.b), false);
    }

    void drawText(int x, int y, const std::string &text, tr::Rgb c) override {
        if (x < 0 || y < 0 || x >= width() || y >= height()) return;
        screen_.DrawSysfont(text, static_cast<u32>(x), static_cast<u32>(y), Color(c.r, c.g, c.b));
    }

    float measureText(const std::string &text) const override {
        return OSD::GetTextWidth(true, text);
    }

    int lineHeight() const override { return 16; }

private:
    const Screen &screen_;
};

static std::string CurrentTitleIdHex() {
    std::string tid;
    Process::GetTitleID(tid);
    return tid;
}

static bool EncodeSnapshotJpeg(
    CaptureTarget target,
    std::vector<uint8_t> &jpegOut,
    int &outW,
    int &outH) {
    auto unpackRgb565Row = [](const uint16_t *src, int w, uint8_t *rgb) {
        for (int x = 0; x < w; x++, rgb += 3) {
            uint16_t v = src[x];
            uint8_t r5 = static_cast<uint8_t>((v >> 11) & 0x1F);
            uint8_t g6 = static_cast<uint8_t>((v >> 5) & 0x3F);
            uint8_t b5 = static_cast<uint8_t>(v & 0x1F);
            rgb[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
            rgb[1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
            rgb[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
        }
    };

    if (target == CaptureTarget::Top) {
        if (!g_topSnap) return false;
        outW = 400;
        outH = 240;
        return tr::encodeBaselineJpeg(
            outW, outH, Cfg().jpegQuality,
            [&](int y, uint8_t *rgb) { unpackRgb565Row(g_topSnap + y * 400, 400, rgb); },
            jpegOut);
    }

    if (target == CaptureTarget::Bottom) {
        if (!g_botSnap) return false;
        outW = 320;
        outH = 240;
        return tr::encodeBaselineJpeg(
            outW, outH, Cfg().jpegQuality,
            [&](int y, uint8_t *rgb) { unpackRgb565Row(g_botSnap + y * 320, 320, rgb); },
            jpegOut);
    }

    if (!g_topSnap || !g_botSnap) return false;
    outW = 400;
    outH = 480;
    return tr::encodeBaselineJpeg(
        outW, outH, Cfg().jpegQuality,
        [&](int y, uint8_t *rgb) {
            if (y < 240) {
                unpackRgb565Row(g_topSnap + y * 400, 400, rgb);
            } else {
                std::memset(rgb, 0, 400u * 3u);
                unpackRgb565Row(g_botSnap + (y - 240) * 320, 320, rgb + 40u * 3u);
            }
        },
        jpegOut);
}

static tr::TranslationResult SendTranslationRequest(
    CaptureTarget target,
    const std::vector<uint8_t> &jpeg,
    int imgW,
    int imgH) {
    tr::TranslationResult res;
    std::string cfgReason;
    if (!tr::isConfigured(Cfg(), cfgReason)) {
        res.ok = false;
        res.error = cfgReason;
        return res;
    }

    if (!System::IsConnectedToInternet()) {
        res.ok = false;
        res.error = "3DS Wi-Fi is not connected.\nEnable wireless and connect in System Settings.";
        return res;
    }

    auto cancelCheck = []() -> bool {
        Controller::Update();
        if (WantsSleep()) return true;
        return (Controller::GetKeysPressed() & Key::B) != 0;
    };

    const std::string titleId = CurrentTitleIdHex();
    const uint64_t t0 = osGetTime();

    if (Cfg().mode == tr::TranslateMode::GeminiDirect) {
        std::string jsonBody = tr::buildGeminiDirectRequest(
            jpeg.data(), jpeg.size(), imgW, imgH, Cfg().targetLang, titleId);

        tr::HttpRequest req;
        req.method = "POST";
        req.url = "https://generativelanguage.googleapis.com/v1beta/models/" +
                  Cfg().geminiModel + ":generateContent?key=" + Cfg().apiKey;
        req.headers.push_back({"Content-Type", "application/json"});
        req.body = reinterpret_cast<const uint8_t *>(jsonBody.data());
        req.bodyLen = jsonBody.size();
        req.timeoutMs = Cfg().timeoutMs;
        req.tlsInsecure = Cfg().tlsInsecure;
        req.customCaPem = CustomCa();
        req.cancelCheck = cancelCheck;

        tr::HttpResponse http = tr::httpExecute(req);
        if (!http.ok) {
            if (!http.body.empty()) {
                tr::TranslationResult parsedErr = tr::parseGeminiDirectResponse(http.body, imgW, imgH);
                if (!parsedErr.error.empty()) return parsedErr;
            }
            res.ok = false;
            res.error = http.error.empty() ? "Direct Gemini request failed" : http.error;
            return res;
        }
        res = tr::parseGeminiDirectResponse(http.body, imgW, imgH);
        res.latencyMs = static_cast<int>(osGetTime() - t0);
        return res;
    }

    // Cloud Relay mode (raw JPEG binary POST)
    tr::HttpRequest req;
    req.method = "POST";
    req.url = Cfg().relayUrl;
    req.headers.push_back({"Content-Type", "image/jpeg"});
    req.headers.push_back({"X-3DS-Protocol", "3DST1"});
    req.headers.push_back({"X-3DS-Width", std::to_string(imgW)});
    req.headers.push_back({"X-3DS-Height", std::to_string(imgH)});
    req.headers.push_back({"X-3DS-Target-Lang", Cfg().targetLang});
    req.headers.push_back({"X-3DS-Screen",
                           target == CaptureTarget::Top ? "top"
                                                        : (target == CaptureTarget::Bottom ? "bottom" : "both")});
    if (!titleId.empty()) req.headers.push_back({"X-3DS-Title", titleId});
    if (!Cfg().authToken.empty()) {
        req.headers.push_back({"Authorization", "Bearer " + Cfg().authToken});
    }
    req.body = jpeg.data();
    req.bodyLen = jpeg.size();
    req.timeoutMs = Cfg().timeoutMs;
    req.tlsInsecure = Cfg().tlsInsecure;
    req.customCaPem = CustomCa();
    req.cancelCheck = cancelCheck;

    tr::HttpResponse http = tr::httpExecute(req);
    if (!http.body.empty() && http.body.rfind("3DST1 ", 0) == 0) {
        res = tr::parse3DST1(http.body, imgW, imgH);
        if (res.latencyMs == 0) res.latencyMs = static_cast<int>(osGetTime() - t0);
        return res;
    }
    if (!http.ok) {
        res.ok = false;
        res.error = http.error.empty() ? ("Relay error HTTP " + std::to_string(http.statusCode)) : http.error;
        return res;
    }
    res = tr::parse3DST1(http.body, imgW, imgH);
    if (res.latencyMs == 0) res.latencyMs = static_cast<int>(osGetTime() - t0);
    return res;
}

static void DrawActiveOverlay(
    const tr::TranslationResult &result,
    tr::OverlayState &state,
    CaptureTarget target) {
    const Screen &topScr = OSD::GetTopScreen();
    const Screen &botScr = OSD::GetBottomScreen();
    tr::FramebufferView topFb = ToFbView(topScr);
    tr::FramebufferView botFb = ToFbView(botScr);

    const int topDim = (state.peekOriginal || state.layout == tr::OverlayLayout::SubtitleCard) ? 100 : 72;
    const int botDim = state.peekOriginal ? 100 : 68;

    if (g_topSnap) tr::blitRGB565(topFb, g_topSnap, topDim);
    if (g_botSnap) tr::blitRGB565(botFb, g_botSnap, botDim);

    CtrpfCanvas topCanvas(topScr);
    CtrpfCanvas botCanvas(botScr);

    const bool hasTop = (target == CaptureTarget::Top || target == CaptureTarget::Both);
    const bool hasBot = (target == CaptureTarget::Bottom || target == CaptureTarget::Both);

    tr::renderOverlayTop(topCanvas, result, state, hasTop);
    tr::renderOverlayBottom(botCanvas, result, state, hasBot);
    PresentScreens();
}

static void RunTranslationSession(CaptureTarget initialTarget, bool alreadyPaused = false) {
    if (g_overlayActive) return;
    g_overlayActive = true;
    ReserveSnapshotBuffers();

    if (!alreadyPaused) {
        Process::Pause(false);
    }

    // Capture untouched snapshots of BOTH screens right away while game is paused
    if (g_topSnap) tr::captureRGB565(ToFbView(OSD::GetTopScreen()), g_topSnap);
    if (g_botSnap) tr::captureRGB565(ToFbView(OSD::GetBottomScreen()), g_botSnap);

    CaptureTarget target = initialTarget;
    tr::OverlayState state;
    state.layout = Cfg().layout;

    auto doTranslate = [&]() {
        state.targetScreenName =
            target == CaptureTarget::Top ? "Top" : (target == CaptureTarget::Bottom ? "Bottom" : "Both");
        state.scrollLine = 0;
        state.peekOriginal = false;

        // Show immediate progress HUD on touchscreen while keeping top screen clean
        if (g_topSnap) tr::blitRGB565(ToFbView(OSD::GetTopScreen()), g_topSnap, 100);
        if (g_botSnap) tr::blitRGB565(ToFbView(OSD::GetBottomScreen()), g_botSnap, 55);
        CtrpfCanvas botCanvas(OSD::GetBottomScreen());
        tr::renderBusyCard(
            botCanvas,
            "3DS Instant Translate",
            "Translating " + state.targetScreenName + " screen over Wi-Fi...",
            "Press [B] to cancel");
        PresentScreens();

        std::vector<uint8_t> jpeg;
        int imgW = 400, imgH = 240;
        if (!EncodeSnapshotJpeg(target, jpeg, imgW, imgH)) {
            tr::TranslationResult errRes;
            errRes.ok = false;
            errRes.error = "Failed to encode screenshot JPEG.";
            LastResult() = errRes;
        } else {
            LastResult() = SendTranslationRequest(target, jpeg, imgW, imgH);
        }

        if (!LastResult().ok) {
            LastError() = LastResult().error;
        }
        DrawActiveOverlay(LastResult(), state, target);
    };

    doTranslate();

    // Interactive overlay loop until user presses B / A or closes lid
    while (true) {
        if (WantsSleep()) break;
        Controller::Update();
        const u32 pressed = Controller::GetKeysPressed();
        const u32 held = Controller::GetKeysDown();

        if (pressed & (Key::B | Key::A)) {
            break;
        }
        if (pressed & Key::Y) {
            int next = (static_cast<int>(state.layout) + 1) % 3;
            state.layout = static_cast<tr::OverlayLayout>(next);
            Cfg().layout = state.layout;
            state.scrollLine = 0;
            SaveConfigToSd();
            DrawActiveOverlay(LastResult(), state, target);
            continue;
        }
        if (pressed & Key::X) {
            state.peekOriginal = !state.peekOriginal;
            DrawActiveOverlay(LastResult(), state, target);
            continue;
        }
        if (pressed & Key::R) {
            doTranslate();
            continue;
        }
        if (pressed & Key::L) {
            target = (target == CaptureTarget::Top) ? CaptureTarget::Bottom : CaptureTarget::Top;
            doTranslate();
            continue;
        }
        if ((pressed & (Key::DPadDown | Key::CPadDown)) ||
            ((held & (Key::DPadDown | Key::CPadDown)) && state.scrollLine < state.maxScrollLine)) {
            if (state.scrollLine < state.maxScrollLine) {
                state.scrollLine++;
                DrawActiveOverlay(LastResult(), state, target);
                Sleep(Milliseconds(90));
                continue;
            }
        }
        if ((pressed & (Key::DPadUp | Key::CPadUp)) ||
            ((held & (Key::DPadUp | Key::CPadUp)) && state.scrollLine > 0)) {
            if (state.scrollLine > 0) {
                state.scrollLine--;
                DrawActiveOverlay(LastResult(), state, target);
                Sleep(Milliseconds(90));
                continue;
            }
        }

        Sleep(Milliseconds(16));
    }

    // Restore clean game framebuffers before resuming gameplay
    if (g_topSnap) tr::blitRGB565(ToFbView(OSD::GetTopScreen()), g_topSnap, 100);
    if (g_botSnap) tr::blitRGB565(ToFbView(OSD::GetBottomScreen()), g_botSnap, 100);
    PresentScreens();

    if (!alreadyPaused) {
        Process::Play();
    }
    g_overlayActive = false;
}

// Safe VBlank OSD callback for optional Auto-Translate screen-change detection.
// Reads the live top framebuffer ONLY inside CTRPF's synchronized OSD callback.
static bool AutoTranslateOsdCallback(const Screen &screen) {
    if (!screen.IsTop || !Cfg().autoTranslate || g_overlayActive || g_autoTriggerPending) {
        return false;
    }
    const uint64_t now = osGetTime();
    if (now - g_lastAutoCheckMs < Cfg().autoIntervalMs) return false;
    g_lastAutoCheckMs = now;

    const uint64_t h = tr::hashFramebufferDialogue(ToFbView(screen));
    if (h != 0 && h != g_lastStableHash) {
        if (h == g_pendingHash) {
            g_pendingStableTicks++;
            if (g_pendingStableTicks >= 1) {
                g_lastStableHash = h;
                g_pendingStableTicks = 0;
                g_autoTriggerPending = true;
            }
        } else {
            g_pendingHash = h;
            g_pendingStableTicks = 0;
        }
    }
    return false;
}

// Per-frame background watcher running while the game plays
static void HotkeyWatcher() {
    if (g_overlayActive) return;

    // Trigger deferred capture requested from Settings Menu after menu closes cleanly
    if (g_pendingMenuCapture >= 0) {
        if (g_pendingMenuDelayFrames > 0) {
            g_pendingMenuDelayFrames--;
            return;
        }
        CaptureTarget target = static_cast<CaptureTarget>(g_pendingMenuCapture);
        g_pendingMenuCapture = -1;
        RunTranslationSession(target);
        return;
    }

    if (g_autoTriggerPending) {
        g_autoTriggerPending = false;
        RunTranslationSession(CaptureTarget::Top);
        return;
    }

    Controller::Update();
    const u32 held = Controller::GetKeysDown();
    const u32 pressed = Controller::GetKeysPressed();

    if (tr::comboTriggered(Cfg().hotkeyTop, held, pressed)) {
        RunTranslationSession(CaptureTarget::Top);
        return;
    }
    if (tr::comboTriggered(Cfg().hotkeyBottom, held, pressed)) {
        RunTranslationSession(CaptureTarget::Bottom);
        return;
    }
    if (tr::comboTriggered(Cfg().hotkeyBoth, held, pressed)) {
        RunTranslationSession(CaptureTarget::Both);
        return;
    }
    if (tr::comboTriggered(Cfg().hotkeyMenu, held, pressed)) {
        PluginMenu::ForceOpen();
        return;
    }
}

// ---------------------------------------------------------------------------
// CTRPF Settings Menu Actions (accessible in-game via Select or L+R+Start)
// ---------------------------------------------------------------------------

static void QueueMenuCapture(CaptureTarget target, const char *label) {
    g_pendingMenuCapture = static_cast<int>(target);
    g_pendingMenuDelayFrames = 4;  // let the game redraw cleanly after menu closes
    MessageBox("Translate " + std::string(label),
               "Press [B] to close the menu.\nYour game screen will be captured and translated automatically.")();
}

static void MenuTranslateTop(MenuEntry *) {
    QueueMenuCapture(CaptureTarget::Top, "Top Screen");
}

static void MenuTranslateBottom(MenuEntry *) {
    QueueMenuCapture(CaptureTarget::Bottom, "Bottom Screen");
}

static void MenuTranslateBoth(MenuEntry *) {
    QueueMenuCapture(CaptureTarget::Both, "Both Screens");
}

static void MenuToggleAuto(MenuEntry *) {
    Cfg().autoTranslate = !Cfg().autoTranslate;
    SaveConfigToSd();
    MessageBox("Auto-Translate",
               Cfg().autoTranslate
                   ? "Auto-Translate is now ON.\nThe plugin will translate whenever new dialogue appears."
                   : "Auto-Translate is now OFF.\nUse hotkeys (" + tr::formatHotkey(Cfg().hotkeyTop) + ") to translate.")();
}

static void MenuSelectMode(MenuEntry *) {
    Keyboard kb("Choose translation backend:", {
        "Cloud Relay (Recommended — Cloudflare / Docker)",
        "Direct Gemini API (Zero server, needs API key)",
    });
    int choice = kb.Open();
    if (choice == 0) {
        Cfg().mode = tr::TranslateMode::Relay;
        SaveConfigToSd();
    } else if (choice == 1) {
        Cfg().mode = tr::TranslateMode::GeminiDirect;
        SaveConfigToSd();
    }
}

static void MenuEditRelayUrl(MenuEntry *) {
    Keyboard kb("Enter Cloud Relay URL (e.g. https://your-worker.workers.dev/translate):");
    kb.SetMaxLength(220);
    std::string val;
    if (kb.Open(val, Cfg().relayUrl) == 0 && !val.empty()) {
        Cfg().relayUrl = val;
        SaveConfigToSd();
    }
}

static void MenuEditAuthToken(MenuEntry *) {
    Keyboard kb("Enter Relay Auth Token (leave empty if none):");
    kb.SetMaxLength(160);
    std::string val;
    if (kb.Open(val, Cfg().authToken) == 0) {
        Cfg().authToken = val;
        SaveConfigToSd();
    }
}

static void MenuEditGeminiKey(MenuEntry *) {
    Keyboard kb("Enter Google Gemini API Key (for Direct Gemini mode):");
    kb.SetMaxLength(160);
    std::string val;
    if (kb.Open(val, Cfg().apiKey) == 0) {
        Cfg().apiKey = val;
        SaveConfigToSd();
    }
}

static void MenuSelectLayout(MenuEntry *) {
    Keyboard kb("Choose default English overlay layout:", {
        "In-Place Boxes (over Japanese text)",
        "Bottom Subtitle Card (clean top screen)",
        "Full-Screen Reader (best for long RPG dialogue)",
    });
    int choice = kb.Open();
    if (choice >= 0 && choice <= 2) {
        Cfg().layout = static_cast<tr::OverlayLayout>(choice);
        SaveConfigToSd();
    }
}

static void MenuSelectHotkeys(MenuEntry *) {
    Keyboard kb("Choose hotkey preset:", {
        "Universal (Old & New 3DS): Top=L+R+Y, Bot=L+R+X, Both=L+R+A",
        "One-Handed: Top=L+Y, Bot=L+X, Both=L+A",
        "New 3DS XL Triggers: Top=ZL+ZR, Bot=ZL+X, Both=ZR+X",
    });
    int choice = kb.Open();
    if (choice == 0) {
        Cfg().hotkeyTop = tr::keys::L | tr::keys::R | tr::keys::Y;
        Cfg().hotkeyBottom = tr::keys::L | tr::keys::R | tr::keys::X;
        Cfg().hotkeyBoth = tr::keys::L | tr::keys::R | tr::keys::A;
        SaveConfigToSd();
    } else if (choice == 1) {
        Cfg().hotkeyTop = tr::keys::L | tr::keys::Y;
        Cfg().hotkeyBottom = tr::keys::L | tr::keys::X;
        Cfg().hotkeyBoth = tr::keys::L | tr::keys::A;
        SaveConfigToSd();
    } else if (choice == 2) {
        Cfg().hotkeyTop = tr::keys::ZL | tr::keys::ZR;
        Cfg().hotkeyBottom = tr::keys::ZL | tr::keys::X;
        Cfg().hotkeyBoth = tr::keys::ZR | tr::keys::X;
        SaveConfigToSd();
    }
}

static void MenuTestConnection(MenuEntry *) {
    if (!System::IsConnectedToInternet()) {
        MessageBox("Connection Test", "3DS Wi-Fi is NOT connected.\nTurn on wireless and connect first.")();
        return;
    }

    std::string healthUrl = Cfg().relayUrl;
    size_t trPos = healthUrl.rfind("/translate");
    if (trPos != std::string::npos) {
        healthUrl.replace(trPos, 10, "/health");
    }

    tr::HttpRequest req;
    req.method = "GET";
    req.url = (Cfg().mode == tr::TranslateMode::Relay)
                  ? healthUrl
                  : "https://generativelanguage.googleapis.com/";
    req.timeoutMs = 10000;
    req.tlsInsecure = Cfg().tlsInsecure;
    req.customCaPem = CustomCa();

    const uint64_t t0 = osGetTime();
    tr::HttpResponse resp = tr::httpExecute(req);
    const uint64_t dt = osGetTime() - t0;

    std::string msg = "URL: " + req.url + "\n";
    msg += "Time: " + std::to_string(dt) + " ms\n";
    if (resp.statusCode > 0) {
        msg += "HTTP Status: " + std::to_string(resp.statusCode) + "\n";
        if (!resp.body.empty()) {
            msg += "Reply: " + resp.body.substr(0, 140);
        }
    } else {
        msg += "Error: " + resp.error;
    }
    MessageBox("Connection Test", msg)();
}

static void MenuDiagnostics(MenuEntry *) {
    std::string info;
    info += "Console: " + std::string(System::IsNew3DS() ? "New 3DS / 2DS XL" : "Old 3DS / 2DS XL") + "\n";
    info += "Luma3DS >= 13.2: " + std::string(System::CfwIsLuma3DS(13, 2, 0) ? "Yes (OK)" : "No - Update Luma!") + "\n";
    info += "Wi-Fi Connected: " + std::string(System::IsConnectedToInternet() ? "Yes" : "No") + "\n";
    info += "Mode: " + std::string(Cfg().mode == tr::TranslateMode::Relay ? "Cloud Relay" : "Direct Gemini") + "\n";
    info += "Hotkeys: Top=" + tr::formatHotkey(Cfg().hotkeyTop) + " Bot=" + tr::formatHotkey(Cfg().hotkeyBottom) + "\n";
    info += "Title ID: " + CurrentTitleIdHex() + "\n";
    if (!LastError().empty()) {
        info += "Last Error: " + LastError().substr(0, 120);
    }
    MessageBox("Diagnostics", info)();
}

}  // namespace

void PatchProcess(FwkSettings &settings) {
    settings.AllowActionReplay = false;
    settings.AllowSearchEngine = false;
    settings.WaitTimeToBoot = Seconds(3);
}

int main(void) {
    PluginMenu *menu = new PluginMenu(
        "3DS Instant Translate", 1, 0, 0,
        "Instant in-game Japanese-to-English translator.\n"
        "Default hotkeys (Old & New 3DS XL):\n"
        "  L+R+Y : Translate Top Screen\n"
        "  L+R+X : Translate Bottom Screen\n"
        "  L+R+A : Translate Both Screens\n"
        "  Select / L+R+Start : Settings Menu");

    menu->SynchronizeWithFrame(true);
    menu->ShowWelcomeMessage(true);

    // Disable CTRPF's built-in screenshot shortcut so it never collides with game controls
    {
        bool *enabled = nullptr;
        u32 *hotkey = nullptr;
        PluginMenu::ScreenshotSettings(&enabled, &hotkey);
        if (enabled) *enabled = false;
    }

    // Reserve network & snapshot memory early while the plugin heap is completely unfragmented
    tr::netReserveBuffer();
    ReserveSnapshotBuffers();
    LoadConfigFromSd();

    *menu += new MenuEntry("Translate Top Screen Now", nullptr, MenuTranslateTop);
    *menu += new MenuEntry("Translate Bottom Screen Now", nullptr, MenuTranslateBottom);
    *menu += new MenuEntry("Translate Both Screens Now", nullptr, MenuTranslateBoth);
    *menu += new MenuEntry("Toggle Auto-Translate Mode", nullptr, MenuToggleAuto);

    auto *settingsFolder = new MenuFolder("Settings");
    *settingsFolder += new MenuEntry("Backend Mode (Cloud Relay / Direct Gemini)", nullptr, MenuSelectMode);
    *settingsFolder += new MenuEntry("Edit Cloud Relay URL", nullptr, MenuEditRelayUrl);
    *settingsFolder += new MenuEntry("Edit Relay Auth Token", nullptr, MenuEditAuthToken);
    *settingsFolder += new MenuEntry("Edit Gemini API Key (Direct Mode)", nullptr, MenuEditGeminiKey);
    *settingsFolder += new MenuEntry("Overlay Layout Style", nullptr, MenuSelectLayout);
    *settingsFolder += new MenuEntry("Hotkey Preset (Old / New 3DS XL)", nullptr, MenuSelectHotkeys);
    *settingsFolder += new MenuEntry("Test Wi-Fi & Relay Connection", nullptr, MenuTestConnection);
    *settingsFolder += new MenuEntry("System Diagnostics", nullptr, MenuDiagnostics);
    *menu += settingsFolder;

    OSD::Run(AutoTranslateOsdCallback);
    *menu += HotkeyWatcher;
    menu->Run();

    // Intentionally omit `delete menu` / `free()` on exit: Luma3DS reclaims the entire
    // plugin memory block safely when the game terminates.
    return 0;
}

}  // namespace CTRPluginFramework
