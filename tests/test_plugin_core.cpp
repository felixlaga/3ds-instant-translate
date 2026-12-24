#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "base64.hpp"
#include "config.hpp"
#include "framebuffer.hpp"
#include "hotkeys.hpp"
#include "http_client.hpp"
#include "jpeg_encoder.hpp"
#include "overlay.hpp"
#include "protocol.hpp"
#include "text_wrap.hpp"

using namespace tr;

static int g_passed = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "FAIL at " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::exit(1);                                                                \
        }                                                                                \
        g_passed++;                                                                      \
    } while (0)

class MockCanvas final : public Canvas {
public:
    MockCanvas(int w, int h) : w_(w), h_(h) {}
    int width() const override { return w_; }
    int height() const override { return h_; }
    void fillRect(int x, int y, int w, int h, Rgb) override {
        CHECK(x >= 0 && y >= 0 && x + w <= w_ && y + h <= h_);
        rectCount++;
    }
    void strokeRect(int x, int y, int w, int h, Rgb) override {
        CHECK(x >= 0 && y >= 0 && x + w <= w_ && y + h <= h_);
        strokeCount++;
    }
    void drawText(int x, int y, const std::string &text, Rgb) override {
        CHECK(x >= 0 && y >= 0 && x < w_ && y < h_);
        drawnTexts.push_back(text);
    }
    float measureText(const std::string &text) const override {
        return static_cast<float>(text.size()) * 7.0f;
    }
    int lineHeight() const override { return 16; }

    int rectCount = 0;
    int strokeCount = 0;
    std::vector<std::string> drawnTexts;

private:
    int w_, h_;
};

static void testHotkeysAndConfig() {
    CHECK(formatHotkey(keys::DefaultTop) == "L+R+Y");
    CHECK(formatHotkey(keys::ZL | keys::ZR) == "ZL+ZR");
    CHECK(parseHotkey("l + r + x", 0) == (keys::L | keys::R | keys::X));
    CHECK(parseHotkey("off", keys::DefaultTop) == 0);

    CHECK(comboTriggered(keys::L | keys::R | keys::Y, keys::L | keys::R | keys::Y, keys::Y));
    CHECK(!comboTriggered(keys::L | keys::R | keys::Y, keys::L | keys::R, keys::R));
    CHECK(!comboTriggered(keys::L | keys::R | keys::Y, keys::L | keys::R | keys::Y, 0));

    Config cfg;
    cfg.mode = TranslateMode::GeminiDirect;
    cfg.apiKey = "AIzaTestKey123";
    cfg.relayUrl = "https://my-worker.workers.dev/translate";
    cfg.authToken = "secret-token";
    cfg.layout = OverlayLayout::SubtitleCard;
    cfg.autoTranslate = true;
    cfg.jpegQuality = 82;
    cfg.hotkeyTop = keys::L | keys::Y;

    std::string serialized = serializeConfig(cfg);
    Config reparsed = parseConfig(serialized);
    CHECK(reparsed.mode == TranslateMode::GeminiDirect);
    CHECK(reparsed.apiKey == "AIzaTestKey123");
    CHECK(reparsed.relayUrl == "https://my-worker.workers.dev/translate");
    CHECK(reparsed.authToken == "secret-token");
    CHECK(reparsed.layout == OverlayLayout::SubtitleCard);
    CHECK(reparsed.autoTranslate == true);
    CHECK(reparsed.jpegQuality == 82);
    CHECK(reparsed.hotkeyTop == (keys::L | keys::Y));

    std::string why;
    CHECK(isConfigured(reparsed, why));
    Config unconfigured;
    CHECK(!isConfigured(unconfigured, why));
    CHECK(!why.empty());
}

