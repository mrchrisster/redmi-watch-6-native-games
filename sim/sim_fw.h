/*
 * sim/sim_fw.h — host-side stand-ins for the fw 3.200.085 bindings so the
 * exact game source (src/rw6_fishing.c) can run on a PC for screenshots,
 * GIFs and WAV checks.  Mirrors the types in miwear_system.h.
 */
#ifndef SIM_FW_H
#define SIM_FW_H
#include <stdint.h>
#include <stddef.h>

typedef struct lv_obj lv_obj_t;
typedef struct lv_event lv_event_t;
typedef struct lv_timer lv_timer_t;
typedef int32_t lv_coord_t;
typedef uint8_t lv_event_code_t;
typedef void (*lv_event_cb_t)(lv_event_t *e);
typedef void (*lv_timer_cb_t)(lv_timer_t *t);

#define LV_OBJ_FLAG_CLICKABLE (1u << 1)
#define LV_EVENT_CLICKED 7u
#define LV_IMAGE_HEADER_MAGIC 0x19u
#define LV_COLOR_FORMAT_RGB565 0x12u

typedef struct {
    uint32_t magic : 8; uint32_t cf : 8; uint32_t flags : 16;
    uint32_t w : 16; uint32_t h : 16;
    uint32_t stride : 16; uint32_t reserved_2 : 16;
} lv_image_header_t;
typedef struct {
    lv_image_header_t header;
    uint32_t data_size;
    const uint8_t *data;
    const void *reserved, *reserved_2;
} lv_image_dsc_t;

typedef struct { void *on_keyevent; } miwear_page_t;

#define MIWEAR_MSG_CROWN 2u
#define CROWN_EVT_BEGIN 17u
#define CROWN_EVT_MOVE 18u
typedef struct { uint32_t type; int32_t delta; } rw6_crown_payload_t;
typedef struct { uint32_t id; void *user_data; const void *payload; void *arg3; } miwear_msg_t;
typedef void (*miwear_msg_cb_t)(const miwear_msg_t *msg);

#define RW6_KEY_CROWN_SHORT  0x01000003u
#define RW6_KEY_CROWN_DOUBLE 0x01000005u
#define RW6_KEY_POWER_SHORT  0x02000003u

lv_obj_t *lv_image_create(lv_obj_t *parent, void *data);
void lv_image_set_src(lv_obj_t *o, const void *src);
void lv_image_set_scale(lv_obj_t *o, uint32_t z);
void lv_image_set_antialias(lv_obj_t *o, uint8_t a);
void lv_obj_set_x(lv_obj_t *o, lv_coord_t v);
void lv_obj_set_y(lv_obj_t *o, lv_coord_t v);
void lv_obj_set_width(lv_obj_t *o, lv_coord_t v);
void lv_obj_set_height(lv_obj_t *o, lv_coord_t v);
void lv_obj_add_flag(lv_obj_t *o, uint32_t f);
void *lv_obj_add_event_cb(lv_obj_t *o, lv_event_cb_t cb, lv_event_code_t f, void *u);
void lv_obj_invalidate(lv_obj_t *o);
lv_timer_t *lv_timer_create(lv_timer_cb_t cb, uint32_t period, void *u);
void lv_timer_delete(lv_timer_t *t);
uint32_t lv_tick_get(void);
static inline void lv_set_pos(lv_obj_t *o, lv_coord_t x, lv_coord_t y) { lv_obj_set_x(o, x); lv_obj_set_y(o, y); }
static inline void lv_set_size(lv_obj_t *o, lv_coord_t w, lv_coord_t h) { lv_obj_set_width(o, w); lv_obj_set_height(o, h); }

void *msg_subscribe(uint32_t id, miwear_msg_cb_t cb, void *u, void *a3);
int msg_unsubscribe(void *h);

void *fw_fopen(const char *path, const char *mode);
int fw_fclose(void *fp);
uint32_t fw_fread(void *p, uint32_t s, uint32_t n, void *fp);
uint32_t fw_fwrite(const void *p, uint32_t s, uint32_t n, void *fp);
int fw_fflush(void *fp);
int fw_remove(const char *path);
void fw_vib_play(uint8_t id);
void fw_go_home(int anim);

void *uv_pl_open(void *loop, const char *stream, void (*cb)(void *, int), void *cookie);
int uv_pl_prep(void *h, const char *url, const char *opt, void *cb, void *a4, void *cookie);
int uv_pl_loop(void *h, int loop, void *cb, void *cookie);
int uv_pl_start(void *h, const char *stream, void (*cb)(void *, int), void *cookie);
int uv_pl_reset(void *h, void *cb, void *cookie);
int uv_pl_close(void *h, int pending, void *cb);
int uv_pol_vol(void *loop, const char *stream, int vol, void *cb, void *cookie);
void *sim_uv_loop(void);
#define SR_UV_LOOP() sim_uv_loop()

#endif
