/*
 * sim/sr_sim.c — host simulator for Sunset Reef.
 *
 * Compiles the real game source with stubbed firmware calls, drives it with
 * scripted crown/key input, and dumps frames (PPM) + the synthesized WAVs.
 *
 *   gcc -O2 -DRW6_SIM -Isrc -Isim sim/sr_sim.c -o sr_sim -lm
 *   ./sr_sim <outdir> tour|demo|audio
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../src/rw6_fishing.c"

static uint32_t g_ms = 1000u;
static const char *g_out = ".";
static int g_gif_every = 0, g_gif_n = 0, g_frames = 0;
static FILE *g_log;

/* ---- LVGL / firmware stubs ---- */
static int dummy_obj;
lv_obj_t *lv_image_create(lv_obj_t *p, void *d) { (void)p; (void)d; return (lv_obj_t *)&dummy_obj; }
void lv_image_set_src(lv_obj_t *o, const void *s) { (void)o; (void)s; }
void lv_image_set_scale(lv_obj_t *o, uint32_t z) { (void)o; (void)z; }
void lv_image_set_antialias(lv_obj_t *o, uint8_t a) { (void)o; (void)a; }
void lv_obj_set_x(lv_obj_t *o, lv_coord_t v) { (void)o; (void)v; }
void lv_obj_set_y(lv_obj_t *o, lv_coord_t v) { (void)o; (void)v; }
void lv_obj_set_width(lv_obj_t *o, lv_coord_t v) { (void)o; (void)v; }
void lv_obj_set_height(lv_obj_t *o, lv_coord_t v) { (void)o; (void)v; }
void lv_obj_add_flag(lv_obj_t *o, uint32_t f) { (void)o; (void)f; }
void *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t f, void *u) { (void)o; (void)cb; (void)f; (void)u; return NULL; }
void lv_obj_invalidate(lv_obj_t *o) { (void)o; }
lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t p, void *u) { (void)cb; (void)p; (void)u; return (lv_timer_t *)&dummy_obj; }
void lv_timer_delete(lv_timer_t *t) { (void)t; }
uint32_t lv_tick_get(void) { return g_ms; }
void *msg_subscribe(uint32_t id, miwear_msg_cb_t cb, void *u, void *a) { (void)id; (void)cb; (void)u; (void)a; return &dummy_obj; }
int msg_unsubscribe(void *h) { (void)h; return 0; }

static void map_path(const char *path, char *buf, size_t n) {
    const char *b = strrchr(path, '/');
    snprintf(buf, n, "%s/%s", g_out, b ? b + 1 : path);
}
void *fw_fopen(const char *path, const char *mode) { char b[512]; map_path(path, b, sizeof b); return fopen(b, mode); }
int fw_fclose(void *fp) { return fclose((FILE *)fp); }
uint32_t fw_fread(void *p, uint32_t s, uint32_t n, void *fp) { return (uint32_t)fread(p, s, n, (FILE *)fp); }
uint32_t fw_fwrite(const void *p, uint32_t s, uint32_t n, void *fp) { return (uint32_t)fwrite(p, s, n, (FILE *)fp); }
int fw_fflush(void *fp) { return fflush((FILE *)fp); }
int fw_remove(const char *path) { char b[512]; map_path(path, b, sizeof b); return remove(b); }
void fw_vib_play(uint8_t id) { fprintf(g_log, "%7.2f VIB %d  st=%d\n", G.t, id, G.state); }
void fw_go_home(int a) { (void)a; fprintf(g_log, "GO_HOME\n"); }
static int loopv;
void *sim_uv_loop(void) { return &loopv; }
static int handles[8], nh;
void *uv_pl_open(void *l, const char *s, void (*cb)(void *, int), void *c) { (void)l; (void)s; (void)cb; (void)c; return &handles[(nh++) & 7]; }
int uv_pl_prep(void *h, const char *u, const char *o, void *cb, void *a, void *c) { (void)o; (void)cb; (void)a; (void)c; fprintf(g_log, "%7.2f PLAY h%d %s\n", G.t, (int)((int *)h - handles), u); return 0; }
int uv_pl_loop(void *h, int l, void *cb, void *c) { (void)h; (void)l; (void)cb; (void)c; return 0; }
int uv_pl_start(void *h, const char *s, void (*cb)(void *, int), void *c) { (void)h; (void)s; (void)cb; (void)c; return 0; }
int uv_pl_reset(void *h, void *cb, void *c) { (void)h; (void)cb; (void)c; return 0; }
int uv_pl_close(void *h, int p, void *cb) { (void)p; (void)cb; fprintf(g_log, "%7.2f CLOSE h%d\n", G.t, (int)((int *)h - handles)); return 0; }
int uv_pol_vol(void *l, const char *s, int v, void *cb, void *c) { (void)l; (void)s; (void)cb; (void)c; fprintf(g_log, "%7.2f VOL %d\n", G.t, v); return 0; }

