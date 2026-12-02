/*
 * src/sr/sr_draw.h — Sunset Reef v4 renderer (216x257 RGB565, 2x scaled).
 *
 * Everything is pixel-drawn each frame: dithered gradient ramps (Bayer 4x4),
 * parametric pixel-art fish, side-view cross-section, a Mode-7 style first-
 * person ocean plane, a foreshortened bending rod, and 16-bit framed UI.
 */
#ifndef SR_DRAW_H
#define SR_DRAW_H

#include "sr_world.h"
#include "../sr_splash_data.h"

/* ------------------------------------------------------------- ramps -- */
#define RAMP_N 8
static const uint16_t SKY_GOLD[RAMP_N] = {
    RGB(36,22,84), RGB(72,34,112), RGB(124,50,128), RGB(188,70,124),
    RGB(236,104,104), RGB(252,148,84), RGB(255,194,96), RGB(255,228,156)
};
static const uint16_t SKY_DUSK[RAMP_N] = {
    RGB(6,6,26), RGB(14,12,44), RGB(30,20,70), RGB(58,30,96),
    RGB(104,42,110), RGB(164,62,100), RGB(220,96,84), RGB(246,150,90)
};
static const uint16_t SEA_SIDE[RAMP_N] = {
    RGB(44,196,204), RGB(28,158,196), RGB(18,120,178), RGB(14,88,152),
    RGB(12,62,124), RGB(10,42,96), RGB(8,26,66), RGB(6,14,40)
};
static const uint16_t SEA_POV[RAMP_N] = {
    RGB(255,210,150), RGB(240,150,128), RGB(176,96,140), RGB(96,82,150),
    RGB(44,92,160), RGB(24,96,150), RGB(14,74,124), RGB(8,50,92)
};
static uint16_t g_sky[RAMP_N], g_sea_pov[RAMP_N];

static inline uint16_t ramp_px(const uint16_t *ramp, float level, int x, int y) {
    /* level 0..RAMP_N-1, ordered-dither between neighbours */
    if (level <= 0.0f) return ramp[0];
    if (level >= (float)(RAMP_N - 1)) return ramp[RAMP_N - 1];
    int i = (int)level;
    uint32_t fr = (uint32_t)((level - (float)i) * 16.0f);
    return ramp[(fr > bayer(x, y)) ? i + 1 : i];
}

static void update_palettes(void) {
    float d = f_clamp(G.dusk, 0.0f, 1.0f);
    for (int i = 0; i < RAMP_N; i++) {
        g_sky[i] = lerp565(SKY_GOLD[i], SKY_DUSK[i], d);
        g_sea_pov[i] = lerp565(SEA_POV[i], dark565(SEA_POV[i], 7u), d * 0.8f);
    }
    /* the far sea reflects the sky near the horizon */
    g_sea_pov[0] = lerp565(g_sky[7], g_sea_pov[0], 0.35f);
    g_sea_pov[1] = lerp565(g_sky[6], g_sea_pov[1], 0.5f);
}

/* --------------------------------------------------------- fish art -- */
/* Parametric pixel fish.  cx,cy = body centre, L = total length px,
 * dir 1 = facing right.  mode 0 = full colour, 1 = dark silhouette,
 * 2 = translucent shadow, 3 = underwater tint (alpha 10). */
static void draw_fish(int cx, int cy, int sp, int dir, float L, float anim, int mode) {
    const species_t *s = &SPECIES[sp];
    if (L < 4.0f) L = 4.0f;
    float H = L * s->hratio;
    float bodyL = L * 0.78f;
    int   tailL = (int)(L * 0.22f + 0.5f);
    float wag = tsin(anim) * (L * 0.06f + 0.6f);
    uint16_t outl = RGB(14, 10, 26);
    uint16_t sil = RGB(18, 16, 40);
    int x0 = cx - (int)(L * 0.5f);
    uint32_t alpha = (mode == 2) ? 6u : (mode == 3 ? 11u : 16u);
#define FPX(xx, yy, cc) do { int _x = (dir) ? (xx) : (2 * cx - (xx)); \
        if (mode == 0) px(_x, (yy), (cc)); else if (mode == 1) px(_x, (yy), sil); \
        else px_a(_x, (yy), (mode == 2) ? RGB(6,10,30) : (cc), alpha); } while (0)

    /* tail fin (forked) */
    for (int i = 0; i < tailL; i++) {
        float f = (float)(tailL - i) / (float)(tailL > 0 ? tailL : 1);
        int spread = (int)(H * (0.15f + 0.42f * f));
        if (s->shape == SH_MARLIN || s->shape == SH_TORPEDO) spread = (int)(H * (0.10f + 0.75f * f));
        int ty = cy + (int)(wag * f);
        int fork = (int)((float)spread * 0.45f * f);
        for (int k = -spread; k <= spread; k++) {
            if (k > -fork && k < fork && f > 0.55f) continue;
            uint16_t c = (k == -spread || k == spread || i == 0) ? outl : s->fin;
            FPX(x0 + i, ty + k, c);
        }
    }
    /* body columns */
    int bx0 = x0 + tailL;
    int nb = (int)(bodyL + 0.5f);
    for (int i = 0; i < nb; i++) {
        float u = ((float)i + 0.5f) / bodyL;          /* 0 = tail end, 1 = nose */
        float prof;
        switch (s->shape) {
        case SH_TALL:    prof = f_sqrt(f_max(0.0f, 1.0f - (2.0f * u - 1.05f) * (2.0f * u - 1.05f))); break;
        case SH_TORPEDO: prof = f_sqrt(f_max(0.0f, 1.0f - (2.0f * u - 0.9f) * (2.0f * u - 0.9f))) * (0.55f + 0.45f * u); break;
        case SH_BLUNT:   prof = (u < 0.85f) ? (0.35f + 0.65f * u / 0.85f) : f_sqrt(f_max(0.0f, 1.0f - ((u - 0.85f) / 0.15f) * ((u - 0.85f) / 0.15f))); break;
        case SH_MARLIN:  prof = f_sqrt(f_max(0.0f, 1.0f - (2.0f * u - 0.95f) * (2.0f * u - 0.95f))) * (0.4f + 0.6f * u); break;
        case SH_ANGLER:  prof = (u > 0.35f) ? f_sqrt(f_max(0.0f, 1.0f - ((u - 0.68f) / 0.36f) * ((u - 0.68f) / 0.36f))) : 0.35f + u; break;
        default:         prof = f_sqrt(f_max(0.0f, 1.0f - (2.0f * u - 1.0f) * (2.0f * u - 1.0f))); break;
        }
        int hh = (int)(prof * H * 0.5f + 0.5f);
        if (hh < 1) hh = 1;
        int bend = (int)(wag * (1.0f - u) * 0.55f);
        int colx = bx0 + i;
        for (int k = -hh; k <= hh; k++) {
            uint16_t c;
            if (k == -hh || k == hh) c = outl;
            else {
                float v = (float)(k + hh) / (float)(2 * hh); /* 0 top .. 1 belly */
                c = (v < 0.32f) ? s->back : (v > 0.70f ? s->belly : s->body);
                if (v > 0.24f && v < 0.34f) c = lerp565(s->back, s->body, 0.5f);
                switch (s->pattern) {
                case PT_VBARS: if (((i * 5 / (nb > 0 ? nb : 1)) & 1) && v < 0.75f && u > 0.15f && u < 0.8f) c = lerp565(c, s->accent, 0.55f); break;
                case PT_STRIPE: if (v > 0.45f && v < 0.58f) c = s->accent; break;
                case PT_SPOTS: if ((hash32((uint32_t)(i * 31 + k * 7 + sp)) & 7u) == 0u && v < 0.8f) c = s->accent; break;
                default: break;
                }
                if (v < 0.14f && (i % 3) == 0) c = add565(c, RGB(40, 40, 40)); /* scale glints */
            }
            FPX(colx, cy + k + bend, c);
        }
        /* dorsal fin */
        int dh = 0;
        if (s->shape == SH_MARLIN) {
            /* sail: tall just behind the head, sweeping back */
            if (u > 0.28f && u < 0.80f) dh = (int)(H * 0.62f * ((u - 0.28f) / 0.52f) * (u < 0.74f ? 1.0f : (0.80f - u) / 0.06f) + 0.5f);
        } else if (s->shape == SH_BLUNT) {
            if (u > 0.15f && u < 0.92f) dh = (int)(H * 0.16f + 0.5f); /* mahi: long low dorsal */
        } else if (u > 0.30f && u < 0.72f) {
            float df = (s->shape == SH_TALL ? 0.5f : 0.28f);
            dh = (int)(H * df * tsin(PI_F * (u - 0.30f) / 0.42f) + 0.5f);
        }
        for (int k = 1; k <= dh; k++) FPX(colx, cy - hh - k + bend, (k == dh) ? outl : ((k & 3) == 0 && s->shape == SH_MARLIN ? dark565(s->fin, 4u) : s->fin));
        if (s->shape == SH_TALL && u > 0.30f && u < 0.72f) /* anal fin */
            for (int k = 1; k <= dh / 2; k++) FPX(colx, cy + hh + k + bend, (k == dh / 2) ? outl : s->fin);
    }
    int nose = bx0 + nb;
    /* bill */
    if (s->shape == SH_MARLIN) {
        int bl = (int)(L * 0.28f);
        for (int i = 0; i < bl; i++) FPX(nose + i, cy - 1 - (i * 2) / (bl > 0 ? bl : 1), (i == bl - 1) ? outl : s->back);
    }
    if (mode == 1 || mode == 2) return;
    /* eye + gill + pectoral */
    int ex = nose - (int)(bodyL * (s->shape == SH_ANGLER ? 0.22f : 0.14f));
    int ey = cy - (int)(H * 0.12f);
    if (L >= 10.0f) {
        FPX(ex, ey, RGB(255, 255, 255));
        if (L >= 26.0f) { FPX(ex + 1, ey, RGB(255,255,255)); FPX(ex, ey + 1, RGB(10,10,20)); FPX(ex + 1, ey + 1, RGB(10,10,20)); }
        else FPX(ex + 1, ey, RGB(10, 10, 20));
        int gx = ex - (int)(L * 0.07f) - 1;
        int gh = (int)(H * 0.22f);
        for (int k = -gh; k <= gh; k++) FPX(gx, cy + k, lerp565(s->body, outl, 0.5f));
        int pl = (int)(L * 0.09f);
        for (int k = 0; k < pl; k++) FPX(gx - 1 - k, cy + (int)(H * 0.12f) + k / 2, s->fin);
    } else {
        FPX(ex, ey, RGB(10, 10, 20));
    }
    /* angler lure */
    if (s->shape == SH_ANGLER) {
        int lx = nose + (int)(L * 0.08f), ly = cy - (int)(H * 0.75f);
        draw_line_a(dir ? ex : 2 * cx - ex, cy - (int)(H * 0.45f), dir ? lx : 2 * cx - lx, ly, s->fin, 12u);
        int gx2 = dir ? lx : 2 * cx - lx;
        draw_glow(gx2, ly, (int)(L * 0.12f) + 3, s->accent);
        px(gx2, ly, RGB(230, 255, 250));
    }
#undef FPX
}

