/*
 * src/rw6_fishing.c — SUNSET REEF v4
 * 16-bit Sega CD / Dave the Diver style fishing adventure for the
 * Redmi Watch 6 (miwear.watch.p65gl, fw 3.200.085, NuttX + LVGL 9 + VG-Lite).
 *
 *  - 216x257 RGB565 software framebuffer, one lv_image scaled 2x (432x514).
 *  - Two perspectives: side-view sailing cross-section and a first-person
 *    over-the-bow fishing view (Mode-7 style sea, foreshortened bending rod).
 *  - Two-track FM/pulse/noise chiptune ("Lantern Waltz" calm loop and the
 *    "Reel 'Em In Breakdown" fight loop) synthesised on the watch, + 9 SFX.
 *  - Crown: sail / spin-cast / lure depth / reel (CW) & give line (CCW).
 *    Crown click: select / hook / haul / confirm.  Power button: quit.
 *  - Multi-level haptics: proximity ticks, size-scaled reel ticks, surge buzz.
 *  - Roguelike voyages: biomes, glowing '?' mystery trenches, 10 species,
 *    persistent records in /data/native/sr.cfg.
 *
 * Build: single translation unit, zero undefined symbols, zero .rel.rodata,
 * zero R_ARM_THM_CALL (see Makefile `check`).
 */

#include "sr/sr_core.h"
#include "sr/sr_audio.h"
#include "sr/sr_world.h"
#include "sr/sr_draw.h"
#ifdef RW6_HOTLOAD_MODULE
#include "rw6_hotload.h"
#endif

#define TR_HALF 0.26f

/* ---------------------------------------------------------- feedback -- */
static void haptic(int id) {
    if (!g_set.hap_on || G.demo || !g_page_alive) return;
    fw_vib_play((uint8_t)id);
}
static void toast(const char *s, uint16_t col) {
    char *p = G.toast, *e = G.toast + sizeof(G.toast) - 1;
    p = fmt_s(p, e, s);
    *p = 0;
    G.toast_t = 1.8f;
    G.toast_col = col;
}
static void flash(uint16_t col, float t) { G.flash_col = col; G.flash_t = t; }

static void set_state(int s) { G.state = (uint8_t)s; G.st_t = 0.0f; }

static void clear_parts(void) { for (int i = 0; i < MAX_PART; i++) G.parts[i].life = 0u; }

static void go(int s) {
    if (G.tr_on) return;
    G.tr_on = 1u; G.tr_t = 0.0f; G.tr_to = (uint8_t)s; G.tr_switched = 0u;
}

/* ------------------------------------------------------------ voyage -- */
static void new_voyage(uint32_t seed) {
    generate_world(seed);
    G.boat_x = PORT_X + 46.0f;
    G.boat_vx = 0.0f; G.boat_dir = 1u; G.sail = 0.0f;
    G.cam_x = 0.0f;
    G.voyage_t = 0.0f; G.dusk = 0.0f;
    G.bag_n = 0; G.bag_lb = 0.0f; G.bag_best = 0.0f; G.bag_records = 0u;
    G.hooked = -1; G.cand = -1;
    G.last_spot_banner = 0u;
}

static void enter_state(int s) {
    set_state(s);
    switch (s) {
    case ST_TITLE:
        G.title_idle = 0.0f;
        bgm_play(1u);
        break;
    case ST_SAIL:
        clear_parts();
        G.hooked = -1; G.cand = -1;
        bgm_play(1u);
        break;
    case ST_POV_READY:
        clear_parts();
        G.spot_x = G.boat_x;
        G.spot_depth = seabed_at(G.boat_x);
        G.spot_biome = (uint8_t)biome_at(G.boat_x);
        G.spot_myst = (uint8_t)spot_at(G.boat_x);
        G.power = 0.0f; G.windup = 0.0f; G.spin_idle = 0.0f; G.whip_t = 0.0f;
        G.cand = -1; G.hooked = -1; G.rod_bend = 0.0f; G.tension = 0.0f;
        G.surging = 0u; G.leap_t = 0.0f;
        bgm_play(1u);
        break;
    case ST_RECORDS:
        break;
    case ST_VOYAGE_END:
        if (!G.demo) {
            G.voyages++;
            if (G.bag_lb > G.best_voyage) G.best_voyage = G.bag_lb;
            save_cfg();
        }
        bgm_play(1u);
        break;
    default: break;
    }
}

/* ----------------------------------------------------------- casting -- */
static void do_cast(void) {
    if (G.power < 0.2f) G.power = 0.2f;
    set_state(ST_POV_FLY);
    G.fly_t = 0.0f;
    G.fly_dur = 0.6f;
    G.cast_z = 7.0f + G.power * 20.0f;
    G.cast_lx = rng_range(-1.6f, 1.2f);
    play_sfx(WAV_CAST);
    haptic(1);
}

