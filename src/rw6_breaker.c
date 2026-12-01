/*
 * rw6_breaker.c (v2 - Visual Polish & High-Speed Arcade Edition)
 *
 * Native 60 fps Sideways Crown Breaker for Redmi Watch 6 (miwear.watch.p65gl, fw 3.200.085)
 *   - Direct native optical crown input (MIWEAR_MSG_CROWN=2: events 17 BEGIN & 18 MOVE)
 *   - Snappy 60 fps arcade physics (4.8 -> 8.4 px/frame, sub-stepped <= 3.2px, combo ramp)
 *   - Built-in Montserrat 20 / 24 / 48 fonts (large, high-contrast arcade typography)
 *   - GPU-friendly visual polish:
 *       * 3D horizontal-gradient neon bricks + glowing bevel rims + cracked steel state
 *       * Multi-stage tile break animation (white-hot pop expand -> shatter shrink & fade)
 *       * 32-particle glowing shard burst pool + 5 expanding shockwave rings
 *       * 5-segment comet ball trails (cyan / molten gold on 3x+ combos / violet on slow-mo)
 *       * Micro screen shake + reactive neon arena rails + paddle recoil impact flash
 *       * Floating 24px score / combo / power-up popups + glowing life orbs HUD
 *       * Polished frosted-glass overlay card with huge 48px titles & big tap pills
 *
 * Zero external symbols (no libc / no libm / no __aeabi_*), zero .rel.rodata.
 */

#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"
#ifdef RW6_HOTLOAD_MODULE
#include "rw6_hotload.h"
#endif

#define SCREEN_W       432
#define SCREEN_H       514
#define APP_ID         0xC4u
#define PAGE_ID        0x00u

/* Sideways arena geometry (roomy 44px top HUD + rounded-corner safe margins) */
#define WALL_L         22.0f
#define WALL_T         46.0f
#define WALL_B         492.0f
#define PADDLE_X       386.0f
#define PADDLE_W       22.0f
#define PADDLE_H       96.0f
#define WIDE_EXTRA     24.0f
#define PADDLE_MIN_Y   WALL_T
#define PADDLE_MAX_Y   (WALL_B - PADDLE_H)

#define BALL_R         10.0f
#define MAX_BALLS      3
#define TRAIL_LEN      5
#define MAX_PICKUPS    2
#define PICKUP_R       16.0f

#define COLS           6
#define ROWS           8
#define BRICK_CNT      (COLS * ROWS)
#define BRICK_W        30.0f
#define BRICK_H        48.0f
#define BRICK_X0       34.0f
#define BRICK_Y0       54.0f
#define BRICK_DX       35.0f
#define BRICK_DY       54.0f

#define LIVES_INIT     3
#define MAX_LIVES      5

/* High-speed 60 fps arcade tuning (px per 16ms frame) */
#define HIT_SLACK      9.0f
#define SPEED_BASE     4.9f     /* ~300 px/s on L1 (2.4x snappier than v1!) */
#define SPEED_LVL_ADD  0.48f    /* scales up each level */
#define SPEED_SERVE_MAX 7.2f
#define SPEED_MAX      8.6f     /* ~520 px/s peak adrenaline */
#define SPEED_RAMP     0.0018f  /* steady speed creep per frame */
#define SLOW_FACTOR    0.62f
#define WIDE_FRAMES    900      /* 15 s at 60 fps */
#define SLOW_FRAMES    600      /* 10 s at 60 fps */
#define PICKUP_CHANCE  0.22f
#define PICKUP_SPEED   2.7f     /* crisp capsule drift */
#define MIN_VX         0.32f

/* Visual effect pools (pre-allocated, zero runtime alloc) */
#define MAX_PARTS      32
#define MAX_RINGS      5
#define MAX_POPUPS     4

#define PHASE_TITLE    0
#define PHASE_SERVE    1
#define PHASE_PLAY     2
#define PHASE_CLEAR    3
#define PHASE_OVER     4
#define PHASE_PAUSE    5

#define SENS_CNT       8

#define PK_WIDE        0
#define PK_MULTI       1
#define PK_SLOW        2
#define PK_LIFE        3

#define PI_F           3.14159265f

/* Diagnostic words at offset 0 of .data */
__attribute__((used, section(".data.00_diag")))
volatile uint32_t g_diag_stage  = 0x22220001u;
__attribute__((used, section(".data.01_diag")))
volatile uint32_t g_diag_lookup = 0u;

static char g_app_tag[]   = "ca.local.crownbreaker";
static char g_app_title[] = "Crown Breaker";
static char g_app_icon[]  = "/data/rw6_breaker_icon.png";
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