/* ------------------------------------------------------- shared sky -- */
static void draw_sky(int hz, float par_x, int sun_x) {
    update_palettes();
    for (int y = 0; y < hz && y < FB_H; y++) {
        float lv = (float)y / (float)hz;
        lv = lv * lv * 0.35f + lv * 0.65f;
        lv *= (float)(RAMP_N - 1);
        uint16_t *row = &g_fb[y * FB_W];
        for (int x = 0; x < FB_W; x++) row[x] = ramp_px(g_sky, lv, x, y);
    }
    /* stars at dusk */
    if (G.dusk > 0.35f) {
        uint32_t na = (uint32_t)((G.dusk - 0.35f) * 24.0f);
        for (uint32_t i = 0; i < 46u; i++) {
            uint32_t h = hash32(i * 977u + 13u);
            int sx = (int)(h % FB_W), sy = (int)((h >> 9) % (uint32_t)(hz * 2 / 3 + 1));
            uint32_t tw = (hash32(i + (G.frame >> 3)) & 15u);
            uint32_t a = na > 16u ? 16u : na;
            if (tw < 3u) a >>= 1;
            px_a(sx, sy, RGB(255, 250, 220), a);
        }
    }
    /* sun: glow + banded disc sinking with the voyage */
    int sun_r = 19;
    int sy = hz - 14 + (int)(G.dusk * 30.0f);
    draw_glow(sun_x, sy, 44, RGB(150, 70, 20));
    for (int dy = -sun_r; dy <= sun_r; dy++) {
        int yy = sy + dy;
        if (yy >= hz) break;
        if (dy > 4 && ((dy + 40) % 5) < (dy - 2) / 5) continue; /* retro slits */
        int w = 0;
        while ((w + 1) * (w + 1) + dy * dy <= sun_r * sun_r + sun_r) w++;
        float t = (float)(dy + sun_r) / (float)(2 * sun_r);
        uint16_t c = lerp565(RGB(255, 246, 170), RGB(255, 110, 60), t);
        c = lerp565(c, RGB(230, 70, 60), G.dusk * 0.6f);
        hline(sun_x - w, sun_x + w, yy, c);
    }
    /* drifting cloud banks lit from below */
    for (int k = 0; k < 5; k++) {
        uint32_t h = hash32((uint32_t)k * 131u + G.seed);
        float cxf = (float)(h % 400u) - par_x * (0.08f + 0.03f * (float)k) + G.t * (1.2f + (float)k * 0.4f);
        cxf -= 300.0f * f_floor(cxf / 300.0f);
        int cx = (int)cxf - 40;
        int cy = 10 + (int)((h >> 10) % (uint32_t)(hz > 40 ? hz - 34 : 6));
        int len = 26 + (int)((h >> 18) % 40u);
        uint16_t body = lerp565(g_sky[2], g_sky[4], (float)cy / (float)hz);
        uint16_t lit = lerp565(g_sky[6], RGB(255, 236, 190), 0.4f - G.dusk * 0.3f);
        for (int p = 0; p < 4; p++) {
            int pcx = cx + p * len / 4;
            int prx = len / 4 + 3 - (p & 1) * 2;
            int pry = 3 + ((p + k) & 1);
            for (int dy = -pry; dy <= pry; dy++) {
                float tt = (float)dy / (float)pry;
                int w = (int)((float)prx * f_sqrt(f_max(0.0f, 1.0f - tt * tt)));
                hline_a(pcx - w, pcx + w, cy + dy, (dy >= pry - 1) ? lit : body, 12u);
            }
        }
    }
    /* gulls */
    for (int k = 0; k < MAX_GULLS; k++) {
        int gx = (int)G.gulls[k].x, gy = (int)G.gulls[k].y;
        if (gy >= hz - 2) continue;
        int fl = (int)((G.frame + G.gulls[k].phase) >> 3) & 3;
        int wy = (fl == 0) ? -2 : (fl == 2 ? 1 : -1);
        uint16_t gc = lerp565(RGB(40, 18, 54), RGB(10, 6, 24), G.dusk);
        px(gx, gy, gc); px(gx - 1, gy, gc); px(gx + 1, gy, gc);
        px(gx - 2, gy + wy, gc); px(gx - 3, gy + wy + (wy < 0 ? -1 : 0), gc);
        px(gx + 2, gy + wy, gc); px(gx + 3, gy + wy + (wy < 0 ? -1 : 0), gc);
    }
}

/* distant island silhouette with palms */
static void draw_island(int cx, int base, int w, int h, uint16_t col) {
    for (int dx = -w; dx <= w; dx++) {
        float t = (float)dx / (float)w;
        int hh = (int)((float)h * (1.0f - t * t) * (0.8f + 0.2f * tsin((float)dx * 0.5f)));
        if (hh > 0) vline(cx + dx, base - hh, base, col);
    }
    for (int p = -1; p <= 1; p += 2) {
        int tx = cx + p * w / 3, ty = base - h + 1;
        int th = h / 2 + 5;
        for (int k = 0; k < th; k++) px(tx + (k * p) / 6, ty - k, col);
        int top_x = tx + (th * p) / 6, top_y = ty - th;
        for (int a = 0; a < 5; a++) {
            float ang = -2.6f + (float)a * 0.55f;
            for (int r = 1; r < 6; r++) px(top_x + (int)(tcos(ang) * (float)r), top_y + (int)(tsin(ang) * (float)r * 0.6f) + r / 3, col);
        }
    }
}

/* ------------------------------------------------- crown helper icon -- */
/* mode 0 = turn CW, 1 = turn CCW, 2 = click, 3 = spin */
static void draw_crown_icon(int x, int y, int mode, float t) {
    uint16_t metal = RGB(206, 212, 226), dark = RGB(60, 64, 84), hi = RGB(255, 255, 255);
    int push = (mode == 2 && ((int)(t * 3.0f) & 1)) ? 2 : 0;
    int kx = x + 2 - push;
    /* knurled crown seen edge-on */
    fill_rect(kx, y - 6, 6, 13, dark);
    fill_rect(kx + 1, y - 5, 4, 11, metal);
    int sc = (mode == 2) ? 0 : ((int)(t * (mode == 1 ? -14.0f : 14.0f)) & 1);
    for (int k = -5; k <= 5; k += 2) hline(kx + 1, kx + 4, y + k + sc, RGB(140, 146, 166));
    vline(kx + 1, y - 5, y + 5, hi);
    fill_rect(kx - 3, y - 2, 3, 5, dark); /* stem into the case */
    if (mode == 2) {
        int ax = x + 11 + push;
        hline(ax, ax + 5, y, RGB(255, 220, 90));
        px(ax + 1, y - 1, RGB(255, 220, 90)); px(ax + 1, y + 1, RGB(255, 220, 90));
        px(ax + 2, y - 2, RGB(255, 220, 90)); px(ax + 2, y + 2, RGB(255, 220, 90));
        return;
    }
    uint16_t c = (mode == 3) ? RGB(255, 206, 80) : (mode == 1 ? RGB(255, 120, 110) : RGB(120, 255, 160));
    int cx = x + 9, r = 7;
    for (int k = -6; k <= 6; k++) {
        float an = (float)k * 0.2f;
        int ax = cx + (int)(tcos(an) * (float)r), ay = y + (int)(tsin(an) * (float)r);
        px(ax, ay, c); px(ax + 1, ay, c);
    }
    /* arrow head: CW points down, CCW points up */
    int hy = (mode == 1) ? y - 7 : y + 7;
    int dir = (mode == 1) ? -1 : 1;
    int hx = cx + (int)(tcos(1.2f) * (float)r);
    for (int k = 0; k < 4; k++) hline(hx - 3 + k, hx + 3 - k, hy + dir * k, c);
    if (mode == 3) {
        int hy2 = y - 7;
        for (int k = 0; k < 3; k++) hline(hx - 2 + k, hx + 2 - k, hy2 - k, c);
    }
}

/* -------------------------------------------------------- particles -- */
static void draw_parts(float camx, int pov) {
    for (int i = 0; i < MAX_PART; i++) {
        part_t *p = &G.parts[i];
        if (!p->life) continue;
        int sx = (int)(p->x - (pov ? 0.0f : camx)), sy = (int)p->y;
        if (p->kind == 1) { /* sparkle */
            uint16_t c = (p->life & 4u) ? RGB(255, 255, 230) : p->col;
            px(sx, sy, c);
            if (p->life > 10u) { px_a(sx - 1, sy, c, 8u); px_a(sx + 1, sy, c, 8u); px_a(sx, sy - 1, c, 8u); px_a(sx, sy + 1, c, 8u); }
        } else if (p->kind == 2) { /* bubble */
            px_a(sx, sy, RGB(200, 250, 255), 9u);
            px(sx, sy - 1, RGB(230, 255, 255));
        } else {
            px(sx, sy, p->col);
            if (p->life > 18u) px(sx + 1, sy, p->col);
        }
    }
}

/* =========================================================================
 *  SIDE VIEW (exploration)
 * ========================================================================= */
static inline uint16_t uw_tint(uint16_t c, float d) {
    uint32_t a = (uint32_t)f_clamp(d * 0.16f + G.dusk * 3.0f, 0.0f, 12.0f);
    return blend565(c, RGB(8, 28, 72), a);
}

static const uint16_t CORAL_COL[4] = { RGB(255,96,150), RGB(255,150,60), RGB(170,90,230), RGB(255,214,70) };

static void draw_decor_side(const decor_t *d, int sx, int by, float dep) {
    float t = G.t;
    switch (d->kind) {
    case DC_KELP: {
        int len = d->size * 2;
        float ph = (float)d->phase * 0.1f;
        int px0 = sx, py0 = by;
        for (int k = 0; k < len; k++) {
            float sw = tsin(t * 1.3f + (float)k * 0.12f + ph) * (float)k * 0.07f;
            int xx = sx + (int)sw, yy = by - k;
            uint16_t c = lerp565(RGB(30, 90, 40), RGB(110, 190, 70), (float)k / (float)len);
            c = uw_tint(c, dep - (float)k / M2PX);
            px(xx, yy, c); px(xx + 1, yy, dark565(c, 4u));
            if ((k % 5) == 2) { int s = (k & 2) ? 1 : -1; px(xx + 2 * s, yy - 1, c); px(xx + 3 * s, yy - 2, c); px(xx + 2 * s, yy, c); }
            px0 = xx; py0 = yy;
        }
        px(px0, py0 - 1, uw_tint(RGB(160, 220, 90), dep));
        break;
    }
    case DC_FAN: {
        uint16_t c = uw_tint(CORAL_COL[d->col & 3u], dep);
        int h = d->size * 2 + 2;
        for (int b = -2; b <= 2; b++) {
            float sw = tsin(t * 0.9f + (float)d->phase) * 0.6f;
            for (int k = 0; k < h - i_abs(b); k++) px(sx + (b * k) / 3 + (int)(sw * (float)k * 0.1f), by - k, (k & 3) == 0 ? add565(c, RGB(30, 30, 30)) : c);
        }
        break;
    }
    case DC_BRAIN: {
        uint16_t c = uw_tint(CORAL_COL[(d->col + 1u) & 3u], dep);
        int r = d->size + 1;
        for (int dy = 0; dy <= r; dy++) {
            int w = (int)((float)r * f_sqrt(1.0f - ((float)dy / (float)(r + 1)) * ((float)dy / (float)(r + 1))) * 1.3f);
            for (int dx = -w; dx <= w; dx++) {
                uint16_t cc = (((dx + dy * 2 + 64) % 4) == 0) ? dark565(c, 6u) : c;
                if (dy == r) cc = add565(c, RGB(40, 40, 30));
                px(sx + dx, by - (r - dy), cc);
            }
        }
        break;
    }
    case DC_TUBE: {
        uint16_t c = uw_tint(CORAL_COL[(d->col + 2u) & 3u], dep);
        for (int k = 0; k < 3; k++) {
            int h = d->size * 2 + k * 3;
            vline(sx + k * 3, by - h, by, c);
            vline(sx + k * 3 + 1, by - h, by, dark565(c, 5u));
            px(sx + k * 3, by - h, add565(c, RGB(60, 60, 60)));
            px(sx + k * 3 + 1, by - h, add565(c, RGB(60, 60, 60)));
        }
        break;
    }
    case DC_ANEMONE: {
        uint16_t c = uw_tint(CORAL_COL[d->col & 3u], dep);
        fill_rect(sx - 2, by - 2, 5, 3, dark565(c, 5u));
        for (int k = -3; k <= 3; k++) {
            float sw = tsin(t * 2.0f + (float)k + (float)d->phase) * 1.5f;
            px(sx + k + (int)sw, by - 4 - (k & 1), c);
            px(sx + k + (int)(sw * 0.5f), by - 3, c);
        }
        break;
    }
    case DC_ROCK: {
        uint16_t c = uw_tint(RGB(84, 78, 96), dep);
        int r = d->size;
        for (int dy = 0; dy <= r; dy++) {
            int w = r + 1 - dy / 2 + (int)(hash32((uint32_t)(dy + d->phase)) & 1u);
            hline(sx - w, sx + w, by - dy + 1, dy == r ? add565(c, RGB(30, 30, 30)) : (dy < 2 ? dark565(c, 5u) : c));
        }
        break;
    }
    case DC_STAR: {
        uint16_t c = uw_tint(RGB(255, 120, 60), dep);
        px(sx, by - 1, c); px(sx - 1, by, c); px(sx + 1, by, c); px(sx - 2, by + 1, c); px(sx + 2, by + 1, c); px(sx, by, c);
        break;
    }
    case DC_SEAGRASS: {
        for (int k = 0; k < 4; k++) {
            int h = d->size + (k & 1) * 2;
            float sw = tsin(t * 1.6f + (float)(k + d->phase));
            uint16_t c = uw_tint(k & 1 ? RGB(80, 170, 80) : RGB(60, 140, 70), dep);
            for (int j = 0; j < h; j++) px(sx + k * 2 - 3 + (int)(sw * (float)j * 0.2f), by - j, c);
        }
        break;
    }
    case DC_WRECK: {
        uint16_t hull = uw_tint(RGB(104, 70, 46), dep), hull2 = uw_tint(RGB(84, 56, 40), dep);
        uint16_t dk = uw_tint(RGB(46, 30, 28), dep), alg = uw_tint(RGB(80, 150, 80), dep);
        int w = 36;
        for (int dx = -w; dx <= w; dx++) {
            float tt = (float)dx / (float)w;
            float at = f_abs(tt);
            int lb = WATER_Y + (int)(seabed_at(d->x + (float)dx) * M2PX);
            int deck = lb - 14 + (int)(tt * 3.0f) - (int)(at * at * at * at * 6.0f);
            if (at > 0.82f) deck += (int)((at - 0.82f) * 40.0f);
            for (int y = deck; y <= lb + 1; y++) {
                int row = y - deck;
                uint16_t c = ((row % 3) == 0) ? hull2 : hull;
                if (row == 0) c = alg;
                else if (row == 1 && (dx & 3) == 0) c = alg;
                if (((dx + 44) % 11) == 0 && row == 4) c = RGB(8, 16, 34);
                if (dx > 6 && dx < 15 && row > 3 && row < 10 - (dx & 1)) c = RGB(10, 14, 30); /* breach */
                if ((dx == -w || dx == w) || y == lb + 1) c = dk;
                px(sx + dx, y, c);
            }
        }
        /* stern cabin + broken mast */
        int cy0 = by - 14 - 5 - 7;
        for (int y = cy0; y < by - 17; y++) hline(sx - 30, sx - 20 + (y - cy0) / 3, y, (y == cy0) ? alg : hull2);
        px(sx - 26, cy0 + 3, RGB(8, 16, 34)); px(sx - 25, cy0 + 3, RGB(8, 16, 34));
        for (int k = 0; k < 28; k++) { px(sx - 3 + k / 4, by - 15 - k, dk); px(sx - 2 + k / 4, by - 15 - k, hull2); }
        for (int k = 0; k < 14; k++) px(sx - 1 + k, by - 36 + k / 3, dk);
        for (int k = 0; k < 10; k++) px(sx + 4 + k / 3, by - 34 + k, uw_tint(RGB(120, 110, 90), dep)); /* torn rigging */
        break;
    }
    default: break;
    }
}