static void testFramebufferAllFormats() {
    const int W = 32, H = 16;
    const int formats[] = {FmtRGBA8, FmtBGR8, FmtRGB565, FmtRGB5A1, FmtRGBA4};
    const int bpps[] = {4, 3, 2, 2, 2};

    for (int f = 0; f < 5; f++) {
        const int bpp = bpps[f];
        const int stride = H * bpp + 8;  // include non-zero column padding to verify stride handling
        std::vector<uint8_t> raw(static_cast<size_t>(W) * stride, 0);
        FramebufferView fb{raw.data(), W, H, stride, bpp, formats[f]};

        // Populate known pattern in 3DS column-major bottom-to-top layout
        for (int x = 0; x < W; x++) {
            for (int y = 0; y < H; y++) {
                uint8_t r = static_cast<uint8_t>((x * 8) & 0xFF);
                uint8_t g = static_cast<uint8_t>((y * 16) & 0xFF);
                uint8_t b = static_cast<uint8_t>(((x + y) * 5) & 0xFF);
                uint8_t *dst = raw.data() + static_cast<size_t>(x) * stride + static_cast<size_t>(H - 1 - y) * bpp;
                encodeFramebufferPixel(r, g, b, formats[f], dst);
            }
        }

        uint8_t tol = (formats[f] == FmtRGBA4) ? 16 : (formats[f] >= FmtRGB565 ? 8 : 0);
        std::vector<uint8_t> row(W * 3);
        readFramebufferRowRGB(fb, 5, row.data());
        for (int x = 0; x < W; x++) {
            uint8_t er = static_cast<uint8_t>((x * 8) & 0xFF);
            uint8_t eg = static_cast<uint8_t>((5 * 16) & 0xFF);
            uint8_t eb = static_cast<uint8_t>(((x + 5) * 5) & 0xFF);
            CHECK(std::abs(int(row[x * 3 + 0]) - int(er)) <= tol);
            CHECK(std::abs(int(row[x * 3 + 1]) - int(eg)) <= tol);
            CHECK(std::abs(int(row[x * 3 + 2]) - int(eb)) <= tol);
        }

        // Capture RGB565 snapshot and blit back at 50% dimming
        std::vector<uint16_t> snap(W * H);
        captureRGB565(fb, snap.data());
        uint64_t h1 = hashFramebufferDialogue(fb);
        CHECK(h1 != 0);

        blitRGB565(fb, snap.data(), 50);
        uint8_t dr, dg, db;
        readFramebufferPixelRGB(fb, 20, 10, dr, dg, db);
        CHECK(dr <= 90 && dg <= 90);
    }
}

static void testJpegEncoderAndBase64() {
    CHECK(base64Encode(reinterpret_cast<const uint8_t *>(""), 0) == "");
    CHECK(base64Encode(reinterpret_cast<const uint8_t *>("f"), 1) == "Zg==");
    CHECK(base64Encode(reinterpret_cast<const uint8_t *>("fo"), 2) == "Zm8=");
    CHECK(base64Encode(reinterpret_cast<const uint8_t *>("foo"), 3) == "Zm9v");
    CHECK(base64Encode(reinterpret_cast<const uint8_t *>("foobar"), 6) == "Zm9vYmFy");

    // Build a realistic 400x240 3DS top screen framebuffer (BGR8 column-major)
    const int W = 400, H = 240, bpp = 3, stride = H * bpp;
    std::vector<uint8_t> raw(static_cast<size_t>(W) * stride, 0);
    FramebufferView fb{raw.data(), W, H, stride, bpp, FmtBGR8};

    for (int x = 0; x < W; x++) {
        for (int y = 0; y < H; y++) {
            uint8_t r = static_cast<uint8_t>((x * 255) / W);
            uint8_t g = static_cast<uint8_t>((y * 255) / H);
            uint8_t b = 120;
            // Draw simulated RPG dialogue box at bottom of screen
            if (x >= 16 && x < 384 && y >= 166 && y < 228) {
                r = 20; g = 28; b = 52;
                if (x >= 28 && x < 350 && (y == 184 || y == 185 || y == 202 || y == 203)) {
                    r = 250; g = 250; b = 250;
                }
            }
            uint8_t *dst = raw.data() + static_cast<size_t>(x) * stride + static_cast<size_t>(H - 1 - y) * bpp;
            encodeFramebufferPixel(r, g, b, FmtBGR8, dst);
        }
    }

    std::vector<uint8_t> jpeg;
    bool ok = encodeBaselineJpeg(
        W, H, 78,
        [&](int y, uint8_t *rgbOut) { readFramebufferRowRGB(fb, y, rgbOut); },
        jpeg);
    CHECK(ok);
    CHECK(jpeg.size() > 1500 && jpeg.size() < 45000);
    // Verify SOI and EOI markers
    CHECK(jpeg[0] == 0xFF && jpeg[1] == 0xD8);
    CHECK(jpeg[jpeg.size() - 2] == 0xFF && jpeg[jpeg.size() - 1] == 0xD9);

    // Save for external decoder verification (Python / macOS sips)
    FILE *fp = std::fopen("test_3ds_frame.jpg", "wb");
    CHECK(fp != nullptr);
    CHECK(std::fwrite(jpeg.data(), 1, jpeg.size(), fp) == jpeg.size());
    std::fclose(fp);
    std::cout << "  [info] Encoded 400x240 3DS JPEG size: " << jpeg.size() << " bytes\n";
}

