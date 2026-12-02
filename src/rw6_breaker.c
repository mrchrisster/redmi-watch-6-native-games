/*
 * rw6_breaker.c (v4 - Synthesized Arcade Audio, 60 FPS Dirty-Tracked Engine, FX Toggle & 0.50 Default Sens)
 *
 * Native 60 fps Sideways Crown Breaker for Redmi Watch 6 (miwear.watch.p65gl, fw 3.200.085)
 *   - Direct native optical crown input (MIWEAR_MSG_CROWN=2: events 17 BEGIN & 18 MOVE)
 *   - Default crown sensitivity 0.50 (8-step stepper 0.15..1.50 + live right-edge paddle preview)
 *   - Synthesized retro arcade WAV audio via native non-blocking media player (SFX: ON/OFF)
 *   - Huge 60 fps optimization via strict dirty-state tracking (zero redundant full-screen invalidations)
 *   - Dedicated FX: ON / OFF toggle (FX: OFF disables particles/trails/shake/gradients for max FPS)
 *   - Built-in Montserrat 20 / 24 / 48 fonts + persisted settings & high score (/data/native/cb.cfg)
 *
 * Zero external symbols (no libc / no libm / no __aeabi_*), zero .rel.rodata.
 */

#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"
#ifdef RW6_HOTLOAD_MODULE
#include "rw6_hotload.h"
#endif

#define SCREEN_W        432
#define SCREEN_H        514
#define APP_ID          0xC4u
#define PAGE_ID         0x00u

/* Sideways arena geometry */
#define WALL_L          22.0f
#define WALL_T          46.0f
#define WALL_B          492.0f
#define PADDLE_X        386.0f
#define PADDLE_W        22.0f
#define PADDLE_H        96.0f
#define WIDE_EXTRA      24.0f
#define PADDLE_MIN_Y    WALL_T
#define PADDLE_MAX_Y    (WALL_B - PADDLE_H)

#define BALL_R          10.0f
#define MAX_BALLS       3
#define TRAIL_LEN       3
#define MAX_PICKUPS     2
#define PICKUP_R        16.0f

#define COLS            6
#define ROWS            8
#define BRICK_CNT       (COLS * ROWS)
#define BRICK_W         30.0f
#define BRICK_H         48.0f
#define BRICK_X0        34.0f
#define BRICK_Y0        54.0f
#define BRICK_DX        35.0f
#define BRICK_DY        54.0f

#define LIVES_INIT      3
#define MAX_LIVES       5

/* High-speed 60 fps arcade tuning */
#define HIT_SLACK       9.0f
#define SPEED_BASE      5.0f
#define SPEED_LVL_ADD   0.48f
#define SPEED_SERVE_MAX 7.2f
#define SPEED_MAX       8.6f
#define SPEED_RAMP      0.0018f
#define SLOW_FACTOR     0.62f
#define WIDE_FRAMES     900
#define SLOW_FRAMES     600
#define PICKUP_CHANCE   0.22f
#define PICKUP_SPEED    2.7f
#define MIN_VX          0.32f

/* Lean GPU-friendly VFX pools */
#define MAX_PARTS       16
#define MAX_RINGS       3
#define MAX_POPUPS      3

#define PHASE_TITLE     0
#define PHASE_SERVE     1
#define PHASE_PLAY      2
#define PHASE_CLEAR     3
#define PHASE_OVER      4
#define PHASE_PAUSE     5

#define CROWN_SENS      0.50f
#define VOL_MIN         1
#define VOL_MAX         10
#define VOL_DEFAULT     7
#define CFG_MAGIC_V6    0xCB060006u

#define PK_WIDE         0
#define PK_MULTI        1
#define PK_SLOW         2
#define PK_LIFE         3

#define PI_F            3.14159265f

__attribute__((used, section(".data.00_diag")))
volatile uint32_t g_diag_stage  = 0x44440001u;
__attribute__((used, section(".data.01_diag")))
volatile uint32_t g_diag_lookup = 0u;

static char g_app_tag[]   = "ca.local.crownbreaker";
static char g_app_title[] = "Crown Breaker";
static char g_app_icon[]  = "/data/native/cb_icon.png";
static char g_page_name[] = "main";

/* Exact 4 level layouts */
static const char LEVELS[4][ROWS][COLS + 1] = {
    {
        "vmaloc", "mvaloc", "vmaloc", "mvaloc",
        "vmaloc", "mvaloc", "vmaloc", "mvaloc"
    },
    {
        "..cc..", ".cmmc.", "cmaamc", "maslam",
        "maslam", "cmaamc", ".cmmc.", "..cc.."
    },
    {
        "s.o.o.", "svlvlv", "s.o.o.", "scacac",
        "s.o.o.", "svlvlv", "s.o.o.", "scacac"
    },
    {
        "ssssss", "colmav", "......", "avmloc",
        "avmloc", "......", "colmav", "ssssss"
    }
};

static const uint8_t PICKUP_BAG[10] = {
    PK_WIDE, PK_WIDE, PK_WIDE,
    PK_MULTI, PK_MULTI, PK_MULTI,
    PK_SLOW, PK_SLOW, PK_SLOW,
    PK_LIFE
};

/* ---- Zero-libm fast FPU math ---- */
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

static float f_cos(float x) {
    return f_sin(x + PI_F * 0.5f);
}

static uint32_t g_rng = 0x5EEDBEEFu;
static float rand_f(void) {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return (float)(x & 0xFFFFu) * (1.0f / 65536.0f);
}

/* ---- Zero-libc string formatting ---- */
static char *fmt_s(char *p, char *end, const char *s) {
    while (*s && p < end) *p++ = *s++;
    return p;
}

static char *fmt_i(char *p, char *end, int32_t v) {
    char tmp[16];
    int n = 0;
    uint32_t u;
    if (v < 0) {
        if (p < end) *p++ = '-';
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0) tmp[n++] = '0';
    else {
        while (u > 0 && n < 15) {
            uint32_t q = u / 10u;
            tmp[n++] = (char)('0' + (u - q * 10u));
            u = q;
        }
    }
    while (n > 0 && p < end) *p++ = tmp[--n];
    return p;
}

/* ---- Synthesized Retro Arcade WAV Audio Engine ---- */
#define WAV_SR      16000u
#define WAV_MAX_SMP 4000u   /* max 250ms @ 16kHz = 8 KB scratch buffer */

static int16_t  g_wav_pcm[WAV_MAX_SMP];
static volatile uint8_t  g_page_alive = 0u;
static uint8_t  g_wavs_ready = 0u;
static uint32_t g_last_sfx_frame = 0u;
static uint32_t g_last_vib_frame = 0u;

/* Direct media_uv_player_* bindings (verified from XIP veneers -> PSRAM) */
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

/* Dedicated InMusic0 (looping BGM) + InMusic1 (SFX) hardware mixer channels */
static void   *g_bgm_h    = NULL;
static void   *g_sfx_h    = NULL;
static uint8_t g_sfx_used = 0u;

static void write_wav_header(uint8_t *hdr, uint32_t num_samples) {
    uint32_t data_sz = num_samples * 2u;
    uint32_t riff_sz = 36u + data_sz;
    hdr[0]='R'; hdr[1]='I'; hdr[2]='F'; hdr[3]='F';
    hdr[4]=(uint8_t)(riff_sz); hdr[5]=(uint8_t)(riff_sz>>8);
    hdr[6]=(uint8_t)(riff_sz>>16); hdr[7]=(uint8_t)(riff_sz>>24);
    hdr[8]='W'; hdr[9]='A'; hdr[10]='V'; hdr[11]='E';
    hdr[12]='f'; hdr[13]='m'; hdr[14]='t'; hdr[15]=' ';
    hdr[16]=16; hdr[17]=0; hdr[18]=0; hdr[19]=0;  /* PCM chunk size */
    hdr[20]=1;  hdr[21]=0;                         /* PCM format */
    hdr[22]=1;  hdr[23]=0;                         /* mono */
    hdr[24]=(uint8_t)(WAV_SR); hdr[25]=(uint8_t)(WAV_SR>>8);
    hdr[26]=(uint8_t)(WAV_SR>>16); hdr[27]=(uint8_t)(WAV_SR>>24);
    uint32_t br = WAV_SR * 2u;
    hdr[28]=(uint8_t)(br); hdr[29]=(uint8_t)(br>>8);
    hdr[30]=(uint8_t)(br>>16); hdr[31]=(uint8_t)(br>>24);
    hdr[32]=2; hdr[33]=0;                          /* block align */
    hdr[34]=16; hdr[35]=0;                         /* 16-bit */
    hdr[36]='d'; hdr[37]='a'; hdr[38]='t'; hdr[39]='a';
    hdr[40]=(uint8_t)(data_sz); hdr[41]=(uint8_t)(data_sz>>8);
    hdr[42]=(uint8_t)(data_sz>>16); hdr[43]=(uint8_t)(data_sz>>24);
}

static void save_wav(const char *path, uint32_t nsmp) {
    void *fp = fw_fopen(path, "wb");
    if (!fp) return;
    uint8_t hdr[44];
    write_wav_header(hdr, nsmp);
    fw_fwrite(hdr, 1u, 44u, fp);
    fw_fwrite(g_wav_pcm, 2u, nsmp, fp);
    fw_fflush(fp);
    fw_fclose(fp);
}

/* Tone sweep: f0 -> f1 with fast attack + exponential decay */
static void gen_sweep_wav(const char *path, uint32_t ms, float f0, float f1, float f2_mix, float amp) {
    uint32_t nsmp = (ms * WAV_SR) / 1000u;
    if (nsmp > WAV_MAX_SMP) nsmp = WAV_MAX_SMP;
    float ph1 = 0.0f, ph2 = 0.0f;
    float inv_n = 1.0f / (float)nsmp;
    for (uint32_t i = 0; i < nsmp; i++) {
        float t = (float)i * inv_n;
        float freq = f0 + (f1 - f0) * t;
        ph1 += (2.0f * PI_F * freq) * (1.0f / (float)WAV_SR);
        if (ph1 > 2.0f * PI_F) ph1 -= 2.0f * PI_F;
        float env = (i < 40u) ? ((float)i * (1.0f / 40.0f)) : (1.0f - t) * (1.0f - t * 0.45f);
        float v = f_sin(ph1);
        if (f2_mix > 0.0f) {
            ph2 += (2.0f * PI_F * f2_mix) * (1.0f / (float)WAV_SR);
            if (ph2 > 2.0f * PI_F) ph2 -= 2.0f * PI_F;
            v = v * 0.65f + f_sin(ph2) * 0.35f;
        }
        int32_t s = (int32_t)(v * env * amp * 26000.0f);
        if (s > 32767) s = 32767;
        if (s < -32767) s = -32767;
        g_wav_pcm[i] = (int16_t)s;
    }
    save_wav(path, nsmp);
}

/* Stepped chiptune arpeggio (2..4 notes) */
static void gen_arp_wav(const char *path, const float *notes, int count, uint32_t note_ms, float amp) {
    uint32_t step = (note_ms * WAV_SR) / 1000u;
    uint32_t total = step * (uint32_t)count;
    if (total > WAV_MAX_SMP) total = WAV_MAX_SMP;
    float ph = 0.0f;
    for (uint32_t i = 0; i < total; i++) {
        uint32_t ni = i / step;
        if (ni >= (uint32_t)count) ni = (uint32_t)(count - 1);
        uint32_t li = i - ni * step;
        float lt = (float)li / (float)step;
        float freq = notes[ni];
        ph += (2.0f * PI_F * freq) * (1.0f / (float)WAV_SR);
        if (ph > 2.0f * PI_F) ph -= 2.0f * PI_F;
        float env = (li < 24u) ? ((float)li * (1.0f / 24.0f)) : (1.0f - lt * 0.65f);
        /* Warm mellow chime with subtle 2nd harmonic so watch micro-speaker reproduces it clearly */
        float sn = f_sin(ph);
        float h2 = f_sin(ph * 2.0f);
        int32_t s = (int32_t)((sn * 0.80f + h2 * 0.20f) * env * amp * 28000.0f);
        if (s > 32767) s = 32767;
        if (s < -32767) s = -32767;
        g_wav_pcm[i] = (int16_t)s;
    }
    save_wav(path, total);
}

static int wav_exists(const char *path) {
    void *fp = fw_fopen(path, "rb");
    if (!fp) return 0;
    fw_fclose(fp);
    return 1;
}

