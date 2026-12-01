/*
 * src/cb_hello.c
 * Minimal v8 hot-load smoke test for Crown Breaker (cb_host -> cb_game).
 */
#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"
#include "rw6_hotload.h"

static rw6_app_hooks_t *g_bound_hooks = NULL;

static int page_on_create(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)data;
    syslog(LOG_WARN, "[cb_hello] v8 page_on_create\n");

    lv_obj_t *bg = lv_obj_create(root, 0);
    lv_set_pos(bg, 0, 0);
    lv_set_size(bg, 432, 514);
    lv_set_bg_color(bg, 0x000A1838u);
    lv_set_bg_opa(bg, 255u);
    lv_set_border_width(bg, 0u);
    lv_set_pad_zero(bg);
    lv_obj_clear_flag(bg, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *lbl = lv_label_create(bg);
    lv_set_pos(lbl, 36, 190);
    lv_obj_set_width(lbl, 360);
    lv_set_text_font(lbl, LV_FONT_MONTSERRAT_24);
    lv_set_text_color(lbl, 0x008FF0A4u);
    lv_obj_set_local_style_prop(lbl, LV_STYLE_TEXT_ALIGN, 2u, 0);
    lv_label_set_text(lbl, "CB v8 HELLO!\n\nHot-load OK!");
    return 0;
}

static int page_on_destroy(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)root; (void)data;
    return 0;
}

static int page_on_signal(void *page, lv_obj_t *root, void *data) {
    (void)page; (void)root; (void)data;
    return 0;
}

__attribute__((constructor, used, section(".text")))
int module_initialize(void) {
    g_bound_hooks = rw6_read_hooks_ptr("/tmp/cb_hooks.ptr");
    if (g_bound_hooks) {
        g_bound_hooks->version    = 8u;
        g_bound_hooks->on_create  = page_on_create;
        g_bound_hooks->on_destroy = page_on_destroy;
        g_bound_hooks->on_signal  = page_on_signal;
        syslog(LOG_WARN, "[cb_hello] bound v8 to hooks=%p\n", (void *)g_bound_hooks);
    }
    return 0;
}

__attribute__((destructor, used, section(".text")))
void module_uninitialize(void) {
    if (g_bound_hooks && g_bound_hooks->magic == RW6_HOOKS_MAGIC) {
        g_bound_hooks->on_create  = NULL;
        g_bound_hooks->on_destroy = NULL;
        g_bound_hooks->on_signal  = NULL;
    }
}
