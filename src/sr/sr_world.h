/*
 * src/sr/sr_world.h — Sunset Reef v4: species, game state, roguelike ocean
 * generator, fish AI and persistence (/data/native/sr.cfg).
 */
#ifndef SR_WORLD_H
#define SR_WORLD_H

#include "sr_core.h"

/* ---------------------------------------------------------- geometry -- */
#define WATER_Y     88          /* side view: waterline row */
#define M2PX        2.6f        /* side view: pixels per metre of depth */
#define WORLD_W     1600.0f     /* side view: world width in pixels */
#define SEABED_N    200         /* seabed samples (8 px each) */
#define PORT_X      70.0f       /* dock at the far left */
#define VOYAGE_SEC  540.0f      /* golden hour -> nightfall */

/* ------------------------------------------------------------ states -- */
enum {
    ST_TITLE = 0, ST_SAIL, ST_POV_READY, ST_POV_FLY, ST_POV_WAIT, ST_POV_BITE,
    ST_POV_FIGHT, ST_CATCH, ST_ESCAPE, ST_RECORDS, ST_VOYAGE_END
};
enum { ESC_SNAP = 0, ESC_SLACK, ESC_MISSED, ESC_SPOOKED };

/* ----------------------------------------------------------- species -- */
enum { SH_OVAL = 0, SH_TALL, SH_TORPEDO, SH_BLUNT, SH_MARLIN, SH_ANGLER };
enum { PT_NONE = 0, PT_VBARS, PT_STRIPE, PT_SPOTS };
#define SPF_MYSTERY 1u
#define SPF_LEAPER  2u
#define SPF_GLOW    4u

typedef struct {
    char     name[14];
    uint16_t body, back, belly, fin, accent;
    uint8_t  shape, pattern, tier, flags;
    float    min_lb, max_lb;
    float    min_d, max_d;    /* metres */
    float    strength;
    float    hratio;          /* body height / length */
    float    len;             /* side-view length in px */
} species_t;

#define NSP 10
static const species_t SPECIES[NSP] = {
    { "SUN PERCH",    RGB(255,196,56),  RGB(196,112,28), RGB(255,240,168), RGB(240,104,40), RGB(120,64,24),
      SH_OVAL,    PT_VBARS,  0, 0,                         0.6f,   2.6f,  2.0f, 16.0f, 0.50f, 0.56f,  9.0f },
    { "COPPER SNAPPER", RGB(240,88,80), RGB(160,36,56),  RGB(255,192,168), RGB(250,140,110), RGB(255,220,200),
      SH_OVAL,    PT_NONE,   0, 0,                         1.5f,   7.0f,  5.0f, 26.0f, 0.75f, 0.44f, 11.0f },
    { "ROYAL ANGEL",  RGB(56,88,232),   RGB(28,36,140),  RGB(250,216,60),  RGB(255,216,40), RGB(255,232,96),
      SH_TALL,    PT_VBARS,  1, 0,                         2.0f,   8.0f,  6.0f, 28.0f, 0.90f, 0.95f, 11.0f },
    { "PARROTFISH",   RGB(56,208,168),  RGB(24,136,136), RGB(180,250,210), RGB(250,112,200), RGB(255,140,220),
      SH_OVAL,    PT_SPOTS,  1, 0,                         4.0f,  14.0f,  4.0f, 22.0f, 1.00f, 0.50f, 13.0f },
    { "BARRACUDA",    RGB(176,192,204), RGB(64,84,104),  RGB(236,240,246), RGB(88,100,120), RGB(40,48,64),
      SH_TORPEDO, PT_VBARS,  1, SPF_LEAPER,                6.0f,  22.0f, 10.0f, 38.0f, 1.30f, 0.24f, 18.0f },
    { "MAHI MAHI",    RGB(64,204,92),   RGB(20,116,156), RGB(252,228,60),  RGB(32,108,204), RGB(36,96,220),
      SH_BLUNT,   PT_SPOTS,  2, SPF_LEAPER,               10.0f,  40.0f,  8.0f, 34.0f, 1.55f, 0.42f, 18.0f },
    { "RED GROUPER",  RGB(204,72,52),   RGB(116,36,40),  RGB(240,152,120), RGB(152,48,40), RGB(255,180,150),
      SH_OVAL,    PT_SPOTS,  2, 0,                        15.0f,  60.0f, 20.0f, 54.0f, 1.75f, 0.52f, 19.0f },
    { "BLUEFIN TUNA", RGB(60,92,164),   RGB(16,28,76),   RGB(222,230,240), RGB(250,208,60), RGB(250,208,60),
      SH_TORPEDO, PT_STRIPE, 2, SPF_LEAPER,               40.0f, 140.0f, 28.0f, 60.0f, 2.15f, 0.34f, 22.0f },
    { "GOLD MARLIN",  RGB(255,198,40),  RGB(196,112,20), RGB(255,244,190), RGB(40,112,232), RGB(60,150,255),
      SH_MARLIN,  PT_VBARS,  3, SPF_MYSTERY | SPF_LEAPER, 120.0f, 420.0f, 20.0f, 56.0f, 2.60f, 0.30f, 28.0f },
    { "GHOST ANGLER", RGB(96,76,148),   RGB(40,28,84),   RGB(156,136,204), RGB(72,52,112), RGB(120,255,228),
      SH_ANGLER,  PT_SPOTS,  3, SPF_MYSTERY | SPF_GLOW,   60.0f, 260.0f, 36.0f, 64.0f, 2.35f, 0.70f, 18.0f },
};

