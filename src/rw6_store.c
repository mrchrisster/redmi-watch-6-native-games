/*
 * native/rw6_store.c
 *
 * Native Apps Store / GitHub OTA Updater for Redmi Watch 6 (fw 3.200.085)
 *   - Lives permanently in the App Menu (APP_ID = 0xC3, "Native Apps")
 *   - Fetches plain-text catalog.txt from public GitHub repo over HTTPS
 *     (via built-in curl 7.86 + mbedTLS over Gadgetbridge Net Proxy)
 *   - Downloads icon + host + hot-reloadable game ELF asynchronously
 *     (background sh script polled by 200ms LVGL timer, zero UI freeze)
 *   - Verifies ELF magic (\x7fELF) before insmod, hot-reloads via rmmod + insmod
 *     with ZERO watch-face changes and ZERO reboots!
 *
 * Zero external symbols, zero .rel.rodata.
 */

#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"

#define SCREEN_W      432
#define SCREEN_H      514
#define APP_ID        0xC3u
#define PAGE_ID       0x00u

#define MAX_APPS      3
#define ST_IDLE       0
#define ST_FETCH_CAT  1
#define ST_DL_ICON    2
#define ST_DL_HOST    3
#define ST_DL_GAME    4

static const char DEFAULT_CATALOG_URL[] =
    "https://raw.githubusercontent.com/mrchrisster/redmi-watch-6-native-games/main/catalog.txt";

__attribute__((used, section(".data.00_diag")))
volatile uint32_t g_diag_stage = 0xC3000001u;

static char g_app_tag[]   = "ca.local.rw6store";
static char g_app_title[] = "Native Apps";
static char g_app_icon[]  = "/data/native/store_icon.png";
static char g_page_name[] = "main";

typedef struct {
    char id[16];
    char name[28];
    char ver[12];
    char inst_ver[12];
    char host_mod[24];
    char game_mod[24];
    char host_url[180];
    char game_url[180];
    char icon_url[180];
    uint8_t host_loaded;
    uint8_t game_loaded;
} store_app_t;

static struct {
    uint8_t     state;
    int32_t     active_idx;
    int32_t     app_cnt;
    uint32_t    ticks;
    uint32_t    dl_ticks;
    char        catalog_url[192];
    store_app_t apps[MAX_APPS];
} S;

static lv_timer_t *g_boot_timer = NULL;
static lv_timer_t *g_poll_timer = NULL;

static lv_obj_t *ui_bg = NULL;
static lv_obj_t *ui_status = NULL;
static lv_obj_t *ui_cards[MAX_APPS];
static lv_obj_t *ui_card_name[MAX_APPS];
static lv_obj_t *ui_card_ver[MAX_APPS];
static lv_obj_t *ui_card_btn[MAX_APPS];
static lv_obj_t *ui_card_blbl[MAX_APPS];
static lv_obj_t *ui_btn_ref = NULL;
static lv_obj_t *ui_lbl_ref = NULL;

static char g_buf[2048];
static char g_cmd[512];
static char g_path[128];
static char g_status_buf[96];
static char g_ver_buf[MAX_APPS][40];
static uint8_t g_cp_buf[1024];