static void land_lure(void) {
    set_state(ST_POV_WAIT);
    G.bob_z = G.cast_z; G.bob_lx = G.cast_lx; G.bob_dip = 0.0f;
    G.lure_d = 0.5f;
    G.lure_set = f_min(G.spot_depth * 0.5f, 14.0f);
    G.cand = -1; G.approach = 0.0f; G.nibbles = 0; G.nibble_t = 0.0f;
    G.wait_t = 0.0f; G.tick_t = 0.0f; G.jig = 0.0f;
    int sx = pov_x(G.bob_lx, G.bob_z), sy = pov_y(G.bob_z);
    for (int k = 0; k < 10; k++) spawn_part((float)sx, (float)sy, rng_range(-0.8f, 0.8f), rng_range(-1.6f, -0.4f), RGB(220, 245, 255), 22, 0);
    haptic(2);
}

static void release_cand(void) {
    if (G.cand >= 0) {
        fish_t *f = &G.fish[G.cand];
        if (f->vx == 0.0f) f->vx = (rng_u32() & 1u) ? 0.3f : -0.3f;
    }
    G.cand = -1; G.approach = 0.0f; G.nibbles = 0; G.nibble_t = 0.0f;
}

static void escape_fish(int reason) {
    int fi = (G.hooked >= 0) ? G.hooked : G.cand;
    if (fi >= 0) {
        G.fish[fi].avoid_t = 12.0f;
        if (G.fish[fi].vx == 0.0f) G.fish[fi].vx = 0.35f;
    }
    G.hooked = -1; G.cand = -1;
    G.res_reason = (uint8_t)reason;
    G.surging = 0u; G.leap_t = 0.0f;
    if (reason == ESC_SNAP) { play_sfx(WAV_SNAP); haptic(6); flash(C_RED, 0.3f); }
    else play_sfx(WAV_ESCAPE);
    if (reason != ESC_SNAP) haptic(3);
    bgm_play(1u);
    set_state(ST_ESCAPE);
}

static void start_fight(void) {
    int fi = G.cand;
    if (fi < 0) return;
    fish_t *f = &G.fish[fi];
    const species_t *s = &SPECIES[f->sp];
    G.hooked = fi;
    G.cand = -1;
    set_state(ST_POV_FIGHT);
    G.line_m = G.bob_z - 2.0f;
    if (G.line_m < 6.0f) G.line_m = 6.0f;
    G.line0 = G.line_m;
    G.tension = 38.0f;
    G.stamina = 1.0f;
    G.fx = G.bob_lx; G.fvx = (rng_u32() & 1u) ? 1.0f : -1.0f;
    G.surge_cd = G.demo ? 1.6f : rng_range(1.6f, 3.4f);
    G.thrash_t = 0.0f; G.surge_t = 0.0f; G.surging = 0u;
    G.leap_cd = G.demo ? 4.5f : rng_range(3.5f, 7.0f);
    G.leap_t = 0.0f; G.slack_t = 0.0f; G.haul_ready = 0u;
    G.vib_cd = 0.0f; G.warn_cd = 0.0f; G.reel_recent = 0.0f; G.give_recent = 0.0f;
    G.rod_bend = 0.5f;
    play_sfx(WAV_HOOK);
    haptic(s->tier >= 2 ? 6 : 5);
    flash(RGB(255, 255, 255), 0.18f);
    bgm_play(2u);
}

static void complete_catch(void) {
    fish_t *f = &G.fish[G.hooked];
    int sp = f->sp;
    float lb = f->weight;
    G.res_sp = (uint8_t)sp; G.res_lb = lb;
    G.res_myst = (uint8_t)(f->spot != 0u);
    G.res_new = 0u; G.res_record = 0u;
    if (!G.demo) {
        if (!((G.species_mask >> sp) & 1u)) { G.species_mask |= 1u << sp; G.res_new = 1u; }
        if (lb > G.best_lb[sp]) { if (G.best_lb[sp] > 0.0f) G.res_record = 1u; G.best_lb[sp] = lb; }
        G.total_caught++;
        G.bag_n++; G.bag_lb += lb;
        if (lb > G.bag_best) G.bag_best = lb;
        save_cfg();
    }
    respawn_fish(G.hooked);
    G.hooked = -1;
    G.surging = 0u; G.leap_t = 0.0f;
    G.count_up = 0.0f;
    clear_parts();
    for (int k = 0; k < 24; k++) spawn_part(108.0f + rng_range(-30.0f, 30.0f), 150.0f, rng_range(-1.5f, 1.5f), rng_range(-3.0f, -1.0f), RGB(220, 245, 255), 40, 0);
    play_sfx(WAV_CATCH);
    haptic(3);
    flash(C_GOLD, 0.25f);
    bgm_play(1u);
    set_state(ST_CATCH);
}

/* --------------------------------------------------------------- menu -- */
static void open_menu(int from_title) {
    G.menu_open = 1u; G.menu_sel = 0u; G.menu_edit = 0u; G.menu_from_title = (uint8_t)from_title;
    play_sfx(WAV_BLIP);
}
static void menu_click(void) {
    int id = menu_item(G.menu_sel);
    play_sfx(WAV_BLIP);
    haptic(1);
    switch (id) {
    case MI_MUSIC:  g_set.bgm_on = !g_set.bgm_on; if (g_set.bgm_on) bgm_play(g_bgm_want ? g_bgm_want : 1u); else bgm_stop(); break;
    case MI_SFX:    g_set.sfx_on = !g_set.sfx_on; break;
    case MI_VOL:    G.menu_edit = !G.menu_edit; break;
    case MI_CROWN:  G.menu_edit = !G.menu_edit; break;
    case MI_HAPTIC: g_set.hap_on = !g_set.hap_on; if (g_set.hap_on) haptic(3); break;
    case MI_END:    G.menu_open = 0u; go(ST_VOYAGE_END); break;
    default:        G.menu_open = 0u; break;
    }
    save_cfg();
}