/* ----------------------------------------------------------- biomes -- */
enum { B_PORT = 0, B_SAND, B_REEF, B_KELP, B_WRECK, B_DROP, B_COUNT };
static const char BIOME_NAME[B_COUNT][12] = { "HARBOR", "SAND FLATS", "CORAL REEF", "KELP FOREST", "SHIPWRECK", "DROP-OFF" };
static const float BIOME_DMIN[B_COUNT] = { 3.0f,  5.0f,  7.0f, 15.0f, 24.0f, 38.0f };
static const float BIOME_DMAX[B_COUNT] = { 5.0f, 11.0f, 17.0f, 28.0f, 34.0f, 56.0f };

/* ------------------------------------------------------------ entities -- */
#define MAX_FISH    28
#define MAX_SPOTS   3
#define MAX_DECOR   72
#define MAX_PART    40
#define MAX_GULLS   3

typedef struct {
    float   x, d;           /* world x (px), depth (m) */
    float   vx, home, range;
    float   weight;
    float   avoid_t;        /* spooked cooldown */
    uint8_t sp, alive, spot; /* spot = mystery index + 1 */
    uint8_t phase;
} fish_t;

typedef struct { float x, r; uint8_t found; } spot_t;

enum { DC_KELP = 0, DC_FAN, DC_BRAIN, DC_TUBE, DC_ROCK, DC_STAR, DC_ANEMONE, DC_WRECK, DC_SEAGRASS };
typedef struct { float x; uint8_t kind, size, col, phase; } decor_t;

typedef struct { float x, y, vx, vy; uint16_t col; uint8_t life, kind; } part_t;
typedef struct { float x, y, vx; uint8_t phase; } gull_t;

/* -------------------------------------------------------------- state -- */
static struct {
    uint8_t  state;
    float    st_t;          /* seconds in current state */
    uint32_t frame;
    float    t;             /* global seconds */
    float    dts;           /* last frame dt (s) */

    /* records (persisted) */
    uint32_t total_caught, voyages, species_mask;
    float    best_lb[NSP];
    float    best_voyage;

    /* voyage */
    uint32_t seed;
    float    voyage_t, dusk;  /* dusk 0 = golden hour .. 1 = night */
    int32_t  bag_n;
    float    bag_lb, bag_best;
    uint8_t  bag_records;

    /* boat (side view) */
    float    boat_x, boat_vx, cam_x, sail;
    uint8_t  boat_dir, last_spot_banner;
    float    crown_idle;

