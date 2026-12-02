/*
 * src/sr_host.c
 *
 * Permanent ~3 KB host stub for Sunset Reef (APP_ID = 0xC5).
 * Owns packagemanager registration so sr_game.elf can be safely hot-reloaded
 * (rmmod sr_game + insmod /data/native/sr_game.elf sr_game) without rebooting!
 */

#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"
#include "rw6_hotload.h"

#define APP_ID        0xC5u
#define PAGE_ID       0x00u
#define HOOKS_FILE    "/tmp/sr_hooks.ptr"
#define GAME_ELF_PATH "/data/native/sr_game.elf"

__attribute__((used, section(".data.00_diag")))
volatile uint32_t g_diag_stage = 0xC5000001u;

static char g_app_tag[]   = "ca.local.sunsetreef";
static char g_app_title[] = "Sunset Reef";
static char g_app_icon[]  = "/data/native/sr_icon.png";
static char g_page_name[] = "main";

static rw6_app_hooks_t g_hooks;
static miwear_app_t    g_app;
static miwear_page_t   g_page;
static lv_timer_t     *g_boot_timer = NULL;

static char *app_get_name(void) { return g_app_title; }

static void try_load_game_module(void) {
    if (g_hooks.on_create != NULL) return;
    void *fp = fw_fopen(GAME_ELF_PATH, "rb");
    if (!fp) return;
    fw_fclose(fp);
    nsh_system("insmod /data/native/sr_game.elf sr_game");
}

static int host_on_create(void *page, lv_obj_t *root, void *data) {
    if (g_hooks.on_create == NULL) {
        try_load_game_module();
    }
    if (g_hooks.on_create != NULL) {
        return g_hooks.on_create(page, root, data);
    }

    lv_obj_t *bg = lv_obj_create(root, 0);
    lv_set_pos(bg, 0, 0);
    lv_set_size(bg, 432, 514);
    lv_set_bg_color(bg, 0x000B1C34u);
    lv_set_bg_opa(bg, 255u);
    lv_set_border_width(bg, 0u);
    lv_set_pad_zero(bg);
    lv_obj_clear_flag(bg, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(bg);
    lv_set_pos(lbl, 36, 170);
    lv_obj_set_width(lbl, 360);
    lv_set_text_font(lbl, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(lbl, 0x00FFD166u);
    lv_obj_set_local_style_prop(lbl, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_label_set_text(lbl, "SUNSET REEF\n\nOpen Native Apps\nto install/update!");
    return 0;
}

static int host_on_destroy(void *page, lv_obj_t *root, void *data) {
    if (g_hooks.on_destroy != NULL) {
        return g_hooks.on_destroy(page, root, data);
    }
    return 0;
}

static int host_on_signal(void *page, lv_obj_t *root, void *data) {
    if (g_hooks.on_signal != NULL) {
        return g_hooks.on_signal(page, root, data);
    }
    return 0;
}

static void register_host(void) {
    g_diag_stage = 0xC5000002u;
    if (app_lookup(APP_ID) != NULL) {
        launcher_refresh_ui();
        try_load_game_module();
        g_diag_stage = 0xC5005551u;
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
    g_page.on_signal   = (void *)host_on_signal;
    g_page.on_create   = (void *)host_on_create;
    g_page.on_destroy  = (void *)host_on_destroy;

    miwear_page_t *pages[1] = { &g_page };
    g_packagemanager_api->install(&g_app, pages, 1);
    app_launcher_add(APP_ID);
    launcher_refresh_ui();
    try_load_game_module();
    g_diag_stage = 0xC5005555u;
    syslog(LOG_WARN, "[sr_host] registered app_id=0x%x hooks=%p\n", APP_ID, (void *)&g_hooks);
}

static void on_boot_timer(lv_timer_t *t) {
    (void)t;
    if (g_boot_timer) { lv_timer_delete(g_boot_timer); g_boot_timer = NULL; }
    register_host();
}

__attribute__((constructor, used, section(".text")))
int module_initialize(void) {
    g_hooks.magic      = RW6_HOOKS_MAGIC;
    g_hooks.version    = 0u;
    g_hooks.on_create  = NULL;
    g_hooks.on_destroy = NULL;
    g_hooks.on_signal  = NULL;
    rw6_write_hooks_ptr(HOOKS_FILE, &g_hooks);
    g_boot_timer = lv_timer_create(on_boot_timer, 350u, NULL);
    return 0;
}

__attribute__((destructor, used, section(".text")))
void module_uninitialize(void) {
    g_hooks.on_create  = NULL;
    g_hooks.on_destroy = NULL;
    g_hooks.on_signal  = NULL;
}