static void testProtocolAndGemini() {
    std::string payload =
        "3DST1 OK\n"
        "META provider=gemini cached=1 ms=420\n"
        "BOX 12 164 376 68\n"
        "T Hello, brave traveler!\n"
        "T Welcome to the village.\n"
        "END\n"
        "BOX 999 999 500 500\n"
        "T Clamped box\n"
        "END\n"
        "SUMMARY\n"
        "Hello, brave traveler! Welcome to the village.\n"
        "END\n";

    TranslationResult r = parse3DST1(payload, 400, 240);
    CHECK(r.ok);
    CHECK(!r.empty);
    CHECK(r.provider == "gemini");
    CHECK(r.cached == true);
    CHECK(r.latencyMs == 420);
    CHECK(r.boxes.size() == 2);
    CHECK(r.boxes[0].x == 12 && r.boxes[0].y == 164 && r.boxes[0].w == 376 && r.boxes[0].h == 68);
    CHECK(r.boxes[0].text == "Hello, brave traveler!\nWelcome to the village.");
    CHECK(r.boxes[1].x <= 399 && r.boxes[1].y <= 239);
    CHECK(r.summary == "Hello, brave traveler! Welcome to the village.");

    TranslationResult emptyR = parse3DST1("3DST1 OK\nEMPTY\n", 400, 240);
    CHECK(emptyR.ok && emptyR.empty);

    TranslationResult errR = parse3DST1("3DST1 ERR Invalid API key\n", 400, 240);
    CHECK(!errR.ok && errR.error == "Invalid API key");

    // Gemini Direct request + response parsing
    const uint8_t fakeJpeg[] = {0xFF, 0xD8, 0xFF, 0xD9};
    std::string reqJson = buildGeminiDirectRequest(fakeJpeg, sizeof(fakeJpeg), 400, 240, "en", "0004000000123400");
    CHECK(reqJson.find("\"mimeType\":\"image/jpeg\"") != std::string::npos);
    CHECK(reqJson.find("/9j/2Q==") != std::string::npos);

    std::string geminiJson =
        "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":"
        "\"3DST1 OK\\nBOX 10 170 380 60\\nT \\u300CStart New Game\\u300D\\nEND\\nSUMMARY\\nStart New Game\\nEND\""
        "}]}}]}";
    TranslationResult gr = parseGeminiDirectResponse(geminiJson, 400, 240);
    CHECK(gr.ok);
    CHECK(gr.provider == "gemini-direct");
    CHECK(gr.boxes.size() == 1);
    CHECK(gr.boxes[0].text == "\"Start New Game\"");

    std::string geminiErr = "{\"error\":{\"code\":403,\"message\":\"API key not valid.\"}}";
    TranslationResult ger = parseGeminiDirectResponse(geminiErr, 400, 240);
    CHECK(!ger.ok && ger.error == "Gemini: API key not valid.");
}