    /* POV fishing */
    float    spot_x, spot_depth;
    uint8_t  spot_biome, spot_myst;
    float    power, spin_idle, windup, whip_t;
    float    fly_t, fly_dur, cast_z, cast_lx;
    float    bob_z, bob_lx, bob_sink, bob_dip;
    float    lure_d, lure_set;     /* metres */
    int      cand;                 /* index into fish[] approaching */
    float    approach, tick_t, nibble_t, wait_t, jig;
    int      nibbles;
    float    bite_t, bite_win;
    float    shadow_ang;

    /* fight */
    int      hooked;
    float    line_m, line0, tension, stamina, fx, fvx;
    float    surge_t, surge_cd, thrash_t, slack_t;
    float    leap_t, leap_cd;
    uint8_t  surging, leap_bonus, haul_ready;
    float    reel_ang, reel_recent, give_recent, vib_cd, warn_cd;
    float    rod_bend;

    /* result */
    uint8_t  res_sp, res_record, res_new, res_myst, res_reason;
    float    res_lb, count_up;

    /* UI */
    uint8_t  menu_open, menu_sel, menu_edit, menu_from_title;
    uint8_t  title_sel;
    float    title_idle;
    float    toast_t; char toast[28]; uint16_t toast_col;
    float    flash_t; uint16_t flash_col;
    float    shake;

    /* attract / tutorial demo */
    uint8_t  demo, demo_cap;
    float    demo_t, bot_t, bot_hold;

    /* transition */
    uint8_t  tr_on, tr_to, tr_switched;
    float    tr_t;

    /* world */
    float    seabed[SEABED_N];  /* depth in metres */
    uint8_t  biome[SEABED_N];
    spot_t   spots[MAX_SPOTS];
    fish_t   fish[MAX_FISH];
    decor_t  decor[MAX_DECOR];
    int      n_decor;
    part_t   parts[MAX_PART];
    gull_t   gulls[MAX_GULLS];
    float    wreck_x;
    float    isl_x[3];
    uint8_t  isl_h[3];
} G;

/* ------------------------------------------------------- world helpers -- */
static float seabed_at(float wx) {
    float f = wx * (1.0f / 8.0f);
    int i = (int)f;
    if (i < 0) return G.seabed[0];
    if (i >= SEABED_N - 1) return G.seabed[SEABED_N - 1];
    float t = f - (float)i;
    return G.seabed[i] * (1.0f - t) + G.seabed[i + 1] * t;
}
static int biome_at(float wx) { return G.biome[i_clamp((int)(wx * (1.0f / 8.0f)), 0, SEABED_N - 1)]; }
static int spot_at(float wx) {
    for (int i = 0; i < MAX_SPOTS; i++) if (f_abs(wx - G.spots[i].x) < G.spots[i].r) return i + 1;
    return 0;
}
static float wave_h(float wx, float t) {
    return tsin(wx * 0.045f + t * 1.7f) * 1.6f + tsin(wx * 0.11f - t * 2.3f) * 0.8f;
}

static void spawn_part(float x, float y, float vx, float vy, uint16_t col, int life, int kind) {
    for (int i = 0; i < MAX_PART; i++) {
        if (G.parts[i].life == 0u) {
            part_t *p = &G.parts[i];
            p->x = x; p->y = y; p->vx = vx; p->vy = vy; p->col = col;
            p->life = (uint8_t)i_clamp(life, 1, 255); p->kind = (uint8_t)kind;
            return;
        }
    }
}

/* Pick a species suitable for depth D (m); mystery spots favour giants. */
static int pick_species(float D, int myst) {
    float w[NSP], sum = 0.0f;
    for (int s = 0; s < NSP; s++) {
        const species_t *sp = &SPECIES[s];
        w[s] = 0.0f;
        if ((sp->flags & SPF_MYSTERY) && !myst) continue;
        if (sp->min_d > D - 1.0f) continue;
        static const float TW[4] = { 10.0f, 6.0f, 3.0f, 0.0f };
        static const float MW[4] = { 0.0f, 1.5f, 5.0f, 3.2f };
        w[s] = myst ? MW[sp->tier] : TW[sp->tier];
        sum += w[s];
    }
    if (sum <= 0.0f) return 0;
    float r = rng_f() * sum;
    for (int s = 0; s < NSP; s++) { r -= w[s]; if (r <= 0.0f && w[s] > 0.0f) return s; }
    return 0;
}

