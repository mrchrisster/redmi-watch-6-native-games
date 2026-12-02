/*
 * src/sr/sr_audio.h — Sunset Reef v4 16-bit chiptune synthesizer + playback.
 *
 * Offline, on-watch synthesis (first launch only, cached in /data/native/):
 *   - 2-operator FM voices in the spirit of the YM2612: guitar pluck, banjo
 *     twang, slap bass, bell, brass.
 *   - Pulse-wave leads (12.5% / 25% duty) with delayed vibrato and pedal-steel
 *     slide-in, softened by a one-pole filter (SNES-style warmth).
 *   - 15-bit LFSR noise (NES/Genesis PSG style) for brushes, hats, snares and
 *     water splashes.
 *   - Feedback echo line (SNES DSP style) on the calm track.
 * Loops are rendered after a one-bar pre-roll of the final bar, so note tails
 * and echoes carry across the loop point and the DSP loop is seamless.
 *
 * The watch micro-speaker rolls off below ~400 Hz, so every bass/low voice is
 * FM-rich (strong 2nd-4th harmonics) to stay audible.
 *
 * Playback: two simultaneous handles on the "Music" stream of the Audio DSP:
 *   channel 0 = looping BGM (set_loop -1, zero AP CPU), channel 1 = SFX.
 */
#ifndef SR_AUDIO_H
#define SR_AUDIO_H

#include "sr_core.h"

#ifndef RW6_SIM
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
#define SR_UV_LOOP() (*(void * volatile *)0x3C4782B0u)
#endif

/* ----------------------------------------------------------- settings -- */
static struct {
    int32_t bgm_on;
    int32_t sfx_on;
    int32_t vol;     /* 1..10 hardware stream volume */
    int32_t hap_on;
    int32_t crown;   /* crown sensitivity 1..5 */
} g_set = { 1, 1, 7, 1, 3 };

/* Raw optical crown deltas are large (device-tested: ~0.35 px per raw tick
 * feels right for a paddle).  Gameplay is tuned in "crown units" where a
 * relaxed turn is roughly 30 units/s. */
static float crown_k(void) {
    static const float K[5] = { 0.022f, 0.034f, 0.05f, 0.072f, 0.10f };
    return K[(g_set.crown < 1 ? 1 : (g_set.crown > 5 ? 5 : g_set.crown)) - 1];
}

/* ----------------------------------------------------- file locations -- */
#define AUD_DIR        "/data/native/"
#define AUD_MARK       AUD_DIR "sr_aud_v4.ok"
#define WAV_CALM       AUD_DIR "sr4_calm.wav"
#define WAV_FIGHT      AUD_DIR "sr4_fight.wav"
#define WAV_CAST       AUD_DIR "sr4_cast.wav"
#define WAV_BITE       AUD_DIR "sr4_bite.wav"
#define WAV_HOOK       AUD_DIR "sr4_hook.wav"
#define WAV_CATCH      AUD_DIR "sr4_catch.wav"
#define WAV_SNAP       AUD_DIR "sr4_snap.wav"
#define WAV_SPLASH     AUD_DIR "sr4_splash.wav"
#define WAV_BLIP       AUD_DIR "sr4_blip.wav"
#define WAV_MYSTERY    AUD_DIR "sr4_mystery.wav"
#define WAV_ESCAPE     AUD_DIR "sr4_escape.wav"

/* ------------------------------------------------------------- synth -- */
#define WAV_SR     16000u
#define WAV_CHUNK  2000u
#define NV         12
#define ECHO_MAX   5000u

enum { I_OFF = 0, I_GTR, I_BANJO, I_BASS, I_LEAD, I_BELL, I_NOISE, I_KICK, I_BRASS };

typedef struct {
    uint32_t ph, dph;          /* carrier phase (Q32 turn) */
    uint32_t mph, mdph;        /* modulator phase */
    uint32_t base_dph;
    float    amp, amp_k;       /* envelope + per-sample decay multiplier */
    float    atk, atk_inc;     /* linear attack ramp 0..1 */
    float    rel_k;            /* release multiplier when gate off */
    float    idx, idx_k, idx_floor, idx_rise; /* FM index envelope */
    float    vol;
    float    lp, lp_a;         /* one-pole filter */
    uint32_t duty;             /* pulse duty in Q16 */
    float    vib_ph, vib_inc, vib_depth;
    uint32_t vib_delay, t;
    float    slide, slide_k;   /* pitch multiplier easing to 1.0 */
    float    sweep;            /* per-sample dph multiplier (sfx sweeps) */
    uint16_t lfsr;
    float    nval;
    uint8_t  inst, gate;
} voice_t;

