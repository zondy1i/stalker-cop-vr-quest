#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace copvr_watch_oled {

constexpr uint32_t kSize = 512;

struct WatchState {
    uint32_t hour = 12;
    uint32_t minute = 0;
    bool blinkSlow = true;
    bool blinkFast = true;
    int hpPct = 100;
    int stamPct = 100;
    int radPct = 0;
    bool bleeding = false;
    bool hasWeapon = false;
    int ammoElapsed = 0;
    int ammoReserve = 0;
    int fireMode = 1; // -1=AUTO, 1=SEMI, 2..9=BURST
    int toolTag = 0;  // 0=SAFE, 1=KNIFE, 2=BOLT, 3=GRN, 4=BIN, 5=DET
    int litStep = 10; // 0..10

    bool operator==(const WatchState& o) const {
        return hour == o.hour && minute == o.minute && blinkSlow == o.blinkSlow &&
               blinkFast == o.blinkFast && hpPct == o.hpPct && stamPct == o.stamPct &&
               radPct == o.radPct && bleeding == o.bleeding && hasWeapon == o.hasWeapon &&
               ammoElapsed == o.ammoElapsed && ammoReserve == o.ammoReserve &&
               fireMode == o.fireMode && toolTag == o.toolTag && litStep == o.litStep;
    }
};

struct Rgba {
    uint8_t r, g, b, a;
};

// Own one cache per persistent canvas. An intervening ordinary render
// requires invalidate(). Keep the same bottom-up RGBA layout as the texture.
struct GlassCache {
    uint8_t background[kSize*kSize*4];
    WatchState previous{};
    bool valid{};
    void invalidate(){valid=false;}
};
class Canvas512 {
    // Stored bottom-up for OpenGL ES glTexSubImage2D (row 0 = bottom, row 511 = top)
    uint8_t buf_[kSize * kSize * 4]{};

    static inline uint8_t clampU8(float v) {
        return static_cast<uint8_t>(std::clamp(v, 0.f, 255.f));
    }

    static inline float smoothstep(float e0, float e1, float x) {
        float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f);
        return t * t * (3.f - 2.f * t);
    }

    inline void blendPx(int x, int y, uint8_t r, uint8_t g, uint8_t b, float alpha) {
        if (x < 0 || x >= int(kSize) || y < 0 || y >= int(kSize) || alpha <= 0.002f) return;
        const int glY = int(kSize) - 1 - y;
        uint8_t* p = &buf_[(glY * int(kSize) + x) * 4];
        if (p[3] == 0) return; // Keep outside octagonal bezel mask strictly transparent
        const float a = std::clamp(alpha, 0.f, 1.f);
        const float inv = 1.f - a;
        p[0] = clampU8(p[0] * inv + r * a);
        p[1] = clampU8(p[1] * inv + g * a);
        p[2] = clampU8(p[2] * inv + b * a);
    }

    inline void addGlowPx(int x, int y, uint8_t r, uint8_t g, uint8_t b, float alpha) {
        // Even the largest additive channel is below 255/256 here.
        // Conversion to uint8_t truncates each channel back to its input.
        if (alpha < 1.f / 256.f) return;
        if (x < 0 || x >= int(kSize) || y < 0 || y >= int(kSize)) return;
        const int glY = int(kSize) - 1 - y;
        uint8_t* p = &buf_[(glY * int(kSize) + x) * 4];
        if (p[3] == 0) return;
        const float a = std::clamp(alpha, 0.f, 1.f);
        p[0] = clampU8(p[0] + r * a);
        p[1] = clampU8(p[1] + g * a);
        p[2] = clampU8(p[2] + b * a);
    }