static void spawn_fish_at(int i, float x, int myst) {
    fish_t *f = &G.fish[i];
    float D = seabed_at(x);
    int s = pick_species(D, myst);
    const species_t *sp = &SPECIES[s];
    float r = rng_f();
    f->sp = (uint8_t)s;
    f->x = x; f->home = x;
    f->range = myst ? 26.0f : rng_range(40.0f, 110.0f);
    f->d = rng_range(f_max(sp->min_d, 2.0f), f_max(f_min(sp->max_d, D - 1.5f), f_max(sp->min_d, 2.0f) + 0.5f));
    f->vx = rng_range(0.18f, 0.42f) * (rng_u32() & 1u ? 1.0f : -1.0f) * (1.0f - 0.25f * (float)sp->tier / 3.0f);
    f->weight = sp->min_lb + (sp->max_lb - sp->min_lb) * r * r;
    if (myst) f->weight *= rng_range(1.25f, 1.85f);
    f->alive = 1u;
    f->spot = (uint8_t)myst;
    f->avoid_t = 0.0f;
    f->phase = (uint8_t)rng_u32();
}

static void respawn_fish(int i) {
    /* half the time repopulate a mystery spot, else open water */
    if ((rng_u32() & 3u) == 0u) {
        int k = rng_int(MAX_SPOTS);
        spawn_fish_at(i, G.spots[k].x + rng_range(-14.0f, 14.0f), k + 1);
    } else {
        float x;
        int tries = 0;
        do { x = rng_range(PORT_X + 120.0f, WORLD_W - 30.0f); } while (spot_at(x) && ++tries < 8);
        spawn_fish_at(i, x, 0);
    }
}

static void add_decor(float x, int kind, int size, int col) {
    if (G.n_decor >= MAX_DECOR) return;
    decor_t *d = &G.decor[G.n_decor++];
    d->x = x; d->kind = (uint8_t)kind; d->size = (uint8_t)size; d->col = (uint8_t)col; d->phase = (uint8_t)rng_u32();
}