/* --------------------------------------------------------------- demo -- */
static void start_demo(void) {
    G.demo = 1u; G.demo_t = 0.0f; G.demo_cap = 0u; G.bot_t = 0.0f; G.bot_hold = 0.0f;
    new_voyage(0xD3C0FEEDu);
    G.dusk = 0.12f;
    /* stage a willing mahi-mahi in the first mystery trench */
    float sx = G.boat_x + 170.0f;
    G.spots[0].x = sx;
    for (int i = 0; i < SEABED_N; i++) {
        float dx = ((float)i * 8.0f - sx) / 40.0f, dip = 1.0f - dx * dx;
        if (dip > 0.0f) G.seabed[i] = f_max(G.seabed[i], 22.0f + 8.0f * dip);
    }
    fish_t *f = &G.fish[0];
    f->sp = 5; f->weight = 31.4f; f->d = 12.0f; f->x = sx; f->home = sx; f->range = 12.0f;
    f->alive = 1u; f->spot = 1u; f->avoid_t = 0.0f;
    for (int i = 1; i < 3; i++) G.fish[i].alive = 0u;
    go(ST_SAIL);
}
static void end_demo(void) {
    G.demo = 0u;
    G.menu_open = 0u;
    go(ST_TITLE);
}

/* -------------------------------------------------------------- input -- */
static void action_click(int from_bot);

static void crown_input(float d, int from_bot) {
    if (G.demo && !from_bot) { end_demo(); return; }
    if (G.tr_on) return;
    G.crown_idle = 0.0f;
    if (G.menu_open) {
        static float acc = 0.0f;
        acc += d;
        while (acc >= 6.0f || acc <= -6.0f) {
            int s = acc > 0.0f ? 1 : -1;
            acc -= (float)s * 6.0f;
            if (G.menu_edit && menu_item(G.menu_sel) == MI_VOL) { g_set.vol = i_clamp(g_set.vol + s, 1, 10); apply_vol(); play_sfx(WAV_BLIP); }
            else if (G.menu_edit) { g_set.crown = i_clamp(g_set.crown + s, 1, 5); }
            else { int n = menu_count(); G.menu_sel = (uint8_t)((G.menu_sel + n + s) % n); }
            haptic(1);
        }
        return;
    }
    switch (G.state) {
    case ST_TITLE: {
        static float tacc = 0.0f;
        G.title_idle = 0.0f;
        tacc += d;
        if (tacc >= 6.0f || tacc <= -6.0f) {
            int s = tacc > 0.0f ? 1 : -1;
            tacc = 0.0f;
            G.title_sel = (uint8_t)((G.title_sel + 4 + s) & 3);
            play_sfx(WAV_BLIP);
            haptic(1);
        }
        break;
    }
    case ST_SAIL:
        G.boat_vx = f_clamp(G.boat_vx + d * 0.32f, -3.4f, 3.4f);
        if (d > 0.3f) G.boat_dir = 1u; else if (d < -0.3f) G.boat_dir = 0u;
        break;
    case ST_POV_READY:
        if (G.whip_t > 0.0f) break;
        G.power = f_clamp(G.power + f_abs(d) * 0.024f, 0.0f, 1.0f);
        G.windup = G.power;
        G.spin_idle = 0.0f;
        G.reel_ang += d * 0.35f;
        if (((int)(G.power * 20.0f)) != ((int)((G.power - f_abs(d) * 0.024f) * 20.0f))) haptic(1);
        break;
    case ST_POV_WAIT:
        G.lure_set = f_clamp(G.lure_set - d * 0.15f, 1.0f, G.spot_depth - 0.6f);
        G.jig = 1.0f;
        G.reel_ang += d * 0.35f;
        break;
    case ST_POV_FIGHT: {
        fish_t *f = &G.fish[G.hooked];
        const species_t *s = &SPECIES[f->sp];
        float str = s->strength * (0.35f + 0.65f * G.stamina);
        G.reel_ang += d * 0.45f;
        if (d > 0.0f) {          /* CW: reel in */
            G.line_m = f_max(0.6f, G.line_m - d * 0.075f / (0.45f + 0.55f * str));
            G.tension = f_min(100.0f, G.tension + d * (0.30f + 0.42f * str) * (G.surging ? 3.2f : 1.0f));
            G.reel_recent = 0.15f;
        } else if (d < 0.0f) {   /* CCW: give line */
            G.tension = f_max(0.0f, G.tension + d * 2.4f);
            G.line_m = f_min(G.line0 + 40.0f, G.line_m - d * 0.06f * (0.2f + 0.8f * G.tension / 100.0f));
            G.give_recent = 0.2f;
        }
        break;
    }
    case ST_RECORDS:
        break;
    default: break;
    }
}