/* Stream a seamless 16.0s (8-bar, 64-step @ 250ms = 120 BPM) jazzy Caribbean reggae steelpan groove */
static void gen_bgm_wav(const char *path) {
    /* 16 half-bars (4 steps each) of jazzy island harmony:
       Cmaj7 | Cmaj7 | Am7 | Am7 | Fmaj7 | Fmaj7 | G7 | G7 |
       Dm7   | Dm7   | G9  | G9  | Em7   | A7    | Dm7| G7 */
    static const float BASS_ROOT[16] = {
        261.63f, 261.63f, 220.00f, 220.00f, 174.61f, 174.61f, 196.00f, 196.00f,
        293.66f, 293.66f, 196.00f, 196.00f, 329.63f, 220.00f, 293.66f, 196.00f
    };
    static const float BASS_FIFTH[16] = {
        196.00f, 329.63f, 329.63f, 261.63f, 261.63f, 220.00f, 293.66f, 246.94f,
        220.00f, 349.23f, 293.66f, 246.94f, 246.94f, 277.18f, 220.00f, 293.66f
    };
    /* Reggae off-beat skank triads (3 notes per half-bar, upper voicings for watch speaker clarity) */
    static const float CHORD_HZ[16][3] = {
        { 523.25f, 659.25f, 987.77f }, { 523.25f, 659.25f, 987.77f }, /* Cmaj7 */
        { 440.00f, 523.25f, 783.99f }, { 440.00f, 523.25f, 783.99f }, /* Am7   */
        { 440.00f, 523.25f, 659.25f }, { 440.00f, 523.25f, 659.25f }, /* Fmaj7 */
        { 493.88f, 587.33f, 698.46f }, { 493.88f, 587.33f, 698.46f }, /* G7    */
        { 440.00f, 523.25f, 698.46f }, { 440.00f, 523.25f, 698.46f }, /* Dm7   */
        { 493.88f, 659.25f, 880.00f }, { 493.88f, 659.25f, 880.00f }, /* G9    */
        { 493.88f, 587.33f, 783.99f }, { 554.37f, 659.25f, 783.99f }, /* Em7, A7 */
        { 440.00f, 523.25f, 698.46f }, { 493.88f, 587.33f, 783.99f }  /* Dm7, G7 */
    };
    /* Breezy, non-repetitive 8-bar Caribbean steelpan melody (0 = rest for breathing room!) */
    static const float PAN_HZ[64] = {
        /* Bar 1 (Cmaj7) */ 659.25f, 0.0f,    783.99f, 987.77f, 880.00f, 783.99f, 0.0f,    659.25f,
        /* Bar 2 (Am7)   */ 0.0f,    523.25f, 659.25f, 783.99f, 659.25f, 0.0f,    587.33f, 523.25f,
        /* Bar 3 (Fmaj7) */ 659.25f, 698.46f, 880.00f, 0.0f,    783.99f, 698.46f, 659.25f, 0.0f,
        /* Bar 4 (G7)    */ 587.33f, 0.0f,    698.46f, 783.99f, 987.77f, 880.00f, 783.99f, 0.0f,
        /* Bar 5 (Dm7)   */ 880.00f, 0.0f,    1046.50f,880.00f, 783.99f, 698.46f, 0.0f,    659.25f,
        /* Bar 6 (G9)    */ 587.33f, 659.25f, 783.99f, 880.00f, 0.0f,    783.99f, 659.25f, 587.33f,
        /* Bar 7 (Em7-A7)*/ 783.99f, 0.0f,    987.77f, 880.00f, 783.99f, 659.25f, 554.37f, 659.25f,
        /* Bar 8 (Dm7-G7)*/ 698.46f, 0.0f,    587.33f, 698.46f, 783.99f, 0.0f,    659.25f, 587.33f
    };

    const uint32_t step_smp = (250u * WAV_SR) / 1000u; /* 4000 samples per 8th-note (120 BPM) */
    const uint32_t total_smp = step_smp * 64u;         /* 256000 samples = 16.0s */

    void *fp = fw_fopen(path, "wb");
    if (!fp) return;

    uint8_t hdr[44];
    write_wav_header(hdr, total_smp);
    fw_fwrite(hdr, 1u, 44u, fp);

    float ph_b1 = 0.0f, ph_b2 = 0.0f;
    float ph_c0 = 0.0f, ph_c1 = 0.0f, ph_c2 = 0.0f;
    float ph_p  = 0.0f, ph_rim = 0.0f;
    const float inv_sr = 1.0f / (float)WAV_SR;
    const float inv_step = 1.0f / (float)step_smp;

    for (uint32_t st = 0; st < 64u; st++) {
        uint32_t hb = st >> 2;        /* half-bar 0..15 */
        uint32_t bs = st & 7u;        /* step within bar 0..7 */

        /* Reggae syncopated bass hits on steps 0, 3, 4, 6 */
        float bf = (bs == 0u || bs == 4u) ? BASS_ROOT[hb] : BASS_FIFTH[hb];
        uint8_t has_bass  = (bs == 0u || bs == 3u || bs == 4u || bs == 6u) ? 1u : 0u;
        /* Classic reggae off-beat skank chops on odd steps (1, 3, 5, 7) */
        uint8_t has_skank = (bs & 1u) ? 1u : 0u;
        /* Subtle one-drop wooden rim click on beat 3 (step 4) */
        uint8_t has_rim   = (bs == 4u) ? 1u : 0u;
        float pf = PAN_HZ[st];

        float db1 = 2.0f * PI_F * bf * inv_sr;
        float db2 = 2.0f * PI_F * (bf * 2.0f) * inv_sr;
        float dc0 = 2.0f * PI_F * CHORD_HZ[hb][0] * inv_sr;
        float dc1 = 2.0f * PI_F * CHORD_HZ[hb][1] * inv_sr;
        float dc2 = 2.0f * PI_F * CHORD_HZ[hb][2] * inv_sr;
        float dp  = 2.0f * PI_F * pf * inv_sr;
        float dr  = 2.0f * PI_F * 1180.0f * inv_sr;

        for (uint32_t i = 0; i < step_smp; i++) {
            float t = (float)i * inv_step;
            float mix = 0.0f;

            /* 1. Warm bouncy dub bass (root + octave for micro-speaker punch) */
            if (has_bass) {
                ph_b1 += db1; if (ph_b1 > 2.0f * PI_F) ph_b1 -= 2.0f * PI_F;
                ph_b2 += db2; if (ph_b2 > 2.0f * PI_F) ph_b2 -= 2.0f * PI_F;
                float eb = (i < 48u) ? ((float)i * (1.0f / 48.0f)) : (1.0f - t * 0.72f);
                if (eb < 0.0f) eb = 0.0f;
                mix += (f_sin(ph_b1) * 0.42f + f_sin(ph_b2) * 0.58f) * eb * 0.34f;
            }

            /* 2. Crisp reggae off-beat skank organ/guitar chop */
            if (has_skank && i < 1400u) {
                ph_c0 += dc0; if (ph_c0 > 2.0f * PI_F) ph_c0 -= 2.0f * PI_F;
                ph_c1 += dc1; if (ph_c1 > 2.0f * PI_F) ph_c1 -= 2.0f * PI_F;
                ph_c2 += dc2; if (ph_c2 > 2.0f * PI_F) ph_c2 -= 2.0f * PI_F;
                float ts = (float)i * (1.0f / 1400.0f);
                float es = (i < 24u) ? ((float)i * (1.0f / 24.0f)) : ((1.0f - ts) * (1.0f - ts));
                mix += (f_sin(ph_c0) + f_sin(ph_c1) + f_sin(ph_c2)) * (0.33f * es * 0.30f);
            }

            /* 3. Caribbean steelpan melody (warm mallet fundamental + shimmering 2nd/3rd harmonics) */
            if (pf > 1.0f) {
                ph_p += dp; if (ph_p > 2.0f * PI_F) ph_p -= 2.0f * PI_F;
                float ep = (i < 32u) ? ((float)i * (1.0f / 32.0f)) : ((1.0f - t * 0.78f) * (1.0f - t * 0.55f));
                float h_dec = (1.0f - t) * (1.0f - t);
                float pan = f_sin(ph_p) * 0.70f + f_sin(ph_p * 2.0f) * (0.24f * h_dec) + f_sin(ph_p * 3.0f) * (0.08f * h_dec);
                mix += pan * ep * 0.44f;
            }

            /* 4. Subtle wooden one-drop rim click on beat 3 */
            if (has_rim && i < 280u) {
                ph_rim += dr; if (ph_rim > 2.0f * PI_F) ph_rim -= 2.0f * PI_F;
                float tr = (float)i * (1.0f / 280.0f);
                float er = (1.0f - tr) * (1.0f - tr);
                mix += f_sin(ph_rim) * er * 0.22f;
            }

            int32_t s = (int32_t)(mix * 11500.0f);
            if (s > 32767) s = 32767;
            if (s < -32767) s = -32767;
            g_wav_pcm[i] = (int16_t)s;
        }
        fw_fwrite(g_wav_pcm, 2u, step_smp, fp);
    }

    fw_fflush(fp);
    fw_fclose(fp);
}

static void init_arcade_wavs(void) {
    if (g_wavs_ready) return;
    g_wavs_ready = 1u;
    if (wav_exists("/data/native/cb_16k_v7.ok")) return;
    /* Short, small, deep woody "tok" tuned for watch micro-speaker */
    gen_sweep_wav("/data/native/cb_brk.wav", 110u, 480.0f, 280.0f, 720.0f, 0.92f);
    /* Clear, soft, inconspicuous two-note chime on power-up (G5 -> C6) */
    {
        static const float pku[2] = { 784.0f, 1046.5f };
        gen_arp_wav("/data/native/cb_pku.wav", pku, 2, 75u, 0.95f);
    }
    /* Seamless 16s jazzy Caribbean reggae steelpan loop */
    gen_bgm_wav("/data/native/cb_bgm.wav");
    {
        void *fp = fw_fopen("/data/native/cb_16k_v7.ok", "wb");
        if (fp) { fw_fwrite("1", 1u, 1u, fp); fw_fflush(fp); fw_fclose(fp); }
    }
}