static void draw_port(float camx) {
    int ox = (int)(-camx);
    if (ox < -140) return;
    uint16_t sand = RGB(236, 196, 130), sand2 = RGB(200, 150, 96), wood = RGB(120, 76, 44), wd = RGB(70, 44, 30);
    /* island hill */
    for (int x = -10; x < 46; x++) {
        float t = (float)x / 46.0f;
        int h = (int)(26.0f * (1.0f - t * t * t));
        for (int y = WATER_Y - h; y < WATER_Y + 3; y++) px(ox + x, y, (y < WATER_Y - h + 2) ? sand : (y > WATER_Y - 3 ? sand2 : lerp565(sand, RGB(110, 170, 80), (y - (WATER_Y - h)) < 5 ? 0.0f : 0.25f)));
    }
    draw_island(ox + 14, WATER_Y - 18, 8, 8, RGB(40, 110, 60));
    /* hut */
    fill_rect(ox + 20, WATER_Y - 40, 16, 12, RGB(200, 150, 90));
    for (int k = 0; k < 10; k++) hline(ox + 18 + k, ox + 38 - k, WATER_Y - 41 - k, k & 1 ? RGB(190, 60, 50) : RGB(220, 80, 60));
    fill_rect(ox + 26, WATER_Y - 36, 4, 8, wd);
    fill_rect(ox + 21, WATER_Y - 37, 3, 3, RGB(255, 220, 120));
    /* pier */
    for (int x = 34; x < (int)PORT_X + 6; x++) { px(ox + x, WATER_Y - 6, wood); px(ox + x, WATER_Y - 5, wd); }
    for (int x = 36; x < (int)PORT_X + 6; x += 9) vline(ox + x, WATER_Y - 5, WATER_Y + 8, wd);
    /* lamp post */
    vline(ox + (int)PORT_X + 2, WATER_Y - 20, WATER_Y - 6, wd);
    draw_glow(ox + (int)PORT_X + 2, WATER_Y - 21, 6 + (int)(G.dusk * 6.0f), RGB(120, 90, 30));
    px(ox + (int)PORT_X + 2, WATER_Y - 21, RGB(255, 230, 140));
}

static void draw_mystery_marker(int sx, int bed_y, int spot_i) {
    float t = G.t;
    /* light column into the deep */
    for (int y = WATER_Y + 2; y < bed_y; y++) {
        float fy = (float)(y - WATER_Y) / (float)(bed_y - WATER_Y + 1);
        int w = 6 + (int)(fy * 6.0f) + (int)(tsin(t * 2.0f + (float)y * 0.15f) * 2.0f);
        uint16_t c = lerp565(RGB(255, 210, 90), RGB(190, 80, 255), fy);
        uint32_t a = (uint32_t)(5.0f - fy * 3.0f);
        if (((y + (int)(t * 20.0f)) & 7) == 0) a += 2u;
        hline_a(sx - w, sx + w, y, c, a);
    }
    /* floating sign */
    int by = WATER_Y - 22 + (int)(tsin(t * 2.4f + (float)spot_i) * 2.5f);
    draw_glow(sx, by + 6, 16, RGB(120, 70, 10));
    draw_panel(sx - 7, by, 15, 15, RGB(70, 20, 110), RGB(255, 214, 80), RGB(255, 250, 200), 14u);
    draw_text(sx - 2, by + 4, "?", RGB(255, 236, 120), RGB(40, 0, 60), 1);
    vline(sx, by + 15, WATER_Y - 1, RGB(255, 214, 80));
    if (((G.frame + (uint32_t)spot_i * 7u) % 9u) == 0u)
        spawn_part((float)sx + G.cam_x + rng_range(-8.0f, 8.0f), (float)by + rng_range(0.0f, 14.0f), 0.0f, -0.25f, RGB(255, 220, 110), 30, 1);
}

static void draw_boat_side(int bx, int sy, int dir, float sail) {
    int s = dir ? 1 : -1;
    uint16_t h1 = RGB(150, 86, 46), h2 = RGB(112, 62, 36), h3 = RGB(70, 38, 26), rim = RGB(236, 220, 190), red = RGB(206, 60, 54);
    /* hull */
    for (int y = 0; y < 9; y++) {
        int inset = (y * y) / 6 + 1;
        int x0 = -19 + inset + (y > 4 ? 1 : 0), x1 = 19 - inset / 2;
        for (int x = x0; x <= x1; x++) {
            uint16_t c = (y == 0) ? rim : (y == 1 ? red : ((y % 3 == 2) ? h2 : h1));
            if (y >= 7) c = h3;
            px(bx + x * s, sy - 4 + y, c);
        }
    }
    px(bx + 20 * s, sy - 5, rim); px(bx + 21 * s, sy - 6, rim);   /* bow stem */
    /* mast + sail */
    int mx = bx + 2 * s;
    vline(mx, sy - 30, sy - 4, RGB(96, 60, 36));
    int sw = (int)(6.0f + sail * 10.0f);
    for (int k = 0; k < 22; k++) {
        int w = (k * sw) / 22;
        uint16_t c = (k % 6 == 5) ? RGB(220, 200, 170) : RGB(250, 238, 214);
        hline(mx + s, mx + s * (1 + w), sy - 28 + k, c);
        px(mx + s * (1 + w), sy - 28 + k, RGB(190, 160, 130));
    }
    /* pennant */
    int wv = (int)(tsin(G.t * 9.0f) * 1.5f);
    px(mx - s, sy - 31, red); px(mx - 2 * s, sy - 31 + wv / 2, red); px(mx - 3 * s, sy - 30 + wv, red);
    /* captain (stern) */
    int cx = bx - 11 * s;
    fill_rect(cx - 2, sy - 10, 5, 6, RGB(48, 96, 190));       /* shirt */
    fill_rect(cx - 1, sy - 14, 4, 4, RGB(236, 180, 128));     /* face */
    hline(cx - 4, cx + 4, sy - 15, RGB(240, 200, 90));        /* straw hat brim */
    fill_rect(cx - 2, sy - 18, 5, 3, RGB(250, 214, 104));
    hline(cx - 2, cx + 2, sy - 16, RGB(200, 60, 50));
    px(cx + 2 * s, sy - 13, RGB(30, 20, 20));
    /* rod held up */
    int rx0 = cx + 2 * s, ry0 = sy - 9;
    int rx1 = cx + 13 * s, ry1 = sy - 34;
    draw_line(rx0, ry0, rx1, ry1, RGB(70, 44, 30));
    draw_line_a(rx1, ry1, rx1 + 3 * s, sy - 4, RGB(230, 230, 240), 6u);
    /* bow lantern */
    int lx = bx + 17 * s;
    vline(lx, sy - 12, sy - 5, h3);
    float fl = 0.8f + 0.2f * tsin(G.t * 13.0f);
    draw_glow(lx, sy - 13, (int)(5.0f + G.dusk * 9.0f * fl), RGB(140, 90, 20));
    fill_rect(lx - 1, sy - 14, 3, 3, RGB(255, 220, 120));
}

static int g_surf[FB_W], g_bed[FB_W];

