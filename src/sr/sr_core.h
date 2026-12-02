/*
 * src/sr/sr_core.h — Sunset Reef v4: platform shim, libm-free math, RGB565
 * framebuffer primitives, 5x7 pixel font and string formatting.
 *
 * Part of a single translation unit (included by src/rw6_fishing.c) so every
 * internal call is resolved by the assembler: no R_ARM_THM_CALL relocations.
 */
#ifndef SR_CORE_H
#define SR_CORE_H

#include <stdint.h>
#ifdef RW6_SIM
#include "sim_fw.h"
#else
#include "platform/rw6/fw_3.200.085/miwear_system.h"
#endif

#define SCREEN_W 432
#define SCREEN_H 514
#define FB_W     216
#define FB_H     257
#define PI_F     3.14159265f
#define TAU_F    6.28318531f

/* Compile-time RGB565 for const tables (no runtime relocations). */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

/* ---------------------------------------------------------------- math -- */
static inline float f_abs(float x) { return x < 0.0f ? -x : x; }
static inline float f_min(float a, float b) { return a < b ? a : b; }
static inline float f_max(float a, float b) { return a > b ? a : b; }
static inline float f_clamp(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline float f_lerp(float a, float b, float t) { return a + (b - a) * t; }
static inline int   i_min(int a, int b) { return a < b ? a : b; }
static inline int   i_max(int a, int b) { return a > b ? a : b; }
static inline int   i_clamp(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline int   i_abs(int x) { return x < 0 ? -x : x; }
static inline float f_sign(float x) { return x < 0.0f ? -1.0f : 1.0f; }

static inline float f_floor(float x) {
    float f = (float)(int32_t)x;
    return (f > x) ? f - 1.0f : f;
}
static inline float f_frac(float x) { return x - f_floor(x); }

static inline float f_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
#ifdef RW6_SIM
    return __builtin_sqrtf(x);
#else
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
#endif
}

/* 7th-order odd polynomial after range reduction to [-pi/2, pi/2]. */
static float f_sin(float x) {
    x -= TAU_F * f_floor(x * (1.0f / TAU_F) + 0.5f);
    if (x > PI_F * 0.5f) x = PI_F - x;
    else if (x < -PI_F * 0.5f) x = -PI_F - x;
    float x2 = x * x;
    return x * (1.0f - x2 * (1.0f / 6.0f - x2 * (1.0f / 120.0f - x2 * (1.0f / 5040.0f))));
}
static inline float f_cos(float x) { return f_sin(x + PI_F * 0.5f); }

/* Smoothstep for eased animation. */
static inline float f_smooth(float t) { t = f_clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

/* xorshift32 RNG (seeded from lv_tick_get per voyage). */
static uint32_t g_rng = 0x51A7BEEFu;
static uint32_t rng_u32(void) {
    uint32_t x = g_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g_rng = x ? x : 0xCAFEBABEu;
    return g_rng;
}
static float rng_f(void) { return (float)(rng_u32() & 0xFFFFu) * (1.0f / 65536.0f); }
static float rng_range(float lo, float hi) { return lo + (hi - lo) * rng_f(); }
static int   rng_int(int n) { return (int)((rng_u32() >> 8) % (uint32_t)(n > 0 ? n : 1)); }

/* Stateless hash for per-pixel sparkle / texture noise. */
static inline uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7FEB352Du;
    x ^= x >> 15; x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

/* 1024-entry sine table shared by renderer and synthesizer (4 KB BSS). */
static float   g_sintab[1024];
static uint8_t g_sintab_ok = 0u;
static void sintab_init(void) {
    if (g_sintab_ok) return;
    for (int i = 0; i < 1024; i++) g_sintab[i] = f_sin((float)i * (TAU_F / 1024.0f));
    g_sintab_ok = 1u;
}
/* phase in 1/1024 turns (any int, wraps). */
static inline float tsin_i(int32_t ph) { return g_sintab[(uint32_t)ph & 1023u]; }
/* phase in radians (fast table lookup). */
static inline float tsin(float rad) { return g_sintab[(uint32_t)(int32_t)(rad * (1024.0f / TAU_F) + 1048576.0f) & 1023u]; }
static inline float tcos(float rad) { return tsin(rad + PI_F * 0.5f); }

/* --------------------------------------------------------- framebuffer -- */
static uint16_t       g_fb[FB_W * FB_H];
static lv_image_dsc_t g_fb_dsc;

static const uint8_t BAYER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
static inline uint32_t bayer(int x, int y) { return BAYER4[((y & 3) << 2) | (x & 3)]; }

static inline uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | ((b & 0xF8u) >> 3));
}
/* 4-bit alpha blend (a = 0..16). */
static inline uint16_t blend565(uint16_t dst, uint16_t src, uint32_t a) {
    if (a >= 16u) return src;
    uint32_t ia = 16u - a;
    uint32_t r = (((dst >> 11) & 31u) * ia + ((src >> 11) & 31u) * a) >> 4;
    uint32_t g = (((dst >> 5) & 63u) * ia + ((src >> 5) & 63u) * a) >> 4;
    uint32_t b = ((dst & 31u) * ia + (src & 31u) * a) >> 4;
    return (uint16_t)((r << 11) | (g << 5) | b);
}
static inline uint16_t lerp565(uint16_t a, uint16_t b, float t) {
    return blend565(a, b, (uint32_t)(f_clamp(t, 0.0f, 1.0f) * 16.0f + 0.5f));
}
/* Additive light (for glows / sparkles). */
static inline uint16_t add565(uint16_t a, uint16_t b) {
    uint32_t r = ((a >> 11) & 31u) + ((b >> 11) & 31u); if (r > 31u) r = 31u;
    uint32_t g = ((a >> 5) & 63u) + ((b >> 5) & 63u);   if (g > 63u) g = 63u;
    uint32_t bl = (a & 31u) + (b & 31u);                if (bl > 31u) bl = 31u;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}