/* ---- harness ---- */
static void save_ppm(const char *name) {
    char b[512];
    snprintf(b, sizeof b, "%s/%s.ppm", g_out, name);
    FILE *f = fopen(b, "wb");
    fprintf(f, "P6 %d %d 255\n", FB_W, FB_H);
    for (int i = 0; i < FB_W * FB_H; i++) {
        uint16_t c = g_fb[i];
        unsigned char rgb[3] = { (unsigned char)(((c >> 11) & 31) * 255 / 31), (unsigned char)(((c >> 5) & 63) * 255 / 63), (unsigned char)((c & 31) * 255 / 31) };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}
static void frame(void) {
    g_ms += 16u;
    on_frame_timer(NULL);
    g_frames++;
    if (g_gif_every && (g_frames % g_gif_every) == 0) { char n[64]; snprintf(n, sizeof n, "gif_%05d", g_gif_n++); save_ppm(n); }
}
static void crown(int d) {
    rw6_crown_payload_t p = { CROWN_EVT_MOVE, d };
    miwear_msg_t m = { MIWEAR_MSG_CROWN, NULL, &p, NULL };
    on_crown_msg(&m);
}
static miwear_page_t g_page;
static void key(uint32_t k) { page_on_keyevent(&g_page, &k); }
static void click(void) { key(RW6_KEY_CROWN_SHORT); }
static void run(float sec, int crown_d, int every) {
    int n = (int)(sec * 62.5f);
    for (int i = 0; i < n; i++) { if (crown_d && (every <= 1 || (i % every) == 0)) crown(crown_d); frame(); }
}
static void fight_ai(void) {
    if (G.state != ST_POV_FIGHT) return;
    if (G.surging || G.tension > 75.0f) crown(-20); else if (G.tension < 62.0f) crown(8);
}
static void run_ai(float sec) { int n = (int)(sec * 62.5f); for (int i = 0; i < n; i++) { fight_ai(); frame(); } }
static void wait_state(int st, float max_s) {
    int n = (int)(max_s * 62.5f);
    for (int i = 0; i < n && G.state != st; i++) frame();
}

int main(int argc, char **argv) {
    g_out = argc > 1 ? argv[1] : ".";
    const char *mode = argc > 2 ? argv[2] : "tour";
    mkdir(g_out, 0755);
    char lp[512]; snprintf(lp, sizeof lp, "%s/sim_log.txt", g_out);
    g_log = fopen(lp, "w");
    page_on_create(&g_page, NULL, NULL);
    /* let the audio generator finish (incremental, one slice per frame) */
    for (int i = 0; i < 200 && !g_wavs_ready; i++) frame();
    fprintf(g_log, "audio ready after %d frames\n", g_frames);
    if (!strcmp(mode, "audio")) { page_on_destroy(&g_page, NULL, NULL); return 0; }

    if (!strcmp(mode, "demo")) {
        g_gif_every = 3;
        run(1.0f, 0, 0);
        G.title_sel = 1; click();
        for (int i = 0; i < 62 * 70 && (G.demo || G.tr_on); i++) frame();
        run(1.0f, 0, 0);
        fprintf(g_log, "demo done at %.1fs\n", G.t);
        page_on_destroy(&g_page, NULL, NULL);
        return 0;
    }

    /* ---- tour: screenshots of every screen ---- */
    run(1.2f, 0, 0); save_ppm("01_title");
    G.title_sel = 2; click(); run(0.3f, 0, 0); save_ppm("02_settings"); click(); click(); G.menu_sel = 2; click(); crown(130); run(0.2f, 0, 0); save_ppm("03_settings_vol"); click(); G.menu_sel = 5; click(); run(0.2f,0,0);
    G.title_sel = 0; click(); wait_state(ST_SAIL, 2.0f); run(0.6f, 0, 0); save_ppm("04_harbor");
    run(2.5f, 12, 2); save_ppm("05_sailing");
    /* sail to the first mystery spot */
    for (int i = 0; i < 62 * 40 && G.boat_x < G.spots[0].x - 6.0f; i++) { if (G.boat_vx < 2.5f) crown(12); frame(); }
    for (int i = 0; i < 90; i++) frame();
    save_ppm("06_mystery_spot");
    click(); wait_state(ST_POV_READY, 2.0f); run(0.5f, 0, 0); save_ppm("07_pov_ready");
    run(0.5f, 14, 1); save_ppm("08_pov_windup");
    wait_state(ST_POV_FLY, 2.0f); run(0.3f, 0, 0); save_ppm("09_pov_cast_flight");
    wait_state(ST_POV_WAIT, 2.0f); run(1.2f, 0, 0); save_ppm("10_pov_wait");
    /* stage an approaching legendary for the screenshots */
    int fi = -1;
    for (int i = 0; i < MAX_FISH; i++) if (G.fish[i].alive && G.fish[i].spot == 1) { fi = i; break; }
    if (fi < 0) fi = 0;
    G.fish[fi].sp = 8; G.fish[fi].weight = 288.0f; G.fish[fi].d = G.lure_d; G.fish[fi].alive = 1; G.fish[fi].spot = 1; G.fish[fi].avoid_t = 0;
    G.cand = fi; G.approach = 0.55f; G.fish[fi].vx = 0.0f;
    run(0.2f, 0, 0); save_ppm("11_pov_shadow_approach");
    wait_state(ST_POV_BITE, 20.0f); run(0.15f, 0, 0); save_ppm("12_pov_bite");
    click(); run(0.6f, 6, 1); save_ppm("13_fight_reel");
    G.surge_cd = 0.0f; G.leap_cd = 99.0f; wait_state(ST_POV_FIGHT, 0.1f);
    for (int i = 0; i < 62 * 3 && !G.surging; i++) frame();
    run(0.15f, 0, 0); save_ppm("14_fight_surge");
    run_ai(1.5f);
    G.leap_cd = 0.0f; G.surge_cd = 99.0f;
    for (int i = 0; i < 62 * 3 && G.leap_t <= 0.0f; i++) { fight_ai(); frame(); }
    run_ai(0.45f); save_ppm("15_fight_leap");
    /* reel it in carefully */
    for (int i = 0; i < 62 * 90 && G.state == ST_POV_FIGHT && !G.haul_ready; i++) {
        fight_ai();
        G.leap_cd = 99.0f;
        frame();
        if ((g_frames % 312) == 0) fprintf(g_log, "  fight t=%.1f line=%.1f ten=%.0f sta=%.2f\n", G.t, G.line_m, G.tension, G.stamina);
    }
    save_ppm("16_fight_haul"); fprintf(g_log, "haul state=%d t=%.1f stamina=%.2f\n", G.state, G.t, G.stamina);
    click(); run(2.2f, 0, 0); save_ppm("17_catch_card");
    click(); wait_state(ST_POV_READY, 2.0f); run(0.4f, 0, 0);
    /* escape card */
    G.cand = 1; escape_fish(ESC_SNAP); run(1.0f, 0, 0); save_ppm("18_escape_snap");
    click(); wait_state(ST_POV_READY, 2.0f); run(0.3f, 0, 0);
    click(); wait_state(ST_SAIL, 2.0f); run(0.5f, 0, 0);
    /* dusk */
    G.voyage_t = VOYAGE_SEC * 0.8f; run(0.5f, 0, 0); save_ppm("19_dusk_sail");
    key(RW6_KEY_CROWN_DOUBLE); run(0.3f, 0, 0); save_ppm("20_pause_menu"); key(RW6_KEY_CROWN_DOUBLE);
    G.voyage_t = VOYAGE_SEC; wait_state(ST_VOYAGE_END, 3.0f); run(1.5f, 0, 0); save_ppm("21_voyage_end");
    G.state = ST_RECORDS; run(0.2f, 0, 0); save_ppm("22_records");
    /* night POV */
    G.dusk = 0.75f; G.voyage_t = VOYAGE_SEC * 0.75f; G.boat_x = G.spots[1].x; enter_state(ST_POV_READY); run(0.3f, 0, 0); save_ppm("23_pov_dusk");
    page_on_destroy(&g_page, NULL, NULL);
    fprintf(g_log, "frames=%d\n", g_frames);
    fclose(g_log);
    return 0;
}
