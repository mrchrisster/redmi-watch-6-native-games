/*
 * platform/rw6/fw_3.200.085/miwear_system.h
 *
 * Verified firmware bindings for Redmi Watch 6 Global (miwear.watch.p65gl)
 * Firmware: 3.200.085 (Sep 29 2026 12:33:37, CHIP=best1502p, NuttX + LVGL 9 + VG-Lite)
 *
 * Memory map (verified from boot copy table & code xrefs in /dev/ap):
 *   XIP Flash: 0x2C0C0000..0x2CAE0FE8 (I-bus 0x0C0C0000)
 *   PSRAM:     0x3C000000..0x3C3C0A80 (I-bus 0x1C000000)
 *   ITCM SRAM: 0x00360000..0x0039FFFF (LVGL core)
 */

#ifndef RW6_FW_3_200_085_MIWEAR_SYSTEM_H
#define RW6_FW_3_200_085_MIWEAR_SYSTEM_H

#include <stdint.h>
#include <stddef.h>

/* ---- NuttX syslog ---- */
#define LOG_ERR  3
#define LOG_WARN 4
#define LOG_INFO 6
typedef int (*syslog_t)(int priority, const char *fmt, ...);
#define syslog ((syslog_t)(0x2C4F2B9Cu | 1u))

/* ---- LVGL 9 core types ---- */
typedef struct lv_obj lv_obj_t;
typedef struct lv_event lv_event_t;
typedef struct lv_timer lv_timer_t;
typedef int32_t lv_coord_t;
typedef uint32_t lv_color_t;
typedef uint32_t lv_style_selector_t;
typedef uint8_t lv_event_code_t;
typedef void (*lv_event_cb_t)(lv_event_t *e);
typedef void (*lv_timer_cb_t)(lv_timer_t *t);

#define LV_OBJ_FLAG_HIDDEN     (1u << 0)
#define LV_OBJ_FLAG_CLICKABLE  (1u << 1)
#define LV_OBJ_FLAG_SCROLLABLE (1u << 4)

#define LV_EVENT_PRESSED       1u
#define LV_EVENT_CLICKED       7u

#define LV_ALIGN_TOP_LEFT      1u
#define LV_ALIGN_TOP_MID       2u
#define LV_ALIGN_CENTER        9u

/* Verified LVGL 9 style property IDs (from luavgl table @ 0x3C328CDC..0x3C328FF0) */
#define LV_STYLE_RADIUS            0x0Cu
#define LV_STYLE_PAD_TOP           0x10u
#define LV_STYLE_PAD_BOTTOM        0x11u
#define LV_STYLE_PAD_LEFT          0x12u
#define LV_STYLE_PAD_RIGHT         0x13u
#define LV_STYLE_BG_COLOR          0x1Cu
#define LV_STYLE_BG_OPA            0x1Du
#define LV_STYLE_BG_GRAD_DIR       0x20u
#define LV_STYLE_BG_MAIN_STOP      0x21u
#define LV_STYLE_BG_GRAD_STOP      0x22u
#define LV_STYLE_BG_GRAD_COLOR     0x23u
#define LV_STYLE_BORDER_WIDTH      0x30u
#define LV_STYLE_BORDER_COLOR      0x31u
#define LV_STYLE_BORDER_OPA        0x32u
#define LV_STYLE_OUTLINE_WIDTH     0x38u
#define LV_STYLE_OUTLINE_COLOR     0x39u
#define LV_STYLE_OUTLINE_OPA       0x3Au
#define LV_STYLE_OUTLINE_PAD       0x3Bu
#define LV_STYLE_TEXT_COLOR        0x58u
#define LV_STYLE_TEXT_OPA          0x59u
#define LV_STYLE_TEXT_FONT         0x5Au
#define LV_STYLE_TEXT_LETTER_SPACE 0x5Bu
#define LV_STYLE_TEXT_LINE_SPACE   0x5Cu
#define LV_STYLE_TEXT_ALIGN        0x5Eu
#define LV_STYLE_OPA               0x5Fu
#define LV_STYLE_TRANSLATE_X       0x6Au
#define LV_STYLE_TRANSLATE_Y       0x6Bu

#define LV_GRAD_DIR_NONE           0u
#define LV_GRAD_DIR_VER            1u
#define LV_GRAD_DIR_HOR            2u

