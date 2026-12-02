/*
 * src/rw6_fishing.c — SUNSET REEF (16-Bit Sega CD / Dave the Diver Fishing Adventure)
 *
 * Native 60 FPS RGB565 Pixel-Art Engine for Redmi Watch 6 (miwear.watch.p65gl, fw 3.200.085)
 *   - 216x257 true 16-bit RGB565 software framebuffer, scaled 2x crisp nearest-neighbor -> 432x514 AMOLED
 *   - Layered parallax sunset sky, Bayer dithering, sunbeams, waving kelp, coral reefs, 8 pixel-art fish
 *   - Animated Splash + Attract Mode doubling as a live visual tutorial
 *   - Dynamic 2-track 16-bit "Meditative Country" chiptune music (calm <-> exciting fight) + SFX
 *   - Hardware controls:
 *       * Crown rotate: Sail boat / Spin to cast / Reel in (CW) / Give line (CCW)
 *       * Crown click:  Start / Lock spot / Hook fish / Haul out / Continue
 *       * Power button: Clean quit to watchface
 *   - Multi-level haptics: proximity ticks as fish nears hook + size/surge tension buzz during fights
 *   - Roguelike ocean generator with glowing '?' mystery trenches (rarer bites, massive trophy fish!)
 *
 * Zero external symbols (no libc / no libm / no __aeabi_*), zero .rel.rodata, zero R_ARM_THM_CALL.
 */

#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"
#include "sr_splash_data.h"
#ifdef RW6_HOTLOAD_MODULE
#include "rw6_hotload.h"
#endif

#define SCREEN_W        432
#define SCREEN_H        514
#define FB_W            216
#define FB_H            257
#define WATER_Y         90
#define WORLD_W         1280.0f
#define PI_F            3.14159265f

#define CFG_MAGIC_SR    0x53520001u

/* Game states */
#define ST_SPLASH       0
#define ST_ATTRACT      1
#define ST_SAIL         2
#define ST_CAST         3
#define ST_WAIT         4
#define ST_BITE         5
#define ST_FIGHT        6
#define ST_CATCH        7
#define ST_ESCAPE       8

/* Direct media_uv_player_* & policy volume bindings */
typedef void *(*uv_pl_open_t)(void *loop, const char *stream, void (*cb)(void *, int), void *cookie);
typedef int   (*uv_pl_prep_t)(void *h, const char *url, const char *opt, void *cb, void *a4, void *cookie);
typedef int   (*uv_pl_loop_t)(void *h, int loop, void *cb, void *cookie);
typedef int   (*uv_pl_start_t)(void *h, const char *stream, void (*cb)(void *, int), void *cookie);
typedef int   (*uv_pl_reset_t)(void *h, void *cb, void *cookie);
typedef int   (*uv_pl_close_t)(void *h, int pending, void *cb);
typedef int   (*uv_pol_vol_t)(void *loop, const char *stream, int vol, void *cb, void *cookie);
#define uv_pl_open   ((uv_pl_open_t)(0x1C03C1A1u))
#define uv_pl_prep   ((uv_pl_prep_t)(0x1C03C361u))
#define uv_pl_loop   ((uv_pl_loop_t)(0x2C8AC8A9u))
#define uv_pl_start  ((uv_pl_start_t)(0x1C03C521u))
#define uv_pl_reset  ((uv_pl_reset_t)(0x2C8AACB9u))
#define uv_pl_close  ((uv_pl_close_t)(0x2C8AD4C1u))
#define uv_pol_vol   ((uv_pol_vol_t)(0x2C8AD679u))

/* ---- Zero-libm fast math ---- */
static inline float f_abs(float x) { return x < 0.0f ? -x : x; }
static inline float f_min(float a, float b) { return a < b ? a : b; }
static inline float f_max(float a, float b) { return a > b ? a : b; }
static inline float f_clamp(float x, float lo, float hi) { return f_max(lo, f_min(hi, x)); }

static inline float f_sqrt(float x) {
    if (x <= 0.0f) return 0.0f;
    float r;
    __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
    return r;
}

static float f_sin(float x) {
    while (x >  PI_F) x -= 2.0f * PI_F;
    while (x < -PI_F) x += 2.0f * PI_F;
    if (x >  PI_F * 0.5f) x =  PI_F - x;
    if (x < -PI_F * 0.5f) x = -PI_F - x;
    float x2 = x * x;
    return x * (1.0f - x2 * (1.0f / 6.0f - x2 * (1.0f / 120.0f - x2 * (1.0f / 5040.0f))));
}

static uint32_t g_rng = 0x51A7BEEFu;
static uint32_t rng_u32(void) {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x ? x : 0xCAFEBABEu;
    return g_rng;
}
static float rng_f(void) { return (float)(rng_u32() & 0xFFFFu) * (1.0f / 65536.0f); }
static float rng_range(float lo, float hi) { return lo + (hi - lo) * rng_f(); }

/* ---- RGB565 Pixel-Art Framebuffer (108 KB BSS) ---- */
static uint16_t g_fb[FB_W * FB_H];
static lv_image_dsc_t g_fb_dsc;

static inline uint16_t rgb565(uint32_t r, uint32_t g, uint32_t b) {
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | ((b & 0xF8u) >> 3));
}

/* Fast 4-bit alpha blend (a = 0..16) */
static inline uint16_t blend565(uint16_t dst, uint16_t src, uint32_t a) {
    uint32_t ia = 16u - a;
    uint32_t dr = (dst >> 11) & 31u, dg = (dst >> 5) & 63u, db = dst & 31u;
    uint32_t sr = (src >> 11) & 31u, sg = (src >> 5) & 63u, sb = src & 31u;
    uint32_t r = (dr * ia + sr * a) >> 4;
    uint32_t g = (dg * ia + sg * a) >> 4;
    uint32_t b = (db * ia + sb * a) >> 4;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline void px(int x, int y, uint16_t c) {
    if ((uint32_t)x < FB_W && (uint32_t)y < FB_H) {
        g_fb[y * FB_W + x] = c;
    }
}

static inline void px_a(int x, int y, uint16_t c, uint32_t a) {
    if ((uint32_t)x < FB_W && (uint32_t)y < FB_H) {
        g_fb[y * FB_W + x] = blend565(g_fb[y * FB_W + x], c, a);
    }
}

static void fill_rect(int x, int y, int w, int h, uint16_t c) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w; if (x1 > FB_W) x1 = FB_W;
    int y1 = y + h; if (y1 > FB_H) y1 = FB_H;
    for (int j = y0; j < y1; j++) {
        uint16_t *row = &g_fb[j * FB_W];
        for (int i = x0; i < x1; i++) row[i] = c;
    }
}

static void fill_rect_a(int x, int y, int w, int h, uint16_t c, uint32_t a) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w; if (x1 > FB_W) x1 = FB_W;
    int y1 = y + h; if (y1 > FB_H) y1 = FB_H;
    for (int j = y0; j < y1; j++) {
        uint16_t *row = &g_fb[j * FB_W];
        for (int i = x0; i < x1; i++) row[i] = blend565(row[i], c, a);
    }
}

static void draw_box_frame(int x, int y, int w, int h, uint16_t bg, uint16_t rim, uint16_t hi) {
    fill_rect_a(x + 1, y + 1, w - 2, h - 2, bg, 13u);
    fill_rect(x + 1, y, w - 2, 1, rim);
    fill_rect(x + 1, y + h - 1, w - 2, 1, rim);
    fill_rect(x, y + 1, 1, h - 2, rim);
    fill_rect(x + w - 1, y + 1, 1, h - 2, rim);
    fill_rect(x + 2, y + 1, w - 4, 1, hi);
}

static void draw_circle(int cx, int cy, int r, uint16_t c) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        int yy = cy + dy;
        if ((uint32_t)yy >= FB_H) continue;
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) {
                int xx = cx + dx;
                if ((uint32_t)xx < FB_W) g_fb[yy * FB_W + xx] = c;
            }
        }
    }
}