static void render_side(void) {
    float cam = G.cam_x;
    int sun_x = 150 - (int)(cam * 0.02f);
    draw_sky(WATER_Y + 3, cam, sun_x);
    /* far islands with parallax */
    for (int k = 0; k < 3; k++) {
        float ix = G.isl_x[k] - cam * 0.25f;
        ix -= 420.0f * f_floor((ix + 60.0f) / 420.0f);
        draw_island((int)ix - 60 + 60, WATER_Y - 1, 18 + G.isl_h[k], G.isl_h[k], lerp565(RGB(70, 30, 90), RGB(20, 10, 40), G.dusk));
    }
    /* columns: surface + seabed heights */
    for (int x = 0; x < FB_W; x++) {
        float wx = cam + (float)x;
        g_surf[x] = WATER_Y + (int)(wave_h(wx, G.t) + 0.5f);
        g_bed[x] = WATER_Y + (int)(seabed_at(wx) * M2PX);
    }
    float dark = G.dusk * 1.4f;
    for (int y = WATER_Y - 3; y < FB_H; y++) {
        uint16_t *row = &g_fb[y * FB_W];
        float d = (float)(y - WATER_Y) / M2PX;
        float lv = d * (7.0f / 62.0f) + dark;
        for (int x = 0; x < FB_W; x++) {
            int sy = g_surf[x];
            if (y < sy) continue;
            int by = g_bed[x];
            if (y < by) {
                uint16_t c = ramp_px(SEA_SIDE, lv, x, y);
                if (y == sy) c = lerp565(RGB(220, 250, 255), g_sky[7], 0.3f);
                else if (y == sy + 1) c = lerp565(c, RGB(160, 240, 250), 0.5f);
                row[x] = c;
            } else {
                int b = G.biome[i_clamp((int)((cam + (float)x) * 0.125f), 0, SEABED_N - 1)];
                uint16_t s0, s1;
                switch (b) {
                case B_REEF:  s0 = RGB(236, 186, 150); s1 = RGB(150, 100, 96); break;
                case B_KELP:  s0 = RGB(150, 140, 90);  s1 = RGB(70, 66, 52);  break;
                case B_WRECK: s0 = RGB(160, 146, 126); s1 = RGB(80, 70, 70);  break;
                case B_DROP:  s0 = RGB(96, 100, 130);  s1 = RGB(36, 38, 64);  break;
                default:      s0 = RGB(244, 214, 150); s1 = RGB(170, 130, 90); break;
                }
                int dyb = y - by;
                int wxi = (int)(cam + (float)x);
                uint16_t c = lerp565(s0, s1, f_clamp((float)dyb / 26.0f, 0.0f, 1.0f));
                int band = (dyb + (int)(tsin((float)wxi * 0.045f) * 3.0f) + 64) / 6;
                if (band & 1) c = dark565(c, 2u);
                uint32_t hb = hash32((uint32_t)((wxi >> 1) * 7 + (y >> 1) * 131));
                if ((hb & 31u) == 0u) c = dark565(c, 6u);
                else if ((hb & 63u) == 1u) c = add565(c, RGB(36, 32, 24));
                uint32_t hsh = hash32((uint32_t)(wxi * 7 + y * 131));
                if ((hsh & 7u) == 0u) c = dark565(c, 2u);
                c = dark565(c, (uint32_t)i_min(dyb / 9, 9));
                if (y == by) {
                    c = add565(c, RGB(30, 30, 20));
                    float cs = tsin((cam + (float)x) * 0.3f + G.t * 2.0f) + tsin((cam + (float)x) * 0.17f - G.t * 1.3f);
                    if (cs > 1.1f && d < 30.0f) c = add565(c, RGB(60, 70, 50));
                }
                row[x] = uw_tint(c, d);
            }
        }
    }
    /* god rays */
    for (int k = 0; k < 4; k++) {
        float base = (float)(k * 61) - f_frac((cam * 0.6f) / 244.0f) * 244.0f + tsin(G.t * 0.4f + (float)k) * 8.0f;
        for (int y = WATER_Y + 2; y < WATER_Y + 120 && y < FB_H; y++) {
            int x0 = (int)(base + (float)(y - WATER_Y) * 0.42f);
            x0 = (x0 % 244 + 244) % 244 - 14;
            uint32_t a = (uint32_t)(4 - (y - WATER_Y) / 32);
            uint32_t dk = (uint32_t)(G.dusk * 2.5f);
            if (a > dk && a < 8u) {
                uint16_t *row = &g_fb[y * FB_W];
                for (int x = i_max(x0, 0); x <= i_min(x0 + 6 + k, FB_W - 1); x++)
                    if (y < g_bed[x] && y > g_surf[x]) row[x] = blend565(row[x], RGB(170, 240, 255), a - dk);
            }
        }
    }
    /* sun glint on the surface */
    for (int x = sun_x - 18; x <= sun_x + 18; x++) {
        if ((uint32_t)x >= FB_W) continue;
        if ((hash32((uint32_t)x * 17u + (G.frame >> 2)) & 3u) == 0u) px(x, g_surf[x], RGB(255, 240, 180));
    }
    draw_port(cam);
    /* decor */
    for (int i = 0; i < G.n_decor; i++) {
        const decor_t *dc = &G.decor[i];
        int sx = (int)(dc->x - cam);
        if (sx < -50 || sx > FB_W + 50) continue;
        float dep = seabed_at(dc->x);
        draw_decor_side(dc, sx, WATER_Y + (int)(dep * M2PX), dep);
    }
    /* mystery spots */
    for (int k = 0; k < MAX_SPOTS; k++) {
        int sx = (int)(G.spots[k].x - cam);
        if (sx < -30 || sx > FB_W + 30) continue;
        draw_mystery_marker(sx, WATER_Y + (int)(seabed_at(G.spots[k].x) * M2PX), k);
    }
    /* fish */
    for (int i = 0; i < MAX_FISH; i++) {
        fish_t *f = &G.fish[i];
        if (!f->alive) continue;
        int sx = (int)(f->x - cam);
        if (sx < -30 || sx > FB_W + 30) continue;
        int sy = WATER_Y + (int)(f->d * M2PX + tsin(G.t * 1.5f + (float)f->phase) * 1.5f);
        const species_t *sp = &SPECIES[f->sp];
        float L = sp->len * (0.8f + 0.25f * f_min(1.0f, (f->weight - sp->min_lb) / (sp->max_lb - sp->min_lb + 0.01f)));
        int mode = f->spot ? 1 : 3;
        draw_fish(sx, sy, f->sp, f->vx > 0.0f, L, G.t * 9.0f + (float)f->phase, mode);
        if (f->spot && (sp->flags & SPF_GLOW)) draw_glow(sx + (f->vx > 0.0f ? 6 : -6), sy - 6, 4, RGB(40, 120, 110));
    }
    draw_parts(cam, 0);
    /* the boat */
    int bx = (int)(G.boat_x - cam);
    int bsy = WATER_Y + (int)(wave_h(G.boat_x, G.t) * 0.8f);
    draw_boat_side(bx, bsy, G.boat_dir, G.sail);
    /* depth plumb line under the boat while choosing a spot */
    if (G.state == ST_SAIL && f_abs(G.boat_vx) < 0.4f) {
        int by = WATER_Y + (int)(seabed_at(G.boat_x) * M2PX);
        for (int y = bsy + 6; y < by; y += 3) px_a(bx, y, RGB(255, 255, 255), 6u);
        px(bx - 1, by - 1, RGB(255, 230, 120)); px(bx + 1, by - 1, RGB(255, 230, 120)); px(bx, by - 2, RGB(255, 230, 120));
    }
}

/* =========================================================================
 *  FIRST-PERSON POV (over the bow)
 * ========================================================================= */
#define POV_F    520.0f
#define POV_CX   108
static int   g_hz = 96;
static float g_bow_dy = 0.0f;

static inline int pov_y(float z) { return g_hz + (int)(POV_F / (z > 0.5f ? z : 0.5f)); }
static inline int pov_x(float lx, float z) { return POV_CX + (int)(lx * POV_F / (z > 0.5f ? z : 0.5f)); }
static inline float pov_s(float z) { return POV_F / (z > 0.5f ? z : 0.5f); }

static void render_pov_water(void) {
    int sun_x = 88;
    float t = G.t;
    for (int y = g_hz; y < FB_H; y++) {
        uint16_t *row = &g_fb[y * FB_W];
        int dy = y - g_hz;
        float z = POV_F / (float)(dy > 0 ? dy : 1);
        float r = (float)dy / (float)(FB_H - g_hz);
        float base = f_sqrt(r) * 7.2f;
        /* wave bands roll toward the viewer */
        float v = z * 0.9f + t * 2.4f;
        float du = z / POV_F;
        float u = (float)(-POV_CX) * du;
        int32_t ph1 = (int32_t)(v * (1024.0f / TAU_F));
        float amp = 0.55f + 0.35f * (1.0f - r);
        int gw = 2 + (int)((float)dy * 0.22f);
        uint32_t fr = G.frame >> 2;
        for (int x = 0; x < FB_W; x++, u += du) {
            int32_t ph2 = (int32_t)(u * 0.45f * (1024.0f / TAU_F)) + (int32_t)(t * 98.0f);
            float w = tsin_i(ph1 + (int32_t)(tsin_i(ph2) * 230.0f));
            float lv = base + w * amp;
            uint16_t c = ramp_px(g_sea_pov, lv, x, y);
            /* sun glitter path */
            int dx = x - sun_x;
            if (dx < 0) dx = -dx;
            if (dx < gw && G.dusk < 0.95f) {
                uint32_t h = hash32((uint32_t)(x * 73 + (y >> 1) * 9781) + fr);
                uint32_t thr = (uint32_t)((float)(10 - (dx * 10) / gw) * (1.0f - r * 0.8f));
                if ((h & 15u) < thr && w > 0.1f) c = (h & 32u) ? RGB(255, 248, 210) : RGB(255, 206, 120);
            }
            row[x] = c;
        }
    }
    /* horizon haze line */
    hline_a(0, FB_W - 1, g_hz, RGB(255, 220, 170), 8u);
}

static void draw_bow(void) {
    int tip_y = 198 + (int)g_bow_dy;
    uint16_t plank = RGB(150, 92, 52), gap = RGB(84, 50, 32), rail = RGB(190, 118, 62), rail_d = RGB(110, 64, 36), lit = RGB(255, 196, 120);
    for (int y = tip_y; y < FB_H; y++) {
        float k = (float)(y - tip_y) / (float)(FB_H - tip_y);
        int half = 2 + (int)(k * 104.0f);
        int xl = POV_CX - half, xr = POV_CX + half;
        for (int x = xl; x <= xr; x++) {
            if ((uint32_t)x >= FB_W) continue;
            float u = (float)(x - POV_CX) / (float)(half > 0 ? half : 1); /* -1..1 */
            int edge = (x - xl < 4 + (int)(k * 6.0f)) || (xr - x < 4 + (int)(k * 6.0f));
            uint16_t c;
            if (edge) {
                int ee = (x - xl < xr - x) ? (x - xl) : (xr - x);
                c = (ee <= 1) ? lit : (ee < 3 ? rail : rail_d);
            } else {
                int pl = (int)((u + 1.0f) * 3.5f);
                float pu = (u + 1.0f) * 3.5f - (float)pl;
                c = (pu < 0.08f) ? gap : plank;
                if (((y * 3 + pl * 17) % 23) == 0) c = gap;            /* butt joints */
                if ((hash32((uint32_t)(x * 7 + y * 131)) & 15u) == 0u) c = dark565(c, 3u);
                c = lerp565(c, dark565(c, 8u), k * 0.5f);
            }
            g_fb[y * FB_W + x] = c;
        }
    }
    /* stem post + lantern */
    int sx = POV_CX, sy = tip_y;
    fill_rect(sx - 1, sy - 9, 3, 10, rail_d);
    px(sx - 1, sy - 9, lit);
    float fl = 0.85f + 0.15f * tsin(G.t * 11.0f);
    draw_glow(sx, sy - 13, (int)(6.0f + G.dusk * 10.0f * fl), RGB(150, 100, 30));
    fill_rect(sx - 2, sy - 15, 5, 5, RGB(60, 40, 30));
    fill_rect(sx - 1, sy - 14, 3, 3, RGB(255, 226, 130));
    /* rope coil */
    int rx = 52, ry = 236 + (int)g_bow_dy;
    for (int r = 8; r >= 3; r -= 2) {
        for (int a = 0; a < 40; a++) {
            float ang = (float)a * (TAU_F / 40.0f);
            px(rx + (int)(tcos(ang) * (float)r), ry + (int)(tsin(ang) * (float)r * 0.45f), (r & 2) ? RGB(220, 190, 130) : RGB(170, 140, 90));
        }
    }
    /* tackle box */
    int tx = 74, ty = 244 + (int)g_bow_dy;
    fill_rect(tx, ty, 20, 9, RGB(40, 130, 90));
    hline(tx, tx + 19, ty, RGB(90, 200, 140));
    fill_rect(tx + 8, ty + 3, 4, 2, RGB(230, 210, 120));
}