public:
    const uint8_t* data() const { return buf_; }

    // Fill octagonal OLED glass background with warm amber radial backlight, subtle scanlines & glass sheen
    void clearGlass(float lit, bool regions = false) {
        // Chamfered octagon in [0..512] matching watch bezel opening (cut ~ 60px)
        const float half = 254.f;
        const float cut = 58.f;
        const float diagLimit = half * 2.f - cut;

        for (int y = 0; y < int(kSize); ++y) {
            const float dy = fabsf(y - 255.5f);
            const float scan = (y & 3) == 0 ? 0.90f : 1.0f;
            const int glY = int(kSize) - 1 - y;
            uint8_t* row = &buf_[glY * int(kSize) * 4];
            // The central span is opaque and has neither rim nor sheen.
            // Both edge distances >= 16 and their sum >= 82 imply
            // dEdge <= -14.5. Start beyond x*.65 + y*.85 == 165.
            const int nearY = std::min(y, glY);
            const int border = std::max(16, 82 - nearY);
            const int start = regions && nearY >= 16 && lit >= 0.f && lit <= 1.f ?
                std::max(border, 1 + int((166.f - y * .85f) / .65f)) : -1;
            for (int x = 0; x < int(kSize); ++x) {
                if (x == start) {
                    for (; x < int(kSize) - border; ++x) {
                        const float dx = fabsf(x - 255.5f);
                        const float r2 = (dx * dx + dy * dy) / (256.f * 256.f);
                        const float vig = std::max(0.25f, 1.f - r2 * 0.62f);
                        row[x * 4 + 0] = uint8_t((14.f + 28.f * lit * vig) * scan);
                        row[x * 4 + 1] = uint8_t((9.f  + 18.f * lit * vig) * scan);
                        row[x * 4 + 2] = uint8_t((3.f  + 5.f  * lit * vig) * scan);
                        row[x * 4 + 3] = 255;
                    }
                }
                const float dx = fabsf(x - 255.5f);
                const float dEdge = std::max(std::max(dx - half, dy - half), (dx + dy - diagLimit) * 0.7071f);
                if (dEdge > 1.5f) {
                    row[x * 4 + 0] = 0;
                    row[x * 4 + 1] = 0;
                    row[x * 4 + 2] = 0;
                    row[x * 4 + 3] = 0;
                    continue;
                }
                const float maskA = 1.f - smoothstep(-1.2f, 1.2f, dEdge);

                // Warm amber radial backlight glow from center
                const float r2 = (dx * dx + dy * dy) / (256.f * 256.f);
                const float vig = std::max(0.25f, 1.f - r2 * 0.62f);

                float bgR = (14.f + 28.f * lit * vig) * scan;
                float bgG = (9.f  + 18.f * lit * vig) * scan;
                float bgB = (3.f  + 5.f  * lit * vig) * scan;

                // Subtle diagonal glass anti-reflective sheen near top-left
                const float sheenPos = (x * 0.65f + y * 0.85f);
                if (sheenPos > 85.f && sheenPos < 165.f) {
                    const float s = 1.f - fabsf(sheenPos - 125.f) / 40.f;
                    const float gAdd = s * s * (5.f + 4.f * lit);
                    bgR += gAdd * 1.1f;
                    bgG += gAdd * 0.9f;
                    bgB += gAdd * 0.6f;
                }

                // Subtle inner octagonal amber rim line
                const float rim = 1.f - smoothstep(0.f, 3.5f, fabsf(dEdge + 11.f));
                if (rim > 0.01f) {
                    const float ra = rim * (0.28f + 0.36f * lit);
                    bgR = bgR * (1.f - ra) + 255.f * ra;
                    bgG = bgG * (1.f - ra) + 182.f * ra;
                    bgB = bgB * (1.f - ra) + 64.f  * ra;
                }

                row[x * 4 + 0] = clampU8(bgR);
                row[x * 4 + 1] = clampU8(bgG);
                row[x * 4 + 2] = clampU8(bgB);
                row[x * 4 + 3] = clampU8(maskA * 255.f);
            }
        }
    }

    // Smooth anti-aliased rounded rectangle with optional soft OLED bloom
    void fillRoundRect(float x0, float y0, float x1, float y1, float rad, Rgba col, float glow = 0.f) {
        const float cx = (x0 + x1) * 0.5f;
        const float cy = (y0 + y1) * 0.5f;
        const float hx = std::max(0.5f, (x1 - x0) * 0.5f - rad);
        const float hy = std::max(0.5f, (y1 - y0) * 0.5f - rad);
        // On an unclamped rounded rectangle, omitted samples are at least
        // pad away from its edge. Their additive alpha is <= 1/289,
        // too small to advance any uint8_t channel after truncation.
        float pad = glow > 0.01f ? 9.f : 2.f;
        if (glow > 0.01f && glow <= .25f && hx > .5f && hy > .5f)
            pad = 8.5f - .5f / std::sqrt(glow);
        const int ix0 = std::max(0, int(std::floor(x0 - pad)));
        const int iy0 = std::max(0, int(std::floor(y0 - pad)));
        const int ix1 = std::min(int(kSize) - 1, int(std::ceil(x1 + pad)));
        const int iy1 = std::min(int(kSize) - 1, int(std::ceil(y1 + pad)));
        const float baseA = col.a / 255.f;

        for (int y = iy0; y <= iy1; ++y) {
            const float qy = std::max(0.f, fabsf(y + 0.5f - cy) - hy);
            for (int x = ix0; x <= ix1; ++x) {
                const float qx = std::max(0.f, fabsf(x + 0.5f - cx) - hx);
                const float d = std::sqrt(qx * qx + qy * qy) - rad;
                if (d < 1.2f) {
                    const float cov = 1.f - smoothstep(-0.9f, 0.9f, d);
                    blendPx(x, y, col.r, col.g, col.b, cov * baseA);
                } else if (glow > 0.01f && d < 8.5f) {
                    const float g = (1.f - d / 8.5f);
                    addGlowPx(x, y, col.r, col.g, col.b, g * g * glow * baseA);
                }
            }
        }
    }

    void strokeRoundRect(float x0, float y0, float x1, float y1, float rad, float thick, Rgba col) {
        const float cx = (x0 + x1) * 0.5f;
        const float cy = (y0 + y1) * 0.5f;
        const float hx = std::max(0.5f, (x1 - x0) * 0.5f - rad);
        const float hy = std::max(0.5f, (y1 - y0) * 0.5f - rad);
        const float ht = thick * 0.5f;
        const int ix0 = std::max(0, int(std::floor(x0 - ht - 2.f)));
        const int iy0 = std::max(0, int(std::floor(y0 - ht - 2.f)));
        const int ix1 = std::min(int(kSize) - 1, int(std::ceil(x1 + ht + 2.f)));
        const int iy1 = std::min(int(kSize) - 1, int(std::ceil(y1 + ht + 2.f)));
        const float baseA = col.a / 255.f;
        for (int y = iy0; y <= iy1; ++y) {
            const float qy = std::max(0.f, fabsf(y + 0.5f - cy) - hy);
            for (int x = ix0; x <= ix1; ++x) {
                const float qx = std::max(0.f, fabsf(x + 0.5f - cx) - hx);
                const float d = fabsf(std::sqrt(qx * qx + qy * qy) - rad) - ht;
                if (d < 1.2f) {
                    const float cov = 1.f - smoothstep(-0.9f, 0.9f, d);
                    blendPx(x, y, col.r, col.g, col.b, cov * baseA);
                }
            }
        }
    }

    // Classic Casio hexagonal chamfered 7-segment bar (horizontal or vertical) with OLED bloom
    void drawSegHex(float cx, float cy, float len, float thick, bool horiz, Rgba col, float glow) {
        const float hl = len * 0.5f;
        const float ht = thick * 0.5f;
        const float pad = glow > 0.01f ? 9.f : 2.f;
        const float bx = horiz ? hl : ht;
        const float by = horiz ? ht : hl;
        const int ix0 = std::max(0, int(std::floor(cx - bx - pad)));
        const int iy0 = std::max(0, int(std::floor(cy - by - pad)));
        const int ix1 = std::min(int(kSize) - 1, int(std::ceil(cx + bx + pad)));
        const int iy1 = std::min(int(kSize) - 1, int(std::ceil(cy + by + pad)));
        const float baseA = col.a / 255.f;

        for (int y = iy0; y <= iy1; ++y) {
            const float dy = fabsf(y + 0.5f - cy);
            for (int x = ix0; x <= ix1; ++x) {
                const float dx = fabsf(x + 0.5f - cx);
                const float u = horiz ? dx : dy; // along segment
                const float v = horiz ? dy : dx; // across segment
                // Hexagonal Casio chamfered ends: |v| <= ht AND |u| + |v| <= hl
                const float d = std::max(v - ht, (u + v - hl) * 0.7071f);
                if (d < 1.2f) {
                    const float cov = 1.f - smoothstep(-0.85f, 0.85f, d);
                    blendPx(x, y, col.r, col.g, col.b, cov * baseA);
                } else if (glow > 0.01f && d < 8.5f) {
                    const float g = 1.f - d / 8.5f;
                    addGlowPx(x, y, col.r, col.g, col.b, g * g * glow * baseA);
                }
            }
        }
    }

    void drawDigit7(float x, float y, float w, float h, char ch, Rgba litCol, Rgba ghostCol, float glow = 0.24f, float thickRatio = 0.19f) {
        uint8_t mask = 0;
        switch (ch) {
            case '0': mask = 0x3F; break;
            case '1': mask = 0x06; break;
            case '2': mask = 0x5B; break;
            case '3': mask = 0x4F; break;
            case '4': mask = 0x66; break;
            case '5': mask = 0x6D; break;
            case '6': mask = 0x7D; break;
            case '7': mask = 0x07; break;
            case '8': mask = 0x7F; break;
            case '9': mask = 0x6F; break;
            case '-': mask = 0x40; break;
            default: mask = 0; break;
        }
        const float t = std::max(4.f, w * thickRatio);
        const float gap = t * 0.24f;
        const float hLen = w - t - gap;
        const float vLen = h * 0.5f - t * 0.85f - gap;
        const float xL = x + t * 0.5f;
        const float xR = x + w - t * 0.5f;
        const float xM = x + w * 0.5f;
        const float yT = y + t * 0.5f;
        const float yM = y + h * 0.5f;
        const float yB = y + h - t * 0.5f;
        const float yTopMid = y + h * 0.25f + t * 0.12f;
        const float yBotMid = y + h * 0.75f - t * 0.12f;

        auto seg = [&](int bit, float cx, float cy, float len, bool horiz) {
            if (mask & (1u << bit)) {
                drawSegHex(cx, cy, len, t, horiz, litCol, glow);
            } else if (ghostCol.a > 0) {
                drawSegHex(cx, cy, len, t, horiz, ghostCol, 0.f);
            }
        };
        seg(0, xM, yT,      hLen, true);  // a
        seg(1, xR, yTopMid, vLen, false); // b
        seg(2, xR, yBotMid, vLen, false); // c
        seg(3, xM, yB,      hLen, true);  // d
        seg(4, xL, yBotMid, vLen, false); // e
        seg(5, xL, yTopMid, vLen, false); // f
        seg(6, xM, yM,      hLen, true);  // g
    }

    // Crisp anti-aliased 5x7 dot-matrix / tactical uppercase font for labels (AUTO, SEMI, BURST, RAD, BLD, HP, ST, etc.)
    void drawLabel5x7(float x, float y, float scale, const char* text, Rgba col, float glow = 0.10f) {
        auto glyphRow = [](char c, int row) -> uint8_t {
            switch (c) {
                case 'A': { static const uint8_t g[7]={0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}; return g[row]; }
                case 'B': { static const uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; return g[row]; }
                case 'C': { static const uint8_t g[7]={0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; return g[row]; }
                case 'D': { static const uint8_t g[7]={0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}; return g[row]; }
                case 'E': { static const uint8_t g[7]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}; return g[row]; }
                case 'F': { static const uint8_t g[7]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}; return g[row]; }
                case 'G': { static const uint8_t g[7]={0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}; return g[row]; }
                case 'H': { static const uint8_t g[7]={0x11,0x11,0x11,0x1F,0x11,0x11,0x11}; return g[row]; }
                case 'I': { static const uint8_t g[7]={0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}; return g[row]; }
                case 'K': { static const uint8_t g[7]={0x11,0x12,0x14,0x18,0x14,0x12,0x11}; return g[row]; }
                case 'L': { static const uint8_t g[7]={0x10,0x10,0x10,0x10,0x10,0x10,0x1F}; return g[row]; }
                case 'M': { static const uint8_t g[7]={0x11,0x1B,0x15,0x15,0x11,0x11,0x11}; return g[row]; }
                case 'N': { static const uint8_t g[7]={0x11,0x19,0x15,0x13,0x11,0x11,0x11}; return g[row]; }
                case 'O': { static const uint8_t g[7]={0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; return g[row]; }
                case 'P': { static const uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}; return g[row]; }
                case 'R': { static const uint8_t g[7]={0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}; return g[row]; }
                case 'S': { static const uint8_t g[7]={0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; return g[row]; }
                case 'T': { static const uint8_t g[7]={0x1F,0x04,0x04,0x04,0x04,0x04,0x04}; return g[row]; }
                case 'U': { static const uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x11,0x0E}; return g[row]; }
                case 'V': { static const uint8_t g[7]={0x11,0x11,0x11,0x11,0x11,0x0A,0x04}; return g[row]; }
                case 'Z': { static const uint8_t g[7]={0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}; return g[row]; }
                case '0': { static const uint8_t g[7]={0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}; return g[row]; }
                case '1': { static const uint8_t g[7]={0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}; return g[row]; }
                case '2': { static const uint8_t g[7]={0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}; return g[row]; }
                case '3': { static const uint8_t g[7]={0x0E,0x11,0x01,0x06,0x01,0x11,0x0E}; return g[row]; }
                case '4': { static const uint8_t g[7]={0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}; return g[row]; }
                case '5': { static const uint8_t g[7]={0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}; return g[row]; }
                case '6': { static const uint8_t g[7]={0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}; return g[row]; }
                case '7': { static const uint8_t g[7]={0x1F,0x01,0x02,0x04,0x08,0x08,0x08}; return g[row]; }
                case '8': { static const uint8_t g[7]={0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}; return g[row]; }
                case '9': { static const uint8_t g[7]={0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}; return g[row]; }
                case '%': { static const uint8_t g[7]={0x18,0x19,0x02,0x04,0x08,0x13,0x03}; return g[row]; }
                case '/': { static const uint8_t g[7]={0x01,0x02,0x02,0x04,0x08,0x08,0x10}; return g[row]; }
                case '-': { static const uint8_t g[7]={0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; return g[row]; }
                default: return 0;
            }
        };
        float cx = x;
        for (const char* p = text; *p; ++p) {
            if (*p == ' ') { cx += scale * 3.5f; continue; }
            for (int r = 0; r < 7; ++r) {
                uint8_t bits = glyphRow(*p, r);
                for (int c = 0; c < 5; ++c) {
                    if (bits & (1u << (4 - c))) {
                        const float px = cx + c * scale;
                        const float py = y + r * scale;
                        fillRoundRect(px, py, px + scale * 0.94f, py + scale * 0.94f, scale * 0.18f, col, glow);
                    }
                }
            }
            cx += scale * 6.2f;
        }
    }

    // Crisp Radiation Trefoil Icon (SDF)
    void drawRadIcon(float cx, float cy, float radius, Rgba col) {
        const int ix0 = std::max(0, int(std::floor(cx - radius - 2.f)));
        const int iy0 = std::max(0, int(std::floor(cy - radius - 2.f)));
        const int ix1 = std::min(int(kSize) - 1, int(std::ceil(cx + radius + 2.f)));
        const int iy1 = std::min(int(kSize) - 1, int(std::ceil(cy + radius + 2.f)));
        const float baseA = col.a / 255.f;
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                const float dx = x + 0.5f - cx;
                const float dy = y + 0.5f - cy;
                const float dist = std::sqrt(dx * dx + dy * dy);
                if (dist > radius + 1.5f) continue;
                float cov = 0.f;
                // Center dot
                if (dist < radius * 0.28f) {
                    cov = 1.f - smoothstep(radius * 0.18f, radius * 0.28f, dist);
                } else if (dist > radius * 0.34f && dist < radius + 1.f) {
                    // Three 60-degree blades at -30, 90, 210 deg
                    float ang = std::atan2(dy, dx); // [-pi..pi]
                    if (ang < 0.f) ang += 6.2831853f;
                    const float sector = fmodf(ang + 0.5235987f, 2.0943951f); // 120 deg repeat
                    const float inBlade = smoothstep(0.06f, 0.14f, sector) * (1.f - smoothstep(0.92f, 1.00f, sector));
                    const float inRing = smoothstep(radius * 0.34f, radius * 0.42f, dist) * (1.f - smoothstep(radius - 1.f, radius + 0.8f, dist));
                    cov = inBlade * inRing;
                }
                if (cov > 0.01f) blendPx(x, y, col.r, col.g, col.b, cov * baseA);
            }
        }
    }

    // Crisp Blood Drop Icon (SDF)
    void drawDropIcon(float cx, float cy, float r, Rgba col) {
        const int ix0 = std::max(0, int(std::floor(cx - r - 2.f)));
        const int iy0 = std::max(0, int(std::floor(cy - r * 1.5f - 2.f)));
        const int ix1 = std::min(int(kSize) - 1, int(std::ceil(cx + r + 2.f)));
        const int iy1 = std::min(int(kSize) - 1, int(std::ceil(cy + r + 2.f)));
        const float baseA = col.a / 255.f;
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                const float dx = x + 0.5f - cx;
                const float dy = y + 0.5f - (cy + r * 0.2f);
                // Bottom circle + upper tapered teardrop
                float d = 1e9f;
                if (dy >= 0.f) {
                    d = std::sqrt(dx * dx + dy * dy) - r * 0.72f;
                } else {
                    const float h = r * 1.35f;
                    const float t = std::clamp(-dy / h, 0.f, 1.f);
                    const float halfW = r * 0.72f * (1.f - t * 0.92f);
                    d = std::max(fabsf(dx) - halfW, -dy - h);
                }
                if (d < 1.2f) {
                    blendPx(x, y, col.r, col.g, col.b, (1.f - smoothstep(-0.9f, 0.9f, d)) * baseA);
                }
            }
        }
    }

    // Render complete Zone Amber ("Янтарь Зоны") Casio tactical OLED layout at 512x512
    void render(const WatchState& st, GlassCache* cache=nullptr) {
        const bool all=!cache || !cache->valid || cache->previous.litStep!=st.litStep;
        const WatchState& prev=cache?cache->previous:st;
        const bool blink=prev.blinkFast!=st.blinkFast;
        const bool time=all || prev.hour!=st.hour || prev.minute!=st.minute || prev.blinkSlow!=st.blinkSlow;
        const bool status=all || prev.bleeding!=st.bleeding || prev.radPct!=st.radPct ||
            (blink && (st.bleeding || st.radPct>=35));
        const bool hp=all || prev.hpPct!=st.hpPct || (blink && st.hpPct<=25);
        const bool stamina=all || prev.stamPct!=st.stamPct || (blink && st.stamPct<=18);
        const bool bottom=all || prev.hasWeapon!=st.hasWeapon || prev.ammoElapsed!=st.ammoElapsed ||
            prev.ammoReserve!=st.ammoReserve || prev.fireMode!=st.fireMode || prev.toolTag!=st.toolTag ||
            (blink && st.hasWeapon && st.ammoElapsed<=5);
        // Regions include the 9-pixel bloom margin. Restore the unblended
        // background before reusing the original primitives, in original order.
        auto restore=[&](int x,int y,int endX,int endY){
            if(all)return;
            for(int j=y;j<endY;++j){
                const size_t i=((kSize-1-j)*kSize+x)*4;
                std::memcpy(buf_+i,cache->background+i,(endX-x)*4);
            }
        };
        const float lit = std::clamp(st.litStep / 10.f, 0.f, 1.f);
        if(all)clearGlass(lit, cache != nullptr);

        auto amb = [&](float r, float g, float b, uint8_t a = 255) -> Rgba {
            const float gain = 0.62f + 0.38f * lit;
            return {clampU8(r * gain), clampU8(g * gain), clampU8(b * gain), a};
        };

        const Rgba brightAmb = amb(255.f, 212.f, 108.f);
        const Rgba mainAmb   = amb(255.f, 184.f, 64.f);
        const Rgba softAmb   = amb(228.f, 156.f, 52.f);
        const Rgba stamAmb   = amb(244.f, 178.f, 66.f);
        const Rgba divCol    = amb(255.f, 180.f, 60.f, uint8_t(75 + 75 * lit));
        const Rgba ghostSeg  = {255, 174, 52, uint8_t(24 + 16 * lit)};
        const Rgba dangerRed = st.blinkFast ? Rgba{255, 62, 46, 255} : Rgba{155, 32, 24, 235};
        const Rgba alertBg   = {180, 26, 18, 175};

        if(all){
        // Horizontal tactical divider lines
        fillRoundRect(46.f, 152.f, 466.f, 156.f, 1.5f, divCol);
        fillRoundRect(46.f, 304.f, 466.f, 308.f, 1.5f, divCol);

        // =====================================================================
        // 1. TOP HEADER (y = 48..142): Game Time HH:MM + RAD/BLEED Badge
        // =====================================================================
        if(cache)std::memcpy(cache->background,buf_,sizeof buf_);
        }
        if(time){
        restore(0,0,256,160);
        drawLabel5x7(58.f, 46.f, 2.5f, "ZONE TIME", softAmb, 0.05f);

        const int h0 = int((st.hour % 24) / 10);
        const int h1 = int((st.hour % 24) % 10);
        const int m0 = int((st.minute % 60) / 10);
        const int m1 = int((st.minute % 60) % 10);
        const float ty = 72.f, tw = 36.f, th = 64.f;
        drawDigit7(56.f,  ty, tw, th, char('0' + h0), brightAmb, ghostSeg, 0.22f);
        drawDigit7(100.f, ty, tw, th, char('0' + h1), brightAmb, ghostSeg, 0.22f);
        // Blinking colon
        const Rgba colCol = st.blinkSlow ? brightAmb : ghostSeg;
        fillRoundRect(145.f, ty + 15.f, 154.f, ty + 24.f, 3.f, colCol, st.blinkSlow ? 0.20f : 0.f);
        fillRoundRect(145.f, ty + 40.f, 154.f, ty + 49.f, 3.f, colCol, st.blinkSlow ? 0.20f : 0.f);
        drawDigit7(164.f, ty, tw, th, char('0' + m0), brightAmb, ghostSeg, 0.22f);
        drawDigit7(208.f, ty, tw, th, char('0' + m1), brightAmb, ghostSeg, 0.22f);

        }
        if(status){
        restore(256,0,512,160);
        // Top-right: Bleeding OR Radiation
        if (st.bleeding) {
            if (st.blinkFast) {
                fillRoundRect(274.f, 64.f, 456.f, 136.f, 10.f, alertBg, 0.22f);
            }
            strokeRoundRect(274.f, 64.f, 456.f, 136.f, 10.f, 3.f, dangerRed);
            drawDropIcon(304.f, 100.f, 18.f, st.blinkFast ? Rgba{255, 232, 220, 255} : dangerRed);
            drawLabel5x7(334.f, 88.f, 3.8f, "BLD!", st.blinkFast ? Rgba{255, 238, 224, 255} : dangerRed, 0.16f);
        } else {
            const bool highRad = st.radPct >= 35;
            const Rgba radCol = highRad ? dangerRed : (st.radPct > 0 ? mainAmb : softAmb);
            if (highRad && st.blinkFast) {
                fillRoundRect(274.f, 64.f, 456.f, 136.f, 10.f, {160, 24, 18, 130}, 0.18f);
            }
            drawLabel5x7(316.f, 46.f, 2.5f, "RADIATION", radCol, 0.05f);
            drawRadIcon(298.f, 104.f, 21.f, radCol);
            char radTxt[8];
            std::snprintf(radTxt, sizeof(radTxt), "%02d", std::clamp(st.radPct, 0, 99));
            drawDigit7(330.f, 74.f, 32.f, 58.f, radTxt[0], radCol, ghostSeg, highRad ? 0.28f : 0.18f);
            drawDigit7(370.f, 74.f, 32.f, 58.f, radTxt[1], radCol, ghostSeg, highRad ? 0.28f : 0.18f);
            drawLabel5x7(412.f, 94.f, 4.0f, "%", radCol, 0.10f);
        }

        // =====================================================================
        // 2. MIDDLE VITALS (y = 166..292): 14-Seg HP Bar + 14-Seg Stamina Bar
        // =====================================================================
        }
        constexpr int kSegs = 14;
        const float barX = 104.f, barW = 248.f;
        const float step = barW / float(kSegs);
        const float segW = step * 0.72f;
        if(hp){
        restore(0,160,512,231);
        const bool lowHp = st.hpPct <= 25;
        const Rgba hpCol = lowHp ? dangerRed : mainAmb;

        // Medical '+' Cross Icon
        fillRoundRect(52.f, 190.f, 88.f, 204.f, 3.f, hpCol, 0.18f);
        fillRoundRect(63.f, 179.f, 77.f, 215.f, 3.f, hpCol, 0.18f);

        // 14-Segment HP Bar
        const int hpLit = std::clamp(int(std::ceil(st.hpPct * 0.01f * kSegs - 0.01f)), 0, kSegs);
        for (int s = 0; s < kSegs; ++s) {
            const float sx = barX + s * step;
            fillRoundRect(sx, 176.f, sx + segW, 218.f, 3.f, s < hpLit ? hpCol : ghostSeg, s < hpLit ? 0.16f : 0.f);
        }

        // Numeric HP (3 digits)
        char hpTxt[8];
        std::snprintf(hpTxt, sizeof(hpTxt), "%3d", std::clamp(st.hpPct, 0, 100));
        for (int i = 0; i < 3; ++i) {
            if (hpTxt[i] != ' ') {
                drawDigit7(366.f + i * 31.f, 174.f, 25.f, 46.f, hpTxt[i], hpCol, ghostSeg, lowHp ? 0.28f : 0.16f);
            }
        }

        }
        if(stamina){
        restore(0,231,512,310);
        // Stamina Row (y = 238..286)
        const Rgba stCol = (st.stamPct <= 18 && !st.blinkFast) ? softAmb : stamAmb;
        drawLabel5x7(52.f, 250.f, 3.4f, "ST", stCol, 0.10f);

        const int stLit = std::clamp(int(std::ceil(st.stamPct * 0.01f * kSegs - 0.01f)), 0, kSegs);
        for (int s = 0; s < kSegs; ++s) {
            const float sx = barX + s * step;
            fillRoundRect(sx, 244.f, sx + segW, 280.f, 3.f, s < stLit ? stCol : ghostSeg, s < stLit ? 0.14f : 0.f);
        }

        char stTxt[8];
        std::snprintf(stTxt, sizeof(stTxt), "%3d", std::clamp(st.stamPct, 0, 100));
        for (int i = 0; i < 3; ++i) {
            if (stTxt[i] != ' ') {
                drawDigit7(366.f + i * 31.f, 242.f, 25.f, 42.f, stTxt[i], stCol, ghostSeg, 0.14f);
            }
        }

        // =====================================================================
        // 3. BOTTOM TACTICAL AMMO & FIRE MODE (y = 320..456)
        // =====================================================================
        }
        if(bottom){
        restore(0,310,512,512);
        if (st.hasWeapon) {
            drawLabel5x7(58.f, 320.f, 2.5f, "MAG", softAmb, 0.05f);
            drawLabel5x7(228.f, 320.f, 2.5f, "RESERVE", softAmb, 0.05f);

            const bool lowAmmo = st.ammoElapsed <= 5;
            const Rgba magCol = lowAmmo ? dangerRed : brightAmb;
            char magTxt[8];
            if (st.ammoElapsed >= 100) {
                std::snprintf(magTxt, sizeof(magTxt), "%3d", std::min(st.ammoElapsed, 999));
                drawDigit7(52.f,  346.f, 44.f, 98.f, magTxt[0], magCol, ghostSeg, 0.30f);
                drawDigit7(104.f, 346.f, 44.f, 98.f, magTxt[1], magCol, ghostSeg, 0.30f);
                drawDigit7(156.f, 346.f, 44.f, 98.f, magTxt[2], magCol, ghostSeg, 0.30f);
            } else {
                std::snprintf(magTxt, sizeof(magTxt), "%02d", std::max(0, st.ammoElapsed));
                drawDigit7(58.f,  346.f, 62.f, 102.f, magTxt[0], magCol, ghostSeg, 0.32f);
                drawDigit7(132.f, 346.f, 62.f, 102.f, magTxt[1], magCol, ghostSeg, 0.32f);
            }

            // Reserve count "/180"
            char resTxt[12];
            std::snprintf(resTxt, sizeof(resTxt), "%d", std::clamp(st.ammoReserve, 0, 999));
            drawLabel5x7(208.f, 360.f, 4.4f, "/", softAmb, 0.08f);
            float rx = 236.f;
            for (const char* p = resTxt; *p; ++p) {
                drawDigit7(rx, 354.f, 28.f, 52.f, *p, softAmb, ghostSeg, 0.14f);
                rx += 34.f;
            }

            // Fire Mode Tactical Pill (bottom-right)
            const char* fmStr = "SEMI";
            if (st.fireMode == -1) fmStr = "AUTO";
            else if (st.fireMode == 2) fmStr = "2-RD";
            else if (st.fireMode >= 3) fmStr = "3-RD";
            fillRoundRect(346.f, 356.f, 456.f, 424.f, 10.f, {255, 180, 60, uint8_t(34 + 26 * lit)});
            strokeRoundRect(346.f, 356.f, 456.f, 424.f, 10.f, 3.5f, mainAmb);
            drawLabel5x7(361.f, 378.f, 3.5f, fmStr, brightAmb, 0.14f);
        } else {
            // Unarmed / Tool standby display
            drawLabel5x7(58.f, 322.f, 2.5f, "STATUS", softAmb, 0.05f);
            drawDigit7(58.f,  358.f, 44.f, 76.f, '-', softAmb, ghostSeg, 0.10f);
            drawDigit7(112.f, 358.f, 44.f, 76.f, '-', softAmb, ghostSeg, 0.10f);
            drawDigit7(166.f, 358.f, 44.f, 76.f, '-', softAmb, ghostSeg, 0.10f);

            const char* tag = "SAFE";
            switch (st.toolTag) {
                case 1: tag = "KNIFE"; break;
                case 2: tag = "BOLT"; break;
                case 3: tag = "GREN"; break;
                case 4: tag = "BINOC"; break;
                case 5: tag = "DETEC"; break;
                default: tag = "SAFE"; break;
            }
            fillRoundRect(256.f, 356.f, 452.f, 424.f, 10.f, {255, 180, 60, uint8_t(28 + 20 * lit)});
            strokeRoundRect(256.f, 356.f, 452.f, 424.f, 10.f, 3.5f, softAmb);
            const float lblW = float(std::strlen(tag)) * 3.8f * 6.2f;
            drawLabel5x7(354.f - lblW * 0.5f, 376.f, 3.8f, tag, brightAmb, 0.14f);
        }
        }
        if(cache){cache->previous=st;cache->valid=true;}
    }
};

} // namespace copvr_watch_oled