static void action_click(int from_bot) {
    if (G.demo && !from_bot) { end_demo(); return; }
    if (G.tr_on) return;
    if (G.menu_open) { menu_click(); return; }
    switch (G.state) {
    case ST_TITLE:
        G.title_idle = 0.0f;
        play_sfx(WAV_BLIP);
        haptic(2);
        if (G.title_sel == 0) { new_voyage(lv_tick_get() * 2654435761u + G.frame); go(ST_SAIL); }
        else if (G.title_sel == 1) start_demo();
        else if (G.title_sel == 2) open_menu(1);
        else go(ST_RECORDS);
        break;
    case ST_SAIL:
        if (G.boat_x < PORT_X + 60.0f) { open_menu(0); break; }
        G.boat_vx = 0.0f;
        haptic(2);
        play_sfx(WAV_BLIP);
        go(ST_POV_READY);
        break;
    case ST_POV_READY:
        if (G.power < 0.05f) { go(ST_SAIL); play_sfx(WAV_BLIP); }
        else do_cast();
        break;
    case ST_POV_WAIT:
        if (G.cand >= 0 && G.approach >= 1.0f) {
            G.fish[G.cand].avoid_t = 9.0f;
            release_cand();
            toast("TOO EARLY! IT FLED", C_RED);
            haptic(3);
        } else {
            release_cand();
            enter_state(ST_POV_READY);
            play_sfx(WAV_BLIP);
        }
        break;
    case ST_POV_BITE:
        start_fight();
        break;
    case ST_POV_FIGHT:
        if (G.leap_t > 0.0f && !G.leap_bonus) { G.leap_bonus = 1u; G.stamina = f_max(0.0f, G.stamina - 0.12f); haptic(2); }
        else if (G.haul_ready) complete_catch();
        break;
    case ST_CATCH:
        if (G.st_t > 0.6f) { if (G.demo) end_demo(); else go(ST_POV_READY); }
        break;
    case ST_ESCAPE:
        if (G.st_t > 0.5f) { if (G.demo) end_demo(); else go(ST_POV_READY); }
        break;
    case ST_RECORDS:
        go(ST_TITLE);
        break;
    case ST_VOYAGE_END:
        if (G.st_t > 0.8f) { new_voyage(lv_tick_get() * 2654435761u + G.frame); go(ST_SAIL); }
        break;
    default: break;
    }
}

/* ------------------------------------------------------- attract bot -- */
static void bot_step(float dts) {
    G.demo_t += dts;
    G.bot_t += dts;
    if (G.tr_on) return;
    fish_t *df = &G.fish[0];
    switch (G.state) {
    case ST_SAIL: {
        float tx = G.spots[0].x;
        if (G.boat_x < tx - 10.0f) { G.demo_cap = 0u; if (G.boat_vx < 2.2f) crown_input(0.6f, 1); G.bot_hold = 0.0f; }
        else {
            G.demo_cap = 1u;
            G.boat_vx *= 0.9f;
            G.bot_hold += dts;
            if (G.bot_hold > 1.4f) { G.bot_hold = 0.0f; action_click(1); }
        }
        break;
    }
    case ST_POV_READY:
        G.demo_cap = 2u;
        if (G.st_t > 0.8f && G.st_t < 1.7f) crown_input(0.75f, 1);
        break;
    case ST_POV_FLY: G.demo_cap = 2u; break;
    case ST_POV_WAIT:
        G.demo_cap = 3u;
        if (G.st_t > 0.6f && f_abs(G.lure_set - df->d) > 0.5f) crown_input(G.lure_set > df->d ? 0.5f : -0.5f, 1);
        if (G.cand < 0 && G.st_t > 2.2f && df->alive) { G.cand = 0; G.approach = 0.0f; G.shadow_ang = 0.7f; df->vx = 0.0f; }
        if (G.cand == 0) G.approach += dts * 0.25f;
        break;
    case ST_POV_BITE:
        G.demo_cap = 4u;
        if (G.st_t > 0.35f) action_click(1);
        break;
    case ST_POV_FIGHT:
        if (G.surging || G.tension > 82.0f) { G.demo_cap = 6u; crown_input(-1.4f, 1); }
        else if (G.haul_ready) { G.demo_cap = 7u; G.bot_hold += dts; if (G.bot_hold > 0.6f) { G.bot_hold = 0.0f; action_click(1); } }
        else if (G.leap_t > 0.0f) { if (G.leap_t < 0.7f && !G.leap_bonus) action_click(1); }
        else {
            G.demo_cap = 5u;
            if (G.tension < 70.0f) crown_input(0.9f, 1);
        }
        break;
    case ST_CATCH:
        G.demo_cap = 7u;
        if (G.st_t > 3.6f) end_demo();
        break;
    case ST_ESCAPE:
        if (G.st_t > 2.5f) end_demo();
        break;
    default: break;
    }
    if (G.demo_t > 70.0f) end_demo();
}