static inline uint16_t dark565(uint16_t c, uint32_t a) { return blend565(c, 0u, a); }
static inline uint32_t luma565(uint16_t c) {
    return (((c >> 11) & 31u) * 8u * 3u + ((c >> 5) & 63u) * 4u * 6u + (c & 31u) * 8u) / 10u;
}

static inline void px(int x, int y, uint16_t c) {
    if ((uint32_t)x < FB_W && (uint32_t)y < FB_H) g_fb[y * FB_W + x] = c;
}
static inline void px_a(int x, int y, uint16_t c, uint32_t a) {
    if ((uint32_t)x < FB_W && (uint32_t)y < FB_H) g_fb[y * FB_W + x] = blend565(g_fb[y * FB_W + x], c, a);
}
static inline void px_add(int x, int y, uint16_t c) {
    if ((uint32_t)x < FB_W && (uint32_t)y < FB_H) g_fb[y * FB_W + x] = add565(g_fb[y * FB_W + x], c);
}

static void fill_rect(int x, int y, int w, int h, uint16_t c) {
    int x0 = i_max(x, 0), y0 = i_max(y, 0);
    int x1 = i_min(x + w, FB_W), y1 = i_min(y + h, FB_H);
    for (int j = y0; j < y1; j++) {
        uint16_t *row = &g_fb[j * FB_W];
        for (int i = x0; i < x1; i++) row[i] = c;
    }
}
static void fill_rect_a(int x, int y, int w, int h, uint16_t c, uint32_t a) {
    int x0 = i_max(x, 0), y0 = i_max(y, 0);
    int x1 = i_min(x + w, FB_W), y1 = i_min(y + h, FB_H);
    for (int j = y0; j < y1; j++) {
        uint16_t *row = &g_fb[j * FB_W];
        for (int i = x0; i < x1; i++) row[i] = blend565(row[i], c, a);
    }
}
static inline void hline(int x0, int x1, int y, uint16_t c) {
    if ((uint32_t)y >= FB_H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    x0 = i_max(x0, 0); x1 = i_min(x1, FB_W - 1);
    uint16_t *row = &g_fb[y * FB_W];
    for (int i = x0; i <= x1; i++) row[i] = c;
}
static inline void hline_a(int x0, int x1, int y, uint16_t c, uint32_t a) {
    if ((uint32_t)y >= FB_H) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    x0 = i_max(x0, 0); x1 = i_min(x1, FB_W - 1);
    uint16_t *row = &g_fb[y * FB_W];
    for (int i = x0; i <= x1; i++) row[i] = blend565(row[i], c, a);
}
static void vline(int x, int y0, int y1, uint16_t c) {
    if ((uint32_t)x >= FB_W) return;
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    y0 = i_max(y0, 0); y1 = i_min(y1, FB_H - 1);
    for (int j = y0; j <= y1; j++) g_fb[j * FB_W + x] = c;
}

static void draw_disc(int cx, int cy, int r, uint16_t c) {
    int r2 = r * r + r;
    for (int dy = -r; dy <= r; dy++) {
        int w = 0;
        while ((w + 1) * (w + 1) + dy * dy <= r2) w++;
        hline(cx - w, cx + w, cy + dy, c);
    }
}
static void draw_ellipse_a(int cx, int cy, int rx, int ry, uint16_t c, uint32_t a) {
    if (rx < 1 || ry < 1) { px_a(cx, cy, c, a); return; }
    for (int dy = -ry; dy <= ry; dy++) {
        float t = (float)dy / (float)ry;
        int w = (int)((float)rx * f_sqrt(1.0f - t * t) + 0.5f);
        hline_a(cx - w, cx + w, cy + dy, c, a);
    }
}
/* Soft radial glow (additive), radius r. */
static void draw_glow(int cx, int cy, int r, uint16_t c) {
    if (r < 1) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        int yy = cy + dy;
        if ((uint32_t)yy >= FB_H) continue;
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= r2) continue;
            int xx = cx + dx;
            if ((uint32_t)xx >= FB_W) continue;
            uint32_t a = (uint32_t)(16 - (d2 * 16) / r2);
            if (((uint32_t)a > bayer(xx, yy)) || a > 10u) {
                uint16_t *p = &g_fb[yy * FB_W + xx];
                *p = add565(*p, blend565(0u, c, a >> 1));
            }
        }
    }
}