/* Rod: quadratic bezier from the butt to a (possibly bent) tip. */
static int g_tip_x, g_tip_y;
static void draw_hand(int cx, int cy) {
    draw_disc(cx, cy, 6, RGB(120, 70, 50));
    draw_disc(cx, cy, 5, RGB(236, 176, 126));
    hline(cx - 4, cx + 2, cy - 1, RGB(200, 136, 96));
    hline(cx - 4, cx + 2, cy + 1, RGB(200, 136, 96));
    hline(cx - 3, cx + 1, cy + 3, RGB(200, 136, 96));
    px(cx - 2, cy - 4, RGB(255, 214, 170)); px(cx - 1, cy - 4, RGB(255, 214, 170));
}
static void draw_rod(float tip_x, float tip_y, float bend_x, float bend_y) {
    float bx = 204.0f, by = 266.0f + g_bow_dy;
    float rx = tip_x, ry = tip_y;
    float cx = bx + (rx - bx) * 0.55f, cy = by + (ry - by) * 0.55f;
    float ex = rx + bend_x, ey = ry + bend_y;
    int lx = -999, ly = -999;
    int reel_x = 0, reel_y = 0, hand_x = 0, hand_y = 0;
    for (int i = 0; i <= 90; i++) {
        float t = (float)i / 90.0f, it = 1.0f - t;
        float x = it * it * bx + 2.0f * it * t * cx + t * t * ex;
        float y = it * it * by + 2.0f * it * t * cy + t * t * ey;
        int ix = (int)x, iy = (int)y;
        if (i == 20) { reel_x = ix; reel_y = iy; }
        if (i == 8) { hand_x = ix; hand_y = iy; }
        if (ix == lx && iy == ly) continue;
        lx = ix; ly = iy;
        int th;
        uint16_t c, edge;
        if (t < 0.16f)      { th = 3; c = RGB(206, 160, 104); edge = RGB(150, 110, 70); if ((i & 1) == 0) c = RGB(190, 146, 96); }
        else if (t < 0.42f) { th = 2; c = RGB(52, 46, 60); edge = RGB(20, 16, 26); }
        else if (t < 0.72f) { th = 1; c = RGB(70, 62, 80); edge = RGB(26, 22, 32); }
        else                { th = 0; c = RGB(96, 88, 104); edge = c; }
        if (t > 0.95f) c = RGB(255, 90, 80);
        for (int k = -th; k <= th; k++) px(ix + k, iy, (k == th) ? edge : c);
        if (th > 0 && t >= 0.16f) px(ix - th, iy, RGB(170, 160, 190));
        if (i == 15 || i == 16) for (int k = -th; k <= th; k++) px(ix + k, iy, RGB(255, 200, 60));
        if (i == 40 || i == 55 || i == 68 || i == 79) {
            px(ix + th + 1, iy, RGB(230, 230, 240)); px(ix + th + 2, iy, RGB(150, 150, 170)); px(ix + th + 2, iy - 1, RGB(230, 230, 240));
            px(ix - th, iy, RGB(255, 200, 60)); px(ix + th, iy, RGB(255, 200, 60));
        }
    }
    g_tip_x = (int)ex; g_tip_y = (int)ey;
    /* spinning reel slung under the rod + crank */
    int rcx = reel_x - 9, rcy = reel_y + 4;
    draw_disc(rcx, rcy, 7, RGB(40, 44, 58));
    draw_disc(rcx, rcy, 6, RGB(168, 174, 190));
    draw_disc(rcx, rcy, 3, RGB(96, 102, 120));
    px(rcx - 3, rcy - 5, RGB(255, 255, 255)); px(rcx - 2, rcy - 5, RGB(255, 255, 255));
    draw_line(rcx, rcy, reel_x, reel_y, RGB(120, 126, 140));
    int hx = rcx + (int)(tcos(G.reel_ang) * 9.0f), hy = rcy + (int)(tsin(G.reel_ang) * 5.0f);
    draw_line(rcx, rcy, hx, hy, RGB(210, 214, 228));
    fill_rect(hx - 1, hy - 1, 3, 3, RGB(240, 200, 90));
    /* gloved hands + sleeves */
    for (int k = 0; k < 6; k++) draw_line(hand_x + 2 + k, hand_y + 4, FB_W - 1, FB_H - 8 + k + (int)g_bow_dy, RGB(40, 84, 176));
    draw_hand(hand_x, hand_y);
    for (int k = 0; k < 5; k++) draw_line(hx - 2 + k, hy + 4, hx - 16 + k, FB_H + 2, RGB(48, 96, 190));
    draw_hand(hx - 1, hy + 2);
}

static void draw_line_to(int x1, int y1, float sag) {
    int x0 = g_tip_x, y0 = g_tip_y;
    float mx = (float)(x0 + x1) * 0.5f, my = (float)(y0 + y1) * 0.5f + sag;
    int lx = x0, ly = y0;
    for (int i = 1; i <= 24; i++) {
        float t = (float)i / 24.0f, it = 1.0f - t;
        int x = (int)(it * it * (float)x0 + 2.0f * it * t * mx + t * t * (float)x1);
        int y = (int)(it * it * (float)y0 + 2.0f * it * t * my + t * t * (float)y1);
        draw_line_a(lx, ly, x, y, G.tension > 78.0f && G.state == ST_POV_FIGHT ? RGB(255, 110, 100) : RGB(236, 240, 250), 11u);
        lx = x; ly = y;
    }
}

static void draw_ripples(int x, int y, float s, float t) {
    for (int k = 0; k < 3; k++) {
        float ph = f_frac(t * 0.6f + (float)k / 3.0f);
        int rx = (int)(s * (0.3f + ph * 1.6f)), ry = rx / 4 + 1;
        uint32_t a = (uint32_t)(9.0f * (1.0f - ph));
        for (int i = 0; i < 28; i++) {
            float ang = (float)i * (TAU_F / 28.0f);
            px_a(x + (int)(tcos(ang) * (float)rx), y + (int)(tsin(ang) * (float)ry), RGB(230, 250, 255), a);
        }
    }
}

static float fight_z(void) { return 4.0f + G.line_m * 0.7f; }
static float fish_len_m(int sp, float lb) {
    (void)sp;
    return 0.35f + 0.11f * f_sqrt(lb);
}

static void render_pov(void) {
    g_hz = 94 + (int)(tsin(G.t * 1.25f) * 1.5f);
    g_bow_dy = tsin(G.t * 1.25f + 0.7f) * 2.0f;
    draw_sky(g_hz, G.spot_x, 88);
    /* islands on the horizon */
    uint16_t ic = lerp565(RGB(74, 30, 92), RGB(18, 8, 40), G.dusk);
    draw_island(24, g_hz, 30, 9 + (int)(G.seed & 3u), ic);
    draw_island(184, g_hz, 22, 6 + (int)((G.seed >> 2) & 3u), ic);
    render_pov_water();

    int st = G.state;
    /* approaching fish shadow during wait */
    if ((st == ST_POV_WAIT || st == ST_POV_BITE) && G.cand >= 0 && G.approach > 0.05f) {
        fish_t *f = &G.fish[G.cand];
        float a = G.approach;
        float sz = G.bob_z + (1.0f - a) * 9.0f * tcos(G.shadow_ang);
        float slx = G.bob_lx + (1.0f - a) * 7.0f * tsin(G.shadow_ang) + tsin(G.t * 1.7f) * 0.3f * (1.0f - a);
        float L = fish_len_m(f->sp, f->weight) * pov_s(sz);
        int sx = pov_x(slx, sz), sy = pov_y(sz) + 2;
        draw_ellipse_a(sx, sy, (int)(L * 0.5f) + 1, (int)(L * 0.12f) + 1, RGB(6, 14, 40), (uint32_t)(3.0f + a * 6.0f));
    }

    /* bobber / fish */
    int tx = 0, ty = 0;
    if (st == ST_POV_FLY) {
        float p = f_clamp(G.fly_t / G.fly_dur, 0.0f, 1.0f);
        float z = f_lerp(3.0f, G.cast_z, p);
        float lx = f_lerp(0.8f, G.cast_lx, p);
        float hgt = 4.0f * p * (1.0f - p) * (1.2f + G.cast_z * 0.07f);
        tx = pov_x(lx, z);
        ty = pov_y(z) - (int)(hgt * pov_s(z));
        draw_disc(tx, ty, 1, RGB(255, 60, 60));
        draw_line_to(tx, ty, 6.0f);
    } else if (st == ST_POV_WAIT || st == ST_POV_BITE) {
        float s = pov_s(G.bob_z);
        tx = pov_x(G.bob_lx, G.bob_z);
        ty = pov_y(G.bob_z) + (int)(tsin(G.t * 2.6f) * 0.8f) + (int)(G.bob_dip * s * 0.12f);
        int r = i_clamp((int)(s * 0.08f), 1, 5);
        draw_ripples(tx, ty + 1, s * 0.5f * (1.0f + G.bob_dip * 0.5f), G.t);
        draw_line_to(tx, ty - r, 10.0f + (st == ST_POV_BITE ? -6.0f : 0.0f));
        if (G.bob_dip < 1.6f) {
            for (int dy = -r; dy <= r; dy++) {
                int yy = ty + dy;
                int w = 0;
                while ((w + 1) * (w + 1) + dy * dy <= r * r + r) w++;
                hline(tx - w, tx + w, yy, dy < 0 ? RGB(240, 50, 60) : RGB(250, 250, 250));
            }
            vline(tx, ty - r - 2, ty - r, RGB(255, 236, 120));
            px(tx - r / 2, ty - r / 2, RGB(255, 180, 180));
        }
        hline_a(tx - r - 1, tx + r + 1, ty + 1, RGB(10, 40, 70), 8u);
    } else if (st == ST_POV_FIGHT) {
        fish_t *f = &G.fish[G.hooked];
        float z = fight_z();
        float s = pov_s(z);
        tx = pov_x(G.fx, z);
        ty = pov_y(z);
        float L = f_min(fish_len_m(f->sp, f->weight) * s, 120.0f);
        if (G.leap_t > 0.0f) {
            /* leaping out of the water! */
            float p = 1.0f - G.leap_t / 1.1f;
            float hgt = 4.0f * p * (1.0f - p) * (0.6f + fish_len_m(f->sp, f->weight) * 0.45f);
            int fy = ty - (int)(hgt * s);
            draw_ellipse_a(tx, ty + 1, (int)(L * 0.5f), (int)(L * 0.12f) + 1, RGB(255, 255, 255), 6u);
            draw_fish(tx, fy, f->sp, G.fvx >= 0.0f, L, G.t * 20.0f, 0);
            for (int k = 0; k < 6; k++) {
                int dx = (int)(tsin((float)k * 1.7f + G.t * 3.0f) * L * 0.4f);
                px(tx + dx, fy + (int)(L * 0.15f) + (int)(p * 10.0f) + k, RGB(220, 245, 255));
            }
            draw_line_to(tx, fy, 0.0f);
        } else {
            if (G.line_m < 16.0f) draw_fish(tx, ty + 3 + (int)(L * 0.12f), f->sp, G.fvx >= 0.0f, L, G.t * 16.0f, 3);
            /* thrashing foam */
            int n = 8 + (int)(G.tension * 0.12f) + (G.surging ? 16 : 0) + (G.thrash_t > 0.0f ? 10 : 0);
            for (int k = 0; k < n; k++) {
                uint32_t h = hash32((uint32_t)k * 977u + (G.frame >> 1));
                int ox = ((int)(h & 63u) - 32) * (int)(L * 0.7f + 6.0f) / 64;
                int oy = -(int)((h >> 6) & 7u) * (G.surging ? 2 : 1) / 2;
                uint16_t fc = (h & 256u) ? RGB(255, 255, 255) : RGB(190, 230, 250);
                px(tx + ox, ty + oy, fc);
                if (h & 512u) px(tx + ox + 1, ty + oy, fc);
            }
            draw_ripples(tx, ty + 1, L * 0.6f + 4.0f, G.t * 2.0f);
            /* V wake */
            int wd = G.fvx >= 0.0f ? -1 : 1;
            for (int k = 2; k < 14; k++) { px_a(tx + wd * k * 2, ty + k / 3, RGB(230, 250, 255), 7u); px_a(tx + wd * k * 2, ty - k / 4, RGB(230, 250, 255), 5u); }
            draw_line_to(tx, ty, 0.0f);
        }
    }

    draw_bow();

    /* rod pose */
    float rest_x = 150.0f, rest_y = 112.0f + g_bow_dy;
    float rx = rest_x, ry = rest_y, bx = 0.0f, byy = 0.0f;
    if (st == ST_POV_READY) {
        float w = f_smooth(G.windup);
        rx = f_lerp(rest_x, 200.0f, w); ry = f_lerp(rest_y, 34.0f, w);
        if (G.whip_t > 0.0f) { float p = G.whip_t / 0.18f; rx = f_lerp(128.0f, 200.0f, p); ry = f_lerp(150.0f, 34.0f, p); }
    } else if (st == ST_POV_FLY) {
        float p = f_clamp(G.fly_t / 0.25f, 0.0f, 1.0f);
        rx = f_lerp(124.0f, rest_x, p); ry = f_lerp(156.0f, rest_y, f_smooth(p));
    } else if (st == ST_POV_FIGHT || st == ST_POV_BITE) {
        float b = G.rod_bend;
        float dx = (float)(tx - (int)rest_x);
        bx = f_clamp(dx * 0.35f * b, -38.0f, 30.0f);
        byy = b * 58.0f;
        if (G.surging) byy += tsin(G.t * 40.0f) * 2.0f;
    } else if (st == ST_POV_WAIT) {
        byy = (G.bob_dip > 0.2f) ? 4.0f : 0.0f;
    }
    draw_rod(rx, ry, bx, byy);
    if (st == ST_POV_READY && G.windup > 0.05f) {
        /* line dangling from the raised tip */
        draw_line_a(g_tip_x, g_tip_y, g_tip_x - 2, g_tip_y + 14, RGB(236, 240, 250), 10u);
        draw_disc(g_tip_x - 2, g_tip_y + 15, 1, RGB(255, 60, 60));
    }
    draw_parts(0.0f, 1);
}