/* --------------------------------------------------------- simulation -- */
static void step_parts(float k, int pov) {
    for (int i = 0; i < MAX_PART; i++) {
        part_t *p = &G.parts[i];
        if (!p->life) continue;
        p->x += p->vx * k; p->y += p->vy * k;
        if (p->kind == 0) p->vy += 0.09f * k;
        else if (p->kind == 2) { p->x += tsin(G.t * 3.0f + (float)i) * 0.15f * k; if (!pov && p->y < (float)WATER_Y + 1.0f) p->life = 1u; }
        p->life--;
    }
}

static void step_ambient(float dts) {
    float k = dts * 60.0f;
    for (int g = 0; g < MAX_GULLS; g++) {
        G.gulls[g].x += G.gulls[g].vx * k;
        if (G.gulls[g].x > (float)FB_W + 10.0f) { G.gulls[g].x = -10.0f; G.gulls[g].y = rng_range(12.0f, 56.0f); }
    }
    step_fish(dts);
}

static void step_sail(float dts) {
    float k = dts * 60.0f;
    G.boat_vx *= (1.0f - 0.035f * k);
    G.boat_x += G.boat_vx * k;
    if (G.boat_x < 30.0f) { G.boat_x = 30.0f; G.boat_vx = 0.0f; }
    if (G.boat_x > WORLD_W - 30.0f) { G.boat_x = WORLD_W - 30.0f; G.boat_vx = 0.0f; }
    G.sail += (f_min(1.0f, f_abs(G.boat_vx) / 2.5f) - G.sail) * 0.05f * k;
    float tgt = G.boat_x - 108.0f + G.boat_vx * 16.0f;
    G.cam_x += (tgt - G.cam_x) * 0.07f * k;
    G.cam_x = f_clamp(G.cam_x, 0.0f, WORLD_W - (float)FB_W);
    if (f_abs(G.boat_vx) > 0.8f && (G.frame & 3u) == 0u) {
        float sx = G.boat_x - (G.boat_dir ? 18.0f : -18.0f);
        spawn_part(sx, (float)WATER_Y + wave_h(sx, G.t), (G.boat_dir ? -0.4f : 0.4f), -0.5f, RGB(235, 250, 255), 18, 0);
    }
    if ((G.frame % 23u) == 0u) {
        float bx = G.cam_x + rng_range(0.0f, (float)FB_W);
        spawn_part(bx, (float)WATER_Y + seabed_at(bx) * M2PX - 3.0f, 0.0f, -0.35f, 0u, 160, 2);
    }
    int sp = spot_at(G.boat_x);
    if (sp && !G.spots[sp - 1].found) {
        G.spots[sp - 1].found = 1u;
        if (!G.demo) { play_sfx(WAV_MYSTERY); toast("MYSTERY SPOT FOUND!", C_GOLD); haptic(2); }
    }
}

static void step_wait(float dts) {
    G.wait_t += dts;
    G.lure_d += f_clamp(G.lure_set - G.lure_d, -6.0f * dts, 6.0f * dts);
    G.bob_dip *= (1.0f - 4.0f * dts);
    G.jig *= (1.0f - 1.5f * dts);
    if (G.cand < 0) {
        G.tick_t -= dts;
        if (G.tick_t <= 0.0f && !G.demo) {
            G.tick_t = 0.5f;
            int best = -1; float best_p = 0.0f;
            for (int i = 0; i < MAX_FISH; i++) {
                fish_t *f = &G.fish[i];
                if (!f->alive || f->avoid_t > 0.0f || f_abs(f->x - G.spot_x) > 60.0f + G.cast_z * 1.5f) continue;
                const species_t *s = &SPECIES[f->sp];
                float band = f->spot ? 5.0f : 8.0f;
                float diff = f_abs(f->d - G.lure_d);
                if (diff > band) continue;
                float p = (1.0f - diff / band) * (f->spot ? 0.20f : 0.45f) * (s->tier >= 3 ? 0.7f : 1.0f) * (1.0f + G.jig * 0.4f);
                if (rng_f() < p && p > best_p) { best = i; best_p = p; }
            }
            if (best >= 0) {
                G.cand = best; G.approach = 0.0f; G.tick_t = 0.6f;
                G.shadow_ang = rng_range(-1.2f, 1.2f);
                G.fish[best].vx = 0.0f;
            }
        }
        return;
    }
    fish_t *f = &G.fish[G.cand];
    const species_t *s = &SPECIES[f->sp];
    float band = f->spot ? 5.0f : 8.0f;
    if (f_abs(f->d - G.lure_d) > band + 2.0f && G.approach < 1.0f) { release_cand(); return; }
    if (G.approach < 1.0f) {
        float rate = (f->spot ? 0.13f : 0.2f) * (1.0f + G.jig * 0.5f) / (0.8f + 0.1f * (float)s->tier);
        if (!G.demo) G.approach += dts * rate;
        /* proximity ticks speed up as the fish closes in */
        G.tick_t -= dts;
        if (G.tick_t <= 0.0f) { haptic(1); G.tick_t = f_lerp(1.0f, 0.16f, G.approach); }
        if (G.approach >= 1.0f) {
            G.approach = 1.0f;
            G.nibbles = G.demo ? 1 : (f->spot ? 2 + rng_int(3) : 1 + rng_int(3));
            G.nibble_t = rng_range(0.5f, 1.1f);
        }
        return;
    }
    G.nibble_t -= dts;
    if (G.nibble_t <= 0.0f) {
        if (G.nibbles > 0) {
            G.nibbles--;
            G.bob_dip = 1.0f;
            haptic(2);
            G.nibble_t = rng_range(0.55f, 1.3f);
        } else {
            set_state(ST_POV_BITE);
            G.bite_t = 0.0f;
            G.bite_win = 1.25f - 0.12f * (float)s->tier;
            G.bob_dip = 3.0f;
            G.rod_bend = 0.25f;
            play_sfx(WAV_BITE);
            haptic(s->tier >= 2 ? 5 : 4);
            flash(RGB(255, 255, 255), 0.12f);
        }
    }
}