/* Verified built-in LVGL 9 fonts in PSRAM (from luavgl BUILTIN_FONT @ 0x2C9F0DF0..0x2C9F0E14) */
#define LV_FONT_MONTSERRAT_14      ((const void *)0x3C1E1BB8u) /* line_h=16 */
#define LV_FONT_MONTSERRAT_20      ((const void *)0x3C1E70E0u) /* line_h=22 */
#define LV_FONT_MONTSERRAT_24      ((const void *)0x3C1EE0F8u) /* line_h=27 */
#define LV_FONT_MONTSERRAT_48      ((const void *)0x3C205ACCu) /* line_h=52 */

/* ---- LVGL 9 functions (verified from luavgl tables & veneers) ---- */
typedef lv_obj_t *(*lv_obj_create_t)(lv_obj_t *parent, void *data);
typedef lv_obj_t *(*lv_label_create_t)(lv_obj_t *parent);
typedef void (*lv_obj_delete_t)(lv_obj_t *obj);
typedef void (*lv_obj_clean_t)(lv_obj_t *obj);
typedef void (*lv_obj_set_coord_t)(lv_obj_t *obj, lv_coord_t v);
typedef void (*lv_obj_align_t)(lv_obj_t *obj, uint8_t align, lv_coord_t x_ofs, lv_coord_t y_ofs);
typedef void (*lv_obj_flag_t)(lv_obj_t *obj, uint32_t flag);
typedef void (*lv_obj_invalidate_t)(lv_obj_t *obj);
typedef void (*lv_obj_set_local_style_prop_t)(lv_obj_t *obj, uint32_t prop, uint32_t value, uint32_t selector);
typedef void *(*lv_obj_add_event_cb_t)(lv_obj_t *obj, lv_event_cb_t cb, lv_event_code_t filter, void *user_data);
typedef void (*lv_label_set_text_t)(lv_obj_t *obj, const char *text);
typedef void (*lv_label_set_text_static_t)(lv_obj_t *obj, const char *text);
typedef lv_timer_t *(*lv_timer_create_t)(lv_timer_cb_t cb, uint32_t period_ms, void *user_data);
typedef void (*lv_timer_delete_t)(lv_timer_t *timer);
typedef uint32_t (*lv_tick_get_t)(void);
typedef lv_obj_t *(*lv_image_create_t)(lv_obj_t *parent, void *data);
typedef void (*lv_image_set_src_t)(lv_obj_t *obj, const void *src);
typedef void (*lv_image_set_scale_t)(lv_obj_t *obj, uint32_t zoom);
typedef void (*lv_image_set_antialias_t)(lv_obj_t *obj, uint8_t antialias);

/* LVGL 9.x image descriptor (verified against lv_image_set_src @ 0x2C7A65E0) */
#define LV_IMAGE_HEADER_MAGIC      0x19u
#define LV_COLOR_FORMAT_RGB565     0x12u

typedef struct {
    uint32_t magic : 8;
    uint32_t cf : 8;
    uint32_t flags : 16;
    uint32_t w : 16;
    uint32_t h : 16;
    uint32_t stride : 16;
    uint32_t reserved_2 : 16;
} lv_image_header_t;

typedef struct {
    lv_image_header_t header;
    uint32_t          data_size;
    const uint8_t    *data;
    const void       *reserved;
    const void       *reserved_2;
} lv_image_dsc_t;

#define lv_obj_create               ((lv_obj_create_t)(0x00387B7Du))
#define lv_label_create             ((lv_label_create_t)(0x0C7A75D5u))
#define lv_obj_delete               ((lv_obj_delete_t)(0x0037FF2Du))
#define lv_obj_clean                ((lv_obj_clean_t)(0x00385AB9u))
#define lv_obj_set_x                ((lv_obj_set_coord_t)(0x003786C9u))
#define lv_obj_set_y                ((lv_obj_set_coord_t)(0x00378701u))
#define lv_obj_set_width            ((lv_obj_set_coord_t)(0x00378795u))
#define lv_obj_set_height           ((lv_obj_set_coord_t)(0x003787CDu))
#define lv_obj_align                ((lv_obj_align_t)(0x00378965u))
#define lv_obj_add_flag             ((lv_obj_flag_t)(0x00387B9Du))
#define lv_obj_clear_flag           ((lv_obj_flag_t)(0x00387C49u))
#define lv_obj_invalidate           ((lv_obj_invalidate_t)(0x003796A5u))
#define lv_obj_set_local_style_prop ((lv_obj_set_local_style_prop_t)(0x0037E40Du))
#define lv_obj_add_event_cb         ((lv_obj_add_event_cb_t)(0x0038809Du))
#define lv_label_set_text           ((lv_label_set_text_t)(0x2C7A83A8u | 1u))
#define lv_label_set_text_static    ((lv_label_set_text_static_t)(0x0C7A848Cu | 1u))
#define lv_timer_create             ((lv_timer_create_t)(0x0C75F228u | 1u))
#define lv_timer_delete             ((lv_timer_delete_t)(0x0C75F2BCu | 1u))
#define lv_tick_get                 ((lv_tick_get_t)(0x2C79E190u | 1u))
#define lv_image_create             ((lv_image_create_t)(0x2C7A6250u | 1u))
#define lv_image_set_src            ((lv_image_set_src_t)(0x2C7A65E0u | 1u))
#define lv_image_set_scale          ((lv_image_set_scale_t)(0x2C7A6E70u | 1u))
#define lv_image_set_antialias      ((lv_image_set_antialias_t)(0x2C7A6EF0u | 1u))