static voice_t  g_v[NV];
static int16_t  g_wav_buf[WAV_CHUNK];
static int16_t  g_echo[ECHO_MAX];
static uint32_t g_echo_pos, g_echo_len;
static float    g_echo_fb, g_echo_mix, g_echo_lp, g_master;

static const float SEMI[12] = {
    1.0f, 1.0594631f, 1.1224620f, 1.1892071f, 1.2599210f, 1.3348399f,
    1.4142136f, 1.4983071f, 1.5874011f, 1.6817929f, 1.7817974f, 1.8877486f
};
static float midi_hz(int n) {
    if (n < 0) n = 0;
    float f = 8.1757989f * SEMI[n % 12];
    for (int o = n / 12; o > 0; o--) f *= 2.0f;
    return f;
}
static inline uint32_t hz_dph(float hz) { return (uint32_t)(hz * 268435.456f); }
/* Per-sample exponential decay multiplier reaching ~1/e^3 after `sec`. */
static inline float decay_k(float sec) { return sec <= 0.0f ? 0.0f : 1.0f - 3.0f / (sec * (float)WAV_SR); }

static void synth_reset(void) {
    uint8_t *p = (uint8_t *)g_v;
    for (uint32_t i = 0; i < sizeof(g_v); i++) p[i] = 0u;
    for (uint32_t i = 0; i < ECHO_MAX; i++) g_echo[i] = 0;
    g_echo_pos = 0u; g_echo_len = 0u; g_echo_fb = 0.0f; g_echo_mix = 0.0f; g_echo_lp = 0.0f;
    g_master = 1.0f;
}

/* Trigger a note. dec = amplitude decay seconds (0 = instrument default). */
static void note_on(int vi, int inst, int midi, float vol, float dec) {
    voice_t *v = &g_v[vi];
    float hz = midi_hz(midi);
    v->inst = (uint8_t)inst;
    v->gate = 1u;
    v->t = 0u;
    v->base_dph = hz_dph(hz);
    v->dph = v->base_dph;
    v->vol = vol;
    v->atk = 0.0f;
    v->atk_inc = 1.0f / 24.0f;
    v->amp = 1.0f;
    v->rel_k = decay_k(0.05f);
    v->lp_a = 1.0f;
    v->slide = 1.0f; v->slide_k = 0.0f;
    v->vib_depth = 0.0f; v->vib_delay = 0u; v->vib_inc = 0.0f;
    v->sweep = 1.0f;
    v->idx_rise = 0.0f;
    if (v->lfsr == 0u) v->lfsr = 0x4A3Bu;
    switch (inst) {
    case I_GTR:   /* warm nylon/steel pluck: 1:1 FM, bright attack mellowing out */
        v->mdph = v->dph; v->idx = 2.4f; v->idx_floor = 0.35f; v->idx_k = decay_k(0.35f);
        v->amp_k = decay_k(dec > 0.0f ? dec : 1.4f); v->atk_inc = 1.0f / 16.0f; v->lp_a = 0.75f;
        break;
    case I_BANJO: /* twangy banjo: 3:1 FM, very fast index + amp decay */
        v->mdph = v->dph * 3u; v->idx = 2.9f; v->idx_floor = 0.25f; v->idx_k = decay_k(0.09f);
        v->amp_k = decay_k(dec > 0.0f ? dec : 0.45f); v->atk_inc = 1.0f / 8.0f;
        break;
    case I_BASS:  /* Genesis slap bass: index stays high so harmonics survive the speaker */
        v->mdph = v->dph; v->idx = 3.0f; v->idx_floor = 1.25f; v->idx_k = decay_k(0.25f);
        v->amp_k = decay_k(dec > 0.0f ? dec : 1.1f); v->atk_inc = 1.0f / 20.0f; v->lp_a = 0.85f;
        v->rel_k = decay_k(0.08f);
        break;
    case I_LEAD:  /* pulse lead: pedal steel / harmonica / fiddle */
        v->duty = 16384u; /* 25% */
        v->amp_k = decay_k(dec > 0.0f ? dec : 6.0f); v->atk_inc = 1.0f / 220.0f;
        v->lp_a = 0.42f;
        v->vib_inc = 5.6f / (float)WAV_SR; v->vib_depth = 0.010f; v->vib_delay = 3200u;
        v->slide = 0.9439f; v->slide_k = 0.0045f; /* slide up a semitone into the note */
        v->rel_k = decay_k(0.09f);
        break;
    case I_BELL:  /* inharmonic 3.5:1 FM bell / music box */
        v->mdph = (uint32_t)((float)v->dph * 3.5f); v->idx = 1.6f; v->idx_floor = 0.15f; v->idx_k = decay_k(0.6f);
        v->amp_k = decay_k(dec > 0.0f ? dec : 1.6f); v->atk_inc = 1.0f / 6.0f;
        break;
    case I_NOISE: /* LFSR noise clocked at the note frequency */
        v->amp_k = decay_k(dec > 0.0f ? dec : 0.12f); v->atk_inc = 1.0f / 4.0f;
        v->lp_a = 0.9f;
        break;
    case I_KICK:  /* pitch-dropping FM thump with audible upper partials */
        v->mdph = v->dph * 2u; v->idx = 2.2f; v->idx_floor = 0.4f; v->idx_k = decay_k(0.05f);
        v->amp_k = decay_k(dec > 0.0f ? dec : 0.16f); v->atk_inc = 1.0f / 4.0f;
        v->sweep = 0.99985f;
        break;
    case I_BRASS: /* FM brass: index swells during the attack */
        v->mdph = v->dph; v->idx = 0.3f; v->idx_floor = 0.3f; v->idx_k = 1.0f; v->idx_rise = 2.0f / 1200.0f;
        v->amp_k = decay_k(dec > 0.0f ? dec : 2.5f); v->atk_inc = 1.0f / 300.0f; v->lp_a = 0.6f;
        v->vib_inc = 5.0f / (float)WAV_SR; v->vib_depth = 0.006f; v->vib_delay = 4000u;
        v->rel_k = decay_k(0.12f);
        break;
    default: v->inst = I_OFF; break;
    }
}
static inline void note_off(int vi) { g_v[vi].gate = 0u; }