static void step_fight(float dts) {
    fish_t *f = &G.fish[G.hooked];
    const species_t *s = &SPECIES[f->sp];
    float str = s->strength;
    float P = str * (0.35f + 0.65f * G.stamina);
    G.reel_recent -= dts; G.give_recent -= dts;

    /* lateral darting */
    G.fvx += rng_range(-1.0f, 1.0f) * dts * 3.0f;
    float vmax = 0.8f + str * 0.5f;
    G.fvx = f_clamp(G.fvx, -vmax, vmax);
    G.fx += G.fvx * dts * (G.surging ? 2.5f : 1.0f);
    float lim = fight_z() * 0.15f;
    if (G.fx > lim) { G.fx = lim; G.fvx = -f_abs(G.fvx); }
    if (G.fx < -lim) { G.fx = -lim; G.fvx = f_abs(G.fvx); }

    /* surges: telegraph (thrash) -> surge */
    if (!G.surging && G.leap_t <= 0.0f) {
        if (G.thrash_t > 0.0f) {
            G.thrash_t -= dts;
            if (G.thrash_t <= 0.0f) {
                G.surging = 1u;
                G.surge_t = rng_range(0.9f, 1.6f) * (0.75f + 0.25f * str);
                G.fvx = (rng_u32() & 1u ? 1.0f : -1.0f) * (2.5f + str);
                G.warn_cd = 0.32f;
                haptic(6);
                flash(C_RED, 0.22f);
                play_sfx(WAV_SPLASH);
            }
        } else {
            G.surge_cd -= dts;
            if (G.surge_cd <= 0.0f && G.line_m > 2.5f) { G.thrash_t = 0.5f; haptic(3); }
        }
    }
    if (G.surging) {
        G.surge_t -= dts;
        G.tension += P * 26.0f * dts;
        G.line_m += P * 0.9f * dts;
        G.warn_cd -= dts;
        if (G.warn_cd <= 0.0f && G.tension > 50.0f) { haptic(5); G.warn_cd = 0.3f; }
        if (G.surge_t <= 0.0f) {
            G.surging = 0u;
            G.surge_cd = rng_range(2.6f, 6.0f) / (0.6f + 0.3f * str) * (1.8f - 0.8f * G.stamina); /* tired fish surge less */
            if (s->tier == 0) G.surge_cd *= 1.6f;
            if (G.demo) G.surge_cd = 30.0f;
        }
    } else {
        /* drag eases tension back toward the fish's baseline pull (slower while cranking) */
        float base = 18.0f + 9.0f * P;
        G.tension += (base - G.tension) * (G.reel_recent > 0.0f ? 0.5f : 1.3f) * dts;
    }
    G.tension = f_clamp(G.tension, 0.0f, 100.0f);

    /* leaps */
    if (G.leap_t > 0.0f) {
        G.leap_t -= dts;
        if (G.leap_t <= 0.0f) {
            G.leap_t = 0.0f;
            play_sfx(WAV_SPLASH);
            if (!G.leap_bonus) { G.tension = f_min(100.0f, G.tension + 16.0f); haptic(4); }
            G.leap_cd = rng_range(5.0f, 10.0f);
            int sx = pov_x(G.fx, fight_z()), sy = pov_y(fight_z());
            for (int k = 0; k < 14; k++) spawn_part((float)sx, (float)sy, rng_range(-1.2f, 1.2f), rng_range(-2.4f, -0.6f), RGB(230, 248, 255), 26, 0);
        }
    } else if (!G.surging && G.thrash_t <= 0.0f && ((s->flags & SPF_LEAPER) || s->tier >= 2)) {
        G.leap_cd -= dts;
        if (G.leap_cd <= 0.0f && G.line_m > 4.0f) {
            G.leap_t = 1.1f; G.leap_bonus = 0u;
            play_sfx(WAV_SPLASH);
            haptic(4);
            int sx = pov_x(G.fx, fight_z()), sy = pov_y(fight_z());
            for (int k = 0; k < 12; k++) spawn_part((float)sx, (float)sy, rng_range(-1.0f, 1.0f), rng_range(-2.6f, -1.0f), RGB(230, 248, 255), 24, 0);
        }
    }

    /* stamina */
    float drain = (0.014f + 0.06f * G.tension / 100.0f + (G.reel_recent > 0.0f ? 0.025f : 0.0f)) / (0.62f + 0.3f * str);
    G.stamina = f_clamp(G.stamina - drain * dts, 0.0f, 1.0f);

    /* reel haptics scaled by fish size */
    if (G.reel_recent > 0.0f && !G.surging) {
        G.vib_cd -= dts;
        if (G.vib_cd <= 0.0f) { haptic(1 + s->tier); G.vib_cd = 0.11f + 0.04f * (float)s->tier; }
    }

    /* slack + snap + spool */
    if (G.tension < 9.0f) G.slack_t += dts; else G.slack_t = f_max(0.0f, G.slack_t - dts * 2.0f);
    G.rod_bend += (f_clamp(G.tension / 100.0f + (G.surging ? 0.15f : 0.0f), 0.05f, 1.0f) - G.rod_bend) * f_min(1.0f, 8.0f * dts);
    uint8_t was = G.haul_ready;
    G.haul_ready = (uint8_t)(G.line_m <= 3.0f);
    if (G.haul_ready && !was) { haptic(2); play_sfx(WAV_BLIP); }

    if (G.tension >= 100.0f) { escape_fish(ESC_SNAP); return; }
    if (G.slack_t > 3.2f) { escape_fish(ESC_SLACK); return; }
    if (G.line_m > G.line0 + 40.0f) { escape_fish(ESC_SNAP); return; }
}