static void bgm_stop(void) {
    if (g_bgm_h != NULL) {
        uv_pl_close(g_bgm_h, 0, NULL);
        g_bgm_h = NULL;
    }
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

/* ---- Game & VFX state ---- */
typedef struct {
    float   x, y;
    uint8_t ch;
    uint8_t hp;
    uint8_t break_anim;
    uint8_t hit_flash;
} brick_t;

typedef struct {
    float   x, y, vx, vy;
    float   tx[TRAIL_LEN];
    float   ty[TRAIL_LEN];
    uint8_t trail_cnt;
    uint8_t active;
} ball_t;

typedef struct {
    float   x, y;
    uint8_t type;
    uint8_t active;
} pickup_t;

typedef struct {
    float    x, y, vx, vy;
    float    size;
    uint32_t color;
    uint8_t  life;
    uint8_t  max_life;
} particle_t;

typedef struct {
    float    cx, cy;
    uint32_t color;
    uint8_t  life;
    uint8_t  max_life;
} ring_t;

typedef struct {
    float    x, y;
    uint32_t color;
    uint8_t  life;
    uint8_t  max_life;
    char     text[16];
} popup_t;

static struct {
    uint8_t  phase;
    uint8_t  prev_phase;
    int32_t  level;
    int32_t  score;
    int32_t  best;
    int32_t  lives;
    int32_t  combo;
    float    paddle_y;
    float    last_pad_y;
    float    paddle_vel;
    int32_t  wide;
    int32_t  slow;
    float    speed;
    int32_t  left;
    uint32_t frame;

    /* Persisted settings */
    int32_t  fx_on;
    int32_t  sfx_on;
    int32_t  bgm_on;
    int32_t  vol;
    int32_t  fps_on;
    uint8_t  dbg_open;

    /* Juice timers */
    uint8_t  shake;
    uint8_t  pad_flash;
    uint8_t  rail_l_flash;
    uint8_t  rail_t_flash;
    uint8_t  rail_b_flash;
    uint8_t  score_flash;
    uint8_t  ov_dirty;

    /* Dirty-state caches (prevents redundant LVGL invalidations!) */
    int32_t  c_pad_style;
    int32_t  c_pad_x;
    int32_t  c_pad_y;
    int32_t  c_pad_h;
    int32_t  c_ball_style;
    int32_t  c_shake_x;
    int32_t  c_shake_y;
    uint8_t  c_rl, c_rt, c_rb;
    int32_t  c_hud_lvl, c_hud_score, c_hud_lives, c_hud_sflash, c_hud_wsec, c_hud_ssec;
    uint8_t  c_pause_vis;
    uint8_t  c_serve_vis;
    uint8_t  c_pk_type[MAX_PICKUPS];
    uint8_t  c_pk_vis[MAX_PICKUPS];
    uint8_t  c_ball_vis[MAX_BALLS];
    uint8_t  c_trail_vis[MAX_BALLS][TRAIL_LEN];
    uint8_t  c_part_vis[MAX_PARTS];
    uint8_t  c_ring_vis[MAX_RINGS];
    uint8_t  c_popup_vis[MAX_POPUPS];

    brick_t    bricks[BRICK_CNT];
    ball_t     balls[MAX_BALLS];
    pickup_t   pickups[MAX_PICKUPS];
    particle_t parts[MAX_PARTS];
    ring_t     rings[MAX_RINGS];
    popup_t    popups[MAX_POPUPS];
} G;

/* ---- LVGL UI handles ---- */
static lv_timer_t *g_boot_timer  = NULL;
static lv_timer_t *g_frame_timer = NULL;
static void       *g_crown_sub   = NULL;

static lv_obj_t *ui_bg = NULL;
static lv_obj_t *ui_arena = NULL;
static lv_obj_t *ui_rail_l = NULL;
static lv_obj_t *ui_rail_t = NULL;
static lv_obj_t *ui_rail_b = NULL;
static lv_obj_t *ui_bricks[BRICK_CNT];
static lv_obj_t *ui_rings[MAX_RINGS];
static lv_obj_t *ui_parts[MAX_PARTS];
static lv_obj_t *ui_trails[MAX_BALLS][TRAIL_LEN];
static lv_obj_t *ui_balls[MAX_BALLS];
static lv_obj_t *ui_pickups[MAX_PICKUPS];
static lv_obj_t *ui_pickup_lbl[MAX_PICKUPS];
static lv_obj_t *ui_popups[MAX_POPUPS];
static lv_obj_t *ui_pad = NULL;
static lv_obj_t *ui_pad_core = NULL;

static lv_obj_t *ui_hud_l = NULL;
static lv_obj_t *ui_hud_fx = NULL;
static lv_obj_t *ui_btn_pause = NULL;
static lv_obj_t *ui_lives[MAX_LIVES];
static lv_obj_t *ui_serve = NULL;

static lv_obj_t *ui_overlay = NULL;
static lv_obj_t *ui_ov_title = NULL;
static lv_obj_t *ui_ov_stats = NULL;
static lv_obj_t *ui_ov_cta = NULL;
static lv_obj_t *ui_ov_cta_lbl = NULL;
static lv_obj_t *ui_btn_bgm = NULL;
static lv_obj_t *ui_lbl_bgm = NULL;
static lv_obj_t *ui_btn_sfx = NULL;
static lv_obj_t *ui_lbl_sfx = NULL;
static lv_obj_t *ui_btn_vol_dn = NULL;
static lv_obj_t *ui_btn_vol = NULL;
static lv_obj_t *ui_lbl_vol = NULL;
static lv_obj_t *ui_btn_vol_up = NULL;
static lv_obj_t *ui_btn_dbg = NULL;
static lv_obj_t *ui_lbl_dbg = NULL;
static lv_obj_t *ui_btn_fx = NULL;
static lv_obj_t *ui_lbl_fx = NULL;
static lv_obj_t *ui_btn_fps = NULL;
static lv_obj_t *ui_lbl_fps = NULL;

static char hud_l_buf[48];
static char hud_fx_buf[24];
static char ov_stats_buf[72];
static char vol_lbl_buf[16];

static uint32_t g_last_tick_ms = 0u;
static uint32_t g_bm_win_ms  = 0u;
static uint32_t g_bm_frames  = 0u;
static uint32_t g_bm_max_dt  = 0u;
static int32_t  g_bm_fps     = 0;
static int32_t  g_bm_dt_disp = 0;
static uint8_t  g_bm_dirty   = 0u;

static void apply_hw_volume(void) {
    void *loop = *(void * volatile *)0x3C4782B0u;
    if (loop) {
        uv_pol_vol(loop, "Music", G.vol, NULL, NULL);
    }
}

static void bgm_sync(void) {
    if (!g_page_alive) return;
    apply_hw_volume();
    if (!G.bgm_on) {
        bgm_stop();
        return;
    }
    if (g_bgm_h != NULL) return;
    if (!g_wavs_ready) init_arcade_wavs();
    void *loop = *(void * volatile *)0x3C4782B0u;
    if (!loop) return;
    g_bgm_h = uv_pl_open(loop, "Music", NULL, NULL);
    if (!g_bgm_h) return;
    uv_pl_prep(g_bgm_h, "/data/native/cb_bgm.wav", "", NULL, NULL, NULL);
    uv_pl_loop(g_bgm_h, -1, NULL, NULL);
    uv_pl_start(g_bgm_h, "Music", NULL, NULL);
}

static void play_sfx(const char *wav_path, uint8_t force) {
    if (!G.sfx_on || !g_page_alive) return;
    if (!g_wavs_ready) init_arcade_wavs();
    if (!force && (G.frame - g_last_sfx_frame) < 4u) return;
    g_last_sfx_frame = G.frame;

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
    uv_pl_prep(g_sfx_h, wav_path, "", NULL, NULL, NULL);
    uv_pl_start(g_sfx_h, "Music", NULL, NULL);
}

static void play_micro_buzz(void) {
    if (!g_page_alive) return;
    if ((G.frame - g_last_vib_frame) < 4u) return;
    g_last_vib_frame = G.frame;
    fw_vib_play(1u); /* CROWN micro-tick: minimum possible haptic pulse */
}

/* ---- Persistence (/data/native/cb.cfg) ---- */
static void load_cfg(void) {
    G.best     = 0;
    G.fx_on    = 1;
    G.sfx_on   = 1;
    G.bgm_on   = 1;
    G.vol      = VOL_DEFAULT;
    G.fps_on   = 0;
    G.dbg_open = 0u;

    void *fp = fw_fopen("/data/native/cb.cfg", "rb");
    if (!fp) return;
    uint32_t raw[7];
    uint32_t n = fw_fread(raw, 4u, 7u, fp);
    fw_fclose(fp);
    if (n >= 7u && raw[0] == CFG_MAGIC_V6) {
        int32_t bs = (int32_t)raw[1];
        int32_t vl = (int32_t)raw[5];
        if (bs >= 0 && bs < 9999999) G.best = bs;
        G.fx_on  = raw[2] ? 1 : 0;
        G.sfx_on = raw[3] ? 1 : 0;
        G.bgm_on = raw[4] ? 1 : 0;
        if (vl >= VOL_MIN && vl <= VOL_MAX) G.vol = vl;
        G.fps_on = raw[6] ? 1 : 0;
    } else if (n >= 5u && raw[0] == 0xCB050005u) {
        int32_t bs = (int32_t)raw[1];
        if (bs >= 0 && bs < 9999999) G.best = bs;
        G.fx_on  = raw[2] ? 1 : 0;
        G.sfx_on = raw[3] ? 1 : 0;
        G.bgm_on = raw[4] ? 1 : 0;
    } else if (n >= 6u && raw[0] == 0xCB040004u) {
        int32_t bs = (int32_t)raw[3];
        if (bs >= 0 && bs < 9999999) G.best = bs;
        G.fx_on  = raw[4] ? 1 : 0;
        G.sfx_on = raw[5] ? 1 : 0;
    }
}

static void save_cfg(void) {
    void *fp = fw_fopen("/data/native/cb.cfg", "wb");
    if (!fp) return;
    uint32_t raw[7] = {
        CFG_MAGIC_V6,
        (uint32_t)G.best,
        (uint32_t)G.fx_on,
        (uint32_t)G.sfx_on,
        (uint32_t)G.bgm_on,
        (uint32_t)G.vol,
        (uint32_t)G.fps_on
    };
    fw_fwrite(raw, 4u, 7u, fp);
    fw_fflush(fp);
    fw_fclose(fp);
}

/* ---- Neon Arcade Palette ---- */
static uint32_t brick_bright(uint8_t ch, uint8_t hp) {
    if (ch == 's') return hp >= 2 ? 0x009AA7BEu : 0x00525B70u;
    if (ch == 'c') return 0x0018D8FFu;
    if (ch == 'm') return 0x00FF36B8u;
    if (ch == 'a') return 0x00FFB81Cu;
    if (ch == 'l') return 0x0065E82Au;
    if (ch == 'v') return 0x00965EFFu;
    if (ch == 'o') return 0x00FF5E3Au;
    return 0x0018D8FFu;
}

static uint32_t brick_rim(uint8_t ch, uint8_t hp) {
    if (ch == 's') return hp >= 2 ? 0x00EBF1FAu : 0x00FF9F2Eu;
    if (ch == 'c') return 0x0099F6FFu;
    if (ch == 'm') return 0x00FFA8E8u;
    if (ch == 'a') return 0x00FFE494u;
    if (ch == 'l') return 0x00C8FFA3u;
    if (ch == 'v') return 0x00D8C2FFu;
    if (ch == 'o') return 0x00FFBCA8u;
    return 0x0099F6FFu;
}

static uint32_t pickup_color(uint8_t t) {
    if (t == PK_WIDE)  return 0x001ED2FFu;
    if (t == PK_MULTI) return 0x00FFAE1Cu;
    if (t == PK_SLOW)  return 0x00A870FFu;
    return 0x00FF4272u;
}

static const char *pickup_char(uint8_t t) {
    if (t == PK_WIDE)  return "W";
    if (t == PK_MULTI) return "M";
    if (t == PK_SLOW)  return "S";
    return "+";
}

/* ---- VFX Spawners (no-op immediately when FX: OFF!) ---- */
static void trigger_shake(uint8_t mag) {
    if (!G.fx_on) return;
    if (mag > G.shake) G.shake = mag;
}

static void spawn_particles(float x, float y, uint32_t col, int count, float min_spd, float max_spd, float base_sz) {
    if (!G.fx_on) return;
    int spawned = 0;
    for (int i = 0; i < MAX_PARTS && spawned < count; i++) {
        if (G.parts[i].life > 0) continue;
        float a = rand_f() * 2.0f * PI_F;
        float spd = min_spd + rand_f() * (max_spd - min_spd);
        G.parts[i].x = x;
        G.parts[i].y = y;
        G.parts[i].vx = f_cos(a) * spd;
        G.parts[i].vy = f_sin(a) * spd;
        G.parts[i].size = base_sz + rand_f() * 3.0f;
        G.parts[i].color = col;
        uint8_t lf = (uint8_t)(14 + (int)(rand_f() * 6.0f));
        G.parts[i].life = lf;
        G.parts[i].max_life = lf;
        spawned++;
    }
}

static void spawn_ring(float cx, float cy, uint32_t col) {
    if (!G.fx_on) return;
    int slot = -1;
    uint8_t min_life = 255;
    for (int i = 0; i < MAX_RINGS; i++) {
        if (G.rings[i].life == 0) { slot = i; break; }
        if (G.rings[i].life < min_life) { min_life = G.rings[i].life; slot = i; }
    }
    if (slot < 0) return;
    G.rings[slot].cx = cx;
    G.rings[slot].cy = cy;
    G.rings[slot].color = col;
    G.rings[slot].life = 11;
    G.rings[slot].max_life = 11;
}

static void spawn_popup(float x, float y, uint32_t col, const char *txt) {
    if (!G.fx_on) return;
    int slot = -1;
    uint8_t min_life = 255;
    for (int i = 0; i < MAX_POPUPS; i++) {
        if (G.popups[i].life == 0) { slot = i; break; }
        if (G.popups[i].life < min_life) { min_life = G.popups[i].life; slot = i; }
    }
    if (slot < 0) return;
    popup_t *pu = &G.popups[slot];
    pu->x = f_clamp(x - 42.0f, 34.0f, 300.0f);
    pu->y = f_clamp(y - 16.0f, 58.0f, 444.0f);
    pu->color = col;
    pu->life = 28;
    pu->max_life = 28;
    char *p = fmt_s(pu->text, pu->text + sizeof(pu->text) - 1, txt);
    *p = '\0';
    if (ui_popups[slot]) {
        lv_label_set_text(ui_popups[slot], pu->text);
        lv_set_text_color(ui_popups[slot], col);
    }
}

static void spawn_score_popup(float x, float y, int32_t pts, int32_t combo) {
    if (!G.fx_on) return;
    char buf[16];
    char *p = buf, *end = buf + sizeof(buf) - 1;
    uint32_t col = 0x00EAF6FFu;
    if (combo >= 2) {
        p = fmt_i(p, end, combo);
        p = fmt_s(p, end, "x!");
        col = combo >= 4 ? 0x00FF5E9Au : 0x00FFD54Fu;
    } else {
        p = fmt_s(p, end, "+");
        p = fmt_i(p, end, pts);
    }
    *p = '\0';
    spawn_popup(x, y, col, buf);
}

static void clear_vfx(void) {
    for (int i = 0; i < MAX_PARTS; i++) {
        G.parts[i].life = 0;
        G.c_part_vis[i] = 0u;
        if (ui_parts[i]) lv_obj_add_flag(ui_parts[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < MAX_RINGS; i++) {
        G.rings[i].life = 0;
        G.c_ring_vis[i] = 0u;
        if (ui_rings[i]) lv_obj_add_flag(ui_rings[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < MAX_POPUPS; i++) {
        G.popups[i].life = 0;
        G.c_popup_vis[i] = 0u;
        if (ui_popups[i]) lv_obj_add_flag(ui_popups[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < MAX_BALLS; i++) {
        G.balls[i].trail_cnt = 0;
        for (int t = 0; t < TRAIL_LEN; t++) {
            G.c_trail_vis[i][t] = 0u;
            if (ui_trails[i][t]) lv_obj_add_flag(ui_trails[i][t], LV_OBJ_FLAG_HIDDEN);
        }
    }
    G.shake = 0;
    G.pad_flash = 0;
    G.rail_l_flash = G.rail_t_flash = G.rail_b_flash = 0;
}

/* ---- Core game logic ---- */
static inline float pad_extra(void) { return G.wide > 0 ? WIDE_EXTRA : 0.0f; }

static void stick_ball(void) {
    G.balls[0].x = PADDLE_X - BALL_R - 2.0f;
    G.balls[0].y = G.paddle_y + PADDLE_H * 0.5f;
    G.balls[0].vx = 0.0f;
    G.balls[0].vy = 0.0f;
    G.balls[0].trail_cnt = 0;
    G.balls[0].active = 1;
}

static void sync_brick_ui(int i) {
    lv_obj_t *o = ui_bricks[i];
    if (!o) return;
    brick_t *br = &G.bricks[i];
    if (br->break_anim > 0) {
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        if (!G.fx_on) {
            /* Ultra-fast FX: OFF clean white pop */
            lv_set_bg_color(o, 0x00FFFFFFu);
            lv_set_bg_opa(o, 255u);
            lv_set_border_color(o, 0x00FFFFFFu);
            lv_set_border_opa(o, 255u);
        } else if (br->break_anim >= 7) {
            lv_set_pos(o, (int32_t)br->x - 2, (int32_t)br->y - 2);
            lv_set_size(o, (int32_t)BRICK_W + 4, (int32_t)BRICK_H + 4);
            lv_set_bg_color(o, 0x00FFFFFFu);
            lv_set_bg_opa(o, 255u);
            lv_set_border_color(o, 0x00FFFFFFu);
            lv_set_border_opa(o, 255u);
        } else {
            float t = (float)br->break_anim / 6.0f;
            int32_t w = (int32_t)(BRICK_W * (0.30f + 0.70f * t));
            int32_t h = (int32_t)(BRICK_H * (0.30f + 0.70f * t));
            int32_t x = (int32_t)(br->x + (BRICK_W - (float)w) * 0.5f);
            int32_t y = (int32_t)(br->y + (BRICK_H - (float)h) * 0.5f);
            uint32_t opa = (uint32_t)(t * 235.0f);
            lv_set_pos(o, x, y);
            lv_set_size(o, w, h);
            lv_set_bg_color(o, brick_bright(br->ch, 1));
            lv_set_bg_opa(o, opa);
            lv_set_border_color(o, 0x00FFFFFFu);
            lv_set_border_opa(o, opa);
        }
    } else if (br->hp > 0) {
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        lv_set_pos(o, (int32_t)br->x, (int32_t)br->y);
        lv_set_size(o, (int32_t)BRICK_W, (int32_t)BRICK_H);
        lv_set_bg_opa(o, 255u);
        lv_set_border_opa(o, 255u);
        if (br->hit_flash > 0) {
            lv_set_bg_color(o, 0x00FFD27Au);
            lv_set_border_color(o, 0x00FFFFFFu);
        } else {
            /* Crisp solid neon fill + bright rim (zero VG-Lite gradient overhead!) */
            lv_set_bg_color(o, brick_bright(br->ch, br->hp));
            lv_set_border_color(o, brick_rim(br->ch, br->hp));
        }
    } else {
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

static void sync_all_bricks(void) {
    for (int i = 0; i < BRICK_CNT; i++) sync_brick_ui(i);
}

static void build_level(void) {
    int li = G.level % 4;
    G.left = 0;
    for (int r = 0; r < ROWS; r++) {
        for (int c = 0; c < COLS; c++) {
            int idx = r * COLS + c;
            uint8_t ch = (uint8_t)LEVELS[li][r][c];
            brick_t *br = &G.bricks[idx];
            br->x = BRICK_X0 + (float)c * BRICK_DX;
            br->y = BRICK_Y0 + (float)r * BRICK_DY;
            br->ch = ch;
            br->break_anim = 0;
            br->hit_flash = 0;
            if (ch != '.') {
                br->hp = (ch == 's') ? 2 : 1;
                G.left++;
            } else {
                br->hp = 0;
            }
        }
    }
    sync_all_bricks();
}

static void serve_ball(void) {
    G.phase = PHASE_SERVE;
    G.wide = 0;
    G.slow = 0;
    G.combo = 0;
    G.ov_dirty = 1;
    for (int i = 0; i < MAX_PICKUPS; i++) G.pickups[i].active = 0;
    for (int i = 0; i < MAX_BALLS; i++)   G.balls[i].active = 0;
    stick_ball();
}

static void start_game(void) {
    G.level = 0;
    G.score = 0;
    G.lives = LIVES_INIT;
    clear_vfx();
    build_level();
    serve_ball();
}

static void next_level(void) {
    G.level++;
    clear_vfx();
    build_level();
    serve_ball();
}

static void launch_ball(void) {
    if (G.phase != PHASE_SERVE) return;
    float bs = SPEED_BASE + (float)G.level * SPEED_LVL_ADD;
    G.speed = bs < SPEED_SERVE_MAX ? bs : SPEED_SERVE_MAX;
    float a = PI_F + (rand_f() - 0.5f) * 0.85f;
    G.balls[0].vx = f_cos(a) * G.speed;
    G.balls[0].vy = f_sin(a) * G.speed;
    G.balls[0].trail_cnt = 0;
    G.phase = PHASE_PLAY;
    if (G.fx_on) {
        G.pad_flash = 5;
        spawn_particles(G.balls[0].x, G.balls[0].y, 0x006FE6FFu, 4, 1.5f, 4.0f, 6.0f);
    }
    G.ov_dirty = 1;
}

static void normalise_ball(ball_t *b, float speed) {
    float len = f_sqrt(b->vx * b->vx + b->vy * b->vy);
    if (len < 0.001f) { b->vx = -speed; b->vy = 0.0f; return; }
    b->vx = (b->vx / len) * speed;
    b->vy = (b->vy / len) * speed;
    float min_vx = MIN_VX * speed;
    if (f_abs(b->vx) < min_vx) {
        b->vx = (b->vx < 0.0f ? -1.0f : 1.0f) * min_vx;
        float rest = f_sqrt(speed * speed - min_vx * min_vx);
        b->vy = (b->vy < 0.0f ? -1.0f : 1.0f) * rest;
    }
}

static void apply_pickup(uint8_t type, float px, float py) {
    const char *label = "+25";
    uint32_t col = pickup_color(type);
    if (type == PK_WIDE) {
        G.wide = WIDE_FRAMES;
        label = "WIDE!";
    } else if (type == PK_SLOW) {
        G.slow = SLOW_FRAMES;
        label = "SLOW!";
    } else if (type == PK_LIFE) {
        if (G.lives < MAX_LIVES) G.lives++;
        label = "+1 UP!";
    } else if (type == PK_MULTI) {
        label = "MULTI!";
        int src_i = -1;
        for (int i = 0; i < MAX_BALLS; i++) {
            if (G.balls[i].active) { src_i = i; break; }
        }
        if (src_i >= 0) {
            static const float turns[2] = { 0.45f, -0.45f };
            int ti = 0;
            for (int i = 0; i < MAX_BALLS && ti < 2; i++) {
                if (!G.balls[i].active) {
                    float c = f_cos(turns[ti]);
                    float s = f_sin(turns[ti]);
                    ball_t *src = &G.balls[src_i];
                    G.balls[i].x = src->x;
                    G.balls[i].y = src->y;
                    G.balls[i].vx = src->vx * c - src->vy * s;
                    G.balls[i].vy = src->vx * s + src->vy * c;
                    G.balls[i].trail_cnt = 0;
                    G.balls[i].active = 1;
                    ti++;
                }
            }
        }
    }
    G.score += 25;
    if (G.score > G.best) G.best = G.score;
    G.score_flash = 8;
    if (G.fx_on) {
        G.pad_flash = 6;
        spawn_ring(px, py, col);
        spawn_particles(px, py, col, 6, 2.0f, 5.2f, 8.0f);
        spawn_popup(px - 32.0f, py, col, label);
    }
    play_sfx("/data/native/cb_pku.wav", 1u);
}

static void break_brick(int idx) {
    brick_t *br = &G.bricks[idx];
    float cx = br->x + BRICK_W * 0.5f;
    float cy = br->y + BRICK_H * 0.5f;
    br->hp--;
    if (br->hp > 0) {
        br->hit_flash = 4;
        sync_brick_ui(idx);
        spawn_particles(cx, cy, 0x00FFB84Du, 4, 2.0f, 4.8f, 6.0f);
        return;
    }

    G.left--;
    G.combo++;
    int32_t mult = G.combo < 5 ? G.combo : 5;
    int32_t base_pts = (br->ch == 's') ? 30 : 10;
    int32_t pts = base_pts * mult;
    G.score += pts;
    if (G.score > G.best) G.best = G.score;
    G.score_flash = 8;

    if (G.speed < SPEED_MAX) G.speed = f_min(SPEED_MAX, G.speed + 0.04f);

    uint32_t col = brick_bright(br->ch, 1);
    br->break_anim = G.fx_on ? 9u : 3u;
    sync_brick_ui(idx);
    int mb = (G.balls[0].active + G.balls[1].active + G.balls[2].active) > 1;
    spawn_particles(cx, cy, col, mb ? 2 : 4, 2.0f, 5.6f, 8.0f);
    if (!mb) spawn_ring(cx, cy, brick_rim(br->ch, 1));
    spawn_score_popup(cx, cy, pts, G.combo);
    play_micro_buzz();
    play_sfx("/data/native/cb_brk.wav", 0u);

    if (G.left > 0 && rand_f() < PICKUP_CHANCE) {
        for (int i = 0; i < MAX_PICKUPS; i++) {
            if (!G.pickups[i].active) {
                int bi = (int)(rand_f() * 10.0f);
                if (bi < 0) bi = 0;
                if (bi > 9) bi = 9;
                G.pickups[i].x = cx;
                G.pickups[i].y = cy;
                G.pickups[i].type = PICKUP_BAG[bi];
                G.pickups[i].active = 1;
                break;
            }
        }
    }
}

static int hit_bricks(ball_t *b, float prev_x, float prev_y) {
    for (int i = 0; i < BRICK_CNT; i++) {
        brick_t *br = &G.bricks[i];
        if (br->hp == 0) continue;
        float cx = f_clamp(b->x, br->x, br->x + BRICK_W);
        float cy = f_clamp(b->y, br->y, br->y + BRICK_H);
        float dx = b->x - cx;
        float dy = b->y - cy;
        float d2 = dx * dx + dy * dy;
        if (d2 > BALL_R * BALL_R) continue;

        int inside_x = (dx == 0.0f);
        int inside_y = (dy == 0.0f);
        if (inside_x && inside_y) {
            b->x = prev_x;
            b->y = prev_y;
            b->vx = -b->vx;
        } else {
            if (inside_x) {
                b->vy = dy > 0.0f ? f_abs(b->vy) : -f_abs(b->vy);
            } else if (inside_y) {
                b->vx = dx > 0.0f ? f_abs(b->vx) : -f_abs(b->vx);
            } else {
                float d = f_sqrt(d2);
                float nx = dx / d;
                float ny = dy / d;
                float dot = b->vx * nx + b->vy * ny;
                if (dot < 0.0f) {
                    b->vx -= 2.0f * dot * nx;
                    b->vy -= 2.0f * dot * ny;
                }
            }
            float d = f_sqrt(d2);
            if (d < 0.001f) d = 1.0f;
            b->x = cx + (dx / d) * BALL_R;
            b->y = cy + (dy / d) * BALL_R;
        }
        break_brick(i);
        return 1;
    }
    return 0;
}

static void move_ball(ball_t *b, float frac, float speed) {
    float prev_x = b->x;
    float prev_y = b->y;
    b->x += b->vx * frac;
    b->y += b->vy * frac;

    if (b->x - BALL_R < WALL_L) {
        b->x = WALL_L + BALL_R;
        b->vx = f_abs(b->vx);
        if (f_abs(b->vy) < 0.12f * speed) {
            b->vy = (rand_f() < 0.5f ? -1.0f : 1.0f) * 0.20f * speed;
        }
        if (G.fx_on) {
            G.rail_l_flash = 6;
            spawn_particles(WALL_L + 3.0f, b->y, 0x006FE6FFu, 2, 1.5f, 3.4f, 5.0f);
        }
    }
    if (b->y - BALL_R < WALL_T) {
        b->y = WALL_T + BALL_R;
        b->vy = f_abs(b->vy);
        if (G.fx_on) {
            G.rail_t_flash = 6;
            spawn_particles(b->x, WALL_T + 3.0f, 0x006FE6FFu, 2, 1.5f, 3.4f, 5.0f);
        }
    }
    if (b->y + BALL_R > WALL_B) {
        b->y = WALL_B - BALL_R;
        b->vy = -f_abs(b->vy);
        if (G.fx_on) {
            G.rail_b_flash = 6;
            spawn_particles(b->x, WALL_B - 3.0f, 0x006FE6FFu, 2, 1.5f, 3.4f, 5.0f);
        }
    }

    if (b->vx > 0.0f && b->x + BALL_R >= PADDLE_X && prev_x + BALL_R < PADDLE_X + 10.0f) {
        float extra = pad_extra();
        float top = G.paddle_y - extra - HIT_SLACK;
        float bot = G.paddle_y + PADDLE_H + extra + HIT_SLACK;
        if (b->y + BALL_R >= top && b->y - BALL_R <= bot) {
            float half = PADDLE_H * 0.5f + extra;
            float rel = f_clamp((b->y - (G.paddle_y + PADDLE_H * 0.5f)) / half, -1.0f, 1.0f);
            float spin = f_clamp(G.paddle_vel * 0.045f, -0.38f, 0.38f);
            float ang = f_clamp(rel * (PI_F / 3.0f) + spin, -1.15f, 1.15f);
            b->vx = -f_cos(ang) * speed;
            b->vy =  f_sin(ang) * speed;
            b->x = PADDLE_X - BALL_R;
            G.combo = 0;
            if (G.fx_on) {
                G.pad_flash = 5;
                spawn_particles(PADDLE_X - 2.0f, b->y, G.wide > 0 ? 0x00FFD54Fu : 0x006FE6FFu, 4, 1.8f, 4.2f, 6.0f);
            }
            return;
        }
    }

    hit_bricks(b, prev_x, prev_y);
}

static void step_vfx(void) {
    for (int i = 0; i < BRICK_CNT; i++) {
        brick_t *br = &G.bricks[i];
        if (br->break_anim > 0) {
            br->break_anim--;
            if (G.fx_on || br->break_anim == 0) sync_brick_ui(i);
        }
        if (br->hit_flash > 0) {
            br->hit_flash--;
            if (br->hit_flash == 0) sync_brick_ui(i);
        }
    }

    if (G.fx_on) {
        for (int i = 0; i < MAX_PARTS; i++) {
            particle_t *pt = &G.parts[i];
            if (pt->life == 0) continue;
            pt->life--;
            pt->x += pt->vx;
            pt->y += pt->vy;
            pt->vx = pt->vx * 0.92f + 0.04f;
            pt->vy *= 0.92f;
        }
        for (int i = 0; i < MAX_RINGS; i++) {
            if (G.rings[i].life > 0) G.rings[i].life--;
        }
        for (int i = 0; i < MAX_POPUPS; i++) {
            if (G.popups[i].life > 0) {
                G.popups[i].life--;
                G.popups[i].y -= 0.85f;
            }
        }
    }

    if (G.shake > 0) G.shake--;
    if (G.pad_flash > 0) G.pad_flash--;
    if (G.rail_l_flash > 0) G.rail_l_flash--;
    if (G.rail_t_flash > 0) G.rail_t_flash--;
    if (G.rail_b_flash > 0) G.rail_b_flash--;
    if (G.score_flash > 0) G.score_flash--;
}

static void spawn_clear_fireworks(void) {
    if (!G.fx_on) return;
    static const uint32_t cols[3] = { 0x0018D8FFu, 0x00FF36B8u, 0x00FFD54Fu };
    for (int k = 0; k < 3; k++) {
        float fx = 100.0f + rand_f() * 200.0f;
        float fy = 110.0f + rand_f() * 290.0f;
        spawn_particles(fx, fy, cols[k], 5, 2.2f, 6.0f, 8.0f);
        spawn_ring(fx, fy, cols[k]);
    }
    trigger_shake(5);
}

static void step_game(float dt_scale) {
    G.frame++;
    G.paddle_vel = G.paddle_vel * 0.5f + (G.paddle_y - G.last_pad_y) * 0.5f;
    G.last_pad_y = G.paddle_y;

    step_vfx();

    if (G.phase != PHASE_PLAY) return;

    if (G.wide > 0) G.wide--;
    if (G.slow > 0) G.slow--;

    G.speed = f_min(SPEED_MAX, G.speed + SPEED_RAMP * dt_scale);
    float speed = G.speed * (G.slow > 0 ? SLOW_FACTOR : 1.0f);
    float step_dist = speed * dt_scale;

    int sub = (int)(step_dist / 3.2f) + 1;
    if (sub < 1) sub = 1;
    float frac = dt_scale / (float)sub;

    int alive_balls = 0;
    for (int bi = 0; bi < MAX_BALLS; bi++) {
        ball_t *b = &G.balls[bi];
        if (!b->active) continue;

        if (G.fx_on && (G.frame & 1u) == 0u) {
            for (int t = TRAIL_LEN - 1; t > 0; t--) {
                b->tx[t] = b->tx[t - 1];
                b->ty[t] = b->ty[t - 1];
            }
            b->tx[0] = b->x;
            b->ty[0] = b->y;
            if (b->trail_cnt < TRAIL_LEN) b->trail_cnt++;
        }

        for (int s = 0; s < sub; s++) {
            normalise_ball(b, speed);
            move_ball(b, frac, speed);
            if (G.left == 0) break;
        }
        if (b->x - BALL_R > (float)SCREEN_W + 6.0f) {
            b->active = 0;
            b->trail_cnt = 0;
        } else {
            alive_balls++;
        }
    }

    if (G.left == 0) {
        G.phase = PHASE_CLEAR;
        G.ov_dirty = 1;
        for (int i = 0; i < MAX_PICKUPS; i++) G.pickups[i].active = 0;
        spawn_clear_fireworks();
        return;
    }

    float extra = pad_extra();
    for (int i = 0; i < MAX_PICKUPS; i++) {
        pickup_t *pk = &G.pickups[i];
        if (!pk->active) continue;
        pk->x += PICKUP_SPEED * dt_scale;
        int reach = (pk->x + PICKUP_R >= PADDLE_X && pk->x - PICKUP_R <= PADDLE_X + PADDLE_W);
        if (reach && pk->y + PICKUP_R >= G.paddle_y - extra && pk->y - PICKUP_R <= G.paddle_y + PADDLE_H + extra) {
            pk->active = 0;
            apply_pickup(pk->type, pk->x, pk->y);
        } else if (pk->x - PICKUP_R > (float)SCREEN_W) {
            pk->active = 0;
        }
    }

    if (alive_balls == 0) {
        G.lives--;
        if (G.lives <= 0) {
            G.phase = PHASE_OVER;
            G.ov_dirty = 1;
            for (int i = 0; i < MAX_PICKUPS; i++) G.pickups[i].active = 0;
        } else {
            serve_ball();
        }
    }
}

/* ---- Strict Dirty-Tracked Rendering (ZERO redundant style invalidations!) ---- */
static void update_paddle_ui(void) {
    if (!ui_pad) return;
    float extra = pad_extra();
    int32_t top = (int32_t)(G.paddle_y - extra) - 2;
    int32_t h   = (int32_t)(PADDLE_H + 2.0f * extra) + 4;
    if (top < 46) top = 46;
    if (top + h > SCREEN_H - 18) top = SCREEN_H - 18 - h;

    int32_t recoil = (G.fx_on && G.pad_flash > 0) ? (G.pad_flash > 2 ? 4 : 2) : 0;
    int32_t px = (int32_t)PADDLE_X - 2 + recoil;
    if (px != G.c_pad_x) {
        G.c_pad_x = px;
        lv_obj_set_x(ui_pad, px);
    }
    if (top != G.c_pad_y) {
        G.c_pad_y = top;
        lv_obj_set_y(ui_pad, top);
    }
    if (h != G.c_pad_h) {
        G.c_pad_h = h;
        lv_obj_set_height(ui_pad, h);
        if (ui_pad_core) {
            int32_t ch = h - 24;
            if (ch < 22) ch = 22;
            lv_obj_set_height(ui_pad_core, ch);
        }
    }

    int32_t style_id = 0; /* 0=norm, 1=flash, 2=wide, +10 if fx_on */
    if (G.fx_on && G.pad_flash > 0) {
        style_id = 1;
    } else if (G.wide > 0) {
        int blink_off = (G.wide < 180) && (((G.frame >> 3) & 1u) != 0u);
        style_id = blink_off ? 0 : 2;
    }
    style_id += G.fx_on ? 10 : 0;

    if (style_id != G.c_pad_style) {
        G.c_pad_style = style_id;
        int base = style_id % 10;
        uint32_t rim = 0x0078F2FFu, bg0 = 0x000E5A8Cu, bg1 = 0x001CA8E8u, glow = 0x0024D8FFu;
        if (base == 1) {
            rim = 0x00FFFFFFu; bg0 = 0x0058E6FFu; bg1 = 0x00FFFFFFu; glow = 0x00FFFFFFu;
        } else if (base == 2) {
            rim = 0x00FFE47Au; bg0 = 0x008A5A0Au; bg1 = 0x00FFB81Cu; glow = 0x00FFD54Fu;
        }
        lv_set_bg_color(ui_pad, G.fx_on ? bg0 : bg1);
        lv_set_bg_grad(ui_pad, G.fx_on ? LV_GRAD_DIR_HOR : LV_GRAD_DIR_NONE, bg1);
        lv_set_border_color(ui_pad, rim);
        lv_set_outline(ui_pad, G.fx_on ? 3u : 0u, glow, base == 1 ? 170u : 85u, 1u);
    }
}

static void update_rails_and_shake(void) {
    /* Full-screen ui_arena translate shake intentionally disabled: translating a 432x514
       container invalidates all 48 bricks every frame and drops FPS from 60 to ~20. */

    /* Rails: ONLY re-style on 0 <-> 1 transition! */
    uint8_t rl = (G.fx_on && G.rail_l_flash > 0) ? 1u : 0u;
    if (ui_rail_l && rl != G.c_rl) {
        G.c_rl = rl;
        lv_set_bg_color(ui_rail_l, rl ? 0x008CF7FFu : 0x001C3B70u);
    }
    uint8_t rt = (G.fx_on && G.rail_t_flash > 0) ? 1u : 0u;
    if (ui_rail_t && rt != G.c_rt) {
        G.c_rt = rt;
        lv_set_bg_color(ui_rail_t, rt ? 0x008CF7FFu : 0x001C3B70u);
    }
    uint8_t rb = (G.fx_on && G.rail_b_flash > 0) ? 1u : 0u;
    if (ui_rail_b && rb != G.c_rb) {
        G.c_rb = rb;
        lv_set_bg_color(ui_rail_b, rb ? 0x008CF7FFu : 0x001C3B70u);
    }
}

static void update_vfx_ui(void) {
    if (!G.fx_on) return;

    for (int i = 0; i < MAX_PARTS; i++) {
        lv_obj_t *o = ui_parts[i];
        if (!o) continue;
        particle_t *pt = &G.parts[i];
        if (pt->life > 0) {
            float t = (float)pt->life / (float)pt->max_life;
            int32_t sz = (int32_t)(pt->size * (0.35f + 0.65f * t));
            if (sz < 3) sz = 3;
            if (!G.c_part_vis[i]) {
                G.c_part_vis[i] = 1u;
                lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
                lv_set_bg_color(o, pt->color);
            }
            lv_set_pos(o, (int32_t)pt->x - (sz >> 1), (int32_t)pt->y - (sz >> 1));
            lv_set_size(o, sz, sz);
            lv_set_bg_opa(o, (uint32_t)(t * 255.0f));
        } else if (G.c_part_vis[i]) {
            G.c_part_vis[i] = 0u;
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }

    for (int i = 0; i < MAX_RINGS; i++) {
        lv_obj_t *o = ui_rings[i];
        if (!o) continue;
        ring_t *rg = &G.rings[i];
        if (rg->life > 0) {
            float prog = 1.0f - ((float)rg->life / (float)rg->max_life);
            int32_t d = 18 + (int32_t)(prog * 44.0f);
            uint32_t opa = (uint32_t)((1.0f - prog) * 230.0f);
            if (!G.c_ring_vis[i]) {
                G.c_ring_vis[i] = 1u;
                lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
                lv_set_border_color(o, rg->color);
            }
            lv_set_pos(o, (int32_t)rg->cx - (d >> 1), (int32_t)rg->cy - (d >> 1));
            lv_set_size(o, d, d);
            lv_set_border_opa(o, opa);
        } else if (G.c_ring_vis[i]) {
            G.c_ring_vis[i] = 0u;
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }

    for (int i = 0; i < MAX_POPUPS; i++) {
        lv_obj_t *o = ui_popups[i];
        if (!o) continue;
        popup_t *pu = &G.popups[i];
        if (pu->life > 0) {
            float t = (float)pu->life / (float)pu->max_life;
            uint32_t opa = t > 0.60f ? 255u : (uint32_t)((t / 0.60f) * 255.0f);
            if (!G.c_popup_vis[i]) {
                G.c_popup_vis[i] = 1u;
                lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
            }
            lv_set_pos(o, (int32_t)pu->x, (int32_t)pu->y);
            lv_set_text_opa(o, opa);
        } else if (G.c_popup_vis[i]) {
            G.c_popup_vis[i] = 0u;
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void update_hud_and_overlay(void) {
    /* Left HUD: ONLY re-render when level, score, flash, or debug FPS changes! */
    int32_t sf = G.score_flash > 0 ? 1 : 0;
    if (ui_hud_l && (G.level != G.c_hud_lvl || G.score != G.c_hud_score || sf != G.c_hud_sflash || (G.fps_on && g_bm_dirty))) {
        G.c_hud_lvl = G.level;
        G.c_hud_score = G.score;
        G.c_hud_sflash = sf;
        g_bm_dirty = 0u;
        char *p = hud_l_buf, *end = hud_l_buf + sizeof(hud_l_buf) - 1;
        p = fmt_s(p, end, "L");
        p = fmt_i(p, end, G.level + 1);
        p = fmt_s(p, end, " ");
        p = fmt_i(p, end, G.score);
        if (G.fps_on && g_bm_fps > 0) {
            p = fmt_s(p, end, " ");
            p = fmt_i(p, end, g_bm_fps);
            p = fmt_s(p, end, "f/");
            p = fmt_i(p, end, g_bm_dt_disp);
            p = fmt_s(p, end, "m");
        }
        *p = '\0';
        lv_label_set_text(ui_hud_l, hud_l_buf);
        lv_set_text_color(ui_hud_l, sf ? 0x00FFD54Fu : 0x00F0F8FFu);
    }

    /* Active FX countdown: ONLY re-render when integer seconds change! */
    int32_t wsec = G.wide > 0 ? (G.wide + 59) / 60 : 0;
    int32_t ssec = G.slow > 0 ? (G.slow + 59) / 60 : 0;
    if (ui_hud_fx && (wsec != G.c_hud_wsec || ssec != G.c_hud_ssec)) {
        G.c_hud_wsec = wsec;
        G.c_hud_ssec = ssec;
        char *p = hud_fx_buf, *end = hud_fx_buf + sizeof(hud_fx_buf) - 1;
        if (wsec > 0) {
            p = fmt_s(p, end, "W");
            p = fmt_i(p, end, wsec);
            if (ssec > 0) p = fmt_s(p, end, " ");
        }
        if (ssec > 0) {
            p = fmt_s(p, end, "S");
            p = fmt_i(p, end, ssec);
        }
        *p = '\0';
        if (hud_fx_buf[0] != '\0') {
            lv_obj_clear_flag(ui_hud_fx, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(ui_hud_fx, hud_fx_buf);
            lv_set_text_color(ui_hud_fx, wsec > 0 ? 0x00FFD54Fu : 0x00C49EFFu);
        } else {
            lv_obj_add_flag(ui_hud_fx, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Life orbs: ONLY re-style when lives count changes! */
    if (G.lives != G.c_hud_lives) {
        G.c_hud_lives = G.lives;
        for (int i = 0; i < MAX_LIVES; i++) {
            lv_obj_t *o = ui_lives[i];
            if (!o) continue;
            if (i < G.lives) {
                lv_set_bg_color(o, 0x00FF3B6Bu);
                lv_set_border_color(o, 0x00FFC2D1u);
            } else {
                lv_set_bg_color(o, 0x00111B33u);
                lv_set_border_color(o, 0x00263B63u);
            }
        }
    }

    uint8_t sv = (G.phase == PHASE_SERVE) ? 1u : 0u;
    if (ui_serve) {
        if (sv != G.c_serve_vis) {
            G.c_serve_vis = sv;
            if (sv) lv_obj_clear_flag(ui_serve, LV_OBJ_FLAG_HIDDEN);
            else    lv_obj_add_flag(ui_serve, LV_OBJ_FLAG_HIDDEN);
        }
        if (sv && G.fx_on && (G.frame & 3u) == 0u) {
            int32_t pulse = (int32_t)((G.frame * 6u) & 255u);
            if (pulse > 127) pulse = 255 - pulse;
            lv_set_text_opa(ui_serve, (uint32_t)(135 + pulse));
        }
    }

    uint8_t pv = (G.phase == PHASE_PLAY || G.phase == PHASE_SERVE) ? 1u : 0u;
    if (ui_btn_pause && pv != G.c_pause_vis) {
        G.c_pause_vis = pv;
        if (pv) lv_obj_clear_flag(ui_btn_pause, LV_OBJ_FLAG_HIDDEN);
        else    lv_obj_add_flag(ui_btn_pause, LV_OBJ_FLAG_HIDDEN);
    }

    if (ui_overlay && G.ov_dirty) {
        G.ov_dirty = 0;
        int show_ov = (G.phase == PHASE_TITLE || G.phase == PHASE_CLEAR ||
                       G.phase == PHASE_OVER  || G.phase == PHASE_PAUSE);
        if (!show_ov) {
            lv_obj_add_flag(ui_overlay, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_clear_flag(ui_overlay, LV_OBJ_FLAG_HIDDEN);
            char *p = ov_stats_buf, *end = ov_stats_buf + sizeof(ov_stats_buf) - 1;
            if (G.phase == PHASE_TITLE) {
                lv_obj_set_y(ui_ov_title, 14);
                lv_label_set_text(ui_ov_title, "CROWN\nBREAKER");
                lv_set_text_color(ui_ov_title, 0x0038EEFFu);
                lv_set_border_color(ui_overlay, 0x002E8AE0u);
                p = fmt_s(p, end, "60 FPS ARCADE\nBEST  ");
                p = fmt_i(p, end, G.best);
                lv_set_bg_color(ui_ov_cta, 0x000EB8D4u);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x0044F5FFu);
                lv_label_set_text(ui_ov_cta_lbl, "TAP TO PLAY");
            } else if (G.phase == PHASE_PAUSE) {
                lv_obj_set_y(ui_ov_title, 36);
                lv_label_set_text(ui_ov_title, "PAUSED");
                lv_set_text_color(ui_ov_title, 0x0078F2FFu);
                lv_set_border_color(ui_overlay, 0x003D8CE0u);
                p = fmt_s(p, end, "SETTINGS\nSCORE  ");
                p = fmt_i(p, end, G.score);
                lv_set_bg_color(ui_ov_cta, 0x0016A34Au);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x004ADE80u);
                lv_label_set_text(ui_ov_cta_lbl, "RESUME");
            } else if (G.phase == PHASE_CLEAR) {
                lv_obj_set_y(ui_ov_title, 14);
                lv_label_set_text(ui_ov_title, "LEVEL\nCLEAR!");
                lv_set_text_color(ui_ov_title, 0x00FFD54Fu);
                lv_set_border_color(ui_overlay, 0x00FFB81Cu);
                p = fmt_s(p, end, "SCORE  ");
                p = fmt_i(p, end, G.score);
                p = fmt_s(p, end, "\nBEST  ");
                p = fmt_i(p, end, G.best);
                lv_set_bg_color(ui_ov_cta, 0x00E0960Au);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x00FFE169u);
                lv_label_set_text(ui_ov_cta_lbl, "NEXT LEVEL");
            } else {
                lv_obj_set_y(ui_ov_title, 14);
                lv_label_set_text(ui_ov_title, "GAME\nOVER");
                lv_set_text_color(ui_ov_title, 0x00FF4D79u);
                lv_set_border_color(ui_overlay, 0x00E03660u);
                p = fmt_s(p, end, "SCORE  ");
                p = fmt_i(p, end, G.score);
                p = fmt_s(p, end, "\nBEST  ");
                p = fmt_i(p, end, G.best);
                lv_set_bg_color(ui_ov_cta, 0x00D92B5Au);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x00FF6B8Eu);
                lv_label_set_text(ui_ov_cta_lbl, "PLAY AGAIN");
            }
            *p = '\0';
            lv_label_set_text(ui_ov_stats, ov_stats_buf);
        }
    }
}

static void render_frame(void) {
    update_rails_and_shake();
    update_paddle_ui();
    update_vfx_ui();

    /* Balls + trails: ONLY update ball color/outline style when mode changes! */
    int32_t bstyle = (G.slow > 0) ? 2 : ((G.combo >= 3) ? 1 : 0);
    bstyle += G.fx_on ? 10 : 0;
    int restyle_balls = (bstyle != G.c_ball_style);
    if (restyle_balls) G.c_ball_style = bstyle;

    uint32_t trail_col = (bstyle % 10 == 2) ? 0x00B07CFFu : ((bstyle % 10 == 1) ? 0x00FFC83Du : 0x0024D8FFu);
    uint32_t ball_rim  = (bstyle % 10 == 2) ? 0x00D4B8FFu : ((bstyle % 10 == 1) ? 0x00FFE47Au : 0x007CEBFFu);

    static const int32_t  trail_sz[TRAIL_LEN] = { 15, 11, 7 };
    static const uint32_t trail_op[TRAIL_LEN] = { 125u, 80u, 42u };

    int active_balls = 0;
    for (int i = 0; i < MAX_BALLS; i++) {
        if (G.balls[i].active) active_balls++;
    }
    int show_trails = (G.fx_on && active_balls <= 1 && G.phase == PHASE_PLAY);

    for (int i = 0; i < MAX_BALLS; i++) {
        ball_t *b = &G.balls[i];
        lv_obj_t *bo = ui_balls[i];
        if (b->active) {
            if (bo) {
                if (!G.c_ball_vis[i]) {
                    G.c_ball_vis[i] = 1u;
                    lv_obj_clear_flag(bo, LV_OBJ_FLAG_HIDDEN);
                }
                lv_set_pos(bo, (int32_t)(b->x - BALL_R), (int32_t)(b->y - BALL_R));
                if (restyle_balls) {
                    lv_set_border_color(bo, ball_rim);
                }
            }
            if (G.fx_on) {
                for (int t = 0; t < TRAIL_LEN; t++) {
                    lv_obj_t *to = ui_trails[i][t];
                    if (!to) continue;
                    if (show_trails && t < b->trail_cnt) {
                        int32_t sz = trail_sz[t];
                        if (!G.c_trail_vis[i][t]) {
                            G.c_trail_vis[i][t] = 1u;
                            lv_obj_clear_flag(to, LV_OBJ_FLAG_HIDDEN);
                        }
                        lv_set_pos(to, (int32_t)b->tx[t] - (sz >> 1), (int32_t)b->ty[t] - (sz >> 1));
                        if (restyle_balls) {
                            lv_set_bg_color(to, trail_col);
                            lv_set_bg_opa(to, trail_op[t]);
                        }
                    } else if (G.c_trail_vis[i][t]) {
                        G.c_trail_vis[i][t] = 0u;
                        lv_obj_add_flag(to, LV_OBJ_FLAG_HIDDEN);
                    }
                }
            }
        } else {
            if (bo && G.c_ball_vis[i]) {
                G.c_ball_vis[i] = 0u;
                lv_obj_add_flag(bo, LV_OBJ_FLAG_HIDDEN);
            }
            if (G.fx_on) {
                for (int t = 0; t < TRAIL_LEN; t++) {
                    if (ui_trails[i][t] && G.c_trail_vis[i][t]) {
                        G.c_trail_vis[i][t] = 0u;
                        lv_obj_add_flag(ui_trails[i][t], LV_OBJ_FLAG_HIDDEN);
                    }
                }
            }
        }
    }

    /* Power-up capsules: ONLY re-style when type changes! */
    for (int i = 0; i < MAX_PICKUPS; i++) {
        lv_obj_t *o = ui_pickups[i];
        if (!o) continue;
        if (G.pickups[i].active) {
            if (!G.c_pk_vis[i]) {
                G.c_pk_vis[i] = 1u;
                lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
            }
            lv_set_pos(o, (int32_t)(G.pickups[i].x - PICKUP_R), (int32_t)(G.pickups[i].y - PICKUP_R));
            if (G.pickups[i].type != G.c_pk_type[i]) {
                G.c_pk_type[i] = G.pickups[i].type;
                lv_set_bg_color(o, pickup_color(G.pickups[i].type));
                if (ui_pickup_lbl[i]) lv_label_set_text(ui_pickup_lbl[i], pickup_char(G.pickups[i].type));
            }
        } else if (G.c_pk_vis[i]) {
            G.c_pk_vis[i] = 0u;
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }

    update_hud_and_overlay();
}

/* ---- Direct Native Crown Callback ---- */
static void on_crown_msg(const miwear_msg_t *msg) {
    if (!msg || !msg->payload) return;
    const rw6_crown_payload_t *cp = (const rw6_crown_payload_t *)msg->payload;
    if (cp->type == CROWN_EVT_BEGIN || cp->type == CROWN_EVT_MOVE) {
        float dy = (float)cp->delta * CROWN_SENS;
        G.paddle_y = f_clamp(G.paddle_y + dy, PADDLE_MIN_Y, PADDLE_MAX_Y);
        if (G.phase == PHASE_SERVE) {
            stick_ball();
            if (ui_balls[0]) {
                lv_set_pos(ui_balls[0], (int32_t)(G.balls[0].x - BALL_R), (int32_t)(G.balls[0].y - BALL_R));
            }
        }
        update_paddle_ui();
    }
}

/* ---- Touch handlers ---- */
static void sync_setting_buttons(void) {
    if (ui_lbl_bgm)  lv_label_set_text(ui_lbl_bgm, G.bgm_on ? "MUSIC: ON" : "MUSIC: OFF");
    if (ui_btn_bgm) {
        lv_set_bg_color(ui_btn_bgm, G.bgm_on ? 0x00332366u : 0x002B2B3Du);
        lv_set_border_color(ui_btn_bgm, G.bgm_on ? 0x00A78BFAu : 0x006B7280u);
    }
    if (ui_lbl_sfx)  lv_label_set_text(ui_lbl_sfx, G.sfx_on ? "SFX: ON" : "SFX: OFF");
    if (ui_btn_sfx) {
        lv_set_bg_color(ui_btn_sfx, G.sfx_on ? 0x005C410Eu : 0x002B2B3Du);
        lv_set_border_color(ui_btn_sfx, G.sfx_on ? 0x00FFD54Fu : 0x006B7280u);
    }
    if (ui_lbl_vol) {
        char *p = vol_lbl_buf, *end = vol_lbl_buf + sizeof(vol_lbl_buf) - 1;
        p = fmt_s(p, end, "VOL ");
        p = fmt_i(p, end, G.vol);
        p = fmt_s(p, end, "/10");
        *p = '\0';
        lv_label_set_text(ui_lbl_vol, vol_lbl_buf);
    }
    if (ui_lbl_fx)   lv_label_set_text(ui_lbl_fx, G.fx_on ? "VFX: ON" : "VFX: OFF");
    if (ui_btn_fx) {
        lv_set_bg_color(ui_btn_fx, G.fx_on ? 0x00135C40u : 0x002B2B3Du);
        lv_set_border_color(ui_btn_fx, G.fx_on ? 0x004ADE80u : 0x006B7280u);
    }
    if (ui_lbl_fps)  lv_label_set_text(ui_lbl_fps, G.fps_on ? "FPS: ON" : "FPS: OFF");
    if (ui_btn_fps) {
        lv_set_bg_color(ui_btn_fps, G.fps_on ? 0x00163C6Du : 0x002B2B3Du);
        lv_set_border_color(ui_btn_fps, G.fps_on ? 0x004DA6FFu : 0x006B7280u);
    }
    if (ui_lbl_dbg)  lv_label_set_text(ui_lbl_dbg, G.dbg_open ? "BACK" : "DEBUG");

    /* Toggle main controls vs debug controls */
    if (G.dbg_open) {
        if (ui_btn_bgm)    lv_obj_add_flag(ui_btn_bgm, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_sfx)    lv_obj_add_flag(ui_btn_sfx, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_vol_dn) lv_obj_add_flag(ui_btn_vol_dn, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_vol)    lv_obj_add_flag(ui_btn_vol, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_vol_up) lv_obj_add_flag(ui_btn_vol_up, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_fx)     lv_obj_clear_flag(ui_btn_fx, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_fps)    lv_obj_clear_flag(ui_btn_fps, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (ui_btn_bgm)    lv_obj_clear_flag(ui_btn_bgm, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_sfx)    lv_obj_clear_flag(ui_btn_sfx, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_vol_dn) lv_obj_clear_flag(ui_btn_vol_dn, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_vol)    lv_obj_clear_flag(ui_btn_vol, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_vol_up) lv_obj_clear_flag(ui_btn_vol_up, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_fx)     lv_obj_add_flag(ui_btn_fx, LV_OBJ_FLAG_HIDDEN);
        if (ui_btn_fps)    lv_obj_add_flag(ui_btn_fps, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_screen_click(lv_event_t *e) {
    (void)e;
    if (G.phase == PHASE_TITLE || G.phase == PHASE_OVER) {
        G.dbg_open = 0u;
        sync_setting_buttons();
        start_game();
        bgm_sync();
    } else if (G.phase == PHASE_PAUSE) {
        G.dbg_open = 0u;
        sync_setting_buttons();
        G.phase = G.prev_phase;
        bgm_sync();
    } else if (G.phase == PHASE_CLEAR) {
        next_level();
        bgm_sync();
    } else if (G.phase == PHASE_SERVE) {
        launch_ball();
    }
    G.ov_dirty = 1;
    update_hud_and_overlay();
    render_frame();
}

static void on_pause_click(lv_event_t *e) {
    (void)e;
    if (G.phase == PHASE_PLAY || G.phase == PHASE_SERVE) {
        G.prev_phase = G.phase;
        G.phase = PHASE_PAUSE;
        G.ov_dirty = 1;
        update_hud_and_overlay();
        render_frame();
    }
}

static void on_bgm_click(lv_event_t *e) {
    (void)e;
    G.bgm_on = !G.bgm_on;
    sync_setting_buttons();
    save_cfg();
    bgm_sync();
}

static void on_vol_dn_click(lv_event_t *e) {
    (void)e;
    if (G.vol > VOL_MIN) G.vol--;
    apply_hw_volume();
    sync_setting_buttons();
    save_cfg();
    if (!G.bgm_on && G.sfx_on) play_sfx("/data/native/cb_brk.wav", 1u);
}

static void on_vol_up_click(lv_event_t *e) {
    (void)e;
    if (G.vol < VOL_MAX) G.vol++;
    apply_hw_volume();
    sync_setting_buttons();
    save_cfg();
    if (!G.bgm_on && G.sfx_on) play_sfx("/data/native/cb_brk.wav", 1u);
}

static void on_dbg_click(lv_event_t *e) {
    (void)e;
    G.dbg_open = !G.dbg_open;
    sync_setting_buttons();
}

static void on_fx_click(lv_event_t *e) {
    (void)e;
    G.fx_on = !G.fx_on;
    if (!G.fx_on) clear_vfx();
    G.c_pad_style = -1;
    G.c_ball_style = -1;
    sync_all_bricks();
    sync_setting_buttons();
    save_cfg();
}

static void on_fps_click(lv_event_t *e) {
    (void)e;
    G.fps_on = !G.fps_on;
    G.c_hud_score = -1; /* force HUD refresh */
    sync_setting_buttons();
    save_cfg();
}

static void on_sfx_click(lv_event_t *e) {
    (void)e;
    G.sfx_on = !G.sfx_on;
    sync_setting_buttons();
    save_cfg();
    if (G.sfx_on) {
        apply_hw_volume();
        play_sfx("/data/native/cb_brk.wav", 1u);
    }
}

static void on_frame_timer(lv_timer_t *t) {
    (void)t;
    uint32_t t0 = lv_tick_get();
    uint32_t dt_ms = 16u;
    if (g_last_tick_ms != 0u) {
        dt_ms = t0 - g_last_tick_ms;
        if (G.fps_on && dt_ms > g_bm_max_dt) g_bm_max_dt = dt_ms;
    }
    g_last_tick_ms = t0;

    if (G.fps_on) {
        g_bm_frames++;
        if (g_bm_win_ms == 0u) {
            g_bm_win_ms = t0;
        } else if ((t0 - g_bm_win_ms) >= 1000u) {
            g_bm_fps     = (int32_t)g_bm_frames;
            g_bm_dt_disp = (int32_t)g_bm_max_dt;
            g_bm_frames  = 0u;
            g_bm_max_dt  = 0u;
            g_bm_win_ms  = t0;
            g_bm_dirty   = 1u;
        }
    }

    float dt_scale = f_clamp((float)dt_ms * 0.06f, 0.4f, 2.2f);
    step_game(dt_scale);
    render_frame();
}

/* ---- MiWear App / Page Lifecycle ---- */
static char *app_get_name(void) { return g_app_title; }

static lv_obj_t *make_rect(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                           uint32_t bg, uint32_t radius, uint32_t bw, uint32_t bc) {
    lv_obj_t *o = lv_obj_create(parent, 0);
    lv_set_pos(o, x, y);
    lv_set_size(o, w, h);
    lv_set_bg_color(o, bg);
    lv_set_bg_opa(o, 255u);
    lv_set_radius(o, radius);
    lv_set_border_width(o, bw);
    if (bw > 0) lv_set_border_color(o, bc);
    lv_set_pad_zero(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static int page_on_keyevent(void *page, void *ev) {
    (void)page;
    if (!ev) return 0;
    const uint32_t *key_ptr = *(const uint32_t * const *)((const uint8_t *)ev + 12);
    if (!key_ptr) return 0;
    uint32_t key = *key_ptr;

    /* Crown push button = dedicated game button (start / launch / pause / resume / next) */
    if (key == RW6_KEY_CROWN_SHORT) {
        if (G.phase == PHASE_TITLE || G.phase == PHASE_OVER) {
            G.dbg_open = 0u;
            sync_setting_buttons();
            start_game();
            bgm_sync();
        } else if (G.phase == PHASE_SERVE) {
            launch_ball();
        } else if (G.phase == PHASE_PLAY) {
            G.prev_phase = G.phase;
            G.phase = PHASE_PAUSE;
        } else if (G.phase == PHASE_PAUSE) {
            G.dbg_open = 0u;
            sync_setting_buttons();
            G.phase = G.prev_phase;
            bgm_sync();
        } else if (G.phase == PHASE_CLEAR) {
            next_level();
            bgm_sync();
        }
        G.ov_dirty = 1;
        update_hud_and_overlay();
        render_frame();
        return 1;
    }

    /* Power / lower side button = clean quit back to watchface */
    if (key == RW6_KEY_POWER_SHORT) {
        fw_go_home(0);
        return 1;
    }

    return 0;
}

static int page_on_create(void *page, lv_obj_t *root, void *data) {
    (void)data;
    syslog(LOG_WARN, "[rw6_breaker] v5 page_on_create\n");
    if (page) ((miwear_page_t *)page)->on_keyevent = (void *)page_on_keyevent;

    g_page_alive = 1u;
    load_cfg();

    G.phase = PHASE_TITLE;
    G.prev_phase = PHASE_SERVE;
    G.paddle_y = (PADDLE_MIN_Y + PADDLE_MAX_Y) * 0.5f;
    G.last_pad_y = G.paddle_y;
    G.paddle_vel = 0.0f;
    G.level = 0;
    G.score = 0;
    G.lives = LIVES_INIT;
    G.combo = 0;
    G.wide = 0;
    G.slow = 0;
    G.ov_dirty = 1;

    /* Reset dirty caches */
    G.c_pad_style = -1; G.c_pad_x = -999; G.c_pad_y = -999; G.c_pad_h = -1;
    G.c_ball_style = -1;
    G.c_shake_x = 0; G.c_shake_y = 0;
    G.c_rl = G.c_rt = G.c_rb = 0u;
    G.c_hud_lvl = G.c_hud_score = G.c_hud_lives = G.c_hud_sflash = G.c_hud_wsec = G.c_hud_ssec = -1;
    G.c_pause_vis = 2u; G.c_serve_vis = 2u;
    for (int i = 0; i < MAX_PICKUPS; i++) { G.c_pk_type[i] = 255u; G.c_pk_vis[i] = 0u; }
    for (int i = 0; i < MAX_BALLS; i++) {
        G.c_ball_vis[i] = 0u;
        for (int t = 0; t < TRAIL_LEN; t++) G.c_trail_vis[i][t] = 0u;
    }
    for (int i = 0; i < MAX_PARTS; i++)  G.c_part_vis[i] = 0u;
    for (int i = 0; i < MAX_RINGS; i++)  G.c_ring_vis[i] = 0u;
    for (int i = 0; i < MAX_POPUPS; i++) G.c_popup_vis[i] = 0u;

    for (int i = 0; i < MAX_BALLS; i++) G.balls[i].active = 0;
    for (int i = 0; i < MAX_PICKUPS; i++) G.pickups[i].active = 0;

    /* Fast solid deep-cosmic backdrop (zero per-rect gradient overhead!) */
    ui_bg = make_rect(root, 0, 0, SCREEN_W, SCREEN_H, 0x00060A1Cu, 0u, 0u, 0u);
    lv_obj_add_flag(ui_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_bg, on_screen_click, LV_EVENT_CLICKED, NULL);

    ui_arena = make_rect(ui_bg, 0, 0, SCREEN_W, SCREEN_H, 0x00000000u, 0u, 0u, 0u);
    lv_set_bg_opa(ui_arena, 0u);

    /* Subtle cyber grid lines */
    make_rect(ui_arena, 26, 158, 368, 1, 0x000F1B38u, 0u, 0u, 0u);
    make_rect(ui_arena, 26, 269, 368, 1, 0x000F1B38u, 0u, 0u, 0u);
    make_rect(ui_arena, 26, 380, 368, 1, 0x000F1B38u, 0u, 0u, 0u);
    make_rect(ui_arena, 258, 50, 1, 438, 0x000F1B38u, 0u, 0u, 0u);
    make_rect(ui_arena, 326, 50, 1, 438, 0x000F1B38u, 0u, 0u, 0u);

    /* Reactive neon arena rails */
    ui_rail_l = make_rect(ui_arena, 17, 44, 4, 452, 0x001C3B70u, 2u, 0u, 0u);
    ui_rail_t = make_rect(ui_arena, 17, 44, 386, 4, 0x001C3B70u, 2u, 0u, 0u);
    ui_rail_b = make_rect(ui_arena, 17, 492, 386, 4, 0x001C3B70u, 2u, 0u, 0u);

    /* 6x8 brick pool */
    for (int r = 0; r < ROWS; r++) {
        for (int c = 0; c < COLS; c++) {
            int idx = r * COLS + c;
            ui_bricks[idx] = make_rect(
                ui_arena,
                (int32_t)(BRICK_X0 + (float)c * BRICK_DX),
                (int32_t)(BRICK_Y0 + (float)r * BRICK_DY),
                (int32_t)BRICK_W, (int32_t)BRICK_H,
                0x00077294u, 7u, 2u, 0x0099F6FFu
            );
        }
    }

    /* Shockwave ring pool */
    for (int i = 0; i < MAX_RINGS; i++) {
        ui_rings[i] = make_rect(ui_arena, -80, -80, 24, 24, 0x00000000u, 999u, 3u, 0x00FFFFFFu);
        lv_set_bg_opa(ui_rings[i], 0u);
        lv_obj_add_flag(ui_rings[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Shatter particle pool */
    for (int i = 0; i < MAX_PARTS; i++) {
        ui_parts[i] = make_rect(ui_arena, -40, -40, 8, 8, 0x00FFFFFFu, 3u, 0u, 0u);
        lv_obj_add_flag(ui_parts[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Comet ball trail pool */
    static const int32_t trail_sz[TRAIL_LEN] = { 15, 11, 7 };
    for (int i = 0; i < MAX_BALLS; i++) {
        for (int t = 0; t < TRAIL_LEN; t++) {
            int32_t sz = trail_sz[t];
            ui_trails[i][t] = make_rect(ui_arena, -40, -40, sz, sz, 0x0024D8FFu, 99u, 0u, 0u);
            lv_obj_add_flag(ui_trails[i][t], LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Power-up capsule pool */
    for (int i = 0; i < MAX_PICKUPS; i++) {
        ui_pickups[i] = make_rect(ui_arena, -60, -60, 32, 32, 0x001ED2FFu, 16u, 2u, 0x00FFFFFFu);
        lv_obj_add_flag(ui_pickups[i], LV_OBJ_FLAG_HIDDEN);
        ui_pickup_lbl[i] = lv_label_create(ui_pickups[i]);
        lv_set_text_font(ui_pickup_lbl[i], LV_FONT_MONTSERRAT_20);
        lv_set_text_color(ui_pickup_lbl[i], 0x00050816u);
        lv_obj_align(ui_pickup_lbl[i], LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(ui_pickup_lbl[i], LV_OBJ_FLAG_CLICKABLE);
    }

    /* Ball pool */
    for (int i = 0; i < MAX_BALLS; i++) {
        ui_balls[i] = make_rect(ui_arena, -60, -60, 20, 20, 0x00FFFFFFu, 10u, 2u, 0x007CEBFFu);
        lv_obj_add_flag(ui_balls[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Right-edge paddle */
    ui_pad = make_rect(ui_arena, (int32_t)PADDLE_X - 2, (int32_t)G.paddle_y - 2,
                       (int32_t)PADDLE_W, (int32_t)PADDLE_H + 4,
                       0x000E5A8Cu, 11u, 3u, 0x0078F2FFu);
    ui_pad_core = make_rect(ui_pad, 0, 0, 6, (int32_t)PADDLE_H - 24, 0x00E6FBFFu, 3u, 0u, 0u);
    lv_obj_align(ui_pad_core, LV_ALIGN_CENTER, 0, 0);

    /* Floating score/combo popups */
    for (int i = 0; i < MAX_POPUPS; i++) {
        ui_popups[i] = lv_label_create(ui_arena);
        lv_set_text_font(ui_popups[i], LV_FONT_MONTSERRAT_24);
        lv_set_text_color(ui_popups[i], 0x00FFD54Fu);
        lv_obj_add_flag(ui_popups[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_popups[i], LV_OBJ_FLAG_CLICKABLE);
    }

    /* ---- Top HUD ---- */
    ui_hud_l = lv_label_create(ui_bg);
    lv_set_pos(ui_hud_l, 48, 9);
    lv_set_text_font(ui_hud_l, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_hud_l, 0x00F0F8FFu);
    lv_obj_clear_flag(ui_hud_l, LV_OBJ_FLAG_CLICKABLE);

    ui_btn_pause = make_rect(ui_bg, 192, 6, 46, 32, 0x00152B4Du, 10u, 2u, 0x003D8CE0u);
    lv_obj_add_flag(ui_btn_pause, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ui_btn_pause, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(ui_btn_pause, on_pause_click, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *pl = lv_label_create(ui_btn_pause);
        lv_set_text_font(pl, LV_FONT_MONTSERRAT_20);
        lv_set_text_color(pl, 0x007CEBFFu);
        lv_label_set_text(pl, "||");
        lv_obj_align(pl, LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(pl, LV_OBJ_FLAG_CLICKABLE);
    }

    ui_hud_fx = lv_label_create(ui_bg);
    lv_set_pos(ui_hud_fx, 244, 12);
    lv_set_text_font(ui_hud_fx, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_hud_fx, 0x00FFD54Fu);
    lv_obj_add_flag(ui_hud_fx, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_hud_fx, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < MAX_LIVES; i++) {
        ui_lives[i] = make_rect(ui_bg, 294 + i * 18, 15, 14, 14, 0x00FF3B6Bu, 7u, 2u, 0x00FFC2D1u);
    }

    ui_serve = lv_label_create(ui_bg);
    lv_set_pos(ui_serve, 240, 236);
    lv_obj_set_width(ui_serve, 128);
    lv_set_text_font(ui_serve, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_serve, 0x007CEBFFu);
    lv_obj_set_local_style_prop(ui_serve, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_label_set_text(ui_serve, "TAP TO\nSERVE");
    lv_obj_add_flag(ui_serve, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_serve, LV_OBJ_FLAG_CLICKABLE);

    /* ---- Frosted-glass Overlay Card (leaves live right paddle visible!) ---- */
    ui_overlay = make_rect(ui_bg, 14, 44, 358, 428, 0x000A142Du, 26u, 3u, 0x002E8AE0u);
    lv_set_bg_opa(ui_overlay, 242u);
    lv_obj_add_flag(ui_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_overlay, on_screen_click, LV_EVENT_CLICKED, NULL);

    ui_ov_title = lv_label_create(ui_overlay);
    lv_set_pos(ui_ov_title, 6, 14);
    lv_obj_set_width(ui_ov_title, 340);
    lv_set_text_font(ui_ov_title, LV_FONT_MONTSERRAT_48);
    lv_set_text_color(ui_ov_title, 0x0038EEFFu);
    lv_obj_set_local_style_prop(ui_ov_title, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_obj_set_local_style_prop(ui_ov_title, LV_STYLE_TEXT_LINE_SPACE, (uint32_t)(-4), 0);
    lv_obj_clear_flag(ui_ov_title, LV_OBJ_FLAG_CLICKABLE);

    ui_ov_stats = lv_label_create(ui_overlay);
    lv_set_pos(ui_ov_stats, 10, 124);
    lv_obj_set_width(ui_ov_stats, 332);
    lv_set_text_font(ui_ov_stats, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_ov_stats, 0x00EAF4FFu);
    lv_obj_set_local_style_prop(ui_ov_stats, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_obj_set_local_style_prop(ui_ov_stats, LV_STYLE_TEXT_LINE_SPACE, 2u, 0);
    lv_obj_clear_flag(ui_ov_stats, LV_OBJ_FLAG_CLICKABLE);

    ui_ov_cta = make_rect(ui_overlay, 36, 192, 280, 54, 0x000EB8D4u, 27u, 2u, 0x00D8FBFFu);
    lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x0044F5FFu);
    lv_obj_add_flag(ui_ov_cta, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_ov_cta, on_screen_click, LV_EVENT_CLICKED, NULL);
    ui_ov_cta_lbl = lv_label_create(ui_ov_cta);
    lv_set_text_font(ui_ov_cta_lbl, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_ov_cta_lbl, 0x00050816u);
    lv_obj_align(ui_ov_cta_lbl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_ov_cta_lbl, LV_OBJ_FLAG_CLICKABLE);

    /* Row 1: [ MUSIC: ON ] [ SFX: ON ] */
    ui_btn_bgm = make_rect(ui_overlay, 14, 258, 158, 48, 0x00332366u, 14u, 2u, 0x00A78BFAu);
    lv_obj_add_flag(ui_btn_bgm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_bgm, on_bgm_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_bgm = lv_label_create(ui_btn_bgm);
    lv_set_text_font(ui_lbl_bgm, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_bgm, 0x00FFFFFFu);
    lv_obj_align(ui_lbl_bgm, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_bgm, LV_OBJ_FLAG_CLICKABLE);

    ui_btn_sfx = make_rect(ui_overlay, 180, 258, 158, 48, 0x005C410Eu, 14u, 2u, 0x00FFD54Fu);
    lv_obj_add_flag(ui_btn_sfx, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_sfx, on_sfx_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_sfx = lv_label_create(ui_btn_sfx);
    lv_set_text_font(ui_lbl_sfx, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_sfx, 0x00FFFFFFu);
    lv_obj_align(ui_lbl_sfx, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_sfx, LV_OBJ_FLAG_CLICKABLE);

    /* Row 2: Hardware Volume Stepper [ - ] [ VOL 7/10 ] [ + ] */
    ui_btn_vol_dn = make_rect(ui_overlay, 14, 316, 62, 46, 0x00163C6Du, 14u, 2u, 0x004DA6FFu);
    lv_obj_add_flag(ui_btn_vol_dn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_vol_dn, on_vol_dn_click, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *l = lv_label_create(ui_btn_vol_dn);
        lv_set_text_font(l, LV_FONT_MONTSERRAT_24);
        lv_set_text_color(l, 0x00FFFFFFu);
        lv_label_set_text(l, "-");
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }

    ui_btn_vol = make_rect(ui_overlay, 84, 316, 184, 46, 0x0010294Au, 14u, 2u, 0x002B6BB0u);
    ui_lbl_vol = lv_label_create(ui_btn_vol);
    lv_set_text_font(ui_lbl_vol, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_vol, 0x007CEBFFu);
    lv_obj_align(ui_lbl_vol, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_vol, LV_OBJ_FLAG_CLICKABLE);

    ui_btn_vol_up = make_rect(ui_overlay, 276, 316, 62, 46, 0x00163C6Du, 14u, 2u, 0x004DA6FFu);
    lv_obj_add_flag(ui_btn_vol_up, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_vol_up, on_vol_up_click, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *l = lv_label_create(ui_btn_vol_up);
        lv_set_text_font(l, LV_FONT_MONTSERRAT_24);
        lv_set_text_color(l, 0x00FFFFFFu);
        lv_label_set_text(l, "+");
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }

    /* Debug drawer controls (hidden until DEBUG tapped) */
    ui_btn_fx = make_rect(ui_overlay, 14, 280, 158, 52, 0x00135C40u, 14u, 2u, 0x004ADE80u);
    lv_obj_add_flag(ui_btn_fx, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ui_btn_fx, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(ui_btn_fx, on_fx_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_fx = lv_label_create(ui_btn_fx);
    lv_set_text_font(ui_lbl_fx, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_fx, 0x00FFFFFFu);
    lv_obj_align(ui_lbl_fx, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_fx, LV_OBJ_FLAG_CLICKABLE);

    ui_btn_fps = make_rect(ui_overlay, 180, 280, 158, 52, 0x00163C6Du, 14u, 2u, 0x004DA6FFu);
    lv_obj_add_flag(ui_btn_fps, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ui_btn_fps, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(ui_btn_fps, on_fps_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_fps = lv_label_create(ui_btn_fps);
    lv_set_text_font(ui_lbl_fps, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_fps, 0x00FFFFFFu);
    lv_obj_align(ui_lbl_fps, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_fps, LV_OBJ_FLAG_CLICKABLE);

    /* Bottom row: subtle [ DEBUG ] pill + TURN -> */
    ui_btn_dbg = make_rect(ui_overlay, 14, 376, 108, 34, 0x00182238u, 10u, 1u, 0x00475569u);
    lv_obj_add_flag(ui_btn_dbg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_dbg, on_dbg_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_dbg = lv_label_create(ui_btn_dbg);
    lv_set_text_font(ui_lbl_dbg, LV_FONT_MONTSERRAT_14);
    lv_set_text_color(ui_lbl_dbg, 0x0094A3B8u);
    lv_obj_align(ui_lbl_dbg, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_dbg, LV_OBJ_FLAG_CLICKABLE);

    {
        lv_obj_t *cue = lv_label_create(ui_overlay);
        lv_set_pos(cue, 184, 380);
        lv_obj_set_width(cue, 152);
        lv_set_text_font(cue, LV_FONT_MONTSERRAT_20);
        lv_set_text_color(cue, 0x007CEBFFu);
        lv_obj_set_local_style_prop(cue, LV_STYLE_TEXT_ALIGN, 2u, 0);
        lv_label_set_text(cue, "TURN ->");
        lv_obj_clear_flag(cue, LV_OBJ_FLAG_CLICKABLE);
    }

    sync_setting_buttons();
    clear_vfx();
    build_level();
    update_hud_and_overlay();
    render_frame();

    g_crown_sub = msg_subscribe(MIWEAR_MSG_CROWN, on_crown_msg, NULL, NULL);
    g_frame_timer = lv_timer_create(on_frame_timer, 12u, NULL);
    return 0;
}

static int page_on_destroy(void *page, lv_obj_t *root, void *data) {
    (void)root; (void)data;
    syslog(LOG_WARN, "[rw6_breaker] v5 page_on_destroy\n");
    if (page) ((miwear_page_t *)page)->on_keyevent = NULL;
    if (g_frame_timer) { lv_timer_delete(g_frame_timer); g_frame_timer = NULL; }
    if (g_crown_sub)   { msg_unsubscribe(g_crown_sub);   g_crown_sub = NULL; }
    audio_shutdown();
    save_cfg();

    ui_bg = ui_arena = ui_rail_l = ui_rail_t = ui_rail_b = NULL;
    ui_pad = ui_pad_core = ui_hud_l = ui_hud_fx = ui_btn_pause = ui_serve = NULL;
    ui_overlay = ui_ov_title = ui_ov_stats = ui_ov_cta = ui_ov_cta_lbl = NULL;
    ui_btn_bgm = ui_lbl_bgm = ui_btn_sfx = ui_lbl_sfx = NULL;
    ui_btn_vol_dn = ui_btn_vol = ui_lbl_vol = ui_btn_vol_up = NULL;
    ui_btn_dbg = ui_lbl_dbg = ui_btn_fx = ui_lbl_fx = ui_btn_fps = ui_lbl_fps = NULL;
    for (int i = 0; i < BRICK_CNT; i++)   ui_bricks[i] = NULL;
    for (int i = 0; i < MAX_RINGS; i++)   ui_rings[i] = NULL;
    for (int i = 0; i < MAX_PARTS; i++)   ui_parts[i] = NULL;
    for (int i = 0; i < MAX_POPUPS; i++)  ui_popups[i] = NULL;
    for (int i = 0; i < MAX_LIVES; i++)   ui_lives[i] = NULL;
    for (int i = 0; i < MAX_BALLS; i++) {
        ui_balls[i] = NULL;
        for (int t = 0; t < TRAIL_LEN; t++) ui_trails[i][t] = NULL;
    }
    for (int i = 0; i < MAX_PICKUPS; i++) { ui_pickups[i] = NULL; ui_pickup_lbl[i] = NULL; }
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
    (void)g_app_tag; (void)g_app_icon; (void)g_page_name;
    (void)app_get_name; (void)g_boot_timer;
    load_cfg();
    g_bound_hooks = rw6_read_hooks_ptr("/tmp/cb_hooks.ptr");
    if (g_bound_hooks) {
        g_bound_hooks->version    = 5u;
        g_bound_hooks->on_create  = page_on_create;
        g_bound_hooks->on_destroy = page_on_destroy;
        g_bound_hooks->on_signal  = page_on_signal;
        g_diag_stage = 0x44440005u;
        syslog(LOG_WARN, "[cb_game] bound v5 to hooks=%p\n", (void *)g_bound_hooks);
    } else {
        g_diag_stage = 0xEEEEEEEEu;
        syslog(LOG_WARN, "[cb_game] hooks ptr missing!\n");
    }
    return 0;
}

__attribute__((destructor, used, section(".text")))
void module_uninitialize(void) {
    audio_shutdown();
    save_cfg();
    if (g_bound_hooks && g_bound_hooks->magic == RW6_HOOKS_MAGIC) {
        g_bound_hooks->on_create  = NULL;
        g_bound_hooks->on_destroy = NULL;
        g_bound_hooks->on_signal  = NULL;
    }
    syslog(LOG_WARN, "[cb_game] v5 unbound & unloaded\n");
}

#else

static miwear_app_t  g_app;
static miwear_page_t g_page;

static void register_app(void) {
    g_diag_stage = 0x22222222u;
    void *existing = app_lookup(APP_ID);
    g_diag_lookup = (uint32_t)(uintptr_t)existing;
    if (existing != NULL) {
        launcher_refresh_ui();
        g_diag_stage = 0x55550001u;
        return;
    }

    uint8_t *pa = (uint8_t *)&g_app;
    for (uint32_t i = 0; i < sizeof(g_app); i++) pa[i] = 0;
    uint8_t *pp = (uint8_t *)&g_page;
    for (uint32_t i = 0; i < sizeof(g_page); i++) pp[i] = 0;

    g_app.name         = g_app_tag;
    g_app.icon         = g_app_icon;
    g_app.app_id       = APP_ID;
    g_app.app_get_name = app_get_name;

    g_page.page_name   = g_page_name;
    g_page.page_id     = PAGE_ID;
    g_page.app_id      = APP_ID;
    g_page.layer       = 1;
    g_page.on_signal   = (void *)page_on_signal;
    g_page.on_create   = (void *)page_on_create;
    g_page.on_destroy  = (void *)page_on_destroy;

    miwear_page_t *pages[1] = { &g_page };
    g_packagemanager_api->install(&g_app, pages, 1);
    g_diag_lookup = (uint32_t)(uintptr_t)app_lookup(APP_ID);
    app_launcher_add(APP_ID);
    launcher_refresh_ui();
    g_diag_stage = 0x55555555u;
}

static void on_boot_timer(lv_timer_t *t) {
    (void)t;
    if (g_boot_timer) { lv_timer_delete(g_boot_timer); g_boot_timer = NULL; }
    register_app();
}

__attribute__((constructor, used, section(".text")))
int module_initialize(void) {
    load_cfg();
    g_diag_stage = 0x11110005u;
    g_boot_timer = lv_timer_create(on_boot_timer, 400u, NULL);
    return 0;
}

__attribute__((destructor, used, section(".text")))
void module_uninitialize(void) {
    audio_shutdown();
    save_cfg();
}

#endif