static inline float voice_sample(voice_t *v) {
    float out;
    /* pitch modulation: slide-in, vibrato, sweep */
    if (v->slide_k > 0.0f) v->slide += (1.0f - v->slide) * v->slide_k;
    float pm = v->slide;
    if (v->vib_depth > 0.0f && v->t > v->vib_delay) {
        v->vib_ph += v->vib_inc; if (v->vib_ph >= 1.0f) v->vib_ph -= 1.0f;
        pm *= 1.0f + v->vib_depth * g_sintab[(uint32_t)(v->vib_ph * 1023.0f) & 1023u];
    }
    if (v->sweep != 1.0f) {
        float nb = (float)v->base_dph * v->sweep;
        if (nb > 1.0e9f) nb = 1.0e9f;
        if (nb < 2.0e6f) nb = 2.0e6f;
        v->base_dph = (uint32_t)nb;
    }
    v->dph = (uint32_t)((float)v->base_dph * pm);
    v->ph += v->dph;

    switch (v->inst) {
    case I_GTR: case I_BANJO: case I_BASS: case I_BELL: case I_KICK: case I_BRASS: {
        v->mph += (v->inst == I_KICK) ? v->dph * 2u : (v->inst == I_BANJO ? v->dph * 3u :
                  (v->inst == I_BELL ? (uint32_t)((float)v->dph * 3.5f) : v->dph));
        float m = g_sintab[v->mph >> 22];
        if (v->idx_rise > 0.0f) { v->idx += v->idx_rise; if (v->idx > 2.3f) { v->idx = 2.3f; v->idx_rise = 0.0f; } }
        else v->idx = v->idx_floor + (v->idx - v->idx_floor) * v->idx_k;
        int32_t off = (int32_t)(m * v->idx * 162.97f);
        out = g_sintab[(uint32_t)((int32_t)(v->ph >> 22) + off) & 1023u];
        if (v->inst == I_BASS) out = out * 0.8f + g_sintab[((v->ph >> 22) * 2u) & 1023u] * 0.35f;
        break;
    }
    case I_LEAD: {
        float d = (float)v->duty * (1.0f / 65536.0f); /* DC-balanced pulse */
        out = ((v->ph >> 16) < v->duty) ? (1.0f - d) * 1.25f : -d * 1.25f;
        break;
    }
    case I_NOISE: {
        uint32_t prev = v->ph - v->dph;
        if (v->ph < prev) { /* phase wrapped -> clock the LFSR */
            uint16_t l = v->lfsr;
            uint16_t bit = (uint16_t)((l ^ (l >> 1)) & 1u);
            l = (uint16_t)((l >> 1) | (bit << 14));
            v->lfsr = l;
            v->nval = (l & 1u) ? 1.0f : -1.0f;
        }
        out = v->nval;
        break;
    }
    default: return 0.0f;
    }
    if (v->lp_a < 1.0f) { v->lp += (out - v->lp) * v->lp_a; out = v->lp; }

    if (v->atk < 1.0f) { v->atk += v->atk_inc; if (v->atk > 1.0f) v->atk = 1.0f; }
    v->amp *= v->gate ? v->amp_k : v->rel_k;
    v->t++;
    if (v->amp < 0.0004f) { v->inst = I_OFF; return 0.0f; }
    return out * v->amp * v->atk * v->vol;
}