/* Convenience inline helpers */
static inline void lv_set_bg_color(lv_obj_t *o, uint32_t rgb) {
    lv_obj_set_local_style_prop(o, LV_STYLE_BG_COLOR, rgb, 0);
}
static inline void lv_set_bg_opa(lv_obj_t *o, uint32_t opa) {
    lv_obj_set_local_style_prop(o, LV_STYLE_BG_OPA, opa, 0);
}
static inline void lv_set_radius(lv_obj_t *o, uint32_t r) {
    lv_obj_set_local_style_prop(o, LV_STYLE_RADIUS, r, 0);
}
static inline void lv_set_border_width(lv_obj_t *o, uint32_t w) {
    lv_obj_set_local_style_prop(o, LV_STYLE_BORDER_WIDTH, w, 0);
}
static inline void lv_set_border_color(lv_obj_t *o, uint32_t rgb) {
    lv_obj_set_local_style_prop(o, LV_STYLE_BORDER_COLOR, rgb, 0);
}
static inline void lv_set_border_opa(lv_obj_t *o, uint32_t opa) {
    lv_obj_set_local_style_prop(o, LV_STYLE_BORDER_OPA, opa, 0);
}
static inline void lv_set_bg_grad(lv_obj_t *o, uint32_t dir, uint32_t grad_rgb) {
    lv_obj_set_local_style_prop(o, LV_STYLE_BG_GRAD_DIR, dir, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_BG_GRAD_COLOR, grad_rgb, 0);
}
static inline void lv_set_outline(lv_obj_t *o, uint32_t w, uint32_t rgb, uint32_t opa, uint32_t pad) {
    lv_obj_set_local_style_prop(o, LV_STYLE_OUTLINE_WIDTH, w, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_OUTLINE_COLOR, rgb, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_OUTLINE_OPA, opa, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_OUTLINE_PAD, pad, 0);
}
static inline void lv_set_pad_zero(lv_obj_t *o) {
    lv_obj_set_local_style_prop(o, LV_STYLE_PAD_TOP, 0, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_PAD_BOTTOM, 0, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_PAD_LEFT, 0, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_PAD_RIGHT, 0, 0);
}
static inline void lv_set_text_color(lv_obj_t *o, uint32_t rgb) {
    lv_obj_set_local_style_prop(o, LV_STYLE_TEXT_COLOR, rgb, 0);
}
static inline void lv_set_text_opa(lv_obj_t *o, uint32_t opa) {
    lv_obj_set_local_style_prop(o, LV_STYLE_TEXT_OPA, opa, 0);
}
static inline void lv_set_text_font(lv_obj_t *o, const void *font) {
    lv_obj_set_local_style_prop(o, LV_STYLE_TEXT_FONT, (uint32_t)(uintptr_t)font, 0);
}
static inline void lv_set_opa(lv_obj_t *o, uint32_t opa) {
    lv_obj_set_local_style_prop(o, LV_STYLE_OPA, opa, 0);
}
static inline void lv_set_translate(lv_obj_t *o, int32_t x, int32_t y) {
    lv_obj_set_local_style_prop(o, LV_STYLE_TRANSLATE_X, (uint32_t)x, 0);
    lv_obj_set_local_style_prop(o, LV_STYLE_TRANSLATE_Y, (uint32_t)y, 0);
}
static inline void lv_set_pos(lv_obj_t *o, lv_coord_t x, lv_coord_t y) {
    lv_obj_set_x(o, x);
    lv_obj_set_y(o, y);
}
static inline void lv_set_size(lv_obj_t *o, lv_coord_t w, lv_coord_t h) {
    lv_obj_set_width(o, w);
    lv_obj_set_height(o, h);
}