/* =========================================================================
 *  HUD, PROMPTS, CARDS & MENUS
 * ========================================================================= */
#define C_GOLD   RGB(255, 214, 80)
#define C_CREAM  RGB(255, 246, 200)
#define C_INK    RGB(16, 12, 34)
#define C_NAVY   RGB(10, 20, 48)
#define C_RED    RGB(255, 80, 80)
#define C_GREEN  RGB(110, 240, 140)
#define C_CYAN   RGB(120, 230, 255)
#define C_PURP   RGB(190, 110, 255)

static void prompt_box(int y, const char *l1, const char *l2, int icon) {
    int w = text_w(l1, 1);
    if (l2) w = i_max(w, text_w(l2, 1));
    w += (icon >= 0) ? 34 : 16;
    int h = l2 ? 24 : 15;
    int x = (FB_W - w) / 2;
    draw_panel(x, y, w, h, C_NAVY, C_GOLD, RGB(120, 100, 40), 12u);
    int tx = x + (icon >= 0 ? 26 : 8);
    draw_text(tx, y + 4, l1, C_CREAM, C_INK, 1);
    if (l2) draw_text(tx, y + 13, l2, C_GOLD, C_INK, 1);
    if (icon >= 0) draw_crown_icon(x + 6, y + h / 2, icon, G.t);
}

static void draw_bar_h(int x, int y, int w, int h, float v, uint16_t fg, uint16_t bg) {
    fill_rect(x, y, w, h, C_INK);
    fill_rect(x + 1, y + 1, w - 2, h - 2, bg);
    int fw = (int)((float)(w - 2) * f_clamp(v, 0.0f, 1.0f));
    fill_rect(x + 1, y + 1, fw, h - 2, fg);
    if (fw > 1) hline(x + 1, x + fw, y + 1, add565(fg, RGB(60, 60, 60)));
}

static void draw_toast(void) {
    if (G.toast_t <= 0.0f) return;
    int w = text_w(G.toast, 1) + 14;
    int y = 22 - (G.toast_t < 0.25f ? (int)((0.25f - G.toast_t) * 60.0f) : 0);
    draw_panel((FB_W - w) / 2, y, w, 14, C_NAVY, G.toast_col, RGB(80, 80, 120), 13u);
    draw_text_cx(FB_W / 2, y + 4, G.toast, G.toast_col, C_INK, 1);
}

static void hud_side(void) {
    char buf[40];
    if (G.demo) { /* tutorial caption owns the top of the screen */
        int sp = spot_at(G.boat_x);
        if (f_abs(G.boat_vx) > 0.6f || !sp) return;
        prompt_box(226, "? MYSTERY TRENCH", "CLICK CROWN TO FISH HERE", 2);
        return;
    }
    /* top bar: bag + sun-clock */
    draw_panel(3, 2, FB_W - 6, 20, C_NAVY, RGB(120, 160, 220), RGB(40, 60, 100), 10u);
    char *p = buf, *e = buf + 39;
    p = fmt_s(p, e, "BAG "); p = fmt_i(p, e, G.bag_n); p = fmt_s(p, e, "  "); p = fmt_f1(p, e, G.bag_lb); p = fmt_s(p, e, "LB"); *p = 0;
    draw_text(8, 5, buf, C_CREAM, C_INK, 1);
    /* sun clock */
    int cx = 198, cy = 9;
    for (int a = 0; a < 12; a++) { float an = PI_F + (float)a * (PI_F / 11.0f); px(cx + (int)(tcos(an) * 7.0f), cy + 2 + (int)(tsin(an) * 5.0f), RGB(90, 100, 140)); }
    float an = PI_F + f_clamp(G.dusk, 0.0f, 1.0f) * PI_F;
    draw_disc(cx + (int)(tcos(an) * 7.0f), cy + 2 + (int)(tsin(an) * 5.0f), 2, G.dusk < 0.85f ? RGB(255, 190, 70) : RGB(230, 230, 255));
    /* minimap */
    int mx0 = 8, mx1 = FB_W - 9, my = 16;
    hline(mx0, mx1, my, RGB(70, 110, 170));
    float sc = (float)(mx1 - mx0) / WORLD_W;
    px(mx0 + (int)(PORT_X * sc), my - 1, C_CREAM); px(mx0 + (int)(PORT_X * sc), my - 2, C_CREAM);
    for (int k = 0; k < MAX_SPOTS; k++) {
        int x = mx0 + (int)(G.spots[k].x * sc);
        uint16_t c = ((G.frame >> 4) & 1u) ? C_GOLD : C_PURP;
        px(x, my - 1, c); px(x, my - 2, c); px(x - 1, my - 2, c); px(x + 1, my - 2, c);
    }
    int bxm = mx0 + (int)(G.boat_x * sc);
    px(bxm, my - 1, C_RED); px(bxm - 1, my - 2, C_RED); px(bxm, my - 2, C_RED); px(bxm + 1, my - 2, C_RED);
    px(bxm, my + 1, C_RED);

    /* location strip */
    int sp = spot_at(G.boat_x);
    float dep = seabed_at(G.boat_x);
    if (G.boat_x < PORT_X + 60.0f) {
        prompt_box(226, "AT THE DOCK: CLICK = MENU", "TURN CROWN TO SAIL OUT", 0);
        return;
    }
    p = buf;
    p = fmt_s(p, e, sp ? "MYSTERY TRENCH" : BIOME_NAME[biome_at(G.boat_x)]);
    p = fmt_s(p, e, "  "); p = fmt_i(p, e, (int32_t)(dep + 0.5f)); p = fmt_s(p, e, "M"); *p = 0;
    if (sp) {
        int pul = (int)((G.frame >> 3) & 1u);
        draw_text_ocx(FB_W / 2, 30, "? MYSTERY SPOT ?", pul ? C_GOLD : RGB(255, 250, 220), RGB(60, 0, 90), 1);
        draw_text_ocx(FB_W / 2, 40, "SHY FISH - HUGE TROPHIES", C_PURP, C_INK, 1);
    }
    if (f_abs(G.boat_vx) > 0.6f) prompt_box(228, buf, NULL, G.boat_vx > 0.0f ? 0 : 1);
    else prompt_box(226, buf, "CLICK CROWN TO FISH HERE", 2);
}

static void draw_sonar(void) {
    int x = 3, y = 30, w = 24, h = 132;
    draw_panel(x, y, w, h, RGB(4, 16, 30), RGB(60, 200, 160), RGB(20, 60, 60), 13u);
    draw_text(x + 3, y + 3, "SON", RGB(90, 240, 190), 0u, 1);
    int top = y + 13, bot = y + h - 4;
    float D = G.spot_depth;
    float sc = (float)(bot - top) / (D + 2.0f);
    /* sweep line */
    int sw = top + (int)(f_frac(G.t * 0.45f) * (float)(bot - top));
    hline_a(x + 2, x + w - 3, sw, RGB(60, 255, 180), 6u);
    /* seabed */
    int by = top + (int)(D * sc);
    for (int yy = by; yy < bot; yy++) hline(x + 2, x + w - 3, yy, (yy == by) ? RGB(220, 190, 120) : RGB(90, 70, 50));
    for (int yy = top; yy < by; yy += 10) px(x + 2, yy, RGB(40, 120, 100));
    /* fish blips in the pool */
    for (int i = 0; i < MAX_FISH; i++) {
        fish_t *f = &G.fish[i];
        if (!f->alive || f_abs(f->x - G.spot_x) > 70.0f || f->avoid_t > 0.0f || f->d > D + 0.5f) continue;
        int fy = i_min(top + (int)(f->d * sc), by - 2);
        int fx = x + 5 + (int)(hash32((uint32_t)i) % (uint32_t)(w - 12)) + (int)(tsin(G.t + (float)i) * 2.0f);
        const species_t *s = &SPECIES[f->sp];
        uint16_t c = f->spot ? C_PURP : RGB(120, 255, 200);
        if (i == G.cand && (G.frame & 8u)) c = C_GOLD;
        int sz = 1 + s->tier / 2;
        fill_rect(fx - sz, fy, sz * 2 + 1, sz > 1 ? 2 : 1, c);
    }
    /* lure marker */
    if (G.state == ST_POV_WAIT || G.state == ST_POV_BITE) {
        int ly = top + (int)(G.lure_d * sc);
        vline(x + w / 2, top, ly, RGB(200, 200, 210));
        hline(x + 2, x + 5, ly, C_GOLD); px(x + 2, ly - 1, C_GOLD); px(x + 2, ly + 1, C_GOLD);
        char buf[8]; char *p = buf; p = fmt_i(p, buf + 7, (int32_t)(G.lure_d + 0.5f)); p = fmt_s(p, buf + 7, "M"); *p = 0;
        draw_text_o(x + 1, y + h + 3, buf, C_GOLD, C_INK, 1);
    }
}

static void draw_power_meter(void) {
    int x = 196, y = 34, w = 16, h = 130;
    draw_panel(x, y, w, h, C_NAVY, C_GOLD, RGB(90, 70, 30), 13u);
    int top = y + 4, bot = y + h - 4;
    int fy = bot - (int)(f_clamp(G.power, 0.0f, 1.0f) * (float)(bot - top));
    for (int yy = top; yy < bot; yy++) {
        float v = 1.0f - (float)(yy - top) / (float)(bot - top);
        uint16_t c = lerp565(C_GREEN, C_RED, v);
        hline(x + 4, x + w - 5, yy, yy >= fy ? c : dark565(c, 11u));
    }
    hline(x + 2, x + w - 3, fy, C_CREAM);
    draw_text(x + 3, y + h + 3, "P", C_GOLD, C_INK, 1);
}
static void draw_tension_meter(void) {
    int x = 196, y = 34, w = 16, h = 130;
    draw_panel(x, y, w, h, C_NAVY, RGB(200, 200, 220), RGB(60, 60, 90), 13u);
    int top = y + 4, bot = y + h - 4;
    for (int yy = top; yy < bot; yy++) {
        float v = 1.0f - (float)(yy - top) / (float)(bot - top);
        uint16_t c = (v > 0.9f) ? RGB(150, 30, 40) : (v > 0.75f ? RGB(150, 110, 20) : (v > 0.3f ? RGB(30, 110, 60) : RGB(30, 60, 110)));
        hline(x + 3, x + w - 4, yy, c);
    }
    int fy = bot - (int)(f_clamp(G.tension / 100.0f, 0.0f, 1.0f) * (float)(bot - top));
    for (int yy = fy; yy < bot; yy++) {
        float v = 1.0f - (float)(yy - top) / (float)(bot - top);
        uint16_t c = (v > 0.9f) ? C_RED : (v > 0.75f ? RGB(255, 210, 60) : (v > 0.3f ? C_GREEN : RGB(90, 160, 255)));
        hline(x + 4, x + w - 5, yy, c);
    }
    hline(x + 2, x + w - 3, fy, C_CREAM);
    draw_text(x + 3, y + h + 3, "T", C_CREAM, C_INK, 1);
}