static void testWrapAndOverlay() {
    auto measure = [](const std::string &s) { return static_cast<float>(s.size()) * 7.0f; };
    auto lines = wrapTextLines("Welcome hero to the ancient crystal cavern of destiny", 120.0f, measure);
    CHECK(lines.size() >= 3);
    for (const auto &ln : lines) CHECK(measure(ln) <= 120.0f);

    TranslationResult r;
    r.ok = true;
    r.provider = "gemini";
    r.latencyMs = 510;
    r.boxes.push_back(TranslatedBox{20, 170, 360, 56, "Press A to open the mysterious chest."});
    r.summary = "Press A to open the mysterious chest.";

    MockCanvas top(400, 240);
    MockCanvas bot(320, 240);
    OverlayState state;
    state.layout = OverlayLayout::InPlace;
    renderOverlayTop(top, r, state, true);
    renderOverlayBottom(bot, r, state, false);
    CHECK(top.rectCount > 0 && !top.drawnTexts.empty());
    CHECK(bot.rectCount > 0 && !bot.drawnTexts.empty());

    // Reader layout + busy card
    MockCanvas top2(400, 240);
    MockCanvas bot2(320, 240);
    state.layout = OverlayLayout::FullReader;
    renderOverlayTop(top2, r, state, true);
    renderBusyCard(bot2, "3DS Instant Translate", "Translating Top screen...");
    CHECK(!top2.drawnTexts.empty());
    CHECK(bot2.drawnTexts.size() == 3);
}

static void testHttpParsing() {
    ParsedUrl u1 = parseUrl("https://my-relay.workers.dev/translate?provider=gemini");
    CHECK(u1.valid && u1.isHttps && u1.host == "my-relay.workers.dev" && u1.port == 443);
    CHECK(u1.path == "/translate?provider=gemini");

    ParsedUrl u2 = parseUrl("http://192.168.1.50:8080/translate");
    CHECK(u2.valid && !u2.isHttps && u2.host == "192.168.1.50" && u2.port == 8080 && u2.path == "/translate");

    ParsedUrl bad = parseUrl("ftp://example.com");
    CHECK(!bad.valid);

    std::string decoded;
    CHECK(decodeChunkedBody("5\r\n3DST1\r\n4\r\n OK\n\r\n0\r\n\r\n", decoded));
    CHECK(decoded == "3DST1 OK\n");

    HttpResponse resp;
    CHECK(parseRawHttpResponse(
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Type: text/plain\r\n\r\n"
        "9\r\n3DST1 OK\n\r\n6\r\nEMPTY\n\r\n0\r\n\r\n",
        resp));
    CHECK(resp.ok && resp.statusCode == 200 && resp.body == "3DST1 OK\nEMPTY\n");
}

int main(int argc, char **argv) {
    testHotkeysAndConfig();
    testFramebufferAllFormats();
    testJpegEncoderAndBase64();
    testProtocolAndGemini();
    testWrapAndOverlay();
    testHttpParsing();

    // Optional live end-to-end HTTP test against a local relay URL passed as argv[1]
    if (argc >= 2) {
        FILE *fp = std::fopen("test_3ds_frame.jpg", "rb");
        CHECK(fp != nullptr);
        std::fseek(fp, 0, SEEK_END);
        long sz = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);
        std::vector<uint8_t> jpg(static_cast<size_t>(sz));
        CHECK(std::fread(jpg.data(), 1, jpg.size(), fp) == jpg.size());
        std::fclose(fp);

        HttpRequest req;
        req.method = "POST";
        req.url = argv[1];
        req.headers.push_back({"Content-Type", "image/jpeg"});
        req.headers.push_back({"X-3DS-Width", "400"});
        req.headers.push_back({"X-3DS-Height", "240"});
        req.headers.push_back({"Authorization", "Bearer test-secret"});
        req.body = jpg.data();
        req.bodyLen = jpg.size();

        HttpResponse resp = httpExecute(req);
        CHECK(resp.ok && resp.statusCode == 200);
        TranslationResult parsed = parse3DST1(resp.body, 400, 240);
        CHECK(parsed.ok);
        CHECK(parsed.boxes.size() == 1);
        CHECK(parsed.boxes[0].text == "Welcome to Hyrule!");
        std::cout << "  [info] Live C++ plugin -> Node relay E2E HTTP test PASSED!\n";
    }

    std::cout << "ALL " << g_passed << " C++ PLUGIN CORE ASSERTIONS PASSED!\n";
    return 0;
}