/* ---- MiWear App & Page V2 structs (verified byte-for-byte vs com.xiaomi.wear.media @ 0x3C3B0A40) ---- */
typedef struct miwear_app_v2_s {
    int          proto_app;
    int          field_4;
    char        *name;
    char        *icon;
    uint16_t     app_id;
    uint16_t     flags;
    int          field_14;
    int          field_18;
    char        *(*app_get_name)(void);
    int          (*on_uninstall)(void);
    int          field_24;
    int          field_28;
    int          field_2C;
    int          field_30;
    int          field_34;
    int          (*on_signal)(void);
    int          field_3C;
} miwear_app_t;
_Static_assert(sizeof(miwear_app_t) == 0x40, "miwear_app_t must be 0x40 bytes");

typedef struct miwear_page_v2_s {
    void    *parent_descriptor;
    uint8_t  _pad_4[0x0C];
    void    *page_name;
    uint16_t page_id;
    uint16_t app_id;
    uint16_t flags;
    uint8_t  _pad_1a[0x02];
    int32_t  scheduler_deadline;
    int32_t  scheduler_priority;
    uint32_t async_destroy_state;
    uint8_t  lifecycle_state;
    uint8_t  layer;
    uint8_t  page_kind;
    uint8_t  _pad_2b[0x01];
    void    *activity_context;
    void    *root_object;
    void    *on_signal;
    void    *runtime_default_56;
    uint8_t  _pad_3c[0x04];
    void    *registry_prev;
    void    *registry_next;
    void    *runtime_parent;
    void    *on_create;
    void    *on_resume;
    void    *on_newdata;
    void    *on_start;
    void    *on_pause;
    void    *on_stop;
    void    *on_destroy;
    void    *on_back;
    void    *on_keyevent;
    void    *get_scroll_obj;
} miwear_page_t;
_Static_assert(sizeof(miwear_page_t) == 0x74, "miwear_page_t must be 0x74 bytes");

/* ---- PackageManager & Launcher (verified from media app init @ 0x3C02E270 & app_launcher_add @ 0x2C7BB98C) ---- */
struct packagemanager_api_s {
    int   (*install)(miwear_app_t *app, miwear_page_t *pages[], int count);
    int   (*recover)(miwear_app_t *app);
    int   (*uninstall)(miwear_app_t *app);
    int   (*unregister)(miwear_app_t *app);
    int   (*update_notify)(miwear_app_t *app);
    void *(*widgets_add)(miwear_app_t *app, void *widgets, int count);
    void  (*widgets_remove)(miwear_app_t *app);
    int   (*set_hidden)(miwear_app_t *app, int hidden);
    int   (*is_hidden)(miwear_app_t *app);
};

#define g_packagemanager_api ((struct packagemanager_api_s *)0x3C3BF328u)

typedef void *(*app_lookup_t)(uint16_t app_id);
typedef int   (*app_launcher_add_t)(uint16_t app_id);
typedef void  (*launcher_page_update_cb_t)(const uint32_t *msg2);
#define app_lookup             ((app_lookup_t)(0x1C14E2B1u))
#define app_launcher_add       ((app_launcher_add_t)(0x2C7BB98Cu | 1u))
#define launcher_page_update   ((launcher_page_update_cb_t)(0x2C7BBF7Cu | 1u))

static inline void launcher_refresh_ui(void) {
    /* Exact trigger expected by page_update_layout @ 0x2C7BBF7C */
    uint32_t msg[2] = { 0x10000u, 0x3C3B08A0u };
    launcher_page_update(msg);
}

/* ---- Native Crown Message Bus (verified from inputmanager/lv_touchpad_wheel_interface.c @ 0x2C9E333E & 0x2C9E33B6) ---- */
#define MIWEAR_MSG_CROWN       2u
#define CROWN_EVT_BEGIN        17u   /* first tick after idle (delta = accumulated) */
#define CROWN_EVT_MOVE         18u   /* continuous optical sensor ticks while turning */
#define CROWN_EVT_END          19u   /* sent after 120ms idle */