static void hud_pov(void) {
    char buf[40]; char *p, *e = buf + 39;
    int st = G.state;
    /* spot header */
    p = buf;
    p = fmt_s(p, e, G.spot_myst ? "? MYSTERY TRENCH" : BIOME_NAME[G.spot_biome]);
    p = fmt_s(p, e, "  "); p = fmt_i(p, e, (int32_t)(G.spot_depth + 0.5f)); p = fmt_s(p, e, "M"); *p = 0;
    draw_panel(30, 3, FB_W - 60, 14, C_NAVY, G.spot_myst ? C_PURP : RGB(120, 160, 220), RGB(40, 60, 100), 11u);
    draw_text_cx(FB_W / 2, 7, buf, G.spot_myst ? C_GOLD : C_CREAM, C_INK, 1);

    if (st != ST_POV_FIGHT) draw_sonar();

    if (st == ST_POV_READY) {
        draw_power_meter();
        prompt_box(150, "SPIN CROWN TO CAST", "CLICK = BACK TO SAILING", 3);
    } else if (st == ST_POV_WAIT) {
        if (G.nibbles > 0 && G.nibble_t > 0.0f && G.nibble_t < 0.4f) draw_text_ocx(pov_x(G.bob_lx, G.bob_z), pov_y(G.bob_z) - 22, "NIBBLE...", C_CREAM, C_INK, 1);
        if (G.st_t < 3.0f) prompt_box(166, "TURN CROWN: LURE DEPTH", "WAIT FOR A BITE...", 3);
        else if (G.wait_t > 16.0f && G.cand < 0) prompt_box(166, "NO TAKERS AT THIS DEPTH", "TRY DEEPER - CLICK = MOVE", 1);
    } else if (st == ST_POV_BITE) {
        int bx = pov_x(G.bob_lx, G.bob_z), by = pov_y(G.bob_z);
        int jx = (int)(tsin(G.t * 50.0f) * 2.0f);
        draw_panel(bx - 12 + jx, by - 46, 24, 30, RGB(140, 20, 20), C_CREAM, RGB(255, 140, 140), 15u);
        draw_text(bx - 5 + jx, by - 42, "!", C_CREAM, C_INK, 4);
        prompt_box(166, "BITE! CLICK TO HOOK!", NULL, 2);
    } else if (st == ST_POV_FIGHT) {
        draw_tension_meter();
        fish_t *f = &G.fish[G.hooked];
        const species_t *s = &SPECIES[f->sp];
        /* line + fish energy */
        p = buf; p = fmt_s(p, e, "LINE "); p = fmt_f1(p, e, G.line_m); p = fmt_s(p, e, "M"); *p = 0;
        draw_text_o(8, 22, buf, C_CREAM, C_INK, 1);
        draw_text_o(8, 32, (G.species_mask >> f->sp) & 1u ? s->name : "???", s->tier >= 3 ? C_GOLD : C_CYAN, C_INK, 1);
        draw_bar_h(8, 42, 70, 6, G.stamina, RGB(255, 150, 60), RGB(50, 30, 30));
        if (G.surging) {
            int on = (int)((G.frame >> 2) & 1u);
            draw_text_ocx(FB_W / 2, 52, "GIVE LINE!", on ? C_RED : C_CREAM, C_INK, 2);
            prompt_box(166, "SURGE! TURN CROWN BACK", "CCW = GIVE LINE", 1);
        } else if (G.leap_t > 0.0f) {
            draw_text_ocx(FB_W / 2, 62, G.leap_bonus ? "NICE BOW!" : "IT'S JUMPING! CLICK!", G.leap_bonus ? C_GREEN : C_GOLD, C_INK, G.leap_bonus ? 2 : 1);
        } else if (G.haul_ready) {
            int on = (int)((G.frame >> 3) & 1u);
            prompt_box(166, on ? "CLICK TO HAUL IT IN!" : "CLICK TO HAUL IT IN", NULL, 2);
        } else if (G.slack_t > 1.0f) {
            draw_text_ocx(FB_W / 2, 52, "SLACK LINE!", RGB(120, 180, 255), C_INK, 2);
            prompt_box(166, "REEL IN - TURN CROWN", NULL, 0);
        } else if (G.thrash_t > 0.0f) {
            draw_text_ocx(FB_W / 2, 52, "IT'S THRASHING...", C_GOLD, C_INK, 1);
        } else if (G.st_t < 3.5f) {
            prompt_box(166, "TURN CROWN CW TO REEL", "EASE OFF WHEN IT SURGES", 0);
        }
    }
}

/* sunburst rays behind a trophy */
static void draw_sunburst(int cx, int cy, int r, uint16_t c, float t) {
    for (int a = 0; a < 16; a++) {
        float an = t * 0.4f + (float)a * (TAU_F / 16.0f);
        for (int k = 8; k < r; k += 1) {
            float w = 0.09f;
            for (int s = -1; s <= 1; s++) {
                float aa = an + (float)s * w * 0.5f;
                px_a(cx + (int)(tcos(aa) * (float)k), cy + (int)(tsin(aa) * (float)k * 0.8f), c, (uint32_t)(7 - k * 7 / r));
            }
        }
    }
}

static void draw_stars_rating(int cx, int y, int n) {
    int w = n * 10 - 2;
    for (int i = 0; i < n; i++) draw_text_o(cx - w / 2 + i * 10, y, "#", C_GOLD, C_INK, 1);
}

static void render_catch_card(void) {
    fill_rect_a(0, 0, FB_W, FB_H, C_INK, 8u);
    const species_t *s = &SPECIES[G.res_sp];
    int y0 = 28;
    float pop = f_smooth(G.st_t * 3.0f);
    int h = (int)(196.0f * pop);
    draw_panel(10, y0 + (196 - h) / 2, FB_W - 20, h, RGB(16, 22, 56), C_GOLD, RGB(140, 110, 40), 15u);
    if (pop < 0.95f) return;
    static const char TITLES[4][16] = { "NICE CATCH!", "GREAT CATCH!", "TROPHY FISH!", "LEGENDARY!!" };
    uint16_t tc = (s->tier >= 3) ? (((G.frame >> 3) & 1u) ? C_GOLD : RGB(255, 140, 60)) : C_CREAM;
    draw_text_ocx(FB_W / 2, y0 + 8, TITLES[s->tier], tc, C_INK, 2);
    draw_sunburst(FB_W / 2, y0 + 72, 70, s->tier >= 2 ? RGB(255, 200, 80) : RGB(140, 200, 255), G.t);
    float L = 64.0f + 20.0f * (float)s->tier;
    if (s->shape == SH_MARLIN) L -= 14.0f;
    if (s->hratio > 0.8f) L *= 0.75f;
    int bob = (int)(tsin(G.t * 3.0f) * 3.0f);
    draw_fish(FB_W / 2 - (s->shape == SH_MARLIN ? 12 : 4), y0 + 78 + bob, G.res_sp, 1, L, G.t * 8.0f, 0);
    if (((G.frame >> 2) & 7u) == 0u) spawn_part((float)(FB_W / 2) + rng_range(-60.0f, 60.0f), (float)(y0 + 72) + rng_range(-30.0f, 30.0f), 0.0f, -0.2f, C_GOLD, 24, 1);
    draw_parts(0.0f, 1);
    draw_text_ocx(FB_W / 2, y0 + 118, s->name, C_CYAN, C_INK, 1);
    char buf[24];
    float shown = f_min(G.res_lb, G.res_lb * f_smooth(G.count_up));
    fmt_weight(buf, 24, shown);
    draw_text_ocx(FB_W / 2, y0 + 130, buf, C_CREAM, C_INK, 2);
    draw_stars_rating(FB_W / 2, y0 + 150, s->tier + 1);
    int ly = y0 + 162;
    if (G.res_new) { draw_text_ocx(FB_W / 2, ly, "NEW SPECIES LOGGED!", C_GREEN, C_INK, 1); ly += 10; }
    if (G.res_record && ((G.frame >> 3) & 1u)) { draw_text_ocx(FB_W / 2, ly, "* NEW RECORD! *", C_GOLD, C_INK, 1); ly += 10; }
    else if (G.res_record) ly += 10;
    if (G.res_myst) { draw_text_ocx(FB_W / 2, ly, "? MYSTERY BONUS ?", C_PURP, C_INK, 1); }
    if (G.st_t > 1.2f) prompt_box(232, "CLICK TO CONTINUE", NULL, 2);
}

static void render_escape_card(void) {
    fill_rect_a(0, 0, FB_W, FB_H, C_INK, 6u);
    static const char T[4][18] = { "LINE SNAPPED!", "HOOK THROWN!", "MISSED IT!", "SPOOKED IT!" };
    static const char TIP1[4][26] = { "TURN CCW WHEN THE", "DON'T LET THE LINE", "CLICK THE MOMENT", "WAIT FOR THE REAL" };
    static const char TIP2[4][26] = { "WATCH BUZZES HARD", "GO SLACK - REEL IN", "THE BOBBER DIVES", "BITE - NOT NIBBLES" };
    int r = G.res_reason & 3;
    draw_panel(18, 70, FB_W - 36, 96, RGB(40, 10, 24), C_RED, RGB(140, 50, 60), 15u);
    int jx = (G.st_t < 0.4f) ? (int)(tsin(G.t * 60.0f) * 3.0f) : 0;
    draw_text_ocx(FB_W / 2 + jx, 82, T[r], C_RED, C_INK, 2);
    draw_text_ocx(FB_W / 2, 108, "TIP:", C_GOLD, C_INK, 1);
    draw_text_ocx(FB_W / 2, 120, TIP1[r], C_CREAM, C_INK, 1);
    draw_text_ocx(FB_W / 2, 130, TIP2[r], C_CREAM, C_INK, 1);
    if (G.st_t > 0.8f) prompt_box(176, "CLICK TO SAIL ON", NULL, 2);
}

static void render_records(void) {
    update_palettes();
    for (int y = 0; y < FB_H; y++) {
        float lv = (float)y / (float)FB_H * 5.0f;
        uint16_t *row = &g_fb[y * FB_W];
        for (int x = 0; x < FB_W; x++) row[x] = ramp_px(SEA_SIDE, lv + 2.0f, x, y);
    }
    draw_text_ocx(FB_W / 2, 8, "FISHING LOG", C_GOLD, C_INK, 2);
    char buf[40]; char *p, *e = buf + 39;
    for (int s = 0; s < NSP; s++) {
        int y = 30 + s * 19;
        int got = (int)((G.species_mask >> s) & 1u);
        draw_panel(6, y, FB_W - 12, 17, C_NAVY, got ? RGB(90, 140, 200) : RGB(60, 60, 90), RGB(30, 40, 70), 12u);
        draw_fish(24, y + 8, s, 1, SPECIES[s].hratio > 0.8f ? 14.0f : 20.0f, G.t * 6.0f + (float)s, got ? 0 : 1);
        draw_text(42, y + 5, got ? SPECIES[s].name : "?????", got ? (SPECIES[s].tier >= 3 ? C_GOLD : C_CREAM) : RGB(120, 120, 150), C_INK, 1);
        if (got) { fmt_weight(buf, 24, G.best_lb[s]); draw_text(FB_W - 12 - text_w(buf, 1), y + 5, buf, C_CYAN, C_INK, 1); }
    }
    p = buf; p = fmt_s(p, e, "CAUGHT "); p = fmt_i(p, e, (int32_t)G.total_caught);
    p = fmt_s(p, e, "  VOYAGES "); p = fmt_i(p, e, (int32_t)G.voyages); *p = 0;
    draw_text_ocx(FB_W / 2, 224, buf, C_CREAM, C_INK, 1);
    p = buf; p = fmt_s(p, e, "BEST HAUL "); p = fmt_f1(p, e, G.best_voyage); p = fmt_s(p, e, " LB"); *p = 0;
    draw_text_ocx(FB_W / 2, 234, buf, C_GOLD, C_INK, 1);
    draw_text_ocx(FB_W / 2, 246, "CLICK TO RETURN", RGB(150, 160, 200), C_INK, 1);
}