static void step_game(float dts) {
    float k = dts * 60.0f;
    G.t += dts;
    G.st_t += dts;
    G.frame++;
    if (G.toast_t > 0.0f) G.toast_t -= dts;
    if (G.flash_t > 0.0f) G.flash_t -= dts;
    audio_tick(dts);

    if (G.tr_on) {
        G.tr_t += dts;
        if (!G.tr_switched && G.tr_t >= TR_HALF) { G.tr_switched = 1u; enter_state(G.tr_to); }
        if (G.tr_t >= TR_HALF * 2.0f) G.tr_on = 0u;
    }
    if (G.demo) bot_step(dts);

    int st = G.state;
    int pov = (st >= ST_POV_READY && st <= ST_ESCAPE);
    step_parts(k, pov || st == ST_TITLE);
    if (G.menu_open) return;

    step_ambient(dts);
    if (st != ST_TITLE && st != ST_RECORDS && st != ST_VOYAGE_END && !G.demo) {
        G.voyage_t += dts;
        G.dusk = f_clamp(G.voyage_t / VOYAGE_SEC, 0.0f, 1.0f);
        if (G.dusk >= 1.0f && !G.tr_on && (st == ST_SAIL || st == ST_POV_READY || (st == ST_POV_WAIT && G.cand < 0))) go(ST_VOYAGE_END);
    }

    switch (st) {
    case ST_TITLE:
        G.title_idle += dts;
        if (G.title_idle > 15.0f && g_wavs_ready && !G.tr_on) start_demo();
        break;
    case ST_SAIL:
        step_sail(dts);
        break;
    case ST_POV_READY:
        if (G.whip_t > 0.0f) { G.whip_t -= dts; if (G.whip_t <= 0.0f) do_cast(); break; }
        if (G.power > 0.08f) {
            G.spin_idle += dts;
            if (G.spin_idle > 0.35f || G.power >= 1.0f) { G.whip_t = 0.18f; haptic(2); }
        }
        break;
    case ST_POV_FLY:
        G.fly_t += dts;
        if (G.fly_t >= G.fly_dur) land_lure();
        break;
    case ST_POV_WAIT:
        step_wait(dts);
        break;
    case ST_POV_BITE:
        G.bite_t += dts;
        G.bob_dip = 3.0f + tsin(G.t * 20.0f) * 0.5f;
        if (G.bite_t > G.bite_win) escape_fish(ESC_MISSED);
        break;
    case ST_POV_FIGHT:
        step_fight(dts);
        break;
    case ST_CATCH:
        G.count_up = f_min(1.0f, G.count_up + dts * 0.9f);
        break;
    default: break;
    }
}

/* ------------------------------------------------------------ render -- */
static void render_transition(void) {
    if (!G.tr_on) return;
    float lv = (G.tr_t < TR_HALF) ? G.tr_t / TR_HALF : (TR_HALF * 2.0f - G.tr_t) / TR_HALF;
    uint32_t thr = (uint32_t)(f_clamp(lv, 0.0f, 1.0f) * 17.0f);
    if (thr == 0u) return;
    uint16_t c = RGB(8, 6, 24);
    for (int y = 0; y < FB_H; y++) {
        uint16_t *row = &g_fb[y * FB_W];
        /* diagonal wipe bias for a Sega-CD dissolve */
        for (int x = 0; x < FB_W; x++) {
            uint32_t b = bayer(x, y) + (uint32_t)((x + y) >> 6);
            if (b < thr) row[x] = c;
        }
    }
}

static void render_loading(void) {
    if (g_wavs_ready) return;
    float p = audio_gen_progress();
    draw_panel(34, 190, FB_W - 68, 20, C_NAVY, RGB(120, 160, 220), RGB(40, 60, 100), 13u);
    draw_text_cx(FB_W / 2, 193, "TUNING THE BANJO...", C_CREAM, C_INK, 1);
    draw_bar_h(40, 202, FB_W - 80, 5, p, C_GOLD, RGB(30, 30, 60));
}