static const float SENS_TABLE[SENS_CNT] = {
    0.15f, 0.25f, 0.35f, 0.50f, 0.65f, 0.85f, 1.10f, 1.50f
};
static const char SENS_LABELS[SENS_CNT][12] = {
    "SENS 0.15", "SENS 0.25", "SENS 0.35", "SENS 0.50",
    "SENS 0.65", "SENS 0.85", "SENS 1.10", "SENS 1.50"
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

/* Tiny xorshift32 PRNG */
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

/* ---- Game & VFX state ---- */
typedef struct {
    float   x, y;
    uint8_t ch;
    uint8_t hp;
    uint8_t break_anim; /* 12..1: break pop + shrink/fade animation */
    uint8_t hit_flash;  /* 5..1: steel crack flash */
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
    int32_t  sens_idx;
    int32_t  dir_sign;

    /* Juice timers */
    uint8_t  shake;
    uint8_t  pad_flash;
    uint8_t  rail_l_flash;
    uint8_t  rail_t_flash;
    uint8_t  rail_b_flash;
    uint8_t  score_flash;
    uint8_t  ov_dirty;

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
static lv_obj_t *ui_btn_sens_dn = NULL;
static lv_obj_t *ui_btn_sens = NULL;
static lv_obj_t *ui_btn_sens_up = NULL;
static lv_obj_t *ui_lbl_sens = NULL;
static lv_obj_t *ui_btn_dir = NULL;
static lv_obj_t *ui_lbl_dir = NULL;

static char hud_l_buf[36];
static char hud_fx_buf[24];
static char ov_stats_buf[72];

/* ---- Neon Arcade Palette (deep left -> bright specular right + luminous rim) ---- */
static uint32_t brick_deep(uint8_t ch, uint8_t hp) {
    if (ch == 's') return hp >= 2 ? 0x00525D73u : 0x002B3140u;
    if (ch == 'c') return 0x00077294u;
    if (ch == 'm') return 0x008A1364u;
    if (ch == 'a') return 0x00A66005u;
    if (ch == 'l') return 0x0026850Eu;
    if (ch == 'v') return 0x004921A8u;
    if (ch == 'o') return 0x00A82610u;
    return 0x00077294u;
}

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
    if (ch == 's') return hp >= 2 ? 0x00EBF1FAu : 0x00FF9F2Eu; /* amber crack rim when damaged! */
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

/* ---- VFX Spawners ---- */
static void trigger_shake(uint8_t mag) {
    if (mag > G.shake) G.shake = mag;
}

static void spawn_particles(float x, float y, uint32_t col, int count, float min_spd, float max_spd, float base_sz) {
    int spawned = 0;
    for (int i = 0; i < MAX_PARTS && spawned < count; i++) {
        if (G.parts[i].life > 0) continue;
        float a = rand_f() * 2.0f * PI_F;
        float spd = min_spd + rand_f() * (max_spd - min_spd);
        G.parts[i].x = x;
        G.parts[i].y = y;
        G.parts[i].vx = f_cos(a) * spd;
        G.parts[i].vy = f_sin(a) * spd;
        G.parts[i].size = base_sz + rand_f() * 4.0f;
        G.parts[i].color = col;
        uint8_t lf = (uint8_t)(18 + (int)(rand_f() * 10.0f));
        G.parts[i].life = lf;
        G.parts[i].max_life = lf;
        spawned++;
    }
}

static void spawn_ring(float cx, float cy, uint32_t col) {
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
    G.rings[slot].life = 14;
    G.rings[slot].max_life = 14;
}

static void spawn_popup(float x, float y, uint32_t col, const char *txt) {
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
    pu->life = 34;
    pu->max_life = 34;
    char *p = fmt_s(pu->text, pu->text + sizeof(pu->text) - 1, txt);
    *p = '\0';
    if (ui_popups[slot]) {
        lv_label_set_text(ui_popups[slot], pu->text);
        lv_set_text_color(ui_popups[slot], col);
    }
}

static void spawn_score_popup(float x, float y, int32_t pts, int32_t combo) {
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
    for (int i = 0; i < MAX_PARTS; i++)  G.parts[i].life = 0;
    for (int i = 0; i < MAX_RINGS; i++)  G.rings[i].life = 0;
    for (int i = 0; i < MAX_POPUPS; i++) G.popups[i].life = 0;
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
        if (br->break_anim >= 10) {
            /* Stage 1: blazing white impact expansion pop! */
            lv_set_pos(o, (int32_t)br->x - 2, (int32_t)br->y - 2);
            lv_set_size(o, (int32_t)BRICK_W + 4, (int32_t)BRICK_H + 4);
            lv_set_bg_color(o, 0x00FFFFFFu);
            lv_set_bg_grad(o, LV_GRAD_DIR_HOR, 0x00FFFFFFu);
            lv_set_border_color(o, 0x00FFFFFFu);
            lv_set_opa(o, 255u);
        } else {
            /* Stage 2: neon shatter-implode & smooth fade out */
            float t = (float)br->break_anim / 9.0f; /* 1.0 -> 0.11 */
            int32_t w = (int32_t)(BRICK_W * (0.25f + 0.75f * t));
            int32_t h = (int32_t)(BRICK_H * (0.25f + 0.75f * t));
            int32_t x = (int32_t)(br->x + (BRICK_W - (float)w) * 0.5f);
            int32_t y = (int32_t)(br->y + (BRICK_H - (float)h) * 0.5f);
            uint32_t col = brick_bright(br->ch, 1);
            lv_set_pos(o, x, y);
            lv_set_size(o, w, h);
            lv_set_bg_color(o, col);
            lv_set_bg_grad(o, LV_GRAD_DIR_HOR, 0x00FFFFFFu);
            lv_set_border_color(o, 0x00FFFFFFu);
            lv_set_opa(o, (uint32_t)(t * 240.0f));
        }
    } else if (br->hp > 0) {
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
        lv_set_pos(o, (int32_t)br->x, (int32_t)br->y);
        lv_set_size(o, (int32_t)BRICK_W, (int32_t)BRICK_H);
        lv_set_opa(o, 255u);
        if (br->hit_flash > 0) {
            lv_set_bg_color(o, 0x00FFD27Au);
            lv_set_bg_grad(o, LV_GRAD_DIR_HOR, 0x00FFFFFFu);
            lv_set_border_color(o, 0x00FFFFFFu);
        } else {
            lv_set_bg_color(o, brick_deep(br->ch, br->hp));
            lv_set_bg_grad(o, LV_GRAD_DIR_HOR, brick_bright(br->ch, br->hp));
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
    G.pad_flash = 5;
    spawn_particles(G.balls[0].x, G.balls[0].y, 0x006FE6FFu, 5, 1.5f, 4.0f, 6.0f);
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
    G.score_flash = 10;
    G.pad_flash = 7;
    spawn_ring(px, py, col);
    spawn_particles(px, py, col, 8, 2.0f, 5.5f, 8.0f);
    spawn_popup(px - 32.0f, py, col, label);
}

static void break_brick(int idx) {
    brick_t *br = &G.bricks[idx];
    float cx = br->x + BRICK_W * 0.5f;
    float cy = br->y + BRICK_H * 0.5f;
    br->hp--;
    if (br->hp > 0) {
        /* 2-hit steel brick cracked! */
        br->hit_flash = 5;
        sync_brick_ui(idx);
        spawn_particles(cx, cy, 0x00FFB84Du, 5, 2.2f, 5.2f, 6.0f);
        trigger_shake(3);
        return;
    }

    G.left--;
    G.combo++;
    int32_t mult = G.combo < 5 ? G.combo : 5;
    int32_t base_pts = (br->ch == 's') ? 30 : 10;
    int32_t pts = base_pts * mult;
    G.score += pts;
    if (G.score > G.best) G.best = G.score;
    G.score_flash = 10;

    /* Slight adrenaline speed boost on combos */
    if (G.speed < SPEED_MAX) G.speed = f_min(SPEED_MAX, G.speed + 0.04f);

    /* Multi-stage shatter animation + burst particles + shockwave + popup */
    uint32_t col = brick_bright(br->ch, 1);
    br->break_anim = 12;
    sync_brick_ui(idx);
    spawn_particles(cx, cy, col, 6, 2.0f, 6.0f, 8.0f);
    spawn_ring(cx, cy, brick_rim(br->ch, 1));
    spawn_score_popup(cx, cy, pts, G.combo);
    trigger_shake((br->ch == 's' || G.combo >= 3) ? 5 : 3);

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

    /* Reactive neon walls */
    if (b->x - BALL_R < WALL_L) {
        b->x = WALL_L + BALL_R;
        b->vx = f_abs(b->vx);
        if (f_abs(b->vy) < 0.12f * speed) {
            b->vy = (rand_f() < 0.5f ? -1.0f : 1.0f) * 0.20f * speed;
        }
        G.rail_l_flash = 7;
        spawn_particles(WALL_L + 3.0f, b->y, 0x006FE6FFu, 3, 1.5f, 3.6f, 5.0f);
    }
    if (b->y - BALL_R < WALL_T) {
        b->y = WALL_T + BALL_R;
        b->vy = f_abs(b->vy);
        G.rail_t_flash = 7;
        spawn_particles(b->x, WALL_T + 3.0f, 0x006FE6FFu, 3, 1.5f, 3.6f, 5.0f);
    }
    if (b->y + BALL_R > WALL_B) {
        b->y = WALL_B - BALL_R;
        b->vy = -f_abs(b->vy);
        G.rail_b_flash = 7;
        spawn_particles(b->x, WALL_B - 3.0f, 0x006FE6FFu, 3, 1.5f, 3.6f, 5.0f);
    }

    /* Paddle bounce */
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
            G.combo = 0; /* reset combo streak on paddle return */
            G.pad_flash = 6;
            spawn_particles(PADDLE_X - 2.0f, b->y, G.wide > 0 ? 0x00FFD54Fu : 0x006FE6FFu, 5, 1.8f, 4.4f, 6.0f);
            return;
        }
    }

    hit_bricks(b, prev_x, prev_y);
}

static void step_vfx(void) {
    /* Tick brick break & crack animations */
    for (int i = 0; i < BRICK_CNT; i++) {
        brick_t *br = &G.bricks[i];
        if (br->break_anim > 0) {
            br->break_anim--;
            sync_brick_ui(i);
        }
        if (br->hit_flash > 0) {
            br->hit_flash--;
            if (br->hit_flash == 0) sync_brick_ui(i);
        }
    }

    /* Tick shatter particles */
    for (int i = 0; i < MAX_PARTS; i++) {
        particle_t *pt = &G.parts[i];
        if (pt->life == 0) continue;
        pt->life--;
        pt->x += pt->vx;
        pt->y += pt->vy;
        pt->vx = pt->vx * 0.93f + 0.04f;
        pt->vy *= 0.93f;
    }

    /* Tick shockwave rings */
    for (int i = 0; i < MAX_RINGS; i++) {
        if (G.rings[i].life > 0) G.rings[i].life--;
    }

    /* Tick floating popups */
    for (int i = 0; i < MAX_POPUPS; i++) {
        if (G.popups[i].life > 0) {
            G.popups[i].life--;
            G.popups[i].y -= 0.75f;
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
    static const uint32_t cols[4] = { 0x0018D8FFu, 0x00FF36B8u, 0x00FFD54Fu, 0x0065E82Au };
    for (int k = 0; k < 4; k++) {
        float fx = 100.0f + rand_f() * 200.0f;
        float fy = 110.0f + rand_f() * 290.0f;
        spawn_particles(fx, fy, cols[k], 8, 2.2f, 6.5f, 9.0f);
        spawn_ring(fx, fy, cols[k]);
    }
    trigger_shake(6);
}

static void step_game(void) {
    G.frame++;
    G.paddle_vel = G.paddle_vel * 0.5f + (G.paddle_y - G.last_pad_y) * 0.5f;
    G.last_pad_y = G.paddle_y;

    step_vfx();

    if (G.phase != PHASE_PLAY) return;

    if (G.wide > 0) G.wide--;
    if (G.slow > 0) G.slow--;

    G.speed = f_min(SPEED_MAX, G.speed + SPEED_RAMP);
    float speed = G.speed * (G.slow > 0 ? SLOW_FACTOR : 1.0f);

    /* Sub-step <= 3.2 px so high-speed balls never tunnel */
    int sub = (int)(speed / 3.2f) + 1;
    if (sub < 1) sub = 1;
    float frac = 1.0f / (float)sub;

    int alive_balls = 0;
    for (int bi = 0; bi < MAX_BALLS; bi++) {
        ball_t *b = &G.balls[bi];
        if (!b->active) continue;

        /* Record comet trail every 2nd frame for sleek tail */
        if ((G.frame & 1u) == 0u) {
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

    /* Move power-up capsules */
    float extra = pad_extra();
    for (int i = 0; i < MAX_PICKUPS; i++) {
        pickup_t *pk = &G.pickups[i];
        if (!pk->active) continue;
        pk->x += PICKUP_SPEED;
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
        trigger_shake(7);
        if (G.lives <= 0) {
            G.phase = PHASE_OVER;
            G.ov_dirty = 1;
            for (int i = 0; i < MAX_PICKUPS; i++) G.pickups[i].active = 0;
        } else {
            serve_ball();
        }
    }
}

/* ---- Rendering ---- */
static void update_paddle_ui(void) {
    if (!ui_pad) return;
    float extra = pad_extra();
    int32_t top = (int32_t)(G.paddle_y - extra) - 2;
    int32_t h   = (int32_t)(PADDLE_H + 2.0f * extra) + 4;
    if (top < 46) top = 46;
    if (top + h > SCREEN_H - 18) top = SCREEN_H - 18 - h;

    /* Recoil nudge +4px rightward on ball impact! */
    int32_t recoil = G.pad_flash > 3 ? 4 : (G.pad_flash > 0 ? 2 : 0);
    lv_set_pos(ui_pad, (int32_t)PADDLE_X - 2 + recoil, top);
    lv_obj_set_height(ui_pad, h);
    if (ui_pad_core) {
        int32_t ch = h - 24;
        if (ch < 22) ch = 22;
        lv_obj_set_height(ui_pad_core, ch);
    }

    uint32_t rim = 0x0078F2FFu;
    uint32_t bg0 = 0x000A2847u;
    uint32_t bg1 = 0x001CA8E8u;
    uint32_t glow = 0x0024D8FFu;
    if (G.pad_flash > 0) {
        rim = 0x00FFFFFFu;
        bg0 = 0x0058E6FFu;
        bg1 = 0x00FFFFFFu;
        glow = 0x00FFFFFFu;
    } else if (G.wide > 0) {
        int blink_off = (G.wide < 180) && (((G.frame >> 3) & 1u) != 0u);
        if (!blink_off) {
            rim = 0x00FFE47Au;
            bg0 = 0x005C3D08u;
            bg1 = 0x00FFB81Cu;
            glow = 0x00FFD54Fu;
        }
    }
    lv_set_bg_color(ui_pad, bg0);
    lv_set_bg_grad(ui_pad, LV_GRAD_DIR_HOR, bg1);
    lv_set_border_color(ui_pad, rim);
    lv_set_outline(ui_pad, 4u, glow, G.pad_flash > 0 ? 180u : 90u, 1u);
}

static void update_rails_and_shake(void) {
    if (ui_arena) {
        if (G.shake > 0) {
            int32_t mag = (int32_t)G.shake;
            int32_t sx = ((G.frame & 1u) ? mag : -mag);
            int32_t sy = ((G.frame & 2u) ? (mag >> 1) : -(mag >> 1));
            lv_set_translate(ui_arena, sx, sy);
        } else {
            lv_set_translate(ui_arena, 0, 0);
        }
    }

    if (ui_rail_l) {
        lv_set_bg_color(ui_rail_l, G.rail_l_flash > 0 ? 0x008CF7FFu : 0x001C3B70u);
        lv_set_outline(ui_rail_l, G.rail_l_flash > 0 ? 3u : 0u, 0x0038EEFFu, 150u, 0u);
    }
    if (ui_rail_t) {
        lv_set_bg_color(ui_rail_t, G.rail_t_flash > 0 ? 0x008CF7FFu : 0x001C3B70u);
        lv_set_outline(ui_rail_t, G.rail_t_flash > 0 ? 3u : 0u, 0x0038EEFFu, 150u, 0u);
    }
    if (ui_rail_b) {
        lv_set_bg_color(ui_rail_b, G.rail_b_flash > 0 ? 0x008CF7FFu : 0x001C3B70u);
        lv_set_outline(ui_rail_b, G.rail_b_flash > 0 ? 3u : 0u, 0x0038EEFFu, 150u, 0u);
    }
}

static void update_vfx_ui(void) {
    /* Particles */
    for (int i = 0; i < MAX_PARTS; i++) {
        lv_obj_t *o = ui_parts[i];
        if (!o) continue;
        particle_t *pt = &G.parts[i];
        if (pt->life > 0) {
            float t = (float)pt->life / (float)pt->max_life;
            int32_t sz = (int32_t)(pt->size * (0.30f + 0.70f * t));
            if (sz < 3) sz = 3;
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
            lv_set_pos(o, (int32_t)pt->x - (sz >> 1), (int32_t)pt->y - (sz >> 1));
            lv_set_size(o, sz, sz);
            lv_set_bg_color(o, pt->color);
            lv_set_opa(o, (uint32_t)(t * 255.0f));
        } else {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Expanding shockwave rings */
    for (int i = 0; i < MAX_RINGS; i++) {
        lv_obj_t *o = ui_rings[i];
        if (!o) continue;
        ring_t *rg = &G.rings[i];
        if (rg->life > 0) {
            float prog = 1.0f - ((float)rg->life / (float)rg->max_life); /* 0 -> 1 */
            int32_t d = 18 + (int32_t)(prog * 58.0f);
            uint32_t opa = (uint32_t)((1.0f - prog) * 235.0f);
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
            lv_set_pos(o, (int32_t)rg->cx - (d >> 1), (int32_t)rg->cy - (d >> 1));
            lv_set_size(o, d, d);
            lv_set_border_color(o, rg->color);
            lv_set_border_opa(o, opa);
        } else {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Floating score/combo popups */
    for (int i = 0; i < MAX_POPUPS; i++) {
        lv_obj_t *o = ui_popups[i];
        if (!o) continue;
        popup_t *pu = &G.popups[i];
        if (pu->life > 0) {
            float t = (float)pu->life / (float)pu->max_life;
            uint32_t opa = t > 0.65f ? 255u : (uint32_t)((t / 0.65f) * 255.0f);
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
            lv_set_pos(o, (int32_t)pu->x, (int32_t)pu->y);
            lv_set_text_opa(o, opa);
        } else {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void update_hud_and_overlay(void) {
    /* Left HUD: L1  1250 (24px bold, flashes gold on score) */
    if (ui_hud_l) {
        char *p = hud_l_buf, *end = hud_l_buf + sizeof(hud_l_buf) - 1;
        p = fmt_s(p, end, "L");
        p = fmt_i(p, end, G.level + 1);
        p = fmt_s(p, end, "  ");
        p = fmt_i(p, end, G.score);
        *p = '\0';
        lv_label_set_text(ui_hud_l, hud_l_buf);
        lv_set_text_color(ui_hud_l, G.score_flash > 0 ? 0x00FFD54Fu : 0x00F0F8FFu);
    }

    /* Active FX countdown label */
    if (ui_hud_fx) {
        char *p = hud_fx_buf, *end = hud_fx_buf + sizeof(hud_fx_buf) - 1;
        if (G.wide > 0) {
            p = fmt_s(p, end, "W");
            p = fmt_i(p, end, (G.wide + 59) / 60);
            if (G.slow > 0) p = fmt_s(p, end, " ");
        }
        if (G.slow > 0) {
            p = fmt_s(p, end, "S");
            p = fmt_i(p, end, (G.slow + 59) / 60);
        }
        *p = '\0';
        if (hud_fx_buf[0] != '\0') {
            lv_obj_clear_flag(ui_hud_fx, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(ui_hud_fx, hud_fx_buf);
            lv_set_text_color(ui_hud_fx, G.wide > 0 ? 0x00FFD54Fu : 0x00C49EFFu);
        } else {
            lv_obj_add_flag(ui_hud_fx, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Glowing life orbs (top right) */
    for (int i = 0; i < MAX_LIVES; i++) {
        lv_obj_t *o = ui_lives[i];
        if (!o) continue;
        if (i < G.lives) {
            lv_set_bg_color(o, 0x00FF3B6Bu);
            lv_set_border_color(o, 0x00FFC2D1u);
            lv_set_outline(o, 2u, 0x00FF3B6Bu, 110u, 0u);
        } else {
            lv_set_bg_color(o, 0x00111B33u);
            lv_set_border_color(o, 0x00263B63u);
            lv_set_outline(o, 0u, 0u, 0u, 0u);
        }
    }

    /* Pulsing TAP TO SERVE prompt */
    if (ui_serve) {
        if (G.phase == PHASE_SERVE) {
            lv_obj_clear_flag(ui_serve, LV_OBJ_FLAG_HIDDEN);
            int32_t pulse = (int32_t)((G.frame * 6u) & 255u);
            if (pulse > 127) pulse = 255 - pulse;
            lv_set_text_opa(ui_serve, (uint32_t)(135 + pulse));
        } else {
            lv_obj_add_flag(ui_serve, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Pause/Settings button visible only during active play or serve */
    if (ui_btn_pause) {
        if (G.phase == PHASE_PLAY || G.phase == PHASE_SERVE) {
            lv_obj_clear_flag(ui_btn_pause, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(ui_btn_pause, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Overlay card (only refresh text when phase changes) */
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
                lv_obj_set_y(ui_ov_title, 18);
                lv_label_set_text(ui_ov_title, "CROWN\nBREAKER");
                lv_set_text_color(ui_ov_title, 0x0038EEFFu);
                lv_set_border_color(ui_overlay, 0x002E8AE0u);
                lv_set_outline(ui_overlay, 4u, 0x001ED2FFu, 75u, 1u);
                p = fmt_s(p, end, "60 FPS ARCADE\nBEST  ");
                p = fmt_i(p, end, G.best);
                lv_set_bg_color(ui_ov_cta, 0x000EB8D4u);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x0044F5FFu);
                lv_label_set_text(ui_ov_cta_lbl, "TAP TO PLAY");
            } else if (G.phase == PHASE_PAUSE) {
                lv_obj_set_y(ui_ov_title, 44);
                lv_label_set_text(ui_ov_title, "PAUSED");
                lv_set_text_color(ui_ov_title, 0x0078F2FFu);
                lv_set_border_color(ui_overlay, 0x003D8CE0u);
                lv_set_outline(ui_overlay, 4u, 0x0038EEFFu, 85u, 1u);
                p = fmt_s(p, end, "CROWN SETTINGS\nSCORE  ");
                p = fmt_i(p, end, G.score);
                lv_set_bg_color(ui_ov_cta, 0x0016A34Au);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x004ADE80u);
                lv_label_set_text(ui_ov_cta_lbl, "RESUME");
            } else if (G.phase == PHASE_CLEAR) {
                lv_obj_set_y(ui_ov_title, 18);
                lv_label_set_text(ui_ov_title, "LEVEL\nCLEAR!");
                lv_set_text_color(ui_ov_title, 0x00FFD54Fu);
                lv_set_border_color(ui_overlay, 0x00FFB81Cu);
                lv_set_outline(ui_overlay, 4u, 0x00FFD54Fu, 90u, 1u);
                p = fmt_s(p, end, "SCORE  ");
                p = fmt_i(p, end, G.score);
                p = fmt_s(p, end, "\nBEST  ");
                p = fmt_i(p, end, G.best);
                lv_set_bg_color(ui_ov_cta, 0x00E0960Au);
                lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x00FFE169u);
                lv_label_set_text(ui_ov_cta_lbl, "NEXT LEVEL");
            } else {
                lv_obj_set_y(ui_ov_title, 18);
                lv_label_set_text(ui_ov_title, "GAME\nOVER");
                lv_set_text_color(ui_ov_title, 0x00FF4D79u);
                lv_set_border_color(ui_overlay, 0x00E03660u);
                lv_set_outline(ui_overlay, 4u, 0x00FF4D79u, 85u, 1u);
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

    /* Balls + comet trails */
    uint32_t trail_col = 0x0024D8FFu;
    uint32_t ball_rim  = 0x007CEBFFu;
    if (G.slow > 0) {
        trail_col = 0x00B07CFFu;
        ball_rim  = 0x00D4B8FFu;
    } else if (G.combo >= 3) {
        trail_col = 0x00FFC83Du;
        ball_rim  = 0x00FFE47Au;
    }

    static const int32_t trail_sz[TRAIL_LEN]  = { 16, 13, 10, 8, 6 };
    static const uint32_t trail_op[TRAIL_LEN] = { 135u, 100u, 70u, 45u, 25u };

    for (int i = 0; i < MAX_BALLS; i++) {
        ball_t *b = &G.balls[i];
        lv_obj_t *bo = ui_balls[i];
        if (b->active) {
            if (bo) {
                lv_obj_clear_flag(bo, LV_OBJ_FLAG_HIDDEN);
                lv_set_pos(bo, (int32_t)(b->x - BALL_R), (int32_t)(b->y - BALL_R));
                lv_set_border_color(bo, ball_rim);
                lv_set_outline(bo, 3u, trail_col, 115u, 0u);
            }
            for (int t = 0; t < TRAIL_LEN; t++) {
                lv_obj_t *to = ui_trails[i][t];
                if (!to) continue;
                if (G.phase == PHASE_PLAY && t < b->trail_cnt) {
                    int32_t sz = trail_sz[t];
                    lv_obj_clear_flag(to, LV_OBJ_FLAG_HIDDEN);
                    lv_set_pos(to, (int32_t)b->tx[t] - (sz >> 1), (int32_t)b->ty[t] - (sz >> 1));
                    lv_set_bg_color(to, trail_col);
                    lv_set_bg_opa(to, trail_op[t]);
                } else {
                    lv_obj_add_flag(to, LV_OBJ_FLAG_HIDDEN);
                }
            }
        } else {
            if (bo) lv_obj_add_flag(bo, LV_OBJ_FLAG_HIDDEN);
            for (int t = 0; t < TRAIL_LEN; t++) {
                if (ui_trails[i][t]) lv_obj_add_flag(ui_trails[i][t], LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    /* Power-up capsules */
    for (int i = 0; i < MAX_PICKUPS; i++) {
        lv_obj_t *o = ui_pickups[i];
        if (!o) continue;
        if (G.pickups[i].active) {
            uint32_t col = pickup_color(G.pickups[i].type);
            lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
            lv_set_pos(o, (int32_t)(G.pickups[i].x - PICKUP_R), (int32_t)(G.pickups[i].y - PICKUP_R));
            lv_set_bg_color(o, col);
            lv_set_outline(o, 3u, col, 110u, 1u);
            if (ui_pickup_lbl[i]) lv_label_set_text(ui_pickup_lbl[i], pickup_char(G.pickups[i].type));
        } else {
            lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if ((G.frame & 1u) == 0u || G.ov_dirty) {
        update_hud_and_overlay();
    }
}

/* ---- Direct Native Crown Callback (17 BEGIN & 18 MOVE) ---- */
static void on_crown_msg(const miwear_msg_t *msg) {
    if (!msg || !msg->payload) return;
    const rw6_crown_payload_t *cp = (const rw6_crown_payload_t *)msg->payload;
    if (cp->type == CROWN_EVT_BEGIN || cp->type == CROWN_EVT_MOVE) {
        float gain = SENS_TABLE[G.sens_idx] * (float)G.dir_sign;
        float dy = (float)cp->delta * gain;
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
static void on_screen_click(lv_event_t *e) {
    (void)e;
    if (G.phase == PHASE_TITLE || G.phase == PHASE_OVER) {
        start_game();
    } else if (G.phase == PHASE_PAUSE) {
        G.phase = G.prev_phase;
    } else if (G.phase == PHASE_CLEAR) {
        next_level();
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

static void on_sens_dn_click(lv_event_t *e) {
    (void)e;
    if (G.sens_idx > 0) G.sens_idx--;
    if (ui_lbl_sens) lv_label_set_text(ui_lbl_sens, SENS_LABELS[G.sens_idx]);
}

static void on_sens_up_click(lv_event_t *e) {
    (void)e;
    if (G.sens_idx < SENS_CNT - 1) G.sens_idx++;
    if (ui_lbl_sens) lv_label_set_text(ui_lbl_sens, SENS_LABELS[G.sens_idx]);
}

static void on_sens_click(lv_event_t *e) {
    (void)e;
    G.sens_idx = (G.sens_idx + 1) % SENS_CNT;
    if (ui_lbl_sens) lv_label_set_text(ui_lbl_sens, SENS_LABELS[G.sens_idx]);
}

static void on_dir_click(lv_event_t *e) {
    (void)e;
    G.dir_sign = -G.dir_sign;
    if (ui_lbl_dir) lv_label_set_text(ui_lbl_dir, G.dir_sign > 0 ? "DIR: NORM" : "DIR: INV");
}

static void on_frame_timer(lv_timer_t *t) {
    (void)t;
    step_game();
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

static int page_on_create(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)data;
    syslog(LOG_WARN, "[rw6_breaker] v2 page_on_create\n");

    if (G.sens_idx < 0 || G.sens_idx >= SENS_CNT) G.sens_idx = 2; /* default 0.35 */
    if (G.dir_sign != 1 && G.dir_sign != -1) G.dir_sign = 1;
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
    clear_vfx();
    for (int i = 0; i < MAX_BALLS; i++) G.balls[i].active = 0;
    for (int i = 0; i < MAX_PICKUPS; i++) G.pickups[i].active = 0;

    /* Cosmic deep-indigo gradient backdrop */
    ui_bg = make_rect(root, 0, 0, SCREEN_W, SCREEN_H, 0x00050816u, 0u, 0u, 0u);
    lv_set_bg_grad(ui_bg, LV_GRAD_DIR_VER, 0x000D1636u);
    lv_obj_add_flag(ui_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_bg, on_screen_click, LV_EVENT_CLICKED, NULL);

    /* Playfield arena container (translates cleanly for micro screen shake) */
    ui_arena = make_rect(ui_bg, 0, 0, SCREEN_W, SCREEN_H, 0x00000000u, 0u, 0u, 0u);
    lv_set_bg_opa(ui_arena, 0u);

    /* Subtle cyber grid lines inside arena */
    make_rect(ui_arena, 26, 158, 368, 1, 0x00101D3Du, 0u, 0u, 0u);
    make_rect(ui_arena, 26, 269, 368, 1, 0x00101D3Du, 0u, 0u, 0u);
    make_rect(ui_arena, 26, 380, 368, 1, 0x00101D3Du, 0u, 0u, 0u);
    make_rect(ui_arena, 258, 50, 1, 438, 0x00101D3Du, 0u, 0u, 0u);
    make_rect(ui_arena, 326, 50, 1, 438, 0x00101D3Du, 0u, 0u, 0u);

    /* Reactive neon arena rails (left, top, bottom) */
    ui_rail_l = make_rect(ui_arena, 17, 44, 4, 452, 0x001C3B70u, 2u, 0u, 0u);
    ui_rail_t = make_rect(ui_arena, 17, 44, 386, 4, 0x001C3B70u, 2u, 0u, 0u);
    ui_rail_b = make_rect(ui_arena, 17, 492, 386, 4, 0x001C3B70u, 2u, 0u, 0u);

    /* 6x8 3D neon brick pool */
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
            lv_set_bg_grad(ui_bricks[idx], LV_GRAD_DIR_HOR, 0x0018D8FFu);
        }
    }

    /* Expanding shockwave ring pool */
    for (int i = 0; i < MAX_RINGS; i++) {
        ui_rings[i] = make_rect(ui_arena, -80, -80, 24, 24, 0x00000000u, 999u, 3u, 0x00FFFFFFu);
        lv_set_bg_opa(ui_rings[i], 0u);
        lv_obj_add_flag(ui_rings[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Shatter particle shard pool */
    for (int i = 0; i < MAX_PARTS; i++) {
        ui_parts[i] = make_rect(ui_arena, -40, -40, 8, 8, 0x00FFFFFFu, 3u, 1u, 0x00FFFFFFu);
        lv_obj_add_flag(ui_parts[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Comet ball trail pool (created behind balls) */
    static const int32_t trail_sz[TRAIL_LEN] = { 16, 13, 10, 8, 6 };
    for (int i = 0; i < MAX_BALLS; i++) {
        for (int t = 0; t < TRAIL_LEN; t++) {
            int32_t sz = trail_sz[t];
            ui_trails[i][t] = make_rect(ui_arena, -40, -40, sz, sz, 0x0024D8FFu, 99u, 0u, 0u);
            lv_obj_add_flag(ui_trails[i][t], LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Power-up capsule pool (32x32 glowing badges with 20px bold letters) */
    for (int i = 0; i < MAX_PICKUPS; i++) {
        ui_pickups[i] = make_rect(ui_arena, -60, -60, 32, 32, 0x001ED2FFu, 16u, 2u, 0x00FFFFFFu);
        lv_obj_add_flag(ui_pickups[i], LV_OBJ_FLAG_HIDDEN);
        ui_pickup_lbl[i] = lv_label_create(ui_pickups[i]);
        lv_set_text_font(ui_pickup_lbl[i], LV_FONT_MONTSERRAT_20);
        lv_set_text_color(ui_pickup_lbl[i], 0x00050816u);
        lv_obj_align(ui_pickup_lbl[i], LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(ui_pickup_lbl[i], LV_OBJ_FLAG_CLICKABLE);
    }

    /* Glowing Ball pool (20x20 with neon halo) */
    for (int i = 0; i < MAX_BALLS; i++) {
        ui_balls[i] = make_rect(ui_arena, -60, -60, 20, 20, 0x00FFFFFFu, 10u, 2u, 0x007CEBFFu);
        lv_set_outline(ui_balls[i], 3u, 0x0024D8FFu, 115u, 0u);
        lv_obj_add_flag(ui_balls[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Cyber-neon right-edge paddle with bright energy core */
    ui_pad = make_rect(ui_arena, (int32_t)PADDLE_X - 2, (int32_t)G.paddle_y - 2,
                       (int32_t)PADDLE_W, (int32_t)PADDLE_H + 4,
                       0x000A2847u, 11u, 3u, 0x0078F2FFu);
    lv_set_bg_grad(ui_pad, LV_GRAD_DIR_HOR, 0x001CA8E8u);
    lv_set_outline(ui_pad, 4u, 0x0024D8FFu, 90u, 1u);
    ui_pad_core = make_rect(ui_pad, 0, 0, 6, (int32_t)PADDLE_H - 24, 0x00E6FBFFu, 3u, 0u, 0u);
    lv_obj_align(ui_pad_core, LV_ALIGN_CENTER, 0, 0);

    /* Floating score / combo / power-up popups (24px bold!) */
    for (int i = 0; i < MAX_POPUPS; i++) {
        ui_popups[i] = lv_label_create(ui_arena);
        lv_set_text_font(ui_popups[i], LV_FONT_MONTSERRAT_24);
        lv_set_text_color(ui_popups[i], 0x00FFD54Fu);
        lv_obj_add_flag(ui_popups[i], LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(ui_popups[i], LV_OBJ_FLAG_CLICKABLE);
    }

    /* ---- Top HUD bar (outside shake container, large 24px / 20px fonts) ---- */
    ui_hud_l = lv_label_create(ui_bg);
    lv_set_pos(ui_hud_l, 48, 9);
    lv_set_text_font(ui_hud_l, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_hud_l, 0x00F0F8FFu);
    lv_obj_clear_flag(ui_hud_l, LV_OBJ_FLAG_CLICKABLE);

    /* Mid-game Pause / Crown Settings pill button */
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

    /* Large pulsing TAP TO SERVE prompt */
    ui_serve = lv_label_create(ui_bg);
    lv_set_pos(ui_serve, 240, 236);
    lv_obj_set_width(ui_serve, 128);
    lv_set_text_font(ui_serve, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_serve, 0x007CEBFFu);
    lv_obj_set_local_style_prop(ui_serve, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_label_set_text(ui_serve, "TAP TO\nSERVE");
    lv_obj_add_flag(ui_serve, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(ui_serve, LV_OBJ_FLAG_CLICKABLE);

    /* ---- Frosted-glass Arcade Overlay Card (inset left so live paddle stays visible!) ---- */
    ui_overlay = make_rect(ui_bg, 14, 52, 358, 412, 0x000B1530u, 26u, 3u, 0x002E8AE0u);
    lv_set_bg_grad(ui_overlay, LV_GRAD_DIR_VER, 0x00060B1Cu);
    lv_set_bg_opa(ui_overlay, 238u);
    lv_set_outline(ui_overlay, 4u, 0x001ED2FFu, 75u, 1u);
    lv_obj_add_flag(ui_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_overlay, on_screen_click, LV_EVENT_CLICKED, NULL);

    ui_ov_title = lv_label_create(ui_overlay);
    lv_set_pos(ui_ov_title, 6, 18);
    lv_obj_set_width(ui_ov_title, 340);
    lv_set_text_font(ui_ov_title, LV_FONT_MONTSERRAT_48);
    lv_set_text_color(ui_ov_title, 0x0038EEFFu);
    lv_obj_set_local_style_prop(ui_ov_title, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_obj_set_local_style_prop(ui_ov_title, LV_STYLE_TEXT_LINE_SPACE, (uint32_t)(-4), 0);
    lv_obj_clear_flag(ui_ov_title, LV_OBJ_FLAG_CLICKABLE);

    ui_ov_stats = lv_label_create(ui_overlay);
    lv_set_pos(ui_ov_stats, 10, 134);
    lv_obj_set_width(ui_ov_stats, 332);
    lv_set_text_font(ui_ov_stats, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_ov_stats, 0x00EAF4FFu);
    lv_obj_set_local_style_prop(ui_ov_stats, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_obj_set_local_style_prop(ui_ov_stats, LV_STYLE_TEXT_LINE_SPACE, 4u, 0);
    lv_obj_clear_flag(ui_ov_stats, LV_OBJ_FLAG_CLICKABLE);

    /* Big glowing CTA pill button */
    ui_ov_cta = make_rect(ui_overlay, 36, 210, 280, 58, 0x000EB8D4u, 29u, 2u, 0x00D8FBFFu);
    lv_set_bg_grad(ui_ov_cta, LV_GRAD_DIR_HOR, 0x0044F5FFu);
    lv_obj_add_flag(ui_ov_cta, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_ov_cta, on_screen_click, LV_EVENT_CLICKED, NULL);
    ui_ov_cta_lbl = lv_label_create(ui_ov_cta);
    lv_set_text_font(ui_ov_cta_lbl, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_ov_cta_lbl, 0x00050816u);
    lv_obj_align(ui_ov_cta_lbl, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_ov_cta_lbl, LV_OBJ_FLAG_CLICKABLE);

    /* Dedicated Crown Sensitivity stepper row: [ - ] [ SENS 0.35 ] [ + ] */
    ui_btn_sens_dn = make_rect(ui_overlay, 14, 282, 62, 52, 0x0019447Au, 14u, 2u, 0x004DA6FFu);
    lv_set_bg_grad(ui_btn_sens_dn, LV_GRAD_DIR_VER, 0x00102A4Du);
    lv_obj_add_flag(ui_btn_sens_dn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_sens_dn, on_sens_dn_click, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *l = lv_label_create(ui_btn_sens_dn);
        lv_set_text_font(l, LV_FONT_MONTSERRAT_24);
        lv_set_text_color(l, 0x00FFFFFFu);
        lv_label_set_text(l, "-");
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }

    ui_btn_sens = make_rect(ui_overlay, 84, 282, 184, 52, 0x0010294Au, 14u, 2u, 0x002B6BB0u);
    lv_obj_add_flag(ui_btn_sens, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_sens, on_sens_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_sens = lv_label_create(ui_btn_sens);
    lv_set_text_font(ui_lbl_sens, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_sens, 0x007CEBFFu);
    lv_label_set_text(ui_lbl_sens, SENS_LABELS[G.sens_idx]);
    lv_obj_align(ui_lbl_sens, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_sens, LV_OBJ_FLAG_CLICKABLE);

    ui_btn_sens_up = make_rect(ui_overlay, 276, 282, 62, 52, 0x0019447Au, 14u, 2u, 0x004DA6FFu);
    lv_set_bg_grad(ui_btn_sens_up, LV_GRAD_DIR_VER, 0x00102A4Du);
    lv_obj_add_flag(ui_btn_sens_up, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_sens_up, on_sens_up_click, LV_EVENT_CLICKED, NULL);
    {
        lv_obj_t *l = lv_label_create(ui_btn_sens_up);
        lv_set_text_font(l, LV_FONT_MONTSERRAT_24);
        lv_set_text_color(l, 0x00FFFFFFu);
        lv_label_set_text(l, "+");
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }

    /* Bottom row: Direction toggle + live crown test cue pointing to paddle */
    ui_btn_dir = make_rect(ui_overlay, 14, 344, 178, 48, 0x00332366u, 14u, 2u, 0x008A68E8u);
    lv_set_bg_grad(ui_btn_dir, LV_GRAD_DIR_VER, 0x00211647u);
    lv_obj_add_flag(ui_btn_dir, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_dir, on_dir_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_dir = lv_label_create(ui_btn_dir);
    lv_set_text_font(ui_lbl_dir, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_lbl_dir, 0x00FFFFFFu);
    lv_label_set_text(ui_lbl_dir, G.dir_sign > 0 ? "DIR: NORM" : "DIR: INV");
    lv_obj_align(ui_lbl_dir, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_dir, LV_OBJ_FLAG_CLICKABLE);

    {
        lv_obj_t *cue = lv_label_create(ui_overlay);
        lv_set_pos(cue, 200, 356);
        lv_obj_set_width(cue, 140);
        lv_set_text_font(cue, LV_FONT_MONTSERRAT_20);
        lv_set_text_color(cue, 0x007CEBFFu);
        lv_obj_set_local_style_prop(cue, LV_STYLE_TEXT_ALIGN, 2u, 0);
        lv_label_set_text(cue, "TURN ->");
        lv_obj_clear_flag(cue, LV_OBJ_FLAG_CLICKABLE);
    }

    /* Show level 1 brick wall behind title card */
    build_level();
    update_hud_and_overlay();
    render_frame();

    /* Subscribe to direct native crown events & start 60 fps loop */
    g_crown_sub = msg_subscribe(MIWEAR_MSG_CROWN, on_crown_msg, NULL, NULL);
    g_frame_timer = lv_timer_create(on_frame_timer, 16u, NULL);
    return 0;
}

static int page_on_destroy(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)root; (void)data;
    syslog(LOG_WARN, "[rw6_breaker] v3 page_on_destroy\n");
    if (g_frame_timer) { lv_timer_delete(g_frame_timer); g_frame_timer = NULL; }
    if (g_crown_sub)   { msg_unsubscribe(g_crown_sub);   g_crown_sub = NULL; }
    /* Persist crown sensitivity, direction & best score */
    {
        void *fp = fw_fopen("/data/native/cb.cfg", "wb");
        if (fp) {
            int32_t cfg[3] = { G.sens_idx, G.dir_sign, G.best };
            fw_fwrite(cfg, 4u, 3u, fp);
            fw_fflush(fp);
            fw_fclose(fp);
        }
    }
    ui_bg = ui_arena = ui_rail_l = ui_rail_t = ui_rail_b = NULL;
    ui_pad = ui_pad_core = ui_hud_l = ui_hud_fx = ui_btn_pause = ui_serve = NULL;
    ui_overlay = ui_ov_title = ui_ov_stats = ui_ov_cta = ui_ov_cta_lbl = NULL;
    ui_btn_sens_dn = ui_btn_sens = ui_btn_sens_up = ui_lbl_sens = ui_btn_dir = ui_lbl_dir = NULL;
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

__attribute__((constructor, used))
int module_initialize(void) {
    (void)g_app_tag; (void)g_app_icon; (void)g_page_name;
    (void)app_get_name; (void)g_boot_timer;
    G.sens_idx = 2; /* 0.35 */
    G.dir_sign = 1;
    G.best = 0;
    /* Load persisted settings/high-score if present */
    void *fp = fw_fopen("/data/native/cb.cfg", "rb");
    if (fp) {
        int32_t cfg[3];
        if (fw_fread(cfg, 4u, 3u, fp) == 3u) {
            if (cfg[0] >= 0 && cfg[0] < SENS_CNT) G.sens_idx = cfg[0];
            if (cfg[1] == 1 || cfg[1] == -1)      G.dir_sign = cfg[1];
            if (cfg[2] >= 0 && cfg[2] < 9999999)  G.best     = cfg[2];
        }
        fw_fclose(fp);
    }
    g_bound_hooks = rw6_read_hooks_ptr("/tmp/cb_hooks.ptr");
    if (g_bound_hooks) {
        g_bound_hooks->version    = 6u;
        g_bound_hooks->on_create  = page_on_create;
        g_bound_hooks->on_destroy = page_on_destroy;
        g_bound_hooks->on_signal  = page_on_signal;
        g_diag_stage = 0x66660006u;
        syslog(LOG_WARN, "[cb_game] bound v6 (v3 baseline) to hooks=%p\n", (void *)g_bound_hooks);
    } else {
        g_diag_stage = 0xEEEEEEEEu;
        syslog(LOG_WARN, "[cb_game] hooks ptr missing!\n");
    }
    return 0;
}

__attribute__((destructor, used))
void module_uninitialize(void) {
    /* Persist settings & high score before unloading */
    void *fp = fw_fopen("/data/native/cb.cfg", "wb");
    if (fp) {
        int32_t cfg[3] = { G.sens_idx, G.dir_sign, G.best };
        fw_fwrite(cfg, 4u, 3u, fp);
        fw_fflush(fp);
        fw_fclose(fp);
    }
    if (g_bound_hooks && g_bound_hooks->magic == RW6_HOOKS_MAGIC) {
        g_bound_hooks->on_create  = NULL;
        g_bound_hooks->on_destroy = NULL;
        g_bound_hooks->on_signal  = NULL;
    }
    syslog(LOG_WARN, "[cb_game] v3 unbound & unloaded\n");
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
    syslog(LOG_WARN, "[rw6_breaker] v3 installed app_id=0x%x lookup=%p\n", APP_ID, (void *)(uintptr_t)g_diag_lookup);
}

static void on_boot_timer(lv_timer_t *t) {
    (void)t;
    if (g_boot_timer) { lv_timer_delete(g_boot_timer); g_boot_timer = NULL; }
    register_app();
}

__attribute__((constructor, used))
int module_initialize(void) {
    G.sens_idx = 2; /* 0.35 */
    G.dir_sign = 1;
    G.best = 0;
    g_diag_stage = 0x11110003u;
    g_boot_timer = lv_timer_create(on_boot_timer, 400u, NULL);
    return 0;
}

__attribute__((destructor, used))
void module_uninitialize(void) {
    syslog(LOG_WARN, "[rw6_breaker] v3 unloaded\n");
}

#endif