static void render_voyage_end(void) {
    fill_rect_a(0, 0, FB_W, FB_H, C_INK, 9u);
    draw_panel(14, 46, FB_W - 28, 150, RGB(12, 14, 44), C_GOLD, RGB(80, 70, 40), 15u);
    draw_text_ocx(FB_W / 2, 56, "NIGHTFALL", C_GOLD, C_INK, 2);
    draw_text_ocx(FB_W / 2, 76, "VOYAGE COMPLETE", C_CREAM, C_INK, 1);
    char buf[40]; char *p, *e = buf + 39;
    p = buf; p = fmt_s(p, e, "FISH CAUGHT  "); p = fmt_i(p, e, G.bag_n); *p = 0;
    draw_text_ocx(FB_W / 2, 98, buf, C_CREAM, C_INK, 1);
    p = buf; p = fmt_s(p, e, "TOTAL  "); p = fmt_f1(p, e, G.bag_lb); p = fmt_s(p, e, " LB"); *p = 0;
    draw_text_ocx(FB_W / 2, 112, buf, C_CYAN, C_INK, 2);
    p = buf; p = fmt_s(p, e, "BIGGEST  "); p = fmt_f1(p, e, G.bag_best); p = fmt_s(p, e, " LB"); *p = 0;
    draw_text_ocx(FB_W / 2, 134, buf, C_CREAM, C_INK, 1);
    if (G.bag_lb >= G.best_voyage && G.bag_lb > 0.0f) draw_text_ocx(FB_W / 2, 150, "* BEST VOYAGE EVER *", ((G.frame >> 3) & 1u) ? C_GOLD : C_CREAM, C_INK, 1);
    if (G.st_t > 1.0f) prompt_box(172, "CLICK FOR A NEW VOYAGE", NULL, 2);
}

/* settings / pause overlay */
enum { MI_MUSIC = 0, MI_SFX, MI_VOL, MI_CROWN, MI_HAPTIC, MI_END, MI_BACK };
static int menu_count(void) { return G.menu_from_title ? 6 : 7; }
static int menu_item(int i) {
    if (G.menu_from_title) return (i < 4) ? i : (i == 4 ? MI_HAPTIC : MI_BACK);
    return i;
}
static void draw_level_bar(int x, int y, int n, int v) {
    for (int k = 0; k < n; k++) {
        int on = (k < v);
        int bw = (n > 5) ? 8 : 16;
        fill_rect(x + k * (bw + 3), y + 5 - k / 2, bw, 3 + k / 2, on ? lerp565(C_GREEN, C_GOLD, (float)k / (float)(n - 1)) : RGB(50, 54, 80));
    }
}
static void render_menu(void) {
    fill_rect_a(0, 0, FB_W, FB_H, C_INK, 9u);
    int n = menu_count();
    int h = 30 + n * 18;
    int y0 = (FB_H - h) / 2 - 4;
    draw_panel(14, y0, FB_W - 28, h, RGB(14, 22, 58), C_GOLD, RGB(120, 100, 40), 15u);
    draw_text_ocx(FB_W / 2, y0 + 7, G.menu_from_title ? "SETTINGS" : "PAUSED", C_GOLD, C_INK, 1);
    char buf[32]; char *p, *e = buf + 31;
    for (int i = 0; i < n; i++) {
        int y = y0 + 22 + i * 18;
        int sel = (i == G.menu_sel);
        int id = menu_item(i);
        if (sel) draw_panel(20, y - 3, FB_W - 40, 15, G.menu_edit ? RGB(90, 40, 20) : RGB(40, 60, 120), C_CREAM, RGB(100, 120, 170), 14u);
        p = buf;
        switch (id) {
        case MI_MUSIC:  p = fmt_s(p, e, "MUSIC       "); p = fmt_s(p, e, g_set.bgm_on ? "ON" : "OFF"); break;
        case MI_SFX:    p = fmt_s(p, e, "SFX         "); p = fmt_s(p, e, g_set.sfx_on ? "ON" : "OFF"); break;
        case MI_VOL:    p = fmt_s(p, e, "VOL"); break;
        case MI_CROWN:  p = fmt_s(p, e, "CROWN"); break;
        case MI_HAPTIC: p = fmt_s(p, e, "HAPTICS     "); p = fmt_s(p, e, g_set.hap_on ? "ON" : "OFF"); break;
        case MI_END:    p = fmt_s(p, e, "END VOYAGE"); break;
        default:        p = fmt_s(p, e, G.menu_from_title ? "BACK" : "RESUME"); break;
        }
        *p = 0;
        draw_text(28, y + 1, buf, sel ? C_CREAM : RGB(170, 180, 210), C_INK, 1);
        if (id == MI_VOL || id == MI_CROWN) {
            int v = (id == MI_VOL) ? g_set.vol : g_set.crown;
            draw_level_bar(66, y, id == MI_VOL ? 10 : 5, v);
            p = fmt_i(buf, buf + 4, v); *p = 0;
            draw_text(184 - (v >= 10 ? 6 : 0), y + 1, buf, C_GOLD, C_INK, 1);
        }
    }
    draw_text_ocx(FB_W / 2, y0 + h + 5, G.menu_edit ? "TURN = ADJUST  CLICK = OK" : "TURN = MOVE  CLICK = SELECT", RGB(170, 180, 210), C_INK, 1);
}

/* ------------------------------------------------------------- title -- */
static const char TITLE_ITEMS[4][14] = { "SET SAIL", "HOW TO PLAY", "SETTINGS", "FISHING LOG" };

static void render_title(void) {
    uint32_t out = 0u, i = 0u;
    const uint32_t max_px = (uint32_t)(FB_W * FB_H);
    while (i < SR_SPLASH_RLE_LEN && out < max_px) {
        uint8_t b = SR_SPLASH_RLE[i++];
        if (b >= 128u) {
            uint32_t run = (uint32_t)(b - 128u) + 2u;
            uint16_t col = SR_SPLASH_PAL[SR_SPLASH_RLE[i++] & 127u];
            if (out + run > max_px) run = max_px - out;
            while (run--) g_fb[out++] = col;
        } else g_fb[out++] = SR_SPLASH_PAL[b];
    }
    uint32_t fr = G.frame;
    /* logo shine sweep every ~4 s */
    int sweep = (int)((fr % 240u) * 3u) - 60;
    if (sweep > -20 && sweep < 260) {
        for (int y = 4; y < 46; y++) {
            int x0 = sweep - y / 2;
            for (int x = x0; x < x0 + 9; x++) {
                if ((uint32_t)x >= FB_W) continue;
                uint16_t *pp = &g_fb[y * FB_W + x];
                if (luma565(*pp) > 150u) *pp = blend565(*pp, RGB(255, 255, 255), (uint32_t)(12 - i_abs(x - x0 - 4) * 2));
            }
        }
    }
    /* shimmering sun reflection on the lagoon */
    for (int y = 104; y < 118; y++) {
        int w = 6 + (y - 104) * 2;
        for (int x = 108 - w; x <= 108 + w; x++) {
            uint32_t h = hash32((uint32_t)(x * 31 + y * 977) + (fr >> 2));
            if ((h & 31u) == 0u) px(x, y, (h & 64u) ? RGB(255, 255, 230) : RGB(255, 220, 140));
        }
    }
    /* gulls */
    for (int g = 0; g < 2; g++) {
        int gx = (int)G.gulls[g].x, gy = 52 + g * 11;
        int wing = (((fr + G.gulls[g].phase) >> 3) & 1u) ? -2 : 1;
        uint16_t gc = RGB(46, 20, 56);
        px(gx, gy, gc); px(gx - 1, gy + (wing >> 1), gc); px(gx - 2, gy + wing, gc);
        px(gx + 1, gy + (wing >> 1), gc); px(gx + 2, gy + wing, gc);
    }
    /* water sparkles */
    static const int16_t SPX[12] = { 108, 122, 94, 146, 134, 30, 152, 86, 60, 176, 196, 40 };
    static const int16_t SPY[12] = { 104, 112, 118, 152, 166, 140, 184, 178, 130, 132, 170, 160 };
    for (int k = 0; k < 12; k++) {
        uint32_t ph = (fr + (uint32_t)k * 11u) & 31u;
        if (ph < 10u) {
            int sx = SPX[k], sy = SPY[k];
            uint16_t sc = (ph < 5u) ? RGB(255, 255, 224) : RGB(255, 220, 110);
            px(sx, sy, sc);
            if (ph < 6u) { px_a(sx - 1, sy, sc, 10u); px_a(sx + 1, sy, sc, 10u); px_a(sx, sy - 1, sc, 10u); px_a(sx, sy + 1, sc, 10u); }
            if (ph < 3u) { px_a(sx - 2, sy, sc, 6u); px_a(sx + 2, sy, sc, 6u); px_a(sx, sy - 2, sc, 6u); px_a(sx, sy + 2, sc, 6u); }
        }
    }
    /* lantern flicker on the skiff */
    draw_glow(30, 132, 5 + (int)(tsin(G.t * 9.0f) * 1.5f), RGB(90, 60, 10));
    /* rising bubbles in the reef */
    for (int k = 0; k < 6; k++) {
        float yy = 256.0f - f_frac(G.t * 0.25f + (float)k * 0.17f) * 50.0f;
        int bx = 20 + k * 34 + (int)(tsin(G.t * 2.0f + (float)k) * 2.0f);
        px_a(bx, (int)yy, RGB(200, 250, 255), 10u);
    }
    /* menu */
    char buf[40]; char *p, *e = buf + 39;
    if (G.best_voyage > 0.0f) {
        p = buf; p = fmt_s(p, e, "BEST HAUL "); p = fmt_f1(p, e, G.best_voyage); p = fmt_s(p, e, " LB"); *p = 0;
        draw_text_ocx(FB_W / 2, 212, buf, C_CREAM, C_INK, 1);
    }
    int pulse = (int)((fr >> 4) & 1u);
    draw_panel(30, 223, FB_W - 60, 22, RGB(8, 18, 40), C_GOLD, RGB(255, 248, 190), 13u);
    draw_text_cx(FB_W / 2, 229, TITLE_ITEMS[G.title_sel & 3u], pulse ? RGB(255, 246, 168) : C_CREAM, RGB(12, 18, 36), 1);
    draw_text(38, 229, "<", pulse ? C_GOLD : RGB(150, 120, 40), 0u, 1);
    draw_text(FB_W - 44, 229, ">", pulse ? C_GOLD : RGB(150, 120, 40), 0u, 1);
    for (int k = 0; k < 4; k++) px(FB_W / 2 - 9 + k * 6, 241, (k == (int)G.title_sel) ? C_GOLD : RGB(70, 70, 100));
    draw_text_ocx(FB_W / 2, 249, "TURN CROWN - CLICK TO PICK", RGB(160, 200, 230), C_INK, 1);
}

/* tutorial caption for the attract demo */
static const char DEMO_CAP1[8][24] = {
    "1  SAIL", "2  CHOOSE A SPOT", "3  CAST", "4  WAIT FOR A BITE", "5  HOOK IT!", "6  REEL IN", "7  SURGE! GIVE LINE", "8  HAUL IT ABOARD"
};
static const char DEMO_CAP2[8][26] = {
    "TURN THE CROWN", "CLICK THE CROWN", "SPIN THE CROWN FAST", "TURN TO SET LURE DEPTH",
    "CLICK WHEN IT DIVES", "TURN CROWN CLOCKWISE", "TURN BACK - FEEL BUZZ", "CLICK WHEN IT'S CLOSE"
};
static const int8_t DEMO_ICON[8] = { 0, 2, 3, 3, 2, 0, 1, 2 };

static void render_demo_overlay(void) {
    int st = G.state;
    if (st == ST_CATCH || st == ST_ESCAPE) {
        draw_text_ocx(FB_W / 2, 4, "TUTORIAL - CLICK TO EXIT", RGB(255, 200, 200), C_INK, 1);
        return;
    }
    int c = G.demo_cap & 7u;
    int pov = (st >= ST_POV_READY && st <= ST_POV_FIGHT);
    int y = pov ? 208 : 24;
    draw_panel(6, y, FB_W - 12, 38, RGB(60, 10, 30), RGB(255, 120, 120), RGB(140, 60, 70), 14u);
    draw_text(34, y + 5, DEMO_CAP1[c], C_GOLD, C_INK, 1);
    draw_text(34, y + 16, DEMO_CAP2[c], C_CREAM, C_INK, 1);
    draw_text(34, y + 27, "TUTORIAL - CLICK TO EXIT", RGB(230, 150, 160), 0u, 1);
    draw_crown_icon(12, y + 15, DEMO_ICON[c], G.t);
}

#endif /* SR_DRAW_H */