static void draw_line(int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = x1 > x0 ? (x1 - x0) : (x0 - x1);
    int dy = y1 > y0 ? (y1 - y0) : (y0 - y1);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (int step = 0; step < 600; step++) {
        px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}
static void draw_line_a(int x0, int y0, int x1, int y1, uint16_t c, uint32_t a) {
    int dx = x1 > x0 ? (x1 - x0) : (x0 - x1);
    int dy = y1 > y0 ? (y1 - y0) : (y0 - y1);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (int step = 0; step < 600; step++) {
        px_a(x0, y0, c, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

/* 16-bit style framed panel: translucent body, bright rim, top highlight, cut corners. */
static void draw_panel(int x, int y, int w, int h, uint16_t bg, uint16_t rim, uint16_t hi, uint32_t bg_a) {
    fill_rect_a(x + 1, y + 1, w - 2, h - 2, bg, bg_a);
    hline(x + 2, x + w - 3, y, rim);
    hline(x + 2, x + w - 3, y + h - 1, dark565(rim, 6u));
    vline(x, y + 2, y + h - 3, rim);
    vline(x + w - 1, y + 2, y + h - 3, dark565(rim, 6u));
    px(x + 1, y + 1, rim); px(x + w - 2, y + 1, rim);
    px(x + 1, y + h - 2, dark565(rim, 6u)); px(x + w - 2, y + h - 2, dark565(rim, 6u));
    hline(x + 2, x + w - 3, y + 1, hi);
}

/* ----------------------------------------------------- 5x7 pixel font -- */
static void get_glyph_5x7(char ch, uint8_t rows[7]) {
    for (int i = 0; i < 7; i++) rows[i] = 0;
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    static const uint8_t DIG[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
        {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E},
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
        {0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}
    };
    static const uint8_t ALPHA[26][7] = {
        {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
        {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x07,0x02,0x02,0x02,0x12,0x12,0x0C},
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
        {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x11,0x19,0x15,0x13,0x11,0x11,0x11},
        {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
        {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x11,0x11,0x11,0x11,0x0A,0x0A,0x04},
        {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
        {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}
    };
    if (ch >= '0' && ch <= '9') { for (int i = 0; i < 7; i++) rows[i] = DIG[ch - '0'][i]; return; }
    if (ch >= 'A' && ch <= 'Z') { for (int i = 0; i < 7; i++) rows[i] = ALPHA[ch - 'A'][i]; return; }
    switch (ch) {
    case '!': rows[0]=0x04; rows[1]=0x04; rows[2]=0x04; rows[3]=0x04; rows[4]=0x04; rows[6]=0x04; break;
    case '?': rows[0]=0x0E; rows[1]=0x11; rows[2]=0x02; rows[3]=0x04; rows[4]=0x04; rows[6]=0x04; break;
    case '.': rows[6]=0x04; break;
    case ',': rows[5]=0x04; rows[6]=0x08; break;
    case '\'': rows[0]=0x04; rows[1]=0x04; break;
    case ':': rows[2]=0x04; rows[5]=0x04; break;
    case '-': rows[3]=0x0E; break;
    case '+': rows[1]=0x04; rows[2]=0x04; rows[3]=0x1F; rows[4]=0x04; rows[5]=0x04; break;
    case '/': rows[0]=0x01; rows[1]=0x02; rows[2]=0x04; rows[3]=0x04; rows[4]=0x08; rows[5]=0x10; break;
    case '*': rows[1]=0x15; rows[2]=0x0E; rows[3]=0x1F; rows[4]=0x0E; rows[5]=0x15; break;
    case '>': rows[1]=0x08; rows[2]=0x0C; rows[3]=0x0E; rows[4]=0x0C; rows[5]=0x08; break;
    case '<': rows[1]=0x02; rows[2]=0x06; rows[3]=0x0E; rows[4]=0x06; rows[5]=0x02; break;
    case '(': rows[0]=0x02; rows[1]=0x04; rows[2]=0x08; rows[3]=0x08; rows[4]=0x08; rows[5]=0x04; rows[6]=0x02; break;
    case ')': rows[0]=0x08; rows[1]=0x04; rows[2]=0x02; rows[3]=0x02; rows[4]=0x02; rows[5]=0x04; rows[6]=0x08; break;
    case '%': rows[0]=0x18; rows[1]=0x19; rows[2]=0x02; rows[3]=0x04; rows[4]=0x08; rows[5]=0x13; rows[6]=0x03; break;
    case '=': rows[2]=0x1F; rows[4]=0x1F; break;
    case '#': rows[0]=0x04; rows[1]=0x0E; rows[2]=0x1F; rows[3]=0x1F; rows[4]=0x0E; rows[5]=0x04; break; /* gem/star */
    case '^': rows[0]=0x04; rows[1]=0x0E; rows[2]=0x15; rows[3]=0x04; rows[4]=0x04; rows[5]=0x04; rows[6]=0x04; break;
    case '|': rows[0]=0x04; rows[1]=0x04; rows[2]=0x04; rows[3]=0x04; rows[4]=0x04; rows[5]=0x04; rows[6]=0x04; break;
    default: break;
    }
}

static void draw_text(int x, int y, const char *s, uint16_t col, uint16_t shad, int scale) {
    int cx = x;
    while (*s) {
        if (*s == '\n') { cx = x; y += 9 * scale; s++; continue; }
        uint8_t rows[7];
        get_glyph_5x7(*s, rows);
        for (int r = 0; r < 7; r++) {
            uint8_t bits = rows[r];
            if (!bits) continue;
            for (int c = 0; c < 5; c++) {
                if (bits & (0x10u >> c)) {
                    if (shad != 0u) fill_rect(cx + c * scale + 1, y + r * scale + 1, scale, scale, shad);
                    fill_rect(cx + c * scale, y + r * scale, scale, scale, col);
                }
            }
        }
        cx += 6 * scale;
        s++;
    }
}
/* Text with a full 1px dark outline (readable over busy pixel art). */
static void draw_text_o(int x, int y, const char *s, uint16_t col, uint16_t outline, int scale) {
    static const int8_t OX[8] = { -1, 1, 0, 0, -1, 1, -1, 1 };
    static const int8_t OY[8] = { 0, 0, -1, 1, -1, -1, 1, 1 };
    for (int k = 0; k < 8; k++) draw_text(x + OX[k], y + OY[k], s, outline, 0u, scale);
    draw_text(x, y, s, col, 0u, scale);
}
static int text_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int text_w(const char *s, int scale) { return text_len(s) * 6 * scale - scale; }
static void draw_text_cx(int cx, int y, const char *s, uint16_t col, uint16_t shad, int scale) {
    draw_text(cx - (text_w(s, scale) >> 1), y, s, col, shad, scale);
}
static void draw_text_ocx(int cx, int y, const char *s, uint16_t col, uint16_t outline, int scale) {
    draw_text_o(cx - (text_w(s, scale) >> 1), y, s, col, outline, scale);
}

/* ---------------------------------------------------------- formatting -- */
static char *fmt_s(char *p, char *end, const char *s) { while (*s && p < end) *p++ = *s++; return p; }
static char *fmt_i(char *p, char *end, int32_t v) {
    char tmp[12]; int n = 0; uint32_t u;
    if (v < 0) { if (p < end) *p++ = '-'; u = (uint32_t)(-(v + 1)) + 1u; } else u = (uint32_t)v;
    if (u == 0u) tmp[n++] = '0';
    while (u > 0u && n < 11) { uint32_t q = u / 10u; tmp[n++] = (char)('0' + (u - q * 10u)); u = q; }
    while (n > 0 && p < end) *p++ = tmp[--n];
    return p;
}
static char *fmt_f1(char *p, char *end, float v) {
    int32_t t = (int32_t)(v * 10.0f + (v < 0.0f ? -0.5f : 0.5f));
    if (t < 0) { if (p < end) *p++ = '-'; t = -t; }
    p = fmt_i(p, end, t / 10);
    if (p < end) *p++ = '.';
    return fmt_i(p, end, t % 10);
}
static void fmt_weight(char *buf, int sz, float lb) {
    char *p = buf, *end = buf + sz - 1;
    p = fmt_f1(p, end, lb);
    p = fmt_s(p, end, " LB");
    *p = '\0';
}

#endif /* SR_CORE_H */