static void synth_render(int16_t *dst, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        float mix = 0.0f;
        for (int k = 0; k < NV; k++) if (g_v[k].inst != I_OFF) mix += voice_sample(&g_v[k]);
        if (g_echo_len > 0u) {
            float e = (float)g_echo[g_echo_pos] * (1.0f / 32767.0f);
            g_echo_lp += (e - g_echo_lp) * 0.35f; /* darker repeats, like the SNES echo FIR */
            float w = mix + g_echo_lp * g_echo_fb;
            w = f_clamp(w, -1.0f, 1.0f);
            g_echo[g_echo_pos] = (int16_t)(w * 32767.0f);
            if (++g_echo_pos >= g_echo_len) g_echo_pos = 0u;
            mix += g_echo_lp * g_echo_mix;
        }
        mix *= g_master;
        /* gentle cubic soft clip */
        if (mix > 1.0f) mix = 1.0f; else if (mix < -1.0f) mix = -1.0f;
        mix = mix * (1.5f - 0.5f * mix * mix);
        int32_t s = (int32_t)(mix * 30000.0f);
        dst[i] = (int16_t)s;
    }
}

/* --------------------------------------------------------- WAV files -- */
static void write_wav_hdr(uint8_t *h, uint32_t nsmp) {
    uint32_t dsz = nsmp * 2u, rsz = 36u + dsz, br = WAV_SR * 2u;
    h[0]='R'; h[1]='I'; h[2]='F'; h[3]='F';
    h[4]=(uint8_t)rsz; h[5]=(uint8_t)(rsz>>8); h[6]=(uint8_t)(rsz>>16); h[7]=(uint8_t)(rsz>>24);
    h[8]='W'; h[9]='A'; h[10]='V'; h[11]='E'; h[12]='f'; h[13]='m'; h[14]='t'; h[15]=' ';
    h[16]=16; h[17]=0; h[18]=0; h[19]=0; h[20]=1; h[21]=0; h[22]=1; h[23]=0;
    h[24]=(uint8_t)WAV_SR; h[25]=(uint8_t)(WAV_SR>>8); h[26]=0; h[27]=0;
    h[28]=(uint8_t)br; h[29]=(uint8_t)(br>>8); h[30]=(uint8_t)(br>>16); h[31]=0;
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
/* Render n samples through the synth, optionally writing them to fp. */
static void render_to(void *fp, uint32_t n) {
    while (n > 0u) {
        uint32_t c = n > WAV_CHUNK ? WAV_CHUNK : n;
        synth_render(g_wav_buf, c);
        if (fp) fw_fwrite(g_wav_buf, 2u, c, fp);
        n -= c;
    }
}

/* ---------------------------------------------------- music: tracks -- */
/* chord tones: type 0=maj 1=min 2=dom7 */
static int chord_tone(int root, int type, int k) {
    static const int8_t MAJ[4] = { 0, 4, 7, 12 }, MIN[4] = { 0, 3, 7, 12 }, DOM[4] = { 0, 4, 7, 10 };
    int o = (k / 4) * 12; k &= 3;
    return root + o + (type == 1 ? MIN[k] : (type == 2 ? DOM[k] : MAJ[k]));
}

/* Track 1 — "Lantern Waltz": calm meditative country waltz in G (3/4, 96 BPM,
 * 16 bars, 30 s). Fingerpicked FM guitar, FM bass on the one, pedal-steel pulse
 * lead with slide-ins, brushed noise "pah-pah", music-box bell turnarounds,
 * eighth-note echo. */
static const int8_t CALM_ROOT[16] = { 43, 43, 48, 43, 52, 48, 50, 50, 43, 43, 48, 48, 43, 52, 50, 43 };
static const int8_t CALM_TYPE[16] = {  0,  0,  0,  0,  1,  0,  0,  2,  0,  2,  0,  1,  0,  1,  2,  0 };
static const int8_t CALM_MEL[48] = {
    74, 0, 71,   67, 0, 0,    72, 0, 76,   74, 0, 0,
    71, 0, 74,   76, 0, 72,   69, 0, 71,   72, 71, 69,
    67, 0, 71,   74, 0, 77,   76, 0, 72,   75, 0, 72,
    71, 0, 74,   79, 0, 76,   74, 72, 69,  67, 0, -1
};
static void calm_step(int bar, int st) {
    int r = CALM_ROOT[bar], ty = CALM_TYPE[bar];
    if (st == 0) {
        int same = (bar > 0 && CALM_ROOT[bar - 1] == r);
        note_on(0, I_BASS, same ? r - 5 : r, 0.50f, 1.3f);
    }
    if (st == 3) note_on(0, I_BASS, r + 7, 0.26f, 0.7f); /* soft walking fifth */
    /* Travis-style rolling arpeggio */
    static const int8_t ARP[6] = { 0, 1, 2, 3, 2, 1 };
    note_on(1 + (st % 3), I_GTR, chord_tone(r + 12, ty, ARP[st]), st == 0 ? 0.30f : 0.22f, 1.6f);
    if ((st & 1) == 0) {
        int m = CALM_MEL[bar * 3 + (st >> 1)];
        if (m > 0) note_on(4, I_LEAD, m, 0.27f, 7.0f);
        else if (m < 0) note_off(4);
    }
    if (st == 2 || st == 4) { note_on(6, I_NOISE, 103, 0.055f, 0.09f); g_v[6].lp_a = 0.35f; }
    if (st == 5) { note_on(7, I_NOISE, 115, 0.025f, 0.03f); }
    if ((bar & 3) == 3 && st == 4) note_on(5, I_BELL, chord_tone(r + 36, ty, 2), 0.16f, 2.0f);
    if ((bar & 3) == 1 && st == 5) note_on(5, I_BELL, chord_tone(r + 36, ty, 1), 0.10f, 1.5f);
}

/* Track 2 — "Reel 'Em In Breakdown": driving bluegrass in A minor (4/4, 150 BPM,
 * 8 bars, 12.8 s). FM kick + noise snare boom-chick, slap bass root/fifth,
 * 3-3-2 banjo forward roll, mandolin chops, sawing pulse fiddle lead. */
static const int8_t FIGHT_ROOT[8] = { 45, 45, 43, 43, 41, 43, 40, 40 };
static const int8_t FIGHT_TYPE[8] = {  1,  1,  0,  0,  0,  0,  0,  2 };
static const int8_t FIGHT_MEL[64] = {
    69, 72, 76, 72, 81,  0, 79, 76,
    77, 76, 74, 72, 74,  0, 76,  0,
    79,  0, 74, 71, 67, 71, 74, 79,
    77, 76, 74,  0, 71,  0, 74,  0,
    72, 77, 81, 77, 72,  0, 69, 72,
    74, 79, 83, 79, 74,  0, 71, 74,
    76,  0, 80,  0, 83, 80, 76, 74,
    74, 72, 71, 68, 71, 74, 76, 80
};
static void fight_step(int bar, int st) {
    int r = FIGHT_ROOT[bar], ty = FIGHT_TYPE[bar];
    if (st == 0 || st == 8) note_on(8, I_KICK, 52, 0.55f, 0.14f);
    if (st == 4 || st == 12) {
        note_on(7, I_NOISE, 98, 0.30f, 0.11f); g_v[7].lp_a = 0.7f;
        for (int k = 0; k < 3; k++) note_on(9 + k, I_GTR, chord_tone(r + 24, ty, k), 0.11f, 0.07f);
    }
    if ((st & 3) == 2) note_on(6, I_NOISE, 119, 0.07f, 0.035f);
    if (st == 0) note_on(0, I_BASS, r, 0.58f, 0.32f);
    if (st == 8) note_on(0, I_BASS, r + 7, 0.52f, 0.32f);
    if (bar == 7 && (st == 12 || st == 14)) note_on(0, I_BASS, st == 12 ? r + 2 : r + 4, 0.48f, 0.2f);
    /* banjo 3-3-2 forward roll with high drone string */
    static const int8_t ROLL[16] = { 0, 1, 4, 0, 2, 4, 1, 4, 0, 1, 4, 0, 2, 4, 1, 4 };
    int k = ROLL[st];
    int bn = (k == 4) ? chord_tone(r + 24, ty, 2) + 12 : chord_tone(r + 24, ty, k);
    note_on(1 + (st % 3), I_BANJO, bn, (st & 3) == 0 ? 0.20f : 0.14f, 0.32f);
    if ((st & 1) == 0) {
        int m = FIGHT_MEL[bar * 8 + (st >> 1)];
        if (m > 0) {
            note_on(4, I_LEAD, m, 0.25f, 3.0f);
            g_v[4].duty = 8192u;               /* 12.5% nasal fiddle */
            g_v[4].vib_delay = 900u; g_v[4].vib_depth = 0.013f; g_v[4].vib_inc = 6.5f / (float)WAV_SR;
            g_v[4].slide = 0.985f; g_v[4].slide_k = 0.01f;
            g_v[4].lp_a = 0.55f;
        } else if (m < 0) note_off(4);
    }
}

typedef void (*step_fn_t)(int bar, int st);

/* ----------------------------------------------------------- SFX ---- */
typedef struct {
    uint16_t t_ms;
    uint8_t  vi, inst;
    int8_t   midi;
    uint8_t  vol;     /* percent */
    uint16_t dec_ms;
    int16_t  sweep;   /* per-sample pitch multiplier delta, in 1e-6 */
} sfx_ev_t;

static void gen_sfx(const char *path, uint32_t len_ms, const sfx_ev_t *ev, int nev, float master) {
    void *fp = fw_fopen(path, "wb");
    if (!fp) return;
    uint32_t total = len_ms * 16u;
    uint8_t hdr[44];
    write_wav_hdr(hdr, total);
    fw_fwrite(hdr, 1u, 44u, fp);
    synth_reset();
    g_master = master;
    uint32_t pos = 0u;
    for (int e = 0; e <= nev; e++) {
        uint32_t at = (e < nev) ? (uint32_t)ev[e].t_ms * 16u : total;
        if (at > total) at = total;
        if (at > pos) { render_to(fp, at - pos); pos = at; }
        if (e < nev) {
            note_on(ev[e].vi, ev[e].inst, ev[e].midi, (float)ev[e].vol * 0.01f, (float)ev[e].dec_ms * 0.001f);
            if (ev[e].sweep != 0) g_v[ev[e].vi].sweep = 1.0f + (float)ev[e].sweep * 1.0e-6f;
        }
    }
    fw_fflush(fp);
    fw_fclose(fp);
}

static const sfx_ev_t SFX_CAST[] = {   /* rod whoosh -> line zip -> water plop */
    {   0, 6, I_NOISE, 100, 30, 260,  25 },
    {  40, 4, I_LEAD,   84, 10, 200, -60 },
    { 600, 8, I_KICK,   64, 55, 110, 120 },
    { 605, 7, I_NOISE, 110, 30, 160, -40 },
    { 690, 5, I_BELL,   91,  8, 300,   0 },
};
static const sfx_ev_t SFX_BITE[] = {   /* two bright FM dings */
    {   0, 5, I_BELL,  83, 55, 420, 0 },
    {   0, 1, I_GTR,   71, 25, 200, 0 },
    { 130, 6, I_BELL,  88, 55, 600, 0 },
    { 130, 2, I_GTR,   76, 25, 300, 0 },
};
static const sfx_ev_t SFX_HOOK[] = {   /* rising zing + splash */
    {   0, 4, I_LEAD,   67, 40, 260, 160 },
    {   0, 8, I_KICK,   57, 50, 120,   0 },
    {  30, 6, I_NOISE, 112, 40, 200, -50 },
    {  60, 0, I_BASS,   40, 45, 260,   0 },
};
static const sfx_ev_t SFX_CATCH[] = {  /* trophy fanfare: G-B-D-G run, then big G chord */
    {   0, 4, I_LEAD,   67, 32, 160, 0 },
    {  85, 4, I_LEAD,   71, 32, 160, 0 },
    { 170, 4, I_LEAD,   74, 32, 160, 0 },
    { 255, 4, I_LEAD,   79, 34, 1200, 0 },
    { 400, 9, I_BRASS,  67, 24, 1300, 0 },
    { 400,10, I_BRASS,  71, 22, 1300, 0 },
    { 400,11, I_BRASS,  74, 22, 1300, 0 },
    { 400, 0, I_BASS,   43, 50, 900, 0 },
    { 400, 8, I_KICK,   52, 50, 160, 0 },
    { 400, 7, I_NOISE, 104, 22, 300, 0 },
    { 400, 5, I_BELL,   91, 22, 1400, 0 },
    { 560, 1, I_BANJO,  83, 18, 300, 0 },
    { 640, 2, I_BANJO,  86, 18, 300, 0 },
    { 720, 3, I_BANJO,  91, 18, 400, 0 },
};
static const sfx_ev_t SFX_SNAP[] = {   /* crack + descending twang + thud */
    {   0, 7, I_NOISE, 120, 70,  60,    0 },
    {   0, 1, I_BANJO,  79, 60, 600, -110 },
    {  20, 0, I_BASS,   38, 50, 400,  -40 },
    {  60, 6, I_NOISE, 100, 20, 250,  -30 },
};
static const sfx_ev_t SFX_SPLASH[] = { /* fish leaps / lands */
    {   0, 7, I_NOISE, 109, 55, 330, -45 },
    {   0, 8, I_KICK,   55, 40, 120,   0 },
    {  90, 6, I_NOISE, 116, 22, 220, -20 },
};
static const sfx_ev_t SFX_BLIP[] = {
    {   0, 4, I_LEAD, 84, 60, 45, 0 },
    {  35, 5, I_BELL, 91, 40, 80, 0 },
};
static const sfx_ev_t SFX_MYSTERY[] = { /* shimmering arpeggio */
    {   0, 5, I_BELL, 79, 32, 700, 0 },
    {  90, 6, I_BELL, 83, 30, 700, 0 },
    { 180, 1, I_BELL, 86, 30, 700, 0 },
    { 270, 2, I_BELL, 91, 34, 900, 0 },
    { 270, 9, I_BRASS, 67, 12, 700, 0 },
};
static const sfx_ev_t SFX_ESCAPE[] = { /* sad trombone wah-wah */
    {   0, 9, I_BRASS, 62, 32, 300, 0 },
    { 230, 9, I_BRASS, 61, 32, 300, 0 },
    { 460, 9, I_BRASS, 60, 32, 300, 0 },
    { 690, 9, I_BRASS, 59, 34, 700, -8 },
    { 690, 0, I_BASS,  35, 40, 600, 0 },
};

/* ---------------------------------------------------- asset builder -- */
/* Generation is incremental (one SFX or one bar per frame) so the title
 * screen keeps animating and no single LVGL callback blocks for long. */
static uint8_t g_wavs_ready = 0u;
static struct {
    int   phase;   /* 0..8 sfx, 9 calm, 10 fight, 11 marker, 12 done */
    int   bar;
    void *fp;
} g_gen;

#define GEN_NSFX   9
#define GEN_TOTAL  (GEN_NSFX + 1 + 16 + 1 + 8 + 1)

static void gen_sfx_index(int i) {
#define GS(path, ms, tab, m) gen_sfx(path, ms, tab, (int)(sizeof(tab) / sizeof(tab[0])), m)
    switch (i) {
    case 0: GS(WAV_CAST,    950u,  SFX_CAST,    1.0f); break;
    case 1: GS(WAV_BITE,    700u,  SFX_BITE,    1.0f); break;
    case 2: GS(WAV_HOOK,    450u,  SFX_HOOK,    1.0f); break;
    case 3: GS(WAV_CATCH,   1900u, SFX_CATCH,   0.9f); break;
    case 4: GS(WAV_SNAP,    750u,  SFX_SNAP,    1.0f); break;
    case 5: GS(WAV_SPLASH,  500u,  SFX_SPLASH,  1.0f); break;
    case 6: GS(WAV_BLIP,    140u,  SFX_BLIP,    1.0f); break;
    case 7: GS(WAV_MYSTERY, 1100u, SFX_MYSTERY, 1.0f); break;
    default: GS(WAV_ESCAPE, 1300u, SFX_ESCAPE,  1.0f); break;
    }
#undef GS
}

/* returns 1 when a track has been fully written */
static int gen_track_tick(const char *path, int nbars, int spb, uint32_t step_smp, step_fn_t fn,
                          uint32_t echo_len, float echo_fb, float echo_mix, float master) {
    if (g_gen.fp == NULL) {
        g_gen.fp = fw_fopen(path, "wb");
        if (!g_gen.fp) return 1;
        uint8_t hdr[44];
        write_wav_hdr(hdr, (uint32_t)nbars * (uint32_t)spb * step_smp);
        fw_fwrite(hdr, 1u, 44u, g_gen.fp);
        synth_reset();
        g_echo_len = echo_len > ECHO_MAX ? ECHO_MAX : echo_len;
        g_echo_fb = echo_fb; g_echo_mix = echo_mix; g_master = master;
        /* pre-roll the final bar so tails + echo wrap seamlessly */
        for (int st = 0; st < spb; st++) { fn(nbars - 1, st); render_to(NULL, step_smp); }
        g_gen.bar = 0;
        return 0;
    }
    for (int st = 0; st < spb; st++) { fn(g_gen.bar, st); render_to(g_gen.fp, step_smp); }
    if (++g_gen.bar < nbars) return 0;
    fw_fflush(g_gen.fp);
    fw_fclose(g_gen.fp);
    g_gen.fp = NULL;
    return 1;
}

/* Advance asset generation by one slice. Returns 1 once everything is ready. */
static int audio_gen_tick(void) {
    if (g_wavs_ready) return 1;
    sintab_init();
    if (g_gen.phase == 0 && g_gen.fp == NULL && file_exists(AUD_MARK)) { g_wavs_ready = 1u; return 1; }
    if (g_gen.phase == 0) {
        /* free the v1-v3 cache (~0.7 MB) */
        fw_remove(AUD_DIR "sr_calm.wav");  fw_remove(AUD_DIR "sr_fight.wav");
        fw_remove(AUD_DIR "sr_cast.wav");  fw_remove(AUD_DIR "sr_bite.wav");
        fw_remove(AUD_DIR "sr_catch.wav"); fw_remove(AUD_DIR "sr_snap.wav");
        fw_remove(AUD_DIR "sr_aud_v1.ok");
    }
    if (g_gen.phase < GEN_NSFX) { gen_sfx_index(g_gen.phase); g_gen.phase++; return 0; }
    if (g_gen.phase == GEN_NSFX) {
        /* 96 BPM waltz: eighth = 0.3125 s = 5000 samples; echo = one eighth */
        if (gen_track_tick(WAV_CALM, 16, 6, 5000u, calm_step, 5000u, 0.38f, 0.30f, 0.80f)) g_gen.phase++;
        return 0;
    }
    if (g_gen.phase == GEN_NSFX + 1) {
        /* 150 BPM: sixteenth = 0.1 s = 1600 samples; short slapback */
        if (gen_track_tick(WAV_FIGHT, 8, 16, 1600u, fight_step, 2400u, 0.18f, 0.12f, 0.80f)) g_gen.phase++;
        return 0;
    }
    void *fp = fw_fopen(AUD_MARK, "wb");
    if (fp) { fw_fwrite("4", 1u, 1u, fp); fw_fflush(fp); fw_fclose(fp); }
    g_wavs_ready = 1u;
    return 1;
}
/* 0..1 progress for the "tuning instruments" bar */
static float audio_gen_progress(void) {
    int done = g_gen.phase;
    if (g_gen.phase == GEN_NSFX) done += (g_gen.fp ? 1 : 0) + g_gen.bar;
    else if (g_gen.phase > GEN_NSFX) done += 17;
    if (g_gen.phase == GEN_NSFX + 1) done += (g_gen.fp ? 1 : 0) + g_gen.bar;
    else if (g_gen.phase > GEN_NSFX + 1) done += 9;
    return f_clamp((float)done / (float)GEN_TOTAL, 0.0f, 1.0f);
}
static void audio_gen_abort(void) {
    if (g_gen.fp) { fw_fclose(g_gen.fp); g_gen.fp = NULL; }
    if (!g_wavs_ready) { g_gen.phase = 0; g_gen.bar = 0; }
}

/* ------------------------------------------------------- playback ---- */
static volatile uint8_t g_page_alive = 0u;
static void   *g_bgm_h = NULL;
static void   *g_sfx_h = NULL;
static uint8_t g_sfx_used = 0u;
static uint8_t g_bgm_track = 0u;  /* 0 none, 1 calm, 2 fight */
static uint8_t g_bgm_want = 0u;
static int     g_vol_applied = -1;

static void apply_vol_level(int v) {
    if (v < 1) v = 1;
    if (v > 10) v = 10;
    if (v == g_vol_applied) return;
    void *loop = SR_UV_LOOP();
    if (loop) uv_pol_vol(loop, "Music", v, NULL, NULL);
    g_vol_applied = v;
}
static void apply_vol(void) { apply_vol_level(g_set.vol); }

static void bgm_stop(void) {
    if (g_bgm_h != NULL) { uv_pl_close(g_bgm_h, 0, NULL); g_bgm_h = NULL; }
    g_bgm_track = 0u;
}
static float g_duck_t = 0.0f; /* volume swell after a track switch */

static void bgm_play(uint8_t track) {
    g_bgm_want = track;
    if (!g_page_alive || !g_wavs_ready) return;
    if (!g_set.bgm_on || track == 0u) { bgm_stop(); return; }
    if (g_bgm_h != NULL && g_bgm_track == track) return;
    int had = (g_bgm_h != NULL);
    bgm_stop();
    void *loop = SR_UV_LOOP();
    if (!loop) return;
    g_bgm_h = uv_pl_open(loop, "Music", NULL, NULL);
    if (!g_bgm_h) return;
    if (had) { apply_vol_level(g_set.vol - 3); g_duck_t = 0.45f; } else apply_vol();
    uv_pl_prep(g_bgm_h, track == 2u ? WAV_FIGHT : WAV_CALM, "", NULL, NULL, NULL);
    uv_pl_loop(g_bgm_h, -1, NULL, NULL);
    uv_pl_start(g_bgm_h, "Music", NULL, NULL);
    g_bgm_track = track;
}
/* Called every frame: ease volume back up after a crossfade dip. */
static void audio_tick(float dts) {
    if (g_duck_t > 0.0f) {
        g_duck_t -= dts;
        int v = g_set.vol - (int)(g_duck_t * 6.7f + 0.99f);
        apply_vol_level(g_duck_t <= 0.0f ? g_set.vol : v);
    }
}

static void play_sfx(const char *path) {
    if (!g_set.sfx_on || !g_page_alive || !g_wavs_ready) return;
    if (g_sfx_h == NULL) {
        void *loop = SR_UV_LOOP();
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
    if (g_sfx_h != NULL) { uv_pl_close(g_sfx_h, 0, NULL); g_sfx_h = NULL; }
    g_sfx_used = 0u;
    g_vol_applied = -1;
}

#endif /* SR_AUDIO_H */