/* ---- Zero-libc string helpers ---- */
static uint32_t s_len(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static char *s_cat(char *p, char *end, const char *s) {
    while (*s && p < end) *p++ = *s++;
    *p = '\0';
    return p;
}

static int s_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int s_contains(const char *hay, const char *ndl) {
    if (!ndl[0]) return 1;
    for (uint32_t i = 0; hay[i]; i++) {
        uint32_t j = 0;
        while (ndl[j] && hay[i + j] == ndl[j]) j++;
        if (!ndl[j]) return 1;
    }
    return 0;
}

static int read_file_str(const char *path, char *out, uint32_t cap) {
    if (cap == 0) return -1;
    out[0] = '\0';
    void *fp = fw_fopen(path, "rb");
    if (!fp) return -1;
    uint32_t n = fw_fread(out, 1u, cap - 1u, fp);
    fw_fclose(fp);
    out[n] = '\0';
    return (int)n;
}

static int write_file_str(const char *path, const char *data) {
    void *fp = fw_fopen(path, "wb");
    if (!fp) return -1;
    uint32_t n = s_len(data);
    if (n > 0) fw_fwrite(data, 1u, n, fp);
    fw_fflush(fp);
    fw_fclose(fp);
    return 0;
}

static void trim_line(char *s) {
    uint32_t n = s_len(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

static int file_has_magic(const char *path, uint8_t b0, uint8_t b1, uint8_t b2, uint8_t b3) {
    void *fp = fw_fopen(path, "rb");
    if (!fp) return 0;
    uint8_t h[4] = { 0, 0, 0, 0 };
    uint32_t n = fw_fread(h, 1u, 4u, fp);
    fw_fclose(fp);
    return (n == 4u && h[0] == b0 && h[1] == b1 && h[2] == b2 && h[3] == b3);
}

static int copy_file(const char *src, const char *dst) {
    void *in = fw_fopen(src, "rb");
    if (!in) return -1;
    void *out = fw_fopen(dst, "wb");
    if (!out) {
        fw_fclose(in);
        return -1;
    }
    uint32_t total = 0u;
    for (;;) {
        uint32_t n = fw_fread(g_cp_buf, 1u, sizeof(g_cp_buf), in);
        if (n == 0u) break;
        if (fw_fwrite(g_cp_buf, 1u, n, out) != n) {
            fw_fclose(in);
            fw_fclose(out);
            return -1;
        }
        total += n;
    }
    fw_fflush(out);
    fw_fclose(out);
    fw_fclose(in);
    return total > 0u ? 0 : -1;
}

static int file_exists(const char *path) {
    void *fp = fw_fopen(path, "rb");
    if (!fp) return 0;
    fw_fclose(fp);
    return 1;
}

static void set_status(const char *txt, uint32_t col) {
    if (!ui_status) return;
    lv_label_set_text(ui_status, txt);
    lv_set_text_color(ui_status, col);
}

static void load_repo_url(void) {
    if (read_file_str("/data/native/repo.txt", S.catalog_url, sizeof(S.catalog_url)) > 8) {
        trim_line(S.catalog_url);
        if (S.catalog_url[0] == 'h') return;
    }
    char *p = S.catalog_url;
    s_cat(p, S.catalog_url + sizeof(S.catalog_url) - 1, DEFAULT_CATALOG_URL);
}

/* ---- Local status & autoload helpers ---- */
static void refresh_local_states(void) {
    nsh_system("lsmod > /tmp/rw6_lm.txt");
    read_file_str("/tmp/rw6_lm.txt", g_buf, sizeof(g_buf));

    for (int i = 0; i < S.app_cnt; i++) {
        store_app_t *a = &S.apps[i];
        a->host_loaded = (uint8_t)s_contains(g_buf, a->host_mod);
        a->game_loaded = (uint8_t)s_contains(g_buf, a->game_mod);

        char *p = g_path;
        p = s_cat(p, g_path + sizeof(g_path) - 1, "/data/native/");
        p = s_cat(p, g_path + sizeof(g_path) - 1, a->id);
        s_cat(p, g_path + sizeof(g_path) - 1, ".ver");
        if (read_file_str(g_path, a->inst_ver, sizeof(a->inst_ver)) > 0) {
            trim_line(a->inst_ver);
        } else {
            a->inst_ver[0] = '\0';
        }
    }
}

static void ensure_autoload(const char *host_mod) {
    read_file_str("/data/native/autoload.txt", g_buf, sizeof(g_buf));
    if (s_contains(g_buf, host_mod)) return;
    char *p = g_buf + s_len(g_buf);
    char *end = g_buf + sizeof(g_buf) - 1;
    if (p > g_buf && p[-1] != '\n') p = s_cat(p, end, "\n");
    p = s_cat(p, end, host_mod);
    s_cat(p, end, "\n");
    write_file_str("/data/native/autoload.txt", g_buf);
}

/* ---- Async background download via NSH curl ---- */
static void start_dl(const char *url, uint8_t next_state) {
    S.state = next_state;
    S.dl_ticks = 0;
    fw_remove("/tmp/rw6_dl.out");
    fw_remove("/tmp/rw6_dl.done");

    char *p = g_cmd, *end = g_cmd + sizeof(g_cmd) - 1;
    p = s_cat(p, end, "curl -k -L -s --max-time 25 -o /tmp/rw6_dl.out ");
    p = s_cat(p, end, url);
    p = s_cat(p, end, "\necho $? > /tmp/rw6_dl.done\n");
    write_file_str("/tmp/rw6_dl.sh", g_cmd);
    nsh_system("sh /tmp/rw6_dl.sh &");
}

/* ---- Parse pipe-separated catalog.txt ---- */
static const char *next_field(const char *p, char *dst, uint32_t cap) {
    uint32_t i = 0;
    while (*p && *p != '|' && *p != '\n' && *p != '\r') {
        if (i + 1 < cap) dst[i++] = *p;
        p++;
    }
    dst[i] = '\0';
    if (*p == '|') p++;
    return p;
}

static void parse_catalog(const char *raw) {
    S.app_cnt = 0;
    const char *p = raw;
    while (*p && S.app_cnt < MAX_APPS) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        if (*p == '#') {
            while (*p && *p != '\n') p++;
            continue;
        }
        store_app_t *a = &S.apps[S.app_cnt];
        p = next_field(p, a->id, sizeof(a->id));
        p = next_field(p, a->name, sizeof(a->name));
        p = next_field(p, a->ver, sizeof(a->ver));
        p = next_field(p, a->host_mod, sizeof(a->host_mod));
        p = next_field(p, a->game_mod, sizeof(a->game_mod));
        p = next_field(p, a->host_url, sizeof(a->host_url));
        p = next_field(p, a->game_url, sizeof(a->game_url));
        p = next_field(p, a->icon_url, sizeof(a->icon_url));
        while (*p && *p != '\n') p++;
        if (a->id[0] && a->name[0] && a->game_url[0]) {
            S.app_cnt++;
        }
    }
}

/* ---- UI Rendering ---- */
static void render_cards(void) {
    int busy = (S.state != ST_IDLE);
    if (ui_lbl_ref) lv_label_set_text(ui_lbl_ref, busy ? "WORKING..." : "REFRESH");

    for (int i = 0; i < MAX_APPS; i++) {
        if (!ui_cards[i]) continue;
        if (i >= S.app_cnt) {
            lv_obj_add_flag(ui_cards[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(ui_cards[i], LV_OBJ_FLAG_HIDDEN);
        store_app_t *a = &S.apps[i];
        lv_label_set_text(ui_card_name[i], a->name);

        char *p = g_ver_buf[i], *end = g_ver_buf[i] + sizeof(g_ver_buf[i]) - 1;
        int installed = (a->inst_ver[0] != '\0' && a->host_loaded);
        int up_to_date = (installed && s_eq(a->inst_ver, a->ver));

        p = s_cat(p, end, "v");
        p = s_cat(p, end, a->ver);
        if (up_to_date) {
            s_cat(p, end, "  (installed)");
            lv_set_text_color(ui_card_ver[i], 0x008FF0A4u);
            lv_set_bg_color(ui_card_btn[i], 0x001B4578u);
            lv_set_border_color(ui_card_btn[i], 0x0052A8FFu);
            lv_label_set_text(ui_card_blbl[i], "RELOAD");
        } else if (installed) {
            p = s_cat(p, end, " (was v");
            p = s_cat(p, end, a->inst_ver);
            s_cat(p, end, ")");
            lv_set_text_color(ui_card_ver[i], 0x00FFD54Fu);
            lv_set_bg_color(ui_card_btn[i], 0x00C47D0Au);
            lv_set_border_color(ui_card_btn[i], 0x00FFE169u);
            lv_label_set_text(ui_card_blbl[i], "UPDATE");
        } else {
            s_cat(p, end, "  (available)");
            lv_set_text_color(ui_card_ver[i], 0x0099D6FFu);
            lv_set_bg_color(ui_card_btn[i], 0x00148040u);
            lv_set_border_color(ui_card_btn[i], 0x006EF5A8u);
            lv_label_set_text(ui_card_blbl[i], "GET");
        }
        lv_label_set_text(ui_card_ver[i], g_ver_buf[i]);
    }
}

static void finish_install_app(store_app_t *a) {
    /* Verify ELF magic before touching insmod/rmmod */
    if (!file_has_magic("/tmp/rw6_dl.out", 0x7Fu, 'E', 'L', 'F')) {
        set_status("Bad game ELF (404?)", 0x00FF6B8Au);
        S.state = ST_IDLE;
        render_cards();
        return;
    }

    /* Copy downloaded game ELF from tmpfs into /data/native/<game_mod>.elf */
    char *p = g_path, *end = g_path + sizeof(g_path) - 1;
    p = s_cat(p, end, "/data/native/");
    p = s_cat(p, end, a->game_mod);
    s_cat(p, end, ".elf");
    if (copy_file("/tmp/rw6_dl.out", g_path) != 0 || !file_has_magic(g_path, 0x7Fu, 'E', 'L', 'F')) {
        set_status("Copy game ELF failed", 0x00FF6B8Au);
        S.state = ST_IDLE;
        render_cards();
        return;
    }

    /* Check lsmod, hot-swap game module & load host if needed */
    nsh_system("lsmod > /tmp/rw6_lm.txt");
    read_file_str("/tmp/rw6_lm.txt", g_buf, sizeof(g_buf));

    if (s_contains(g_buf, a->game_mod)) {
        char *c = g_cmd, *ce = g_cmd + sizeof(g_cmd) - 1;
        c = s_cat(c, ce, "rmmod ");
        s_cat(c, ce, a->game_mod);
        nsh_system(g_cmd);
    }

    if (!s_contains(g_buf, a->host_mod)) {
        char *c = g_cmd, *ce = g_cmd + sizeof(g_cmd) - 1;
        c = s_cat(c, ce, "insmod /data/native/");
        c = s_cat(c, ce, a->host_mod);
        c = s_cat(c, ce, ".elf ");
        s_cat(c, ce, a->host_mod);
        nsh_system(g_cmd);
        ensure_autoload(a->host_mod);
    }

    /* Load the new game module (binds into host's hooks vtable!) */
    {
        char *c = g_cmd, *ce = g_cmd + sizeof(g_cmd) - 1;
        c = s_cat(c, ce, "insmod /data/native/");
        c = s_cat(c, ce, a->game_mod);
        c = s_cat(c, ce, ".elf ");
        s_cat(c, ce, a->game_mod);
        nsh_system(g_cmd);
    }

    /* Persist installed version */
    p = g_path;
    p = s_cat(p, end, "/data/native/");
    p = s_cat(p, end, a->id);
    s_cat(p, end, ".ver");
    write_file_str(g_path, a->ver);

    S.state = ST_IDLE;
    refresh_local_states();
    render_cards();

    if (!a->game_loaded) {
        set_status("Reload failed - reboot", 0x00FF6B8Au);
        return;
    }

    char *sp = g_status_buf, *se = g_status_buf + sizeof(g_status_buf) - 1;
    sp = s_cat(sp, se, a->name);
    sp = s_cat(sp, se, " v");
    sp = s_cat(sp, se, a->ver);
    s_cat(sp, se, " READY!");
    set_status(g_status_buf, 0x008FF0A4u);
}

static void on_poll_timer(lv_timer_t *t) {
    (void)t;
    S.ticks++;
    if (S.state == ST_IDLE) return;
    S.dl_ticks++;

    /* Check if background curl finished */
    char rc_buf[16];
    if (read_file_str("/tmp/rw6_dl.done", rc_buf, sizeof(rc_buf)) < 0) {
        if (S.dl_ticks > 150u) { /* 30s safety timeout */
            S.state = ST_IDLE;
            set_status("Timeout - check Net Proxy", 0x00FF6B8Au);
            render_cards();
        }
        return;
    }
    trim_line(rc_buf);
    int curl_ok = (rc_buf[0] == '0' && rc_buf[1] == '\0');

    if (S.state == ST_FETCH_CAT) {
        if (!curl_ok) {
            S.state = ST_IDLE;
            set_status("Offline - check Net Proxy", 0x00FF6B8Au);
            render_cards();
            return;
        }
        int n = read_file_str("/tmp/rw6_dl.out", g_buf, sizeof(g_buf));
        if (n <= 0 || s_contains(g_buf, "404: Not Found")) {
            S.state = ST_IDLE;
            set_status("Repo catalog not found", 0x00FFD54Fu);
            render_cards();
            return;
        }
        parse_catalog(g_buf);
        S.state = ST_IDLE;
        refresh_local_states();
        render_cards();
        if (S.app_cnt == 0) {
            set_status("No apps in catalog", 0x00FFD54Fu);
        } else {
            set_status("GitHub synced!", 0x008FF0A4u);
        }
        return;
    }

    store_app_t *a = &S.apps[S.active_idx];
    if (S.state == ST_DL_ICON) {
        if (curl_ok && file_has_magic("/tmp/rw6_dl.out", 0x89u, 'P', 'N', 'G')) {
            char *p = g_path, *end = g_path + sizeof(g_path) - 1;
            p = s_cat(p, end, "/data/native/");
            p = s_cat(p, end, a->id);
            s_cat(p, end, "_icon.png");
            copy_file("/tmp/rw6_dl.out", g_path);
        }
        /* Check if host ELF already exists on /data/native/ */
        char *hp = g_path, *he = g_path + sizeof(g_path) - 1;
        hp = s_cat(hp, he, "/data/native/");
        hp = s_cat(hp, he, a->host_mod);
        s_cat(hp, he, ".elf");
        if (!file_exists(g_path) || !a->host_loaded) {
            set_status("Downloading host...", 0x00FFD54Fu);
            start_dl(a->host_url, ST_DL_HOST);
        } else {
            set_status("Downloading game...", 0x00FFD54Fu);
            start_dl(a->game_url, ST_DL_GAME);
        }
        return;
    }

    if (S.state == ST_DL_HOST) {
        if (!curl_ok || !file_has_magic("/tmp/rw6_dl.out", 0x7Fu, 'E', 'L', 'F')) {
            S.state = ST_IDLE;
            set_status("Host download failed", 0x00FF6B8Au);
            render_cards();
            return;
        }
        char *hp = g_path, *he = g_path + sizeof(g_path) - 1;
        hp = s_cat(hp, he, "/data/native/");
        hp = s_cat(hp, he, a->host_mod);
        s_cat(hp, he, ".elf");
        if (copy_file("/tmp/rw6_dl.out", g_path) != 0) {
            S.state = ST_IDLE;
            set_status("Copy host ELF failed", 0x00FF6B8Au);
            render_cards();
            return;
        }

        set_status("Downloading game...", 0x00FFD54Fu);
        start_dl(a->game_url, ST_DL_GAME);
        return;
    }

    if (S.state == ST_DL_GAME) {
        if (!curl_ok) {
            S.state = ST_IDLE;
            set_status("Game download failed", 0x00FF6B8Au);
            render_cards();
            return;
        }
        set_status("Hot-reloading...", 0x007CEBFFu);
        finish_install_app(a);
    }
}

/* ---- Actions ---- */
static void start_fetch_catalog(void) {
    if (S.state != ST_IDLE) return;
    load_repo_url();
    set_status("Checking GitHub...", 0x00FFD54Fu);
    start_dl(S.catalog_url, ST_FETCH_CAT);
    render_cards();
}

static void start_install_idx(int idx) {
    if (S.state != ST_IDLE || idx < 0 || idx >= S.app_cnt) return;
    S.active_idx = idx;
    nsh_system("mkdir /data/native");
    set_status("Downloading icon...", 0x00FFD54Fu);
    start_dl(S.apps[idx].icon_url, ST_DL_ICON);
    render_cards();
}

static void on_card0_click(lv_event_t *e) { (void)e; start_install_idx(0); }
static void on_card1_click(lv_event_t *e) { (void)e; start_install_idx(1); }
static void on_card2_click(lv_event_t *e) { (void)e; start_install_idx(2); }
static void on_ref_click(lv_event_t *e)   { (void)e; start_fetch_catalog(); }

/* ---- UI Construction ---- */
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

static char *app_get_name(void) { return g_app_title; }

static int page_on_create(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)data;
    syslog(LOG_WARN, "[rw6_store] page_on_create\n");
    S.state = ST_IDLE;
    S.active_idx = 0;

    ui_bg = make_rect(root, 0, 0, SCREEN_W, SCREEN_H, 0x00050816u, 0u, 0u, 0u);
    lv_set_bg_grad(ui_bg, LV_GRAD_DIR_VER, 0x000D1636u);

    lv_obj_t *hdr = lv_label_create(ui_bg);
    lv_set_pos(hdr, 24, 18);
    lv_obj_set_width(hdr, 384);
    lv_set_text_font(hdr, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(hdr, 0x0038EEFFu);
    lv_obj_set_local_style_prop(hdr, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_label_set_text(hdr, "NATIVE APPS v2");

    ui_status = lv_label_create(ui_bg);
    lv_set_pos(ui_status, 24, 52);
    lv_obj_set_width(ui_status, 384);
    lv_set_text_font(ui_status, LV_FONT_MONTSERRAT_20);
    lv_set_text_color(ui_status, 0x00EAF4FFu);
    lv_obj_set_local_style_prop(ui_status, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_label_set_text(ui_status, "Ready");

    for (int i = 0; i < MAX_APPS; i++) {
        int32_t y = 92 + i * 110;
        ui_cards[i] = make_rect(ui_bg, 22, y, 388, 98, 0x000D1B38u, 20u, 2u, 0x00264B80u);
        lv_set_bg_grad(ui_cards[i], LV_GRAD_DIR_VER, 0x00091226u);
        lv_obj_add_flag(ui_cards[i], LV_OBJ_FLAG_HIDDEN);

        ui_card_name[i] = lv_label_create(ui_cards[i]);
        lv_set_pos(ui_card_name[i], 16, 14);
        lv_obj_set_width(ui_card_name[i], 232);
        lv_set_text_font(ui_card_name[i], LV_FONT_MONTSERRAT_24);
        lv_set_text_color(ui_card_name[i], 0x00FFFFFFu);

        ui_card_ver[i] = lv_label_create(ui_cards[i]);
        lv_set_pos(ui_card_ver[i], 16, 52);
        lv_obj_set_width(ui_card_ver[i], 232);
        lv_set_text_font(ui_card_ver[i], LV_FONT_MONTSERRAT_20);
        lv_set_text_color(ui_card_ver[i], 0x0099D6FFu);

        ui_card_btn[i] = make_rect(ui_cards[i], 254, 21, 118, 54, 0x00148040u, 16u, 2u, 0x006EF5A8u);
        lv_obj_add_flag(ui_card_btn[i], LV_OBJ_FLAG_CLICKABLE);
        if (i == 0) lv_obj_add_event_cb(ui_card_btn[i], on_card0_click, LV_EVENT_CLICKED, NULL);
        if (i == 1) lv_obj_add_event_cb(ui_card_btn[i], on_card1_click, LV_EVENT_CLICKED, NULL);
        if (i == 2) lv_obj_add_event_cb(ui_card_btn[i], on_card2_click, LV_EVENT_CLICKED, NULL);

        ui_card_blbl[i] = lv_label_create(ui_card_btn[i]);
        lv_set_text_font(ui_card_blbl[i], LV_FONT_MONTSERRAT_20);
        lv_set_text_color(ui_card_blbl[i], 0x00FFFFFFu);
        lv_obj_align(ui_card_blbl[i], LV_ALIGN_CENTER, 0, 0);
        lv_obj_clear_flag(ui_card_blbl[i], LV_OBJ_FLAG_CLICKABLE);
    }

    ui_btn_ref = make_rect(ui_bg, 96, 434, 240, 56, 0x000EB8D4u, 28u, 2u, 0x00D8FBFFu);
    lv_set_bg_grad(ui_btn_ref, LV_GRAD_DIR_HOR, 0x0044F5FFu);
    lv_obj_add_flag(ui_btn_ref, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui_btn_ref, on_ref_click, LV_EVENT_CLICKED, NULL);
    ui_lbl_ref = lv_label_create(ui_btn_ref);
    lv_set_text_font(ui_lbl_ref, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(ui_lbl_ref, 0x00050816u);
    lv_label_set_text(ui_lbl_ref, "REFRESH");
    lv_obj_align(ui_lbl_ref, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(ui_lbl_ref, LV_OBJ_FLAG_CLICKABLE);

    g_poll_timer = lv_timer_create(on_poll_timer, 200u, NULL);
    start_fetch_catalog();
    return 0;
}

static int page_on_destroy(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)root; (void)data;
    if (g_poll_timer) { lv_timer_delete(g_poll_timer); g_poll_timer = NULL; }
    S.state = ST_IDLE;
    ui_bg = ui_status = ui_btn_ref = ui_lbl_ref = NULL;
    for (int i = 0; i < MAX_APPS; i++) {
        ui_cards[i] = ui_card_name[i] = ui_card_ver[i] = ui_card_btn[i] = ui_card_blbl[i] = NULL;
    }
    return 0;
}

static int page_on_signal(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)root; (void)data;
    return 0;
}

static miwear_app_t  g_app;
static miwear_page_t g_page;

static void register_store(void) {
    g_diag_stage = 0xC3000002u;
    if (app_lookup(APP_ID) != NULL) {
        launcher_refresh_ui();
        g_diag_stage = 0xC3005551u;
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
    app_launcher_add(APP_ID);
    launcher_refresh_ui();
    g_diag_stage = 0xC3005555u;
    syslog(LOG_WARN, "[rw6_store] registered app_id=0x%x\n", APP_ID);
}

static void on_boot_timer(lv_timer_t *t) {
    (void)t;
    if (g_boot_timer) { lv_timer_delete(g_boot_timer); g_boot_timer = NULL; }
    register_store();
}

__attribute__((constructor, used, section(".text")))
int module_initialize(void) {
    S.state = ST_IDLE;
    S.app_cnt = 0;
    g_boot_timer = lv_timer_create(on_boot_timer, 350u, NULL);
    return 0;
}

__attribute__((destructor, used, section(".text")))
void module_uninitialize(void) {
    syslog(LOG_WARN, "[rw6_store] unloaded\n");
}
