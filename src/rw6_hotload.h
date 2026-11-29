/*
 * native/rw6_hotload.h
 *
 * Shared hot-reload ABI between permanent host stub (*_host.elf) and
 * reloadable game/app module (*_game.elf).
 *
 * Host owns packagemanager registration (never rmmod'd).
 * Game module registers/unregisters its page callbacks via the hooks pointer
 * stored in /tmp/<id>_hooks.ptr, so rmmod + insmod hot-updates safely in <1s.
 */

#ifndef RW6_HOTLOAD_H
#define RW6_HOTLOAD_H

#include <stdint.h>
#include "platform/rw6/fw_3.200.085/miwear_system.h"

#define RW6_HOOKS_MAGIC 0x52573648u /* "RW6H" */

typedef struct {
    uint32_t magic;
    uint32_t version;
    int (*on_create)(void *page, lv_obj_t *root, void *data);
    int (*on_destroy)(void *page, lv_obj_t *root, void *data);
    int (*on_signal)(void *page, lv_obj_t *root, void *data);
} rw6_app_hooks_t;

static inline int rw6_write_hooks_ptr(const char *ptr_file, rw6_app_hooks_t *hooks) {
    void *fp = fw_fopen(ptr_file, "wb");
    if (!fp) return -1;
    uint32_t addr = (uint32_t)(uintptr_t)hooks;
    fw_fwrite(&addr, 4u, 1u, fp);
    fw_fflush(fp);
    fw_fclose(fp);
    return 0;
}

static inline rw6_app_hooks_t *rw6_read_hooks_ptr(const char *ptr_file) {
    void *fp = fw_fopen(ptr_file, "rb");
    if (!fp) return NULL;
    uint32_t addr = 0u;
    uint32_t n = fw_fread(&addr, 4u, 1u, fp);
    fw_fclose(fp);
    if (n != 1u || addr < 0x10000000u) return NULL;
    rw6_app_hooks_t *h = (rw6_app_hooks_t *)(uintptr_t)addr;
    if (h->magic != RW6_HOOKS_MAGIC) return NULL;
    return h;
}

#endif /* RW6_HOTLOAD_H */