/* Roguelike ocean: shuffled biome segments, smoothed seabed, 3 mystery trenches. */
static void generate_world(uint32_t seed) {
    g_rng = seed ? seed : 0x1234567u;
    G.seed = seed;
    for (int k = 0; k < 4; k++) rng_u32();

    /* biome segment layout */
    uint8_t order[8] = { B_SAND, B_REEF, B_KELP, B_WRECK, B_DROP, B_REEF, B_KELP, B_DROP };
    for (int i = 4; i > 0; i--) { int j = rng_int(i + 1); uint8_t t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int i = 7; i > 5; i--) { int j = 5 + rng_int(i - 4); uint8_t t = order[i]; order[i] = order[j]; order[j] = t; }
    float target[SEABED_N];
    int seg = 0;
    float seg_end = PORT_X + 50.0f;
    uint8_t cur = B_PORT;
    float seg_depth = 4.0f;
    G.wreck_x = -1000.0f;
    for (int i = 0; i < SEABED_N; i++) {
        float x = (float)i * 8.0f;
        if (x >= seg_end) {
            cur = order[seg < 8 ? seg : 7]; seg++;
            float len = rng_range(150.0f, 230.0f);
            if (cur == B_WRECK) G.wreck_x = x + len * 0.5f;
            seg_end = x + len;
            seg_depth = rng_range(BIOME_DMIN[cur], BIOME_DMAX[cur]);
        }
        G.biome[i] = cur;
        target[i] = seg_depth + tsin(x * 0.05f + (float)(seed & 63u)) * 1.5f + rng_range(-1.2f, 1.2f);
        if (cur == B_REEF) target[i] -= (float)(rng_u32() & 3u) * 0.6f;
    }
    /* far right: open ocean shelf drops away */
    for (int i = SEABED_N - 12; i < SEABED_N; i++) { G.biome[i] = B_DROP; target[i] = 54.0f + (float)(i - (SEABED_N - 12)) * 0.6f; }

    /* mystery trenches in distinct non-port segments */
    for (int k = 0; k < MAX_SPOTS; k++) {
        float x;
        int tries = 0, ok;
        do {
            x = rng_range(PORT_X + 220.0f + (float)k * 380.0f, PORT_X + 220.0f + (float)k * 380.0f + 360.0f);
            if (x > WORLD_W - 60.0f) x = WORLD_W - 60.0f - rng_range(0.0f, 80.0f);
            ok = 1;
            for (int j = 0; j < k; j++) if (f_abs(x - G.spots[j].x) < 220.0f) ok = 0;
        } while (!ok && ++tries < 12);
        G.spots[k].x = x; G.spots[k].r = 30.0f; G.spots[k].found = 0u;
        for (int i = 0; i < SEABED_N; i++) {
            float dx = ((float)i * 8.0f - x) / 40.0f;
            float dip = 1.0f - dx * dx;
            if (dip > 0.0f) target[i] += 14.0f * dip;
        }
    }
    /* smooth twice */
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < SEABED_N; i++) {
            float a = target[i > 0 ? i - 1 : i], b = target[i], c = target[i < SEABED_N - 1 ? i + 1 : i];
            G.seabed[i] = a * 0.25f + b * 0.5f + c * 0.25f;
        }
        for (int i = 0; i < SEABED_N; i++) target[i] = G.seabed[i];
    }
    for (int i = 0; i < SEABED_N; i++) G.seabed[i] = f_clamp(G.seabed[i], 2.5f, 62.0f);

    /* decor */
    G.n_decor = 0;
    for (float x = 6.0f; x < WORLD_W && G.n_decor < MAX_DECOR - 2; x += rng_range(14.0f, 30.0f)) {
        int b = biome_at(x);
        switch (b) {
        case B_REEF:
            add_decor(x, (rng_u32() & 1u) ? DC_FAN : DC_BRAIN, 3 + rng_int(4), rng_int(4));
            if ((rng_u32() & 1u)) add_decor(x + 7.0f, (rng_u32() & 1u) ? DC_TUBE : DC_ANEMONE, 3 + rng_int(3), rng_int(4));
            break;
        case B_KELP: add_decor(x, DC_KELP, 14 + rng_int(16), 0); if (rng_u32() & 1u) add_decor(x + 6.0f, DC_ROCK, 3 + rng_int(3), 0); break;
        case B_SAND: add_decor(x, (rng_u32() & 1u) ? DC_SEAGRASS : DC_STAR, 3 + rng_int(3), rng_int(4)); break;
        case B_WRECK: add_decor(x, (rng_u32() & 1u) ? DC_ROCK : DC_ANEMONE, 3 + rng_int(3), rng_int(4)); break;
        case B_DROP: if ((rng_u32() & 3u) == 0u) add_decor(x, DC_ROCK, 4 + rng_int(5), 0); break;
        default: add_decor(x, DC_SEAGRASS, 3, 0); break;
        }
    }
    if (G.wreck_x > 0.0f) add_decor(G.wreck_x, DC_WRECK, 30, 0);

    /* fish population */
    for (int i = 0; i < MAX_FISH; i++) {
        if (i < MAX_SPOTS * 3) spawn_fish_at(i, G.spots[i / 3].x + rng_range(-16.0f, 16.0f), i / 3 + 1);
        else respawn_fish(i);
    }

    /* horizon islands + gulls */
    for (int k = 0; k < 3; k++) { G.isl_x[k] = rng_range(0.0f, 900.0f) + (float)k * 300.0f; G.isl_h[k] = (uint8_t)(8 + rng_int(10)); }
    for (int k = 0; k < MAX_GULLS; k++) { G.gulls[k].x = rng_range(0.0f, 216.0f); G.gulls[k].y = rng_range(14.0f, 52.0f); G.gulls[k].vx = rng_range(0.15f, 0.4f); G.gulls[k].phase = (uint8_t)rng_u32(); }
    for (int i = 0; i < MAX_PART; i++) G.parts[i].life = 0u;
}