static void render_frame(void) {
    int st = G.state;
    switch (st) {
    case ST_TITLE: render_title(); render_loading(); break;
    case ST_RECORDS: render_records(); break;
    case ST_SAIL: render_side(); hud_side(); break;
    case ST_VOYAGE_END: render_side(); render_voyage_end(); break;
    case ST_CATCH: render_pov(); render_catch_card(); break;
    case ST_ESCAPE: render_pov(); render_escape_card(); break;
    default: render_pov(); hud_pov(); break;
    }
    if (G.surging && st == ST_POV_FIGHT) {
        uint32_t a = 4u + (uint32_t)((G.frame >> 1) & 3u);
        fill_rect_a(0, 0, FB_W, 5, C_RED, a); fill_rect_a(0, FB_H - 5, FB_W, 5, C_RED, a);
        fill_rect_a(0, 5, 5, FB_H - 10, C_RED, a); fill_rect_a(FB_W - 5, 5, 5, FB_H - 10, C_RED, a);
    }
    if (G.flash_t > 0.0f) fill_rect_a(0, 0, FB_W, FB_H, G.flash_col, (uint32_t)f_clamp(G.flash_t * 40.0f, 0.0f, 12.0f));
    draw_toast();
    if (G.demo && st != ST_TITLE) render_demo_overlay();
    if (G.menu_open) render_menu();
    render_transition();
}

/* =========================================================================
 *  INPUT HOOKS
 * ========================================================================= */
static void on_crown_msg(const miwear_msg_t *msg) {
    if (!msg || !msg->payload) return;
    const rw6_crown_payload_t *cp = (const rw6_crown_payload_t *)msg->payload;
    if (cp->type != CROWN_EVT_BEGIN && cp->type != CROWN_EVT_MOVE) return;
    crown_input((float)cp->delta * crown_k(), 0);
}

static int page_on_keyevent(void *page, void *ev) {
    (void)page;
    if (!ev) return 0;
    uint32_t key = *(const uint32_t *)ev;
    if (key == RW6_KEY_CROWN_SHORT) { action_click(0); return 1; }
    if (key == RW6_KEY_POWER_SHORT) { fw_go_home(0); return 1; }
    if (key == RW6_KEY_CROWN_DOUBLE && !G.demo && G.state != ST_TITLE && G.state != ST_RECORDS) {
        if (G.menu_open) G.menu_open = 0u; else open_menu(0);
        return 1;
    }
    return 0;
}

static void on_screen_click(lv_event_t *e) {
    (void)e;
    action_click(0);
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
    float dts = f_clamp((float)dt_ms * 0.001f, 0.004f, 0.05f);
    G.dts = dts;
    if (!g_wavs_ready && G.frame > 2u) {
        if (audio_gen_tick()) bgm_play(g_bgm_want ? g_bgm_want : 1u);
        g_last_ms = lv_tick_get(); /* don't let generation time leak into physics */
    }
    step_game(dts);
    render_frame();
    if (ui_fb_img) lv_obj_invalidate(ui_fb_img);
}

static int page_on_create(void *page, lv_obj_t *root, void *data) {
    (void)data;
    g_page_alive = 1u;
    g_last_ms = 0u;
    g_vol_applied = -1;
    if (page) ((miwear_page_t *)page)->on_keyevent = (void *)page_on_keyevent;

    sintab_init();
    load_cfg();
    G.frame = 0u; G.t = 0.0f;
    G.demo = 0u; G.menu_open = 0u; G.tr_on = 0u; G.toast_t = 0.0f; G.flash_t = 0.0f;
    G.title_sel = 0u;
    new_voyage(lv_tick_get() | 1u);
    enter_state(ST_TITLE);
    g_bgm_want = 1u;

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

    render_frame();

    ui_fb_img = lv_image_create(root, 0);
    lv_set_pos(ui_fb_img, 0, 0);
    lv_set_size(ui_fb_img, SCREEN_W, SCREEN_H);
    lv_image_set_src(ui_fb_img, &g_fb_dsc);
    lv_image_set_scale(ui_fb_img, 512u);       /* crisp 2x: 216x257 -> 432x514 */
    lv_image_set_antialias(ui_fb_img, 0u);
    lv_obj_add_flag(ui_fb_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_fb_img, on_screen_click, LV_EVENT_CLICKED, NULL);

    g_crown_sub = msg_subscribe(MIWEAR_MSG_CROWN, on_crown_msg, NULL, NULL);
    g_frame_timer = lv_timer_create(on_frame_timer, 12u, NULL);
    bgm_play(1u); /* starts immediately when the WAV cache already exists */
    return 0;
}

static int page_on_destroy(void *page, lv_obj_t *root, void *data) {
    (void)root; (void)data;
    if (page) ((miwear_page_t *)page)->on_keyevent = NULL;
    if (g_frame_timer) { lv_timer_delete(g_frame_timer); g_frame_timer = NULL; }
    if (g_crown_sub)   { msg_unsubscribe(g_crown_sub);   g_crown_sub = NULL; }
    audio_gen_abort();
    audio_shutdown();
    if (!G.demo) save_cfg();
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