static void draw_line(int x0, int y0, int x1, int y1, uint16_t c) {
    int dx = x1 > x0 ? (x1 - x0) : (x0 - x1);
    int dy = y1 > y0 ? (y1 - y0) : (y0 - y1);
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (int step = 0; step < 300; step++) {
        px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

/* ---- Crisp 5x7 16-bit Pixel Font (uppercase, digits, punctuation) ---- */
static void get_glyph_5x7(char ch, uint8_t rows[7]) {
    for (int i = 0; i < 7; i++) rows[i] = 0;
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    static const uint8_t DIG[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
        {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
        {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, /* 2 */
        {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}, /* 3 */
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
        {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
        {0x0E,0x10,0x1E,0x11,0x11,0x11,0x0E}, /* 6 */
        {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
        {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}  /* 9 */
    };
    static const uint8_t ALPHA[26][7] = {
        {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
        {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
        {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
        {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}, /* D */
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, /* G */
        {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
        {0x07,0x02,0x02,0x02,0x12,0x12,0x0C}, /* J */
        {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
        {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
        {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
        {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
        {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
        {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
        {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
        {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
        {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
        {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
        {0x11,0x11,0x11,0x11,0x0A,0x0A,0x04}, /* V */
        {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
        {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* X */
        {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* Y */
        {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}  /* Z */
    };
    if (ch >= '0' && ch <= '9') {
        for (int i = 0; i < 7; i++) rows[i] = DIG[ch - '0'][i];
    } else if (ch >= 'A' && ch <= 'Z') {
        for (int i = 0; i < 7; i++) rows[i] = ALPHA[ch - 'A'][i];
    } else if (ch == '!') {
        rows[0]=0x04; rows[1]=0x04; rows[2]=0x04; rows[3]=0x04; rows[4]=0x04; rows[6]=0x04;
    } else if (ch == '?') {
        rows[0]=0x0E; rows[1]=0x11; rows[2]=0x02; rows[3]=0x04; rows[4]=0x04; rows[6]=0x04;
    } else if (ch == '.') {
        rows[6]=0x04;
    } else if (ch == ':') {
        rows[2]=0x04; rows[5]=0x04;
    } else if (ch == '-') {
        rows[3]=0x0E;
    } else if (ch == '+') {
        rows[1]=0x04; rows[2]=0x04; rows[3]=0x1F; rows[4]=0x04; rows[5]=0x04;
    } else if (ch == '/') {
        rows[0]=0x01; rows[1]=0x02; rows[2]=0x04; rows[3]=0x04; rows[4]=0x08; rows[5]=0x10;
    } else if (ch == '*') {
        rows[1]=0x15; rows[2]=0x0E; rows[3]=0x1F; rows[4]=0x0E; rows[5]=0x15;
    } else if (ch == '>') {
        rows[1]=0x08; rows[2]=0x04; rows[3]=0x02; rows[4]=0x04; rows[5]=0x08;
    } else if (ch == '<') {
        rows[1]=0x02; rows[2]=0x04; rows[3]=0x08; rows[4]=0x04; rows[5]=0x02;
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

static int text_len(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static void draw_text_cx(int cx, int y, const char *s, uint16_t col, uint16_t shad, int scale) {
    int w = text_len(s) * 6 * scale - scale;
    draw_text(cx - (w >> 1), y, s, col, shad, scale);
}

/* ---- String formatting helpers ---- */
static char *fmt_s(char *p, char *end, const char *s) {
    while (*s && p < end) *p++ = *s++;
    return p;
}
static char *fmt_i(char *p, char *end, int32_t v) {
    char tmp[16]; int n = 0; uint32_t u;
    if (v < 0) { if (p < end) *p++ = '-'; u = (uint32_t)(-(v + 1)) + 1u; }
    else u = (uint32_t)v;
    if (u == 0) tmp[n++] = '0';
    else while (u > 0 && n < 15) { uint32_t q = u / 10u; tmp[n++] = (char)('0' + (u - q * 10u)); u = q; }
    while (n > 0 && p < end) *p++ = tmp[--n];
    return p;
}
static void fmt_weight(char *buf, int sz, float lb) {
    int32_t t = (int32_t)(lb * 10.0f + 0.5f);
    char *p = buf, *end = buf + sz - 1;
    p = fmt_i(p, end, t / 10);
    p = fmt_s(p, end, ".");
    p = fmt_i(p, end, t % 10);
    p = fmt_s(p, end, " LB");
    *p = '\0';
}

/* =========================================================================
 *  16-BIT "MEDITATIVE COUNTRY" CHIPTUNE AUDIO ENGINE (Calm <-> Fight + SFX)
 * ========================================================================= */
#define WAV_SR      16000u
#define WAV_CHUNK   4000u

static int16_t  g_wav_buf[WAV_CHUNK];
static uint8_t  g_wavs_ready = 0u;
static volatile uint8_t g_page_alive = 0u;
static void    *g_bgm_h = NULL;
static void    *g_sfx_h = NULL;
static uint8_t  g_sfx_used = 0u;
static uint8_t  g_bgm_track = 0u; /* 0=none, 1=calm, 2=fight */

static void write_wav_hdr(uint8_t *h, uint32_t nsmp) {
    uint32_t dsz = nsmp * 2u, rsz = 36u + dsz;
    h[0]='R'; h[1]='I'; h[2]='F'; h[3]='F';
    h[4]=(uint8_t)rsz; h[5]=(uint8_t)(rsz>>8); h[6]=(uint8_t)(rsz>>16); h[7]=(uint8_t)(rsz>>24);
    h[8]='W'; h[9]='A'; h[10]='V'; h[11]='E';
    h[12]='f'; h[13]='m'; h[14]='t'; h[15]=' ';
    h[16]=16; h[17]=0; h[18]=0; h[19]=0;
    h[20]=1; h[21]=0; h[22]=1; h[23]=0;
    h[24]=(uint8_t)WAV_SR; h[25]=(uint8_t)(WAV_SR>>8); h[26]=(uint8_t)(WAV_SR>>16); h[27]=(uint8_t)(WAV_SR>>24);
    uint32_t br = WAV_SR * 2u;
    h[28]=(uint8_t)br; h[29]=(uint8_t)(br>>8); h[30]=(uint8_t)(br>>16); h[31]=(uint8_t)(br>>24);
    h[32]=2; h[33]=0; h[34]=16; h[35]=0;
    h[36]='d'; h[37]='a'; h[38]='t'; h[39]='a';
    h[40]=(uint8_t)dsz; h[41]=(uint8_t)(dsz>>8); h[42]=(uint8_t)(dsz>>16); h[43]=(uint8_t)(dsz>>24);
}

static int file_exists(const char *path) {
    void *fp = fw_fopen(path, "rb");
    if (!fp) return 0;
    fw_fclose(fp);
    return 1;
}

static void save_short_wav(const char *path, uint32_t nsmp) {
    void *fp = fw_fopen(path, "wb");
    if (!fp) return;
    uint8_t hdr[44];
    write_wav_hdr(hdr, nsmp);
    fw_fwrite(hdr, 1u, 44u, fp);
    fw_fwrite(g_wav_buf, 2u, nsmp, fp);
    fw_fflush(fp);
    fw_fclose(fp);
}

/* Track 1: Calm "Meditative Country" (16s seamless loop @ 120 BPM, fingerpicked banjo/guitar + harmonica + upright bass) */
static void gen_country_calm(const char *path) {
    /* 8-bar meditative country in G Major: G | G | Em | Em | C | D7 | G | D7 */
    static const float BASS[16] = {
        196.00f, 293.66f, 196.00f, 246.94f, 164.81f, 246.94f, 164.81f, 196.00f,
        261.63f, 196.00f, 293.66f, 220.00f, 196.00f, 293.66f, 293.66f, 220.00f
    };
    /* Warm Travis-picked guitar/banjo arpeggio notes (64 eighth-note steps) */
    static const float PICK[64] = {
        392.0f,493.9f,587.3f,493.9f, 784.0f,587.3f,493.9f,392.0f,
        392.0f,493.9f,587.3f,659.3f, 587.3f,493.9f,392.0f,493.9f,
        329.6f,392.0f,493.9f,392.0f, 659.3f,493.9f,392.0f,329.6f,
        329.6f,392.0f,493.9f,587.3f, 493.9f,392.0f,329.6f,392.0f,
        523.3f,659.3f,784.0f,659.3f, 523.3f,440.0f,392.0f,523.3f,
        587.3f,740.0f,880.0f,740.0f, 587.3f,440.0f,523.3f,587.3f,
        392.0f,493.9f,587.3f,784.0f, 659.3f,587.3f,493.9f,392.0f,
        440.0f,587.3f,740.0f,587.3f, 523.3f,493.9f,440.0f,392.0f
    };
    /* Gentle floating country harmonica/pedal-steel melody (0 = breathe) */
    static const float HARM[32] = {
        784.0f, 0.0f,   880.0f, 784.0f, 659.3f, 587.3f, 0.0f,   0.0f,
        659.3f, 0.0f,   784.0f, 659.3f, 587.3f, 493.9f, 0.0f,   0.0f,
        523.3f, 659.3f, 784.0f, 0.0f,   740.0f, 880.0f, 740.0f, 587.3f,
        784.0f, 0.0f,   659.3f, 587.3f, 493.9f, 587.3f, 0.0f,   0.0f
    };

    const uint32_t step_smp = 4000u; /* 250ms @ 16kHz -> 16.0s loop */
    void *fp = fw_fopen(path, "wb");
    if (!fp) return;
    uint8_t hdr[44];
    write_wav_hdr(hdr, step_smp * 64u);
    fw_fwrite(hdr, 1u, 44u, fp);

    float pb1 = 0.0f, pb2 = 0.0f, pp = 0.0f, ph = 0.0f;
    const float isr = 1.0f / (float)WAV_SR;
    const float ist = 1.0f / (float)step_smp;

    for (uint32_t st = 0; st < 64u; st++) {
        float bf = BASS[st >> 2];
        float pf = PICK[st];
        float hf = HARM[st >> 1];
        float db1 = 2.0f * PI_F * bf * isr;
        float db2 = 2.0f * PI_F * (bf * 2.0f) * isr;
        float dp  = 2.0f * PI_F * pf * isr;
        float dh  = 2.0f * PI_F * hf * isr;
        uint8_t bass_hit = ((st & 1u) == 0u) ? 1u : 0u;

        for (uint32_t i = 0; i < step_smp; i++) {
            float t = (float)i * ist;
            float mix = 0.0f;
            if (bass_hit) {
                pb1 += db1; if (pb1 > 2.0f * PI_F) pb1 -= 2.0f * PI_F;
                pb2 += db2; if (pb2 > 2.0f * PI_F) pb2 -= 2.0f * PI_F;
                float eb = (i < 48u) ? ((float)i * (1.0f / 48.0f)) : (1.0f - t * 0.65f);
                mix += (f_sin(pb1) * 0.40f + f_sin(pb2) * 0.60f) * eb * 0.30f;
            }
            /* Plucked acoustic/banjo string with warm overtone decay */
            pp += dp; if (pp > 2.0f * PI_F) pp -= 2.0f * PI_F;
            float ep = (i < 24u) ? ((float)i * (1.0f / 24.0f)) : ((1.0f - t * 0.85f) * (1.0f - t * 0.45f));
            float pluck = f_sin(pp) * 0.72f + f_sin(pp * 2.0f) * (0.28f * (1.0f - t));
            mix += pluck * ep * 0.42f;

            /* Warm harmonica/pedal steel swell */
            if (hf > 1.0f) {
                ph += dh; if (ph > 2.0f * PI_F) ph -= 2.0f * PI_F;
                float eh = (i < 240u) ? ((float)i * (1.0f / 240.0f)) : (1.0f - t * 0.35f);
                float hs = f_sin(ph);
                float hq = hs >= 0.0f ? 0.16f : -0.16f;
                mix += (hs * 0.84f + hq) * eh * 0.26f;
            }

            int32_t s = (int32_t)(mix * 10500.0f);
            if (s > 32767) s = 32767;
            if (s < -32767) s = -32767;
            g_wav_buf[i] = (int16_t)s;
        }
        fw_fwrite(g_wav_buf, 2u, step_smp, fp);
    }
    fw_fflush(fp);
    fw_fclose(fp);
}

/* Track 2: Exciting Bluegrass/Country Fight Theme (6.4s fast 150 BPM loop when fish is hooked!) */
static void gen_country_fight(const char *path) {
    /* Driving Em -> G -> D -> C/D bluegrass fiddle & banjo roll! */
    static const float FBASS[16] = {
        164.81f, 246.94f, 196.00f, 293.66f, 293.66f, 220.00f, 261.63f, 293.66f,
        164.81f, 246.94f, 196.00f, 293.66f, 261.63f, 293.66f, 329.63f, 293.66f
    };
    static const float FIDDLE[32] = {
        659.3f, 784.0f, 987.8f, 784.0f,  1174.7f, 987.8f, 880.0f, 784.0f,
        880.0f, 987.8f, 1174.7f, 987.8f, 1318.5f, 1174.7f, 987.8f, 880.0f,
        784.0f, 987.8f, 1174.7f, 1318.5f, 1174.7f, 987.8f, 880.0f, 740.0f,
        659.3f, 740.0f, 880.0f, 987.8f,  1174.7f, 987.8f, 784.0f, 740.0f
    };

    const uint32_t step_smp = 2400u; /* 150ms @ 16kHz -> 4.8s fast thrilling loop */
    void *fp = fw_fopen(path, "wb");
    if (!fp) return;
    uint8_t hdr[44];
    write_wav_hdr(hdr, step_smp * 32u);
    fw_fwrite(hdr, 1u, 44u, fp);

    float pb1 = 0.0f, pb2 = 0.0f, pf = 0.0f, pn = 0.0f;
    const float isr = 1.0f / (float)WAV_SR;
    const float ist = 1.0f / (float)step_smp;

    for (uint32_t st = 0; st < 32u; st++) {
        float bf = FBASS[st >> 1];
        float ff = FIDDLE[st];
        float db1 = 2.0f * PI_F * bf * isr;
        float db2 = 2.0f * PI_F * (bf * 2.0f) * isr;
        float df  = 2.0f * PI_F * ff * isr;
        float dn  = 2.0f * PI_F * 1650.0f * isr;
        uint8_t tick = (st & 1u) ? 1u : 0u;

        for (uint32_t i = 0; i < step_smp; i++) {
            float t = (float)i * ist;
            pb1 += db1; if (pb1 > 2.0f * PI_F) pb1 -= 2.0f * PI_F;
            pb2 += db2; if (pb2 > 2.0f * PI_F) pb2 -= 2.0f * PI_F;
            pf  += df;  if (pf  > 2.0f * PI_F) pf  -= 2.0f * PI_F;

            float eb = (i < 24u) ? ((float)i * (1.0f / 24.0f)) : (1.0f - t * 0.65f);
            float ef = (i < 20u) ? ((float)i * (1.0f / 20.0f)) : (1.0f - t * 0.50f);
            float bass = (f_sin(pb1) * 0.40f + f_sin(pb2) * 0.60f) * eb;
            float fs = f_sin(pf);
            float fq = fs >= 0.0f ? 0.30f : -0.30f;
            float lead = (fs * 0.70f + fq) * ef;

            float perc = 0.0f;
            if (tick && i < 240u) {
                pn += dn; if (pn > 2.0f * PI_F) pn -= 2.0f * PI_F;
                float tr = (float)i * (1.0f / 240.0f);
                perc = f_sin(pn) * (1.0f - tr) * (1.0f - tr) * 0.25f;
            }

            int32_t s = (int32_t)((bass * 0.38f + lead * 0.54f + perc) * 12000.0f);
            if (s > 32767) s = 32767;
            if (s < -32767) s = -32767;
            g_wav_buf[i] = (int16_t)s;
        }
        fw_fwrite(g_wav_buf, 2u, step_smp, fp);
    }
    fw_fflush(fp);
    fw_fclose(fp);
}

static void gen_sfx_wavs(void) {
    /* Cast plop (130ms water drop) */
    {
        uint32_t n = 2080u; float ph = 0.0f;
        for (uint32_t i = 0; i < n; i++) {
            float t = (float)i / (float)n;
            float f = 380.0f + 540.0f * t * t;
            ph += 2.0f * PI_F * f / (float)WAV_SR;
            float e = (i < 32u ? (float)i / 32.0f : 1.0f - t) * (1.0f - t * 0.4f);
            g_wav_buf[i] = (int16_t)(f_sin(ph) * e * 22000.0f);
        }
        save_short_wav("/data/native/sr_cast.wav", n);
    }
    /* Bite alert (2 crisp bright pings) */
    {
        uint32_t n = 2400u; float ph = 0.0f;
        for (uint32_t i = 0; i < n; i++) {
            float f = (i < 1200u) ? 880.0f : 1318.5f;
            float lt = (float)(i % 1200u) / 1200.0f;
            ph += 2.0f * PI_F * f / (float)WAV_SR;
            float e = (1.0f - lt * 0.7f);
            g_wav_buf[i] = (int16_t)(f_sin(ph) * e * 26000.0f);
        }
        save_short_wav("/data/native/sr_bite.wav", n);
    }
    /* Trophy catch fanfare (4-note G-B-D-G country sparkle) */
    {
        static const float notes[4] = { 587.3f, 784.0f, 987.8f, 1568.0f };
        uint32_t st = 960u, n = st * 4u; float ph = 0.0f;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t ni = i / st;
            float lt = (float)(i % st) / (float)st;
            ph += 2.0f * PI_F * notes[ni] / (float)WAV_SR;
            float e = (1.0f - lt * 0.55f);
            float sn = f_sin(ph);
            g_wav_buf[i] = (int16_t)((sn * 0.75f + (sn >= 0.0f ? 0.25f : -0.25f)) * e * 24000.0f);
        }
        save_short_wav("/data/native/sr_catch.wav", n);
    }
    /* Line snap / fish escaped descending twang */
    {
        uint32_t n = 3200u; float ph = 0.0f;
        for (uint32_t i = 0; i < n; i++) {
            float t = (float)i / (float)n;
            float f = 620.0f - 360.0f * t;
            ph += 2.0f * PI_F * f / (float)WAV_SR;
            float e = (1.0f - t) * (1.0f - t * 0.3f);
            g_wav_buf[i] = (int16_t)(f_sin(ph) * e * 24000.0f);
        }
        save_short_wav("/data/native/sr_snap.wav", n);
    }
}

static void init_audio_assets(void) {
    if (g_wavs_ready) return;
    g_wavs_ready = 1u;
    if (file_exists("/data/native/sr_aud_v1.ok")) return;
    gen_sfx_wavs();
    gen_country_calm("/data/native/sr_calm.wav");
    gen_country_fight("/data/native/sr_fight.wav");
    void *fp = fw_fopen("/data/native/sr_aud_v1.ok", "wb");
    if (fp) { fw_fwrite("1", 1u, 1u, fp); fw_fflush(fp); fw_fclose(fp); }
}

/* =========================================================================
 *  ROGUELIKE FISHING WORLD, SPECIES & GAME STATE
 * ========================================================================= */
typedef struct {
    const char *name;
    uint16_t    body_col;
    uint16_t    hi_col;
    uint16_t    fin_col;
    float       min_lb;
    float       max_lb;
    float       min_depth;
    float       max_depth;
    float       strength;   /* pull force & surge speed */
    uint8_t     size_tier;  /* 0=small, 1=med, 2=big, 3=legendary */
    uint8_t     mystery_only;
} species_t;

static const species_t SPECIES[8] = {
    /* 0 */ { "SUN PERCH",      0xFC60u, 0xFFE6u, 0xE2A0u,  0.8f,   2.8f,  25.0f,  75.0f, 0.55f, 0u, 0u },
    /* 1 */ { "CORAL SNAPPER",  0xF2A9u, 0xFD74u, 0xC125u,  2.2f,   6.5f,  40.0f, 105.0f, 0.80f, 0u, 0u },
    /* 2 */ { "ROYAL ANGEL",    0x1C3Fu, 0xFFE0u, 0x0A16u,  3.0f,   8.5f,  35.0f, 100.0f, 0.90f, 1u, 0u },
    /* 3 */ { "BARRACUDA",      0x5E5Bu, 0xCEFFu, 0x2431u,  5.5f,  15.0f,  55.0f, 125.0f, 1.25f, 1u, 0u },
    /* 4 */ { "MAHI MAHI",      0x1F56u, 0xFFE4u, 0x0D8Au, 12.0f,  32.0f,  65.0f, 138.0f, 1.55f, 2u, 0u },
    /* 5 */ { "RED GROUPER",    0xC9C6u, 0xFA6Cu, 0x80A3u, 18.0f,  48.0f,  85.0f, 148.0f, 1.75f, 2u, 0u },
    /* 6 */ { "ABYSSAL TUNA",   0x235Au, 0x9E7Fu, 0x114Bu, 35.0f,  88.0f,  95.0f, 152.0f, 2.10f, 2u, 0u },
    /* 7 */ { "GOLD MARLIN",    0xFE60u, 0xFFF4u, 0x2E9Fu, 85.0f, 220.0f, 100.0f, 154.0f, 2.55f, 3u, 1u }
};

#define MAX_FISH      18
#define MAX_MYSTERY   3
#define MAX_BUBBLES   20
#define MAX_SPLASH    18
#define MAX_GULLS     3

typedef struct {
    float   x, y;       /* world coordinates (y = depth below WATER_Y: 16..155) */
    float   vx;
    float   weight;
    uint8_t sp;
    uint8_t dir;        /* 0=left, 1=right */
    uint8_t alive;
    uint8_t mystery_tag;
} world_fish_t;

typedef struct {
    float x;
    float radius;
    uint8_t discovered;
} mystery_spot_t;

typedef struct {
    float x, y, vy;
    uint8_t r;
} bubble_t;

typedef struct {
    float x, y, vx, vy;
    uint16_t col;
    uint8_t life;
} splash_t;

typedef struct {
    float x, y, vx;
    uint8_t phase;
} gull_t;

static struct {
    uint8_t  state;
    uint32_t frame;
    float    time_s;

    /* Settings (persisted) */
    int32_t  bgm_on;
    int32_t  sfx_on;
    int32_t  vol;
    float    best_lb;
    int32_t  total_caught;

    /* Boat & camera */
    float    boat_x;
    float    boat_vx;
    float    cam_x;
    uint8_t  boat_dir; /* 1=right, 0=left */

    /* Casting & hook */
    float    cast_power;    /* 0..1 */
    float    cast_spin_acc;
    uint8_t  cast_idle_f;
    float    hook_x, hook_y; /* world x, depth below WATER_Y */
    float    hook_target_y;
    float    hook_vx, hook_vy;
    uint8_t  hook_in_water;

    /* Bite & fight */
    int      hooked_idx;
    float    bite_timer;
    float    fish_dist;     /* 0 (boat) .. 100 (deep) */
    float    tension;       /* 0..100 */
    float    surge_timer;
    uint8_t  is_surging;    /* 1 = strong pull -> GIVE LINE! */
    float    rod_bend;      /* 0..1 */
    uint32_t last_vib_f;
    float    crown_vel;     /* recent crown delta */

    /* Last catch trophy */
    uint8_t  last_sp;
    float    last_lb;
    uint8_t  last_record;
    uint8_t  last_mystery;

    /* Attract mode demo state */
    float    demo_t;
    uint8_t  demo_step;     /* 0=sail, 1=cast, 2=fight */

    /* World entities */
    uint8_t        seabed[160]; /* height map across WORLD_W */
    mystery_spot_t spots[MAX_MYSTERY];
    world_fish_t   fish[MAX_FISH];
    bubble_t       bubbles[MAX_BUBBLES];
    splash_t       splashes[MAX_SPLASH];
    gull_t         gulls[MAX_GULLS];
} G;

/* ---- Audio Control Helpers ---- */
static void apply_vol(void) {
    void *loop = *(void * volatile *)0x3C4782B0u;
    if (loop) uv_pol_vol(loop, "Music", G.vol, NULL, NULL);
}

static void bgm_stop(void) {
    if (g_bgm_h != NULL) {
        uv_pl_close(g_bgm_h, 0, NULL);
        g_bgm_h = NULL;
    }
    g_bgm_track = 0u;
}

static void bgm_play(uint8_t track) {
    if (!g_page_alive) return;
    if (!G.bgm_on || track == 0u) { bgm_stop(); return; }
    if (g_bgm_h != NULL && g_bgm_track == track) return;
    bgm_stop();
    if (!g_wavs_ready) init_audio_assets();
    apply_vol();
    void *loop = *(void * volatile *)0x3C4782B0u;
    if (!loop) return;
    g_bgm_h = uv_pl_open(loop, "Music", NULL, NULL);
    if (!g_bgm_h) return;
    const char *path = (track == 2u) ? "/data/native/sr_fight.wav" : "/data/native/sr_calm.wav";
    uv_pl_prep(g_bgm_h, path, "", NULL, NULL, NULL);
    uv_pl_loop(g_bgm_h, -1, NULL, NULL);
    uv_pl_start(g_bgm_h, "Music", NULL, NULL);
    g_bgm_track = track;
}

static void play_sfx(const char *path) {
    if (!G.sfx_on || !g_page_alive) return;
    if (!g_wavs_ready) init_audio_assets();
    if (g_sfx_h == NULL) {
        void *loop = *(void * volatile *)0x3C4782B0u;
        if (!loop) return;
        g_sfx_h = uv_pl_open(loop, "Music", NULL, NULL);
        if (!g_sfx_h) return;
        g_sfx_used = 0u;
    } else if (g_sfx_used) {
        uv_pl_reset(g_sfx_h, NULL, NULL);
    }
    g_sfx_used = 1u;
    uv_pl_prep(g_sfx_h, path, "", NULL, NULL, NULL);
    uv_pl_start(g_sfx_h, "Music", NULL, NULL);
}

static void audio_shutdown(void) {
    g_page_alive = 0u;
    bgm_stop();
    if (g_sfx_h != NULL) {
        uv_pl_close(g_sfx_h, 0, NULL);
        g_sfx_h = NULL;
    }
    g_sfx_used = 0u;
}

/* ---- Config persistence ---- */
static void load_cfg(void) {
    G.bgm_on = 1;
    G.sfx_on = 1;
    G.vol    = 7;
    G.best_lb = 0.0f;
    G.total_caught = 0;

    void *fp = fw_fopen("/data/native/sr.cfg", "rb");
    if (!fp) return;
    uint32_t raw[6];
    uint32_t n = fw_fread(raw, 4u, 6u, fp);
    fw_fclose(fp);
    if (n == 6u && raw[0] == CFG_MAGIC_SR) {
        G.bgm_on = raw[1] ? 1 : 0;
        G.sfx_on = raw[2] ? 1 : 0;
        int32_t v = (int32_t)raw[3];
        if (v >= 1 && v <= 10) G.vol = v;
        G.best_lb = (float)raw[4] * 0.1f;
        G.total_caught = (int32_t)raw[5];
    }
}

static void save_cfg(void) {
    void *fp = fw_fopen("/data/native/sr.cfg", "wb");
    if (!fp) return;
    uint32_t raw[6] = {
        CFG_MAGIC_SR,
        (uint32_t)G.bgm_on,
        (uint32_t)G.sfx_on,
        (uint32_t)G.vol,
        (uint32_t)(G.best_lb * 10.0f + 0.5f),
        (uint32_t)G.total_caught
    };
    fw_fwrite(raw, 4u, 6u, fp);
    fw_fflush(fp);
    fw_fclose(fp);
}

/* ---- Roguelike World Generation ---- */
static void spawn_splash(float wx, float wy, int count, uint16_t col) {
    for (int k = 0; k < count; k++) {
        for (int i = 0; i < MAX_SPLASH; i++) {
            if (G.splashes[i].life == 0) {
                G.splashes[i].x = wx;
                G.splashes[i].y = wy;
                G.splashes[i].vx = rng_range(-1.8f, 1.8f);
                G.splashes[i].vy = rng_range(-2.6f, -0.7f);
                G.splashes[i].col = col;
                G.splashes[i].life = (uint8_t)(14 + (rng_u32() % 12u));
                break;
            }
        }
    }
}

static int in_mystery_spot(float wx) {
    for (int i = 0; i < MAX_MYSTERY; i++) {
        if (f_abs(wx - G.spots[i].x) <= G.spots[i].radius) return i;
    }
    return -1;
}

static void spawn_single_fish(int idx, uint8_t force_mystery, float near_x) {
    world_fish_t *f = &G.fish[idx];
    f->alive = 1u;
    f->mystery_tag = force_mystery;

    uint8_t sp;
    if (force_mystery) {
        /* Mystery '?' spots hold heavyweights & the Legendary Gold Marlin! */
        uint32_t r = rng_u32() % 100u;
        if (r < 32u)      sp = 7u; /* GOLD MARLIN */
        else if (r < 62u) sp = 6u; /* ABYSSAL TUNA */
        else if (r < 85u) sp = 5u; /* RED GROUPER */
        else              sp = 4u; /* MAHI MAHI */
        f->x = f_clamp(near_x + rng_range(-34.0f, 34.0f), 60.0f, WORLD_W - 60.0f);
    } else {
        uint32_t r = rng_u32() % 100u;
        if (r < 24u)      sp = 0u;
        else if (r < 46u) sp = 1u;
        else if (r < 64u) sp = 2u;
        else if (r < 79u) sp = 3u;
        else if (r < 90u) sp = 4u;
        else if (r < 97u) sp = 5u;
        else              sp = 6u;
        f->x = rng_range(50.0f, WORLD_W - 50.0f);
    }

    f->sp = sp;
    f->y = rng_range(SPECIES[sp].min_depth, SPECIES[sp].max_depth);
    float wmult = force_mystery ? rng_range(1.25f, 1.85f) : rng_range(0.85f, 1.15f);
    f->weight = rng_range(SPECIES[sp].min_lb, SPECIES[sp].max_lb) * wmult;
    f->dir = (uint8_t)(rng_u32() & 1u);
    float spd = rng_range(0.22f, 0.58f) * (sp == 3u ? 1.4f : 1.0f);
    f->vx = f->dir ? spd : -spd;
}

static void generate_roguelike_world(void) {
    /* Seed from live hardware tick so every run has a fresh ocean! */
    g_rng ^= lv_tick_get() * 2654435761u + 0x9E3779B9u;

    /* Generate 3 Mystery '?' deep trenches */
    G.spots[0].x = rng_range(260.0f, 440.0f);  G.spots[0].radius = 44.0f; G.spots[0].discovered = 0u;
    G.spots[1].x = rng_range(580.0f, 780.0f);  G.spots[1].radius = 46.0f; G.spots[1].discovered = 0u;
    G.spots[2].x = rng_range(940.0f, 1140.0f); G.spots[2].radius = 48.0f; G.spots[2].discovered = 0u;

    /* Seabed height map (depth below WATER_Y: 115..162) with deep trenches under '?' spots */
    for (int i = 0; i < 160; i++) {
        float wx = (float)i * (WORLD_W / 160.0f);
        float d = 136.0f + f_sin(wx * 0.015f) * 14.0f + f_sin(wx * 0.043f + 1.2f) * 7.0f;
        if (in_mystery_spot(wx) >= 0) d += 18.0f; /* deeper mysterious trench! */
        if (d > 162.0f) d = 162.0f;
        if (d < 112.0f) d = 112.0f;
        G.seabed[i] = (uint8_t)d;
    }

    /* Spawn fish: 12 normal reef fish + 6 mystery '?' monsters (2 per '?' trench) */
    for (int i = 0; i < 12; i++) spawn_single_fish(i, 0u, 0.0f);
    for (int m = 0; m < MAX_MYSTERY; m++) {
        spawn_single_fish(12 + m * 2,     1u, G.spots[m].x);
        spawn_single_fish(12 + m * 2 + 1, 1u, G.spots[m].x);
    }

    /* Ambient bubbles & seagulls */
    for (int i = 0; i < MAX_BUBBLES; i++) {
        G.bubbles[i].x = rng_range(0.0f, WORLD_W);
        G.bubbles[i].y = rng_range(12.0f, 155.0f);
        G.bubbles[i].vy = rng_range(0.18f, 0.45f);
        G.bubbles[i].r = (uint8_t)(1u + (rng_u32() & 1u));
    }
    for (int i = 0; i < MAX_GULLS; i++) {
        G.gulls[i].x = rng_range(0.0f, (float)FB_W);
        G.gulls[i].y = rng_range(14.0f, 52.0f);
        G.gulls[i].vx = rng_range(0.25f, 0.55f);
        G.gulls[i].phase = (uint8_t)(rng_u32() & 63u);
    }
    for (int i = 0; i < MAX_SPLASH; i++) G.splashes[i].life = 0u;

    G.boat_x = 180.0f;
    G.boat_vx = 0.0f;
    G.boat_dir = 1u;
    G.cam_x = G.boat_x - (float)(FB_W >> 1);
    if (G.cam_x < 0.0f) G.cam_x = 0.0f;
}

/* =========================================================================
 *  16-BIT PIXEL-ART SPRITES & SCENE RENDERER (Sega CD / Dave the Diver)
 * ========================================================================= */

/* Draw a detailed 16-bit pixel-art fish at screen (sx, sy) with wagging tail & scale */
static void draw_pixel_fish(int sx, int sy, uint8_t sp, uint8_t dir, float scale, uint32_t anim, uint8_t silhouette) {
    const species_t *s = &SPECIES[sp];
    uint16_t c_body = silhouette ? rgb565(12, 34, 58) : s->body_col;
    uint16_t c_hi   = silhouette ? rgb565(20, 52, 82) : s->hi_col;
    uint16_t c_fin  = silhouette ? rgb565(8, 24, 44)  : s->fin_col;
    uint16_t c_out  = rgb565(6, 14, 28);
    uint16_t c_eye  = silhouette ? rgb565(40, 88, 120) : rgb565(255, 255, 240);

    int rx = (int)(7.0f * scale);
    int ry = (int)((sp == 2u ? 5.8f : (sp == 3u || sp == 7u ? 3.2f : 4.2f)) * scale);
    if (rx < 4) rx = 4;
    if (ry < 2) ry = 2;
    int flip = dir ? 1 : -1;
    int wag = (int)(f_sin((float)anim * 0.28f) * (1.8f * scale));

    /* Tail fin (forked 16-bit silhouette with wag) */
    int tx = sx - flip * (rx + 1);
    for (int dx = 0; dx <= (int)(4.5f * scale); dx++) {
        int spread = 1 + (dx * ry) / (int)(3.5f * scale + 1.0f);
        int px_x = tx - flip * dx;
        for (int dy = -spread; dy <= spread; dy++) {
            /* Fork notch in center */
            if (dx > (int)(2.2f * scale) && (dy > -1 && dy < 1)) continue;
            px(px_x, sy + dy + (wag * dx) / (int)(4.5f * scale + 1.0f), c_fin);
        }
    }

    /* Dorsal fin */
    for (int dx = -rx / 2; dx <= rx / 3; dx++) {
        int fh = (int)((sp == 4u || sp == 7u ? 3.6f : 2.2f) * scale) - ((dx < 0 ? -dx : dx) / 3);
        if (fh < 1) fh = 1;
        for (int dy = 1; dy <= fh; dy++) {
            px(sx + flip * dx, sy - ry - dy + 1, c_fin);
        }
    }

    /* Marlin bill! */
    if (sp == 7u) {
        int blen = (int)(7.0f * scale);
        draw_line(sx + flip * rx, sy, sx + flip * (rx + blen), sy - 1, silhouette ? c_hi : rgb565(255, 244, 180));
    }

    /* Shaded oval body with 1px outline & highlight belly/back */
    int rx2 = rx * rx, ry2 = ry * ry;
    for (int dy = -ry - 1; dy <= ry + 1; dy++) {
        for (int dx = -rx - 1; dx <= rx + 1; dx++) {
            int d = dx * dx * ry2 + dy * dy * rx2;
            int lim = rx2 * ry2;
            if (d <= lim) {
                uint16_t col = c_body;
                if (dy < -ry / 3) col = c_hi;
                else if (dy > ry / 2) col = blend565(c_body, rgb565(245, 248, 255), 5u);
                /* Species stripes! */
                if (!silhouette && (sp == 2u || sp == 0u || sp == 4u) && (((dx + rx) & 3) == 0)) {
                    col = c_hi;
                }
                px(sx + flip * dx, sy + dy, col);
            } else if (d <= lim + (rx2 + ry2) * 2) {
                px(sx + flip * dx, sy + dy, c_out);
            }
        }
    }

    /* Eye */
    int ex = sx + flip * (rx - (int)(2.2f * scale) - 1);
    int ey = sy - (ry / 3);
    px(ex, ey, c_eye);
    if (!silhouette && scale >= 1.3f) {
        px(ex + flip, ey, c_out);
        px(ex, ey - 1, c_eye);
    }

    /* Legendary gold aura shimmer */
    if (sp == 7u && !silhouette && ((anim >> 2) & 1u)) {
        px_a(sx + flip * (rx / 2), sy - ry - 2, rgb565(255, 250, 180), 12u);
        px_a(sx - flip * (rx / 2), sy + ry + 2, rgb565(120, 240, 255), 12u);
    }
}

/* Draw the 16-bit wooden fishing boat, straw-hat Captain, and dynamic bending rod */
static void draw_boat_and_angler(int bx, int by, uint8_t dir, float rod_bend, float cast_power, int *tip_x, int *tip_y) {
    int flip = dir ? 1 : -1;
    uint16_t c_wood1 = rgb565(156, 86, 44);
    uint16_t c_wood2 = rgb565(112, 56, 26);
    uint16_t c_wood3 = rgb565(74, 34, 16);
    uint16_t c_red   = rgb565(220, 58, 52);
    uint16_t c_cream = rgb565(248, 236, 206);
    uint16_t c_out   = rgb565(24, 14, 12);

    /* Boat hull (44x14 curved wooden skiff) */
    for (int dy = 0; dy < 12; dy++) {
        int half_w = 22 - (dy * dy) / 14;
        int x0 = bx - half_w;
        int x1 = bx + half_w;
        uint16_t row_col = (dy < 2) ? c_cream : (dy < 5 ? c_red : (dy < 9 ? c_wood1 : c_wood2));
        for (int x = x0; x <= x1; x++) {
            uint16_t c = row_col;
            if (x == x0 || x == x1 || dy == 11) c = c_out;
            else if (dy == 0) c = c_cream;
            else if (dy == 6 && ((x & 3) == 0)) c = c_wood3;
            px(x, by + dy, c);
        }
    }
    /* Bow lantern with warm golden glow */
    int lx = bx + flip * 17;
    int ly = by - 5;
    fill_rect(lx - 1, ly, 3, 5, rgb565(60, 44, 34));
    px(lx, ly + 2, rgb565(255, 240, 120));
    px_a(lx - 2, ly + 2, rgb565(255, 210, 90), 6u);
    px_a(lx + 2, ly + 2, rgb565(255, 210, 90), 6u);
    px_a(lx, ly - 1, rgb565(255, 210, 90), 6u);

    /* Tackle box in stern */
    int tbx = bx - flip * 12;
    fill_rect(tbx - 4, by - 5, 8, 5, rgb565(184, 48, 42));
    fill_rect(tbx - 4, by - 5, 8, 1, rgb565(244, 198, 92));

    /* Captain (leans back when fighting a big fish!) */
    int lean = (int)(rod_bend * 4.0f);
    int ax = bx - flip * (2 + lean);
    int ay = by - 14;

    /* Blue fisherman shirt + overalls */
    fill_rect(ax - 3, ay + 5, 7, 8, rgb565(42, 118, 186));
    fill_rect(ax - 2, ay + 6, 5, 7, rgb565(28, 78, 138));
    /* Red bandana */
    fill_rect(ax - 3, ay + 4, 7, 2, rgb565(228, 54, 48));
    /* Face */
    fill_rect(ax - 2, ay, 5, 4, rgb565(246, 198, 152));
    px(ax + flip, ay + 1, c_out); /* eye */
    /* Yellow tropical straw hat */
    fill_rect(ax - 6, ay - 1, 13, 2, rgb565(242, 206, 86));
    fill_rect(ax - 4, ay - 4, 9, 3, rgb565(228, 182, 62));
    fill_rect(ax - 4, ay - 2, 9, 1, rgb565(204, 52, 46)); /* hat ribbon */

    /* Dynamic multi-segment bending bamboo fishing rod! */
    int hand_x = ax + flip * 4;
    int hand_y = ay + 6;
    float base_ang = (G.state == ST_CAST) ? (-1.0f - cast_power * 0.9f) : (-0.75f + rod_bend * 0.25f);
    float rx = (float)hand_x;
    float ry = (float)hand_y;
    for (int seg = 0; seg < 7; seg++) {
        float t = (float)seg / 6.0f;
        float bend = rod_bend * t * t * 1.45f;
        float ang = base_ang + bend;
        float len = 4.6f;
        float nx = rx + (float)flip * f_sin(PI_F * 0.5f - ang) * len;
        float ny = ry + f_sin(ang) * len;
        uint16_t rc = (seg < 3) ? rgb565(180, 128, 60) : rgb565(232, 202, 118);
        draw_line((int)rx, (int)ry, (int)nx, (int)ny, rc);
        rx = nx;
        ry = ny;
    }
    *tip_x = (int)rx;
    *tip_y = (int)ry;
}

/* Decode 216x257 128-color RGB565 RLE splash screen + live 16-bit pixel-art sparkle overlays */
static void render_splash(void) {
    uint32_t out = 0u;
    const uint32_t max_px = (uint32_t)(FB_W * FB_H);
    uint32_t i = 0u;
    while (i < SR_SPLASH_RLE_LEN && out < max_px) {
        uint8_t b = SR_SPLASH_RLE[i++];
        if (b >= 128u) {
            uint32_t run = (uint32_t)(b - 128u) + 2u;
            uint16_t col = SR_SPLASH_PAL[SR_SPLASH_RLE[i++] & 127u];
            if (out + run > max_px) run = max_px - out;
            while (run--) g_fb[out++] = col;
        } else {
            g_fb[out++] = SR_SPLASH_PAL[b];
        }
    }

    uint32_t fr = G.frame;

    /* Live animated seagulls gliding across the sunset sky */
    for (int g = 0; g < 2; g++) {
        int gx = (int)G.gulls[g].x;
        int gy = 54 + g * 12;
        int wing = ((fr + G.gulls[g].phase) >> 4) & 1u ? -2 : 1;
        uint16_t gc = rgb565(46, 20, 56);
        px(gx, gy, gc);
        px(gx - 2, gy + wing, gc); px(gx - 1, gy + (wing >> 1), gc);
        px(gx + 2, gy + wing, gc); px(gx + 1, gy + (wing >> 1), gc);
    }

    /* Animated golden water-glint sparkles & marlin shimmer */
    static const int16_t SPARK_X[8] = { 108, 122, 94, 146, 134, 30, 152, 86 };
    static const int16_t SPARK_Y[8] = { 104, 112, 118, 152, 166, 140, 184, 178 };
    for (int k = 0; k < 8; k++) {
        uint32_t ph = (fr + (uint32_t)k * 9u) & 31u;
        if (ph < 10u) {
            int sx = SPARK_X[k], sy = SPARK_Y[k];
            uint16_t sc = (ph < 5u) ? rgb565(255, 255, 224) : rgb565(255, 220, 110);
            px(sx, sy, sc);
            if (ph < 6u) {
                px_a(sx - 1, sy, sc, 10u); px_a(sx + 1, sy, sc, 10u);
                px_a(sx, sy - 1, sc, 10u); px_a(sx, sy + 1, sc, 10u);
            }
        }
    }

    /* Pulsing 16-bit prompt nestled cleanly in the dark cobalt reef space at bottom */
    if (((fr >> 4) & 1u) == 0u) {
        draw_box_frame(34, 228, FB_W - 68, 19, rgb565(8, 18, 40), rgb565(255, 212, 76), rgb565(255, 248, 190));
        draw_text_cx(FB_W / 2, 234, "CLICK CROWN TO PLAY", rgb565(255, 246, 168), rgb565(12, 18, 36), 1);
    }
}

/* Render the full 16-bit Sega CD / Dave the Diver scene into g_fb[216*257] */
static void render_scene(void) {
    if (G.state == ST_SPLASH) {
        render_splash();
        return;
    }
    int cam_i = (int)G.cam_x;
    uint32_t fr = G.frame;

    /* ---- 1. Dithered Golden-Hour Sunset Sky (y = 0..WATER_Y) ---- */
    static const uint8_t SKY_R[6] = { 26,  62, 138, 214, 248, 255 };
    static const uint8_t SKY_G[6] = { 28,  46,  66, 102, 152, 208 };
    static const uint8_t SKY_B[6] = { 74, 108, 122, 114,  96, 120 };

    for (int y = 0; y < WATER_Y; y++) {
        float fy = (float)y * (5.0f / (float)WATER_Y);
        int band = (int)fy;
        if (band > 4) band = 4;
        float frac = fy - (float)band;
        uint16_t c0 = rgb565(SKY_R[band], SKY_G[band], SKY_B[band]);
        uint16_t c1 = rgb565(SKY_R[band + 1], SKY_G[band + 1], SKY_B[band + 1]);
        uint16_t *row = &g_fb[y * FB_W];
        int dith = (frac > 0.35f && frac < 0.72f) ? 1 : 0;
        uint16_t flat = (frac >= 0.72f) ? c1 : c0;
        if (!dith) {
            for (int x = 0; x < FB_W; x++) row[x] = flat;
        } else {
            for (int x = 0; x < FB_W; x++) row[x] = ((x ^ y) & 1) ? c1 : c0;
        }
    }

    /* ---- 2. Glowing Setting Pixel Sun ---- */
    int sun_x = 148 - ((cam_i >> 4) & 63);
    int sun_y = WATER_Y - 14;
    draw_circle(sun_x, sun_y, 24, rgb565(255, 178, 92));
    draw_circle(sun_x, sun_y, 18, rgb565(255, 218, 116));
    draw_circle(sun_x, sun_y, 12, rgb565(255, 248, 186));

    /* ---- 3. Parallax Tropical Clouds & Volcanic Islands ---- */
    for (int c = 0; c < 4; c++) {
        int cx = ((c * 68 + 20 - (cam_i >> 3) + (int)(fr >> 3)) % (FB_W + 60)) - 30;
        int cy = 18 + (c & 1) * 14 + (c >> 1) * 6;
        fill_rect(cx - 14, cy, 28, 5, rgb565(255, 210, 168));
        fill_rect(cx - 8,  cy - 4, 16, 4, rgb565(255, 232, 198));
        fill_rect(cx - 16, cy + 4, 32, 2, rgb565(210, 120, 112));
    }

    /* Distant silhouette islands (0.2x parallax) */
    uint16_t c_isl = rgb565(72, 48, 86);
    uint16_t c_isl_hi = rgb565(118, 70, 98);
    for (int x = 0; x < FB_W; x++) {
        int wx = x + (cam_i >> 2);
        int h = (int)(f_sin((float)wx * 0.022f) * 10.0f + f_sin((float)wx * 0.055f) * 5.0f);
        if (h > 2) {
            for (int y = WATER_Y - h; y < WATER_Y; y++) {
                px(x, y, (y == WATER_Y - h) ? c_isl_hi : c_isl);
            }
        }
    }

    /* Gliding seagulls */
    for (int i = 0; i < MAX_GULLS; i++) {
        int gx = (int)G.gulls[i].x;
        int gy = (int)G.gulls[i].y;
        int wing = ((fr + G.gulls[i].phase) >> 4) & 1u ? -2 : 1;
        uint16_t gc = rgb565(42, 28, 54);
        px(gx, gy, gc);
        px(gx - 2, gy + wing, gc); px(gx - 1, gy + (wing >> 1), gc);
        px(gx + 2, gy + wing, gc); px(gx + 1, gy + (wing >> 1), gc);
    }

    /* ---- 4. Underwater Ocean Depth Gradient (Dave the Diver turquoise -> abyss!) ---- */
    static const uint8_t SEA_R[6] = {  16,  12,   8,   6,   4,   3 };
    static const uint8_t SEA_G[6] = { 164, 126,  86,  54,  30,  16 };
    static const uint8_t SEA_B[6] = { 188, 168, 146, 116,  82,  54 };

    for (int y = WATER_Y; y < FB_H; y++) {
        float fy = (float)(y - WATER_Y) * (5.0f / (float)(FB_H - WATER_Y));
        int band = (int)fy;
        if (band > 4) band = 4;
        float frac = fy - (float)band;
        uint16_t c0 = rgb565(SEA_R[band], SEA_G[band], SEA_B[band]);
        uint16_t c1 = rgb565(SEA_R[band + 1], SEA_G[band + 1], SEA_B[band + 1]);
        uint16_t *row = &g_fb[y * FB_W];
        int dith = (frac > 0.38f && frac < 0.72f) ? 1 : 0;
        uint16_t flat = (frac >= 0.72f) ? c1 : c0;
        if (!dith) {
            for (int x = 0; x < FB_W; x++) row[x] = flat;
        } else {
            for (int x = 0; x < FB_W; x++) row[x] = ((x ^ y) & 1) ? c1 : c0;
        }
    }

    /* ---- 5. Animated Diagonal Golden Sunbeams (God-Rays!) ---- */
    for (int r = 0; r < 4; r++) {
        int base_x = ((r * 64 + 18 - (cam_i >> 1)) % (FB_W + 40)) - 20;
        int sway = (int)(f_sin((float)fr * 0.03f + (float)r * 1.4f) * 6.0f);
        for (int dy = 2; dy < 92; dy += 2) {
            int x0 = base_x + sway + (dy >> 2);
            int w  = 6 + (dy >> 3);
            uint32_t a = (dy < 50) ? 3u : 2u;
            fill_rect_a(x0, WATER_Y + dy, w, 2, rgb565(140, 244, 240), a);
        }
    }

    /* ---- 6. Ocean Surface Waves & Golden Sun Reflection ---- */
    for (int x = 0; x < FB_W; x++) {
        int wx = x + cam_i;
        int wy = WATER_Y + (int)(f_sin((float)wx * 0.08f + (float)fr * 0.10f) * 2.0f);
        px(x, wy, rgb565(220, 252, 255));
        px(x, wy + 1, rgb565(64, 206, 224));
        /* Shimmering sunset reflection path under sun */
        int dist = x - sun_x;
        if (dist < 0) dist = -dist;
        if (dist < 28) {
            for (int ry = 2; ry < 16; ry += 3) {
                int sh = (int)(f_sin((float)(ry * 3 + (int)fr) * 0.18f) * 6.0f);
                if (dist < (26 - ry) + sh) {
                    px_a(x, wy + ry, rgb565(255, 224, 130), 8u);
                }
            }
        }
    }

    /* ---- 7. Mystery '?' Trench Glow & Floating Question Mark ---- */
    for (int m = 0; m < MAX_MYSTERY; m++) {
        int mx = (int)G.spots[m].x - cam_i;
        if (mx < -50 || mx > FB_W + 50) continue;
        /* Shimmering purple-gold underwater column */
        fill_rect_a(mx - 22, WATER_Y + 4, 44, FB_H - WATER_Y - 12, rgb565(132, 68, 220), 2u);
        fill_rect_a(mx - 10, WATER_Y + 4, 20, FB_H - WATER_Y - 12, rgb565(255, 204, 72), 2u);
        /* Bobbing golden '?' icon above surface */
        int qy = WATER_Y - 22 + (int)(f_sin((float)fr * 0.10f + (float)m) * 3.0f);
        draw_box_frame(mx - 9, qy - 2, 18, 17, rgb565(42, 18, 68), rgb565(255, 212, 72), rgb565(255, 248, 180));
        draw_text_cx(mx + 1, qy + 3, "?", rgb565(255, 234, 102), rgb565(32, 12, 48), 1);
    }

    /* ---- 8. Underwater Seabed, Swaying Kelp & Coral Reefs ---- */
    for (int x = 0; x < FB_W; x++) {
        int wx = x + cam_i;
        int hi = (wx * 160) / (int)WORLD_W;
        if (hi < 0) hi = 0;
        if (hi > 159) hi = 159;
        int sy = WATER_Y + G.seabed[hi];
        if (sy < FB_H) {
            px(x, sy, rgb565(212, 174, 114));     /* lit sand crest */
            px(x, sy + 1, rgb565(168, 128, 78));
            for (int y = sy + 2; y < FB_H; y++) {
                px(x, y, ((x + y) & 3) == 0 ? rgb565(96, 68, 44) : rgb565(126, 92, 58));
            }
        }
        /* Swaying kelp fronds every 24 world px */
        if ((wx % 24) == 0 && sy < FB_H - 4) {
            int kh = 18 + ((wx * 7) & 15);
            for (int k = 0; k < kh; k++) {
                int sway = (int)(f_sin((float)fr * 0.06f + (float)k * 0.18f + (float)wx * 0.1f) * 2.5f);
                uint16_t kc = (k & 2) ? rgb565(28, 152, 92) : rgb565(18, 108, 68);
                px(x + sway, sy - k, kc);
                px(x + sway + 1, sy - k, rgb565(14, 82, 54));
            }
        }
        /* Colorful coral fans every 46 world px */
        if ((wx % 46) == 12 && sy < FB_H - 6) {
            uint16_t cc = ((wx / 46) & 1) ? rgb565(238, 86, 134) : rgb565(246, 142, 62);
            fill_rect(x - 3, sy - 6, 7, 6, cc);
            px(x - 4, sy - 5, cc); px(x + 4, sy - 5, cc);
            px(x - 2, sy - 8, cc); px(x + 2, sy - 8, cc);
        }
    }

    /* ---- 9. Rising Air Bubbles ---- */
    for (int i = 0; i < MAX_BUBBLES; i++) {
        int bx = (int)G.bubbles[i].x - cam_i;
        int by = WATER_Y + (int)G.bubbles[i].y;
        if (bx >= 0 && bx < FB_W && by > WATER_Y + 2 && by < FB_H - 4) {
            px_a(bx, by, rgb565(180, 245, 255), 10u);
            if (G.bubbles[i].r > 1) px_a(bx + 1, by, rgb565(110, 210, 240), 6u);
        }
    }

    /* ---- 10. Swimming Pixel-Art Fish Underwater ---- */
    for (int i = 0; i < MAX_FISH; i++) {
        world_fish_t *f = &G.fish[i];
        if (!f->alive) continue;
        int fx = (int)f->x - cam_i;
        int fy = WATER_Y + (int)f->y;
        if (fx < -24 || fx > FB_W + 24) continue;
        /* Size scales visually with actual roguelike weight! */
        float sc = 0.78f + (float)SPECIES[f->sp].size_tier * 0.28f;
        /* Mystery fish appear as mysterious dark giant silhouettes until hooked! */
        uint8_t sil = (f->mystery_tag && i != G.hooked_idx) ? 1u : 0u;
        draw_pixel_fish(fx, fy, f->sp, f->dir, sc, fr + (uint32_t)i * 11u, sil);
    }

    /* ---- 11. Boat, Angler, Fishing Line & Hook ---- */
    int bx = (int)G.boat_x - cam_i;
    int bob = (int)(f_sin((float)fr * 0.08f) * 2.0f);
    int by = WATER_Y - 7 + bob;
    int tip_x = bx, tip_y = by - 20;
    draw_boat_and_angler(bx, by, G.boat_dir, G.rod_bend, G.cast_power, &tip_x, &tip_y);

    if (G.state == ST_CAST || G.state == ST_WAIT || G.state == ST_BITE || G.state == ST_FIGHT ||
        (G.state == ST_ATTRACT && G.demo_step >= 1)) {
        int hx = (int)G.hook_x - cam_i;
        int hy = WATER_Y + (int)G.hook_y;
        uint16_t lcol = (G.state == ST_FIGHT && G.tension > 70.0f)
            ? rgb565(255, 72, 64)
            : rgb565(235, 248, 255);
        draw_line(tip_x, tip_y, hx, hy, lcol);
        /* Red/white pixel bobber at water entry + shiny silver hook */
        if (G.hook_in_water) {
            int bob_x = (tip_x + hx * 2) / 3;
            int bob_y = WATER_Y + (G.state == ST_BITE ? 3 : 0);
            fill_rect(bob_x - 2, bob_y - 2, 4, 2, rgb565(240, 48, 44));
            fill_rect(bob_x - 2, bob_y,     4, 2, rgb565(250, 250, 250));
        }
        /* Hook + glowing lure */
        px(hx, hy, rgb565(255, 230, 120));
        px(hx + 1, hy + 1, rgb565(220, 235, 255));
        px(hx, hy + 2, rgb565(220, 235, 255));
        px(hx - 1, hy + 1, rgb565(255, 92, 92));
    }

    /* ---- 12. Water Splashes ---- */
    for (int i = 0; i < MAX_SPLASH; i++) {
        if (G.splashes[i].life > 0) {
            int sx = (int)G.splashes[i].x - cam_i;
            int sy = WATER_Y + (int)G.splashes[i].y;
            fill_rect(sx, sy, 2, 2, G.splashes[i].col);
        }
    }

    /* =====================================================================
     *  16-BIT RETRO UI OVERLAYS (Rendered crisp into the same pixel buffer!)
     * ===================================================================== */
    if (G.state == ST_ATTRACT) {
        /* SEGA CD-STYLE SHIMMERING SPLASH LOGO */
        uint16_t gold_hi = ((fr >> 3) & 1u) ? rgb565(255, 246, 152) : rgb565(255, 214, 78);
        draw_text_cx(FB_W / 2, 14, "SUNSET", gold_hi, rgb565(88, 28, 18), 3);
        draw_text_cx(FB_W / 2, 40, "REEF", rgb565(92, 244, 255), rgb565(12, 44, 78), 3);
        draw_text_cx(FB_W / 2, 66, "16-BIT FISHING", rgb565(255, 232, 184), rgb565(42, 18, 36), 1);

        /* LIVE TUTORIAL CARD AT BOTTOM (cycles with attract mode!) */
        draw_box_frame(10, 182, FB_W - 20, 64, rgb565(10, 22, 42), rgb565(242, 194, 88), rgb565(255, 242, 178));
        if (G.demo_step == 0) {
            draw_text_cx(FB_W / 2, 190, "1. TURN CROWN: SAIL", rgb565(112, 244, 255), rgb565(6, 14, 28), 1);
            draw_text_cx(FB_W / 2, 202, "FIND ? FOR BIG FISH!", rgb565(255, 224, 96), rgb565(6, 14, 28), 1);
        } else if (G.demo_step == 1) {
            draw_text_cx(FB_W / 2, 190, "2. SPIN CROWN: CAST", rgb565(112, 244, 255), rgb565(6, 14, 28), 1);
            draw_text_cx(FB_W / 2, 202, "CLICK ON ! TO HOOK!", rgb565(255, 136, 92), rgb565(6, 14, 28), 1);
        } else {
            draw_text_cx(FB_W / 2, 190, "3. CW:REEL  CCW:LINE", rgb565(120, 255, 152), rgb565(6, 14, 28), 1);
            draw_text_cx(FB_W / 2, 202, "STRONG BUZZ=GIVE LINE", rgb565(255, 96, 88), rgb565(6, 14, 28), 1);
        }
        if (((fr >> 4) & 1u) == 0u) {
            draw_text_cx(FB_W / 2, 224, "CLICK CROWN TO PLAY", rgb565(255, 248, 168), rgb565(24, 12, 6), 1);
        }
        return;
    }

    /* Compact top HUD bar during gameplay */
    {
        char buf[32];
        char *p = buf, *e = buf + sizeof(buf) - 1;
        p = fmt_s(p, e, "CATCH:");
        p = fmt_i(p, e, G.total_caught);
        *p = '\0';
        draw_text(8, 6, buf, rgb565(255, 242, 196), rgb565(20, 12, 28), 1);

        if (G.best_lb > 0.1f) {
            fmt_weight(buf, sizeof(buf), G.best_lb);
            draw_text(FB_W - text_len(buf) * 6 - 8, 6, buf, rgb565(255, 214, 88), rgb565(20, 12, 28), 1);
        }
    }

    if (G.state == ST_SAIL) {
        int ms = in_mystery_spot(G.boat_x);
        draw_box_frame(14, 216, FB_W - 28, 32, rgb565(10, 24, 46),
                       ms >= 0 ? rgb565(255, 212, 72) : rgb565(72, 178, 220),
                       rgb565(180, 240, 255));
        if (ms >= 0) {
            draw_text_cx(FB_W / 2, 222, "? MYSTERY TRENCH ?", rgb565(255, 228, 92), rgb565(20, 10, 32), 1);
            draw_text_cx(FB_W / 2, 234, "CLICK CROWN TO FISH!", rgb565(255, 255, 255), rgb565(10, 16, 28), 1);
        } else {
            draw_text_cx(FB_W / 2, 222, "< TURN CROWN: SAIL >", rgb565(140, 238, 255), rgb565(8, 16, 28), 1);
            draw_text_cx(FB_W / 2, 234, "CLICK CROWN TO CAST", rgb565(255, 240, 160), rgb565(8, 16, 28), 1);
        }
    } else if (G.state == ST_CAST) {
        draw_box_frame(18, 206, FB_W - 36, 42, rgb565(12, 24, 44), rgb565(255, 196, 72), rgb565(255, 242, 180));
        draw_text_cx(FB_W / 2, 213, "SPIN CROWN TO CAST!", rgb565(255, 236, 132), rgb565(16, 10, 24), 1);
        /* Power gauge */
        int gx = 30, gy = 228, gw = FB_W - 60, gh = 11;
        fill_rect(gx, gy, gw, gh, rgb565(18, 32, 54));
        int fill = (int)(G.cast_power * (float)(gw - 2));
        uint16_t gc = G.cast_power > 0.75f ? rgb565(255, 196, 48) : rgb565(64, 232, 164);
        if (fill > 0) fill_rect(gx + 1, gy + 1, fill, gh - 2, gc);
    } else if (G.state == ST_WAIT) {
        draw_box_frame(28, 222, FB_W - 56, 24, rgb565(10, 24, 46), rgb565(72, 178, 220), rgb565(160, 235, 255));
        draw_text_cx(FB_W / 2, 230, "WAITING FOR BITE...", rgb565(186, 242, 255), rgb565(8, 16, 28), 1);
    } else if (G.state == ST_BITE) {
        /* Dramatic flashing '!' bite alert! */
        uint16_t bc = ((fr >> 2) & 1u) ? rgb565(255, 72, 56) : rgb565(255, 214, 62);
        draw_box_frame(22, 26, FB_W - 44, 44, rgb565(52, 10, 16), bc, rgb565(255, 244, 180));
        draw_text_cx(FB_W / 2, 34, "! BITE !", bc, rgb565(24, 4, 8), 2);
        draw_text_cx(FB_W / 2, 55, "CLICK CROWN NOW!", rgb565(255, 255, 255), rgb565(24, 4, 8), 1);
    } else if (G.state == ST_FIGHT) {
        /* Tension meter + Distance meter + Action cue */
        draw_box_frame(10, 196, FB_W - 20, 54, rgb565(10, 20, 38),
                       G.is_surging ? rgb565(255, 72, 64) : rgb565(80, 212, 240),
                       rgb565(255, 240, 200));

        if (G.fish_dist <= 14.0f) {
            draw_text_cx(FB_W / 2, 202, "CLICK CROWN: HAUL!", rgb565(120, 255, 140), rgb565(8, 20, 12), 1);
        } else if (G.is_surging || G.tension > 72.0f) {
            draw_text_cx(FB_W / 2, 202, "GIVE LINE! << CCW", rgb565(255, 92, 82), rgb565(32, 6, 6), 1);
        } else {
            draw_text_cx(FB_W / 2, 202, "REEL IN! CW >>", rgb565(120, 255, 168), rgb565(6, 20, 12), 1);
        }

        /* Tension bar */
        draw_text(18, 216, "LINE", rgb565(220, 232, 245), 0, 1);
        int bx0 = 48, bw = FB_W - 66;
        fill_rect(bx0, 216, bw, 8, rgb565(22, 30, 48));
        int tf = (int)((G.tension / 100.0f) * (float)(bw - 2));
        uint16_t tc = G.tension > 72.0f ? rgb565(255, 64, 56) : (G.tension > 45.0f ? rgb565(255, 206, 62) : rgb565(68, 236, 138));
        if (tf > 0) fill_rect(bx0 + 1, 217, tf, 6, tc);

        /* Distance bar */
        draw_text(18, 231, "DIST", rgb565(220, 232, 245), 0, 1);
        fill_rect(bx0, 231, bw, 8, rgb565(22, 30, 48));
        int df = (int)(((100.0f - G.fish_dist) / 100.0f) * (float)(bw - 2));
        if (df > 0) fill_rect(bx0 + 1, 232, df, 6, rgb565(72, 214, 255));
    } else if (G.state == ST_CATCH) {
        /* TROPHY CATCH SHOWCASE CARD */
        draw_box_frame(14, 34, FB_W - 28, 188, rgb565(18, 28, 52), rgb565(255, 212, 76), rgb565(255, 248, 192));
        draw_text_cx(FB_W / 2, 44, G.last_record ? "NEW RECORD!" : "NICE CATCH!", rgb565(255, 224, 82), rgb565(36, 18, 6), 2);

        /* Large detailed 16-bit fish portrait! */
        draw_pixel_fish(FB_W / 2, 108, G.last_sp, 1u, 2.6f, fr, 0u);

        draw_text_cx(FB_W / 2, 146, SPECIES[G.last_sp].name, rgb565(120, 244, 255), rgb565(8, 18, 32), 1);

        char wbuf[24];
        fmt_weight(wbuf, sizeof(wbuf), G.last_lb);
        draw_text_cx(FB_W / 2, 162, wbuf, rgb565(255, 248, 178), rgb565(28, 16, 6), 2);

        const char *stars = (SPECIES[G.last_sp].size_tier == 3u) ? "**** LEGEND ****" :
                            (SPECIES[G.last_sp].size_tier == 2u) ? "*** TROPHY ***" :
                            (SPECIES[G.last_sp].size_tier == 1u) ? "** RARE **" : "* CATCH *";
        draw_text_cx(FB_W / 2, 186, stars, rgb565(255, 198, 72), rgb565(16, 10, 20), 1);
        draw_text_cx(FB_W / 2, 204, "CLICK CROWN: SAIL", rgb565(200, 232, 255), rgb565(8, 14, 24), 1);
    } else if (G.state == ST_ESCAPE) {
        draw_box_frame(18, 74, FB_W - 36, 108, rgb565(42, 14, 20), rgb565(255, 86, 76), rgb565(255, 192, 180));
        draw_text_cx(FB_W / 2, 90, "LINE SNAPPED!", rgb565(255, 104, 88), rgb565(24, 4, 8), 2);
        draw_text_cx(FB_W / 2, 118, "GIVE LINE ON STRONG", rgb565(255, 230, 172), rgb565(24, 4, 8), 1);
        draw_text_cx(FB_W / 2, 132, "VIBRATION (CCW)!", rgb565(255, 230, 172), rgb565(24, 4, 8), 1);
        draw_text_cx(FB_W / 2, 158, "CLICK CROWN: RETRY", rgb565(200, 238, 255), rgb565(12, 6, 10), 1);
    }
}

/* =========================================================================
 *  GAMEPLAY SIMULATION & MULTI-LEVEL HAPTICS
 * ========================================================================= */
static void start_cast_launch(void) {
    float p = f_clamp(G.cast_power, 0.25f, 1.0f);
    G.state = ST_WAIT;
    G.hook_in_water = 0u;
    G.hook_x = G.boat_x + (G.boat_dir ? 24.0f : -24.0f);
    G.hook_y = -12.0f;
    G.hook_vx = (G.boat_dir ? 1.0f : -1.0f) * (1.2f + p * 1.4f);
    G.hook_vy = -1.8f;
    G.hook_target_y = 32.0f + p * 116.0f; /* deeper cast reaches mystery monsters! */
    G.cast_power = 0.0f;
    play_sfx("/data/native/sr_cast.wav");
}

static void start_fight(int fish_idx) {
    G.state = ST_FIGHT;
    G.hooked_idx = fish_idx;
    world_fish_t *f = &G.fish[fish_idx];
    const species_t *s = &SPECIES[f->sp];
    G.fish_dist = 48.0f + (float)s->size_tier * 16.0f; /* bigger fish need longer to reel in! */
    G.tension = 28.0f;
    G.is_surging = 0u;
    G.surge_timer = rng_range(1.2f, 2.4f);
    G.rod_bend = 0.55f;
    bgm_play(2u); /* Switch to exciting country fight music! */
    fw_vib_play((uint8_t)(2u + s->size_tier));
}

static void complete_catch(void) {
    world_fish_t *f = &G.fish[G.hooked_idx];
    G.last_sp = f->sp;
    G.last_lb = f->weight;
    G.last_mystery = f->mystery_tag;
    G.last_record = (f->weight > G.best_lb) ? 1u : 0u;
    if (G.last_record) G.best_lb = f->weight;
    G.total_caught++;
    save_cfg();

    /* Respawn a fresh roguelike fish elsewhere */
    float mx = f->mystery_tag ? G.spots[rng_u32() % MAX_MYSTERY].x : 0.0f;
    spawn_single_fish(G.hooked_idx, f->mystery_tag, mx);
    G.hooked_idx = -1;
    G.rod_bend = 0.0f;
    G.state = ST_CATCH;
    spawn_splash(G.boat_x + (G.boat_dir ? 24.0f : -24.0f), 0.0f, 14, rgb565(220, 252, 255));
    bgm_play(1u); /* Back to calm meditative country! */
    play_sfx("/data/native/sr_catch.wav");
    fw_vib_play(3u);
}

static void step_world_ambient(float dt) {
    /* Update bubbles */
    for (int i = 0; i < MAX_BUBBLES; i++) {
        G.bubbles[i].y -= G.bubbles[i].vy * dt;
        if (G.bubbles[i].y < 4.0f) {
            G.bubbles[i].y = rng_range(120.0f, 155.0f);
            G.bubbles[i].x = rng_range(0.0f, WORLD_W);
        }
    }
    /* Update seagulls */
    for (int i = 0; i < MAX_GULLS; i++) {
        G.gulls[i].x += G.gulls[i].vx * dt;
        if (G.gulls[i].x > (float)FB_W + 10.0f) G.gulls[i].x = -10.0f;
    }
    /* Update splashes */
    for (int i = 0; i < MAX_SPLASH; i++) {
        if (G.splashes[i].life > 0) {
            G.splashes[i].x += G.splashes[i].vx * dt;
            G.splashes[i].y += G.splashes[i].vy * dt;
            G.splashes[i].vy += 0.14f * dt;
            G.splashes[i].life--;
        }
    }
    /* Update swimming fish */
    for (int i = 0; i < MAX_FISH; i++) {
        world_fish_t *f = &G.fish[i];
        if (!f->alive) continue;
        if (G.state == ST_FIGHT && i == G.hooked_idx) continue;

        /* During WAIT, nearby fish are drawn toward the hook! */
        if (G.state == ST_WAIT && G.hook_in_water) {
            float dx = G.hook_x - f->x;
            float dy = G.hook_y - f->y;
            float d2 = dx * dx + dy * dy;
            float attract_r = f->mystery_tag ? 48.0f : 62.0f; /* mystery fish are shyer! */
            if (d2 < attract_r * attract_r) {
                float d = f_sqrt(d2) + 0.01f;
                float spd = f->mystery_tag ? 0.35f : 0.52f;
                f->x += (dx / d) * spd * dt;
                f->y += (dy / d) * spd * dt;
                f->dir = (dx >= 0.0f) ? 1u : 0u;
                /* Proximity haptic micro-tick as fish approaches hook! */
                if (d < 34.0f) {
                    uint32_t gap = d < 16.0f ? 10u : 22u;
                    if ((G.frame - G.last_vib_f) >= gap) {
                        G.last_vib_f = G.frame;
                        fw_vib_play(1u); /* CROWN micro-tick proximity feel */
                    }
                }
                /* BITE! */
                if (d < 9.0f) {
                    G.state = ST_BITE;
                    G.hooked_idx = i;
                    G.bite_timer = 1.65f; /* reaction window in seconds */
                    spawn_splash(G.hook_x, 0.0f, 8, rgb565(255, 255, 255));
                    play_sfx("/data/native/sr_bite.wav");
                    fw_vib_play((uint8_t)(2u + SPECIES[f->sp].size_tier));
                }
                continue;
            }
        }

        f->x += f->vx * dt;
        if (f->x < 32.0f) { f->x = 32.0f; f->vx = f_abs(f->vx); f->dir = 1u; }
        if (f->x > WORLD_W - 32.0f) { f->x = WORLD_W - 32.0f; f->vx = -f_abs(f->vx); f->dir = 0u; }
        /* Keep mystery monsters near their '?' trench */
        if (f->mystery_tag && in_mystery_spot(f->x) < 0) {
            f->vx = -f->vx;
            f->dir ^= 1u;
        }
    }
}

static void step_game(float dt) {
    G.frame++;
    G.time_s += dt * (1.0f / 60.0f);
    step_world_ambient(dt);

    if (G.state == ST_SPLASH) {
        G.demo_t += dt * (1.0f / 60.0f);
        if (G.demo_t >= 7.0f) {
            G.demo_t = 0.0f;
            G.demo_step = 0u;
            G.state = ST_ATTRACT;
        }
    } else if (G.state == ST_ATTRACT) {
        /* Autonomous live tutorial demo! */
        G.demo_t += dt * (1.0f / 60.0f);
        if (G.demo_t < 4.5f) {
            G.demo_step = 0u;
            G.boat_x += 0.65f * dt;
            if (G.boat_x > WORLD_W - 220.0f) G.boat_x = 160.0f;
            G.boat_dir = 1u;
            G.rod_bend = 0.0f;
            G.hook_in_water = 0u;
        } else if (G.demo_t < 8.5f) {
            G.demo_step = 1u;
            G.hook_in_water = 1u;
            G.hook_x = G.boat_x + 42.0f;
            G.hook_y = 20.0f + (G.demo_t - 4.5f) * 20.0f;
            G.rod_bend = 0.15f;
        } else if (G.demo_t < 13.0f) {
            G.demo_step = 2u;
            G.hook_in_water = 1u;
            G.hook_x = G.boat_x + 36.0f + f_sin(G.time_s * 9.0f) * 6.0f;
            G.hook_y = 78.0f - (G.demo_t - 8.5f) * 12.0f;
            G.rod_bend = 0.72f + f_sin(G.time_s * 12.0f) * 0.18f;
        } else {
            G.demo_t = 0.0f;
            G.state = ST_SPLASH; /* Cycle back to full pixel-art splash! */
        }
    } else if (G.state == ST_SAIL) {
        G.boat_x = f_clamp(G.boat_x + G.boat_vx * dt, 48.0f, WORLD_W - 48.0f);
        G.boat_vx *= 0.84f;
        G.rod_bend *= 0.85f;
    } else if (G.state == ST_CAST) {
        if (G.cast_spin_acc > 0.01f) {
            G.cast_idle_f++;
            if (G.cast_idle_f > 18u || G.cast_power >= 0.98f) {
                start_cast_launch();
            }
        }
    } else if (G.state == ST_WAIT) {
        if (!G.hook_in_water) {
            G.hook_x += G.hook_vx * dt;
            G.hook_y += G.hook_vy * dt;
            G.hook_vy += 0.16f * dt;
            if (G.hook_y >= 0.0f) {
                G.hook_in_water = 1u;
                G.hook_y = 1.0f;
                G.hook_vx = 0.0f;
                G.hook_vy = 0.9f;
                spawn_splash(G.hook_x, 0.0f, 10, rgb565(220, 252, 255));
            }
        } else {
            float diff = G.hook_target_y - G.hook_y;
            G.hook_y += f_clamp(diff * 0.05f, -0.9f, 1.1f) * dt;
            G.hook_y = f_clamp(G.hook_y, 16.0f, 152.0f);
        }
        G.rod_bend = 0.12f;
    } else if (G.state == ST_BITE) {
        G.bite_timer -= dt * (1.0f / 60.0f);
        G.rod_bend = 0.45f + f_sin(G.time_s * 24.0f) * 0.12f;
        if (G.bite_timer <= 0.0f) {
            /* Missed the bite -> back to waiting */
            G.state = ST_WAIT;
            G.hooked_idx = -1;
        }
    } else if (G.state == ST_FIGHT) {
        world_fish_t *f = &G.fish[G.hooked_idx];
        const species_t *s = &SPECIES[f->sp];

        /* Fish alternates between calm swim and violent SURGE! */
        G.surge_timer -= dt * (1.0f / 60.0f);
        if (G.surge_timer <= 0.0f) {
            G.is_surging ^= 1u;
            G.surge_timer = G.is_surging
                ? rng_range(0.9f, 1.8f + (float)s->size_tier * 0.25f)
                : rng_range(1.2f, 2.3f);
        }

        /* Natural fish pull & tension dynamics */
        if (G.is_surging) {
            G.tension += (0.34f * s->strength) * dt;
            G.fish_dist = f_min(100.0f, G.fish_dist + 0.18f * s->strength * dt);
            /* Strong warning vibration so player FEELS they must give line! */
            uint32_t vgap = (G.tension > 75.0f) ? 8u : 14u;
            if ((G.frame - G.last_vib_f) >= vgap) {
                G.last_vib_f = G.frame;
                fw_vib_play(G.tension > 75.0f ? 5u : 4u);
            }
        } else {
            G.tension = f_max(8.0f, G.tension - 0.18f * dt);
            /* Size-based haptic feedback while reeling */
            if (f_abs(G.crown_vel) > 0.5f && (G.frame - G.last_vib_f) >= 12u) {
                G.last_vib_f = G.frame;
                fw_vib_play((uint8_t)(1u + s->size_tier));
            }
        }
        G.crown_vel *= 0.7f;

        /* Position hooked fish along the line toward boat */
        float ratio = G.fish_dist * 0.01f;
        float thrash = f_sin(G.time_s * (G.is_surging ? 18.0f : 8.0f)) * (G.is_surging ? 8.0f : 3.0f);
        f->x = G.boat_x + (G.boat_dir ? 1.0f : -1.0f) * (20.0f + ratio * 64.0f) + thrash;
        f->y = 10.0f + ratio * 112.0f;
        f->dir = (thrash >= 0.0f) ? 1u : 0u;
        G.hook_x = f->x;
        G.hook_y = f->y;
        G.rod_bend = f_clamp(G.tension * 0.01f, 0.25f, 1.0f);

        if (G.is_surging && ((G.frame & 7u) == 0u)) {
            spawn_splash(f->x, 0.0f, 3, rgb565(220, 252, 255));
        }

        /* Line snap check! */
        if (G.tension >= 100.0f) {
            G.state = ST_ESCAPE;
            G.hooked_idx = -1;
            G.rod_bend = 0.0f;
            bgm_play(1u);
            play_sfx("/data/native/sr_snap.wav");
            fw_vib_play(6u);
        } else if (G.fish_dist <= 2.0f) {
            complete_catch();
        }
    }

    /* Smooth camera follow */
    float target_cam = G.boat_x - (float)(FB_W >> 1);
    target_cam = f_clamp(target_cam, 0.0f, WORLD_W - (float)FB_W);
    G.cam_x += (target_cam - G.cam_x) * 0.14f;
}

/* =========================================================================
 *  CROWN, CLICK & POWER BUTTON INPUT
 * ========================================================================= */
static void on_crown_msg(const miwear_msg_t *msg) {
    if (!msg || !msg->payload) return;
    const rw6_crown_payload_t *cp = (const rw6_crown_payload_t *)msg->payload;
    if (cp->type != CROWN_EVT_BEGIN && cp->type != CROWN_EVT_MOVE) return;

    float d = (float)cp->delta;
    G.crown_vel = d;

    if (G.state == ST_SAIL) {
        G.boat_vx = f_clamp(G.boat_vx + d * 0.42f, -4.5f, 4.5f);
        if (d > 0.5f) G.boat_dir = 1u;
        else if (d < -0.5f) G.boat_dir = 0u;
    } else if (G.state == ST_CAST) {
        float ad = f_abs(d);
        G.cast_spin_acc += ad;
        G.cast_power = f_clamp(G.cast_power + ad * 0.018f, 0.0f, 1.0f);
        G.cast_idle_f = 0u;
    } else if (G.state == ST_WAIT && G.hook_in_water) {
        /* Gentle jigging / depth adjustment */
        G.hook_target_y = f_clamp(G.hook_target_y + d * 1.4f, 18.0f, 150.0f);
    } else if (G.state == ST_FIGHT && G.hooked_idx >= 0) {
        const species_t *s = &SPECIES[G.fish[G.hooked_idx].sp];
        if (d > 0.0f) {
            /* CW = REEL IN! Pulls fish closer, raises tension (dangerous during SURGE!) */
            float pull = d * (0.48f / (0.65f + s->strength * 0.45f));
            G.fish_dist = f_max(0.0f, G.fish_dist - pull);
            float t_add = d * (G.is_surging ? 1.65f * s->strength : 0.42f * s->strength);
            G.tension = f_min(100.0f, G.tension + t_add);
        } else if (d < 0.0f) {
            /* CCW = GIVE LINE! Relieves tension quickly at a small distance cost */
            float give = -d;
            G.tension = f_max(5.0f, G.tension - give * 1.45f);
            G.fish_dist = f_min(100.0f, G.fish_dist + give * 0.18f);
        }
    }
}

static void handle_action_click(void) {
    if (G.state == ST_SPLASH || G.state == ST_ATTRACT) {
        generate_roguelike_world();
        G.state = ST_SAIL;
        bgm_play(1u);
    } else if (G.state == ST_SAIL) {
        G.state = ST_CAST;
        G.cast_power = 0.0f;
        G.cast_spin_acc = 0.0f;
        G.cast_idle_f = 0u;
        G.boat_vx = 0.0f;
    } else if (G.state == ST_CAST) {
        if (G.cast_power < 0.25f) G.cast_power = 0.55f;
        start_cast_launch();
    } else if (G.state == ST_WAIT) {
        /* Reel back to sail somewhere else */
        G.state = ST_SAIL;
        G.hook_in_water = 0u;
    } else if (G.state == ST_BITE) {
        /* Hook the fish! */
        if (G.hooked_idx >= 0) start_fight(G.hooked_idx);
    } else if (G.state == ST_FIGHT) {
        /* Click crown to haul fish out when close! */
        if (G.fish_dist <= 16.0f) complete_catch();
    } else if (G.state == ST_CATCH || G.state == ST_ESCAPE) {
        G.state = ST_SAIL;
        G.hook_in_water = 0u;
    }
}

static int page_on_keyevent(void *page, void *ev) {
    (void)page;
    if (!ev) return 0;
    uint32_t key = *(const uint32_t *)ev;

    if (key == RW6_KEY_CROWN_SHORT) {
        handle_action_click();
        return 1;
    }
    if (key == RW6_KEY_POWER_SHORT) {
        fw_go_home(0);
        return 1;
    }
    return 0;
}

static void on_screen_click(lv_event_t *e) {
    (void)e;
    handle_action_click();
}

/* =========================================================================
 *  LVGL LIFECYCLE & HOT-RELOAD MODULE HOOKS
 * ========================================================================= */
static lv_obj_t   *ui_fb_img     = NULL;
static lv_timer_t *g_frame_timer = NULL;
static void       *g_crown_sub   = NULL;
static uint32_t    g_last_ms     = 0u;

static void on_frame_timer(lv_timer_t *t) {
    (void)t;
    uint32_t now = lv_tick_get();
    uint32_t dt_ms = (g_last_ms != 0u) ? (now - g_last_ms) : 16u;
    g_last_ms = now;
    float dt = f_clamp((float)dt_ms * 0.06f, 0.4f, 2.2f);

    step_game(dt);
    render_scene();
    if (ui_fb_img) lv_obj_invalidate(ui_fb_img);
}

static int page_on_create(void *page, lv_obj_t *root, void *data) {
    (void)data;
    g_page_alive = 1u;
    g_last_ms = 0u;
    if (page) ((miwear_page_t *)page)->on_keyevent = (void *)page_on_keyevent;

    load_cfg();
    generate_roguelike_world();
    G.state = ST_SPLASH;
    G.demo_t = 0.0f;
    G.demo_step = 0u;
    G.hooked_idx = -1;

    g_fb_dsc.header.magic      = LV_IMAGE_HEADER_MAGIC;
    g_fb_dsc.header.cf         = LV_COLOR_FORMAT_RGB565;
    g_fb_dsc.header.flags      = 0u;
    g_fb_dsc.header.w          = FB_W;
    g_fb_dsc.header.h          = FB_H;
    g_fb_dsc.header.stride     = FB_W * 2u;
    g_fb_dsc.header.reserved_2 = 0u;
    g_fb_dsc.data_size         = FB_W * FB_H * 2u;
    g_fb_dsc.data              = (const uint8_t *)g_fb;
    g_fb_dsc.reserved          = NULL;
    g_fb_dsc.reserved_2        = NULL;

    render_scene();

    ui_fb_img = lv_image_create(root, 0);
    lv_set_pos(ui_fb_img, 0, 0);
    lv_set_size(ui_fb_img, SCREEN_W, SCREEN_H);
    lv_image_set_src(ui_fb_img, &g_fb_dsc);
    lv_image_set_scale(ui_fb_img, 512u);       /* Crisp 2x nearest-neighbor 216x257 -> 432x514! */
    lv_image_set_antialias(ui_fb_img, 0u);
    lv_obj_add_flag(ui_fb_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_fb_img, on_screen_click, LV_EVENT_CLICKED, NULL);

    g_crown_sub = msg_subscribe(MIWEAR_MSG_CROWN, on_crown_msg, NULL, NULL);
    g_frame_timer = lv_timer_create(on_frame_timer, 12u, NULL);
    bgm_play(1u); /* Start meditative country right on splash! */
    return 0;
}

static int page_on_destroy(void *page, lv_obj_t *root, void *data) {
    (void)root; (void)data;
    if (page) ((miwear_page_t *)page)->on_keyevent = NULL;
    if (g_frame_timer) { lv_timer_delete(g_frame_timer); g_frame_timer = NULL; }
    if (g_crown_sub)   { msg_unsubscribe(g_crown_sub);   g_crown_sub = NULL; }
    audio_shutdown();
    save_cfg();
    ui_fb_img = NULL;
    return 0;
}

static int page_on_signal(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)root; (void)data;
    return 0;
}

#ifdef RW6_HOTLOAD_MODULE
static rw6_app_hooks_t *g_bound_hooks = NULL;

__attribute__((constructor, used, section(".text")))
int module_initialize(void) {
    rw6_app_hooks_t *h = rw6_read_hooks_ptr("/tmp/sr_hooks.ptr");
    if (h) {
        h->on_create  = page_on_create;
        h->on_destroy = page_on_destroy;
        h->on_signal  = page_on_signal;
        h->version++;
        g_bound_hooks = h;
    }
    return 0;
}

__attribute__((destructor, used, section(".text")))
void module_uninitialize(void) {
    if (g_bound_hooks && g_bound_hooks->on_create == page_on_create) {
        g_bound_hooks->on_create  = NULL;
        g_bound_hooks->on_destroy = NULL;
        g_bound_hooks->on_signal  = NULL;
    }
    g_bound_hooks = NULL;
}
#endif