typedef struct {
    uint32_t type;   /* 17 = CROWN_EVT_MOVE, 19 = CROWN_EVT_STOP */
    int32_t  delta;  /* signed rotation step count */
} rw6_crown_payload_t;

typedef struct {
    uint32_t    id;        /* +0x00: 2 (MIWEAR_MSG_CROWN) */
    void       *user_data; /* +0x04: 3rd param to msg_subscribe */
    const void *payload;   /* +0x08: const rw6_crown_payload_t* */
    void       *arg3;      /* +0x0C: 4th param to msg_subscribe */
} miwear_msg_t;

typedef void  (*miwear_msg_cb_t)(const miwear_msg_t *msg);
typedef void *(*msg_subscribe_t)(uint32_t id, miwear_msg_cb_t cb, void *user_data, void *arg3);
typedef int   (*msg_unsubscribe_t)(void *handle);

#define msg_subscribe   ((msg_subscribe_t)(0x1C131CA5u))
#define msg_unsubscribe ((msg_unsubscribe_t)(0x1C131D85u))

/* Raw PSRAM crown delta global written by sensor_ots0 callback (@ 0x2C9E32F0) */
#define RW6_RAW_CROWN_DELTA_PTR ((volatile int32_t *)0x3C47716Cu)

/* ---- Verified NuttX POSIX / stdio / NSH system bindings (from Lua loslib/liolib) ---- */
typedef int      (*nsh_system_t)(const char *cmd);
typedef void    *(*fw_fopen_t)(const char *path, const char *mode);
typedef int      (*fw_fclose_t)(void *fp);
typedef uint32_t (*fw_fread_t)(void *ptr, uint32_t size, uint32_t nmemb, void *fp);
typedef uint32_t (*fw_fwrite_t)(const void *ptr, uint32_t size, uint32_t nmemb, void *fp);
typedef int      (*fw_fflush_t)(void *fp);
typedef int      (*fw_remove_t)(const char *path);
typedef int      (*fw_rename_t)(const char *oldpath, const char *newpath);

#define nsh_system ((nsh_system_t)(0x0C61D9C0u | 1u))
#define fw_fopen   ((fw_fopen_t)(0x0C4EE800u | 1u))
#define fw_fclose  ((fw_fclose_t)(0x0C4EE8DCu | 1u))
#define fw_fread   ((fw_fread_t)(0x0C4EE9ECu | 1u))
#define fw_fwrite  ((fw_fwrite_t)(0x0C4EEE10u | 1u))
#define fw_fflush  ((fw_fflush_t)(0x0C4EEF24u | 1u))
#define fw_remove  ((fw_remove_t)(0x0C4EDCACu | 1u))
#define fw_rename  ((fw_rename_t)(0x0C8AD320u | 1u))

/* ---- Hardware Key Events (miwear_page_t.on_keyevent) & Go Home ---- */
#define RW6_KEY_CROWN_SHORT    0x01000003u
#define RW6_KEY_CROWN_DOUBLE   0x01000005u
#define RW6_KEY_CROWN_LONG     0x01000007u
#define RW6_KEY_POWER_SHORT    0x02000003u
#define RW6_KEY_POWER_LONG     0x02000007u

typedef void (*fw_go_home_t)(int anim);
#define fw_go_home ((fw_go_home_t)(0x1C131761u))

/* ---- Verified Non-Blocking Audio Player & Haptics (from settings/metronome @ 0x2C866364..0x2C866554) ---- */
typedef void (*fw_audio_cb_t)(void *event);
typedef void (*fw_audio_start_t)(const char *path, const char *tag, fw_audio_cb_t cb);
typedef void (*fw_audio_restart_t)(uint32_t handle, const char *path);
typedef void (*fw_audio_stop_t)(uint32_t handle);
typedef void (*fw_audio_close_t)(uint32_t handle);
typedef void (*fw_vib_play_t)(uint8_t effect_id);

#define fw_audio_start   ((fw_audio_start_t)(0x2C8664ECu | 1u))
#define fw_audio_restart ((fw_audio_restart_t)(0x2C866484u | 1u))
#define fw_audio_stop    ((fw_audio_stop_t)(0x2C8663A8u | 1u))
#define fw_audio_close   ((fw_audio_close_t)(0x2C866364u | 1u))
#define fw_vib_play      ((fw_vib_play_t)(0x2C84407Cu | 1u))

#endif /* RW6_FW_3_200_085_MIWEAR_SYSTEM_H */