static void step_fish(float dts) {
    float k = dts * 60.0f;
    for (int i = 0; i < MAX_FISH; i++) {
        fish_t *f = &G.fish[i];
        if (!f->alive) continue;
        if (i == G.hooked) continue;
        if (f->avoid_t > 0.0f) f->avoid_t -= dts;
        f->x += f->vx * k;
        if (f->x > f->home + f->range || f->x > WORLD_W - 8.0f) { f->vx = -f_abs(f->vx); }
        if (f->x < f->home - f->range || f->x < PORT_X + 60.0f) { f->vx = f_abs(f->vx); }
        float D = seabed_at(f->x);
        if (f->d > D - 1.2f) f->d = D - 1.2f;
        if (f->d < 1.5f) f->d = 1.5f;
    }
}

/* ------------------------------------------------------- persistence -- */
#define CFG_PATH     "/data/native/sr.cfg"
#define CFG_MAGIC_V1 0x53520001u
#define CFG_MAGIC_V4 0x53520004u
#define CFG_WORDS    (10 + NSP)

static void load_cfg(void) {
    g_set.bgm_on = 1; g_set.sfx_on = 1; g_set.vol = 7; g_set.hap_on = 1; g_set.crown = 3;
    G.total_caught = 0u; G.voyages = 0u; G.species_mask = 0u; G.best_voyage = 0.0f;
    for (int s = 0; s < NSP; s++) G.best_lb[s] = 0.0f;
    void *fp = fw_fopen(CFG_PATH, "rb");
    if (!fp) return;
    uint32_t raw[CFG_WORDS];
    for (int i = 0; i < CFG_WORDS; i++) raw[i] = 0u;
    uint32_t n = fw_fread(raw, 4u, CFG_WORDS, fp);
    fw_fclose(fp);
    if (n >= 6u && raw[0] == CFG_MAGIC_V1) { /* migrate v1-v3 save */
        g_set.bgm_on = raw[1] ? 1 : 0; g_set.sfx_on = raw[2] ? 1 : 0;
        if ((int32_t)raw[3] >= 1 && (int32_t)raw[3] <= 10) g_set.vol = (int32_t)raw[3];
        G.total_caught = raw[5];
        return;
    }
    if (n != (uint32_t)CFG_WORDS || raw[0] != CFG_MAGIC_V4) return;
    g_set.bgm_on = raw[1] ? 1 : 0;
    g_set.sfx_on = raw[2] ? 1 : 0;
    if ((int32_t)raw[3] >= 1 && (int32_t)raw[3] <= 10) g_set.vol = (int32_t)raw[3];
    g_set.hap_on = raw[4] ? 1 : 0;
    G.total_caught = raw[5];
    G.voyages = raw[6];
    G.species_mask = raw[7];
    G.best_voyage = (float)raw[8] * 0.1f;
    if ((int32_t)raw[9] >= 1 && (int32_t)raw[9] <= 5) g_set.crown = (int32_t)raw[9];
    for (int s = 0; s < NSP; s++) G.best_lb[s] = (float)raw[10 + s] * 0.1f;
}

static void save_cfg(void) {
    uint32_t raw[CFG_WORDS];
    raw[0] = CFG_MAGIC_V4;
    raw[1] = (uint32_t)g_set.bgm_on; raw[2] = (uint32_t)g_set.sfx_on;
    raw[3] = (uint32_t)g_set.vol;    raw[4] = (uint32_t)g_set.hap_on;
    raw[5] = G.total_caught; raw[6] = G.voyages; raw[7] = G.species_mask;
    raw[8] = (uint32_t)(G.best_voyage * 10.0f + 0.5f);
    raw[9] = (uint32_t)g_set.crown;
    for (int s = 0; s < NSP; s++) raw[10 + s] = (uint32_t)(G.best_lb[s] * 10.0f + 0.5f);
    void *fp = fw_fopen(CFG_PATH, "wb");
    if (!fp) return;
    fw_fwrite(raw, 4u, CFG_WORDS, fp);
    fw_fflush(fp);
    fw_fclose(fp);
}

#endif /* SR_WORLD_H */
