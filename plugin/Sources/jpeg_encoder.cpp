#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("O2")
#endif

#include "jpeg_encoder.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tr {

namespace {

// ITU-T T.81 Annex K standard luminance & chrominance quantization tables (natural order).
static const uint8_t kStdLumQuant[64] = {
    16, 11, 10, 16,  24,  40,  51,  61,
    12, 12, 14, 19,  26,  58,  60,  55,
    14, 13, 16, 24,  40,  57,  69,  56,
    14, 17, 22, 29,  51,  87,  80,  62,
    18, 22, 37, 56,  68, 109, 103,  77,
    24, 35, 55, 64,  81, 104, 113,  92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103,  99
};

static const uint8_t kStdChromQuant[64] = {
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99
};

// Zigzag index mapping: zigzag order i -> natural (row*8 + col) index.
static const uint8_t kZigZag[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

// Standard Annex K Huffman tables
static const uint8_t kDcLumBits[16] = {0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0};
static const uint8_t kDcLumVals[12] = {0,1,2,3,4,5,6,7,8,9,10,11};

static const uint8_t kDcChromBits[16] = {0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0};
static const uint8_t kDcChromVals[12] = {0,1,2,3,4,5,6,7,8,9,10,11};

static const uint8_t kAcLumBits[16] = {0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7d};
static const uint8_t kAcLumVals[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
    0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
    0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
    0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
    0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

static const uint8_t kAcChromBits[16] = {0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77};
static const uint8_t kAcChromVals[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
    0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
    0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
    0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
    0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
    0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
    0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
    0xf9,0xfa
};

struct HuffCode {
    uint16_t code;
    uint8_t bits;
};

void buildHuffTable(const uint8_t bits[16], const uint8_t *vals, HuffCode out[256]) {
    std::memset(out, 0, sizeof(HuffCode) * 256);
    uint16_t code = 0;
    int idx = 0;
    for (int len = 1; len <= 16; len++) {
        for (int i = 0; i < bits[len - 1]; i++) {
            uint8_t sym = vals[idx++];
            out[sym].code = code;
            out[sym].bits = static_cast<uint8_t>(len);
            code++;
        }
        code <<= 1;
    }
}

struct BitWriter {
    std::vector<uint8_t> &out;
    uint32_t bitBuf = 0;
    int bitCount = 0;

    void writeByte(uint8_t b) { out.push_back(b); }
    void writeU16(uint16_t v) {
        out.push_back(static_cast<uint8_t>(v >> 8));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    }

    void writeBits(uint32_t code, int count) {
        bitBuf = (bitBuf << count) | (code & ((1u << count) - 1u));
        bitCount += count;
        while (bitCount >= 8) {
            bitCount -= 8;
            uint8_t b = static_cast<uint8_t>((bitBuf >> bitCount) & 0xFF);
            out.push_back(b);
            if (b == 0xFF) out.push_back(0x00);  // JPEG entropy byte stuffing
        }
    }

    void flushBits() {
        if (bitCount > 0) {
            writeBits((1u << (8 - bitCount)) - 1u, 8 - bitCount);
        }
    }
};

// Precomputed orthonormal 8-point 1D DCT basis matrix C[u][x] = alpha(u) * cos((2x+1)*u*pi/16).
struct DctBasis {
    float c[8][8];
    DctBasis() {
        const float kPi = 3.14159265358979323846f;
        for (int u = 0; u < 8; u++) {
            float alpha = (u == 0) ? 0.35355339059f : 0.5f;  // 1/sqrt(8) vs sqrt(2/8)
            for (int x = 0; x < 8; x++) {
                c[u][x] = alpha * std::cos(((2.0f * x + 1.0f) * u * kPi) / 16.0f);
            }
        }
    }
};

const DctBasis &dctBasis() {
    static const DctBasis kBasis;
    return kBasis;
}

void fdct8x8(const float in[64], float out[64]) {
    const auto &B = dctBasis().c;
    float tmp[64];
    // Horizontal 1D DCT
    for (int y = 0; y < 8; y++) {
        const float *row = in + y * 8;
        for (int u = 0; u < 8; u++) {
            const float *bu = B[u];
            tmp[y * 8 + u] = row[0] * bu[0] + row[1] * bu[1] + row[2] * bu[2] + row[3] * bu[3] +
                             row[4] * bu[4] + row[5] * bu[5] + row[6] * bu[6] + row[7] * bu[7];
        }
    }
    // Vertical 1D DCT
    for (int u = 0; u < 8; u++) {
        for (int v = 0; v < 8; v++) {
            const float *bv = B[v];
            out[v * 8 + u] = tmp[0 * 8 + u] * bv[0] + tmp[1 * 8 + u] * bv[1] +
                             tmp[2 * 8 + u] * bv[2] + tmp[3 * 8 + u] * bv[3] +
                             tmp[4 * 8 + u] * bv[4] + tmp[5 * 8 + u] * bv[5] +
                             tmp[6 * 8 + u] * bv[6] + tmp[7 * 8 + u] * bv[7];
        }
    }
}

inline int bitCategory(int v) {
    int a = v < 0 ? -v : v;
    int bits = 0;
    while (a > 0) {
        bits++;
        a >>= 1;
    }
    return bits;
}

void encodeBlock(
    BitWriter &bw,
    const float samples[64],
    const float invQuant[64],
    const HuffCode dcTable[256],
    const HuffCode acTable[256],
    int &prevDc) {
    float dct[64];
    fdct8x8(samples, dct);

    int zz[64];
    for (int i = 0; i < 64; i++) {
        int naturalIdx = kZigZag[i];
        float q = dct[naturalIdx] * invQuant[naturalIdx];
        zz[i] = (q >= 0.0f) ? static_cast<int>(q + 0.5f) : static_cast<int>(q - 0.5f);
    }

    // DC coefficient (differential)
    int diff = zz[0] - prevDc;
    prevDc = zz[0];
    int cat = bitCategory(diff);
    bw.writeBits(dcTable[cat].code, dcTable[cat].bits);
    if (cat > 0) {
        uint32_t bits = static_cast<uint32_t>(diff < 0 ? (diff + (1 << cat) - 1) : diff);
        bw.writeBits(bits, cat);
    }

    // AC coefficients (run-length encoded)
    int lastNonZero = 63;
    while (lastNonZero > 0 && zz[lastNonZero] == 0) lastNonZero--;

    int zeroRun = 0;
    for (int i = 1; i <= lastNonZero; i++) {
        int val = zz[i];
        if (val == 0) {
            zeroRun++;
            if (zeroRun == 16) {
                // ZRL (16 zeros)
                bw.writeBits(acTable[0xF0].code, acTable[0xF0].bits);
                zeroRun = 0;
            }
        } else {
            int acCat = bitCategory(val);
            uint8_t sym = static_cast<uint8_t>((zeroRun << 4) | acCat);
            bw.writeBits(acTable[sym].code, acTable[sym].bits);
            uint32_t bits = static_cast<uint32_t>(val < 0 ? (val + (1 << acCat) - 1) : val);
            bw.writeBits(bits, acCat);
            zeroRun = 0;
        }
    }

    if (lastNonZero < 63) {
        // EOB (End of Block)
        bw.writeBits(acTable[0x00].code, acTable[0x00].bits);
    }
}

void writeDqt(BitWriter &bw, uint8_t tableId, const uint8_t qNatural[64]) {
    bw.writeByte(0xFF);
    bw.writeByte(0xDB);
    bw.writeU16(67);
    bw.writeByte(tableId);
    for (int i = 0; i < 64; i++) {
        bw.writeByte(qNatural[kZigZag[i]]);
    }
}

void writeDht(BitWriter &bw, uint8_t classAndId, const uint8_t bits[16], const uint8_t *vals, int valCount) {
    bw.writeByte(0xFF);
    bw.writeByte(0xC4);
    bw.writeU16(static_cast<uint16_t>(2 + 1 + 16 + valCount));
    bw.writeByte(classAndId);
    for (int i = 0; i < 16; i++) bw.writeByte(bits[i]);
    for (int i = 0; i < valCount; i++) bw.writeByte(vals[i]);
}

}  // namespace

bool encodeBaselineJpeg(
    int width,
    int height,
    int quality,
    const std::function<void(int y, uint8_t *rgbOut)> &rowProvider,
    std::vector<uint8_t> &jpegOut) {
    if (width <= 0 || height <= 0 || !rowProvider) return false;
    quality = std::max(1, std::min(100, quality));
    int scale = (quality < 50) ? (5000 / quality) : (200 - 2 * quality);

    uint8_t qLum[64], qChrom[64];
    float invQLum[64], invQChrom[64];
    for (int i = 0; i < 64; i++) {
        int ql = (kStdLumQuant[i] * scale + 50) / 100;
        int qc = (kStdChromQuant[i] * scale + 50) / 100;
        qLum[i] = static_cast<uint8_t>(std::max(1, std::min(255, ql)));
        qChrom[i] = static_cast<uint8_t>(std::max(1, std::min(255, qc)));
        invQLum[i] = 1.0f / static_cast<float>(qLum[i]);
        invQChrom[i] = 1.0f / static_cast<float>(qChrom[i]);
    }

    HuffCode dcLum[256], acLum[256], dcChrom[256], acChrom[256];
    buildHuffTable(kDcLumBits, kDcLumVals, dcLum);
    buildHuffTable(kAcLumBits, kAcLumVals, acLum);
    buildHuffTable(kDcChromBits, kDcChromVals, dcChrom);
    buildHuffTable(kAcChromBits, kAcChromVals, acChrom);

    jpegOut.clear();
    jpegOut.reserve(32768);
    BitWriter bw{jpegOut};

    // SOI
    bw.writeByte(0xFF);
    bw.writeByte(0xD8);

    // APP0 (JFIF 1.01)
    static const uint8_t kApp0[] = {
        0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00,
        0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
    };
    jpegOut.insert(jpegOut.end(), kApp0, kApp0 + sizeof(kApp0));

    // DQT
    writeDqt(bw, 0, qLum);
    writeDqt(bw, 1, qChrom);

    // SOF0 (Baseline DCT, YCbCr 4:4:4)
    bw.writeByte(0xFF);
    bw.writeByte(0xC0);
    bw.writeU16(17);
    bw.writeByte(8);
    bw.writeU16(static_cast<uint16_t>(height));
    bw.writeU16(static_cast<uint16_t>(width));
    bw.writeByte(3);
    bw.writeByte(1); bw.writeByte(0x11); bw.writeByte(0);  // Y
    bw.writeByte(2); bw.writeByte(0x11); bw.writeByte(1);  // Cb
    bw.writeByte(3); bw.writeByte(0x11); bw.writeByte(1);  // Cr

    // DHT
    writeDht(bw, 0x00, kDcLumBits, kDcLumVals, 12);
    writeDht(bw, 0x10, kAcLumBits, kAcLumVals, 162);
    writeDht(bw, 0x01, kDcChromBits, kDcChromVals, 12);
    writeDht(bw, 0x11, kAcChromBits, kAcChromVals, 162);

    // SOS
    bw.writeByte(0xFF);
    bw.writeByte(0xDA);
    bw.writeU16(12);
    bw.writeByte(3);
    bw.writeByte(1); bw.writeByte(0x00);
    bw.writeByte(2); bw.writeByte(0x11);
    bw.writeByte(3); bw.writeByte(0x11);
    bw.writeByte(0x00);
    bw.writeByte(0x3F);
    bw.writeByte(0x00);

    // Stream 8 scanlines at a time (~9.6 KB for 400px wide 3DS top screen!)
    std::vector<uint8_t> strip(static_cast<size_t>(width) * 8 * 3);
    int prevDcY = 0, prevDcCb = 0, prevDcCr = 0;

    for (int by = 0; by < height; by += 8) {
        int rowsInStrip = std::min(8, height - by);
        for (int r = 0; r < rowsInStrip; r++) {
            rowProvider(by + r, strip.data() + static_cast<size_t>(r) * width * 3);
        }
        // Pad edge rows if height isn't a multiple of 8
        for (int r = rowsInStrip; r < 8; r++) {
            std::memcpy(
                strip.data() + static_cast<size_t>(r) * width * 3,
                strip.data() + static_cast<size_t>(rowsInStrip - 1) * width * 3,
                static_cast<size_t>(width) * 3);
        }

        for (int bx = 0; bx < width; bx += 8) {
            float yBlk[64], cbBlk[64], crBlk[64];
            for (int r = 0; r < 8; r++) {
                const uint8_t *rowPtr = strip.data() + static_cast<size_t>(r) * width * 3;
                for (int c = 0; c < 8; c++) {
                    int pxX = std::min(bx + c, width - 1);
                    const uint8_t *px = rowPtr + pxX * 3;
                    float R = static_cast<float>(px[0]);
                    float G = static_cast<float>(px[1]);
                    float B = static_cast<float>(px[2]);
                    int idx = r * 8 + c;
                    yBlk[idx]  =  0.299000f * R + 0.587000f * G + 0.114000f * B - 128.0f;
                    cbBlk[idx] = -0.168736f * R - 0.331264f * G + 0.500000f * B;
                    crBlk[idx] =  0.500000f * R - 0.418688f * G - 0.081312f * B;
                }
            }
            encodeBlock(bw, yBlk, invQLum, dcLum, acLum, prevDcY);
            encodeBlock(bw, cbBlk, invQChrom, dcChrom, acChrom, prevDcCb);
            encodeBlock(bw, crBlk, invQChrom, dcChrom, acChrom, prevDcCr);
        }
    }

    bw.flushBits();

    // EOI
    bw.writeByte(0xFF);
    bw.writeByte(0xD9);
    return true;
}

}  // namespace tr
