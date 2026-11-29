# Redmi Watch 6 Native C Apps, Direct Optical Crown & Firmware `3.200.085` Findings

Verified research and engineering notes for **Redmi Watch 6 Global (`miwear.watch.p65gl`)**, firmware **`3.200.085`** (`Sep 29 2026 12:33:37`, `CHIP=best1502p` / BES2700iMP, NuttX + LVGL 9 + VG-Lite 2D GPU).

Items marked **[tested]** were verified live on the watch; **[firmware]** were extracted and disassembled directly from the dumped `/dev/ap` binary (`12,582,912` bytes, SHA-256 `7FE65B808DC83C97200BF160AEBA8A1ABF8D9CA254AE3888F196D3A3B3BCC34A`).

---

## 1. Hardware, OS & Runtime Summary

- **SoC / Display**: BES2700iMP (`best1502p`), ARM Cortex-M33 (`-mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16`), `432 x 514` AMOLED driven by **LVGL 9** with **VG-Lite 2D GPU** acceleration (`lv_vg_lite_flush`) **[tested / firmware]**.
- **OS & Shell**: Apache NuttX RTOS with NSH built-ins (`insmod`, `rmmod`, `lsmod`, `mw`, `xd`, `cp`, `mv`, `dd`, `cat`, `echo`, `mkdir`, `curl`, `getprop`, `ps`, `free`, `mount`, `sh`, `test`). Note: `grep` and `2>&1` are **not** supported in NSH **[tested / firmware]**.
- **Writable Storage**: `/tmp` (tmpfs, cleared on reboot) and `/data` (YAFFS, persists across reboots). `Umem` ~22.95 MB free, `GImageCache` ~11.53 MB **[tested]**.
- **Network (`curl`)**: Built-in **`curl/7.86.0` with `mbedTLS`** supporting full **HTTPS**, `-k`, and `-L` redirects over Gadgetbridge Net Proxy (~110–140 KB/s measured during 12 MB firmware dump) **[tested / firmware]**.
- **Boot scripts (`/etc/init.d/rcS`, `/etc/init.d/rc.sysinit`)**: Stored in read-only flash; neither runs any writable script from `/data/`. Quick Apps (`.rpk`) only expose sandboxed `system.*` JS APIs without `insmod` or shell access. Only **Lua watch faces** expose `os.execute()` → `insmod` **[firmware / tested]**.
- **Watchface slot limit**: Stock firmware enforces a **20-watchface** maximum. Exceeding it causes Gadgetbridge watchface installs to silently fail to appear until older faces are deleted **[tested]**.

---

## 2. Firmware `3.200.085` Memory Map

Verified from boot copy table and code cross-references in `/dev/ap` **[firmware]**:

| Region | File Offset | CPU Address (D-bus / I-bus) | Notes |
|---|---|---|---|
| XIP Flash `.text` | `0x000000..0xA20FE8` | `0x2C0C0000` / `0x0C0C0000` | Main app & NuttX code |
| PSRAM `.text`/`.rodata`/`.data` | `0x02FCFC..0x3F077C` | `0x3C000000` / `0x1C000000` | Size `0x3C0A80`, `.bss` extends to `0x3C47C520` |
| ITCM SRAM | *(loaded at boot)* | `0x00360000..0x0039FFFF` | LVGL 9 core hot path |

---

## 3. Direct Native Optical Crown (`MIWEAR_MSG_CROWN`)

Disassembling `inputmanager/lv_touchpad_wheel_interface.c` (`0x2C9E3200..0x2C9E33F8`) revealed how the rotary crown works natively **[firmware / tested]**:

- `/dev/input0` is the **touchscreen** (`touchpad_read`).
- The rotary crown is optical tracking sensor **`mot6005`** exposed via **`/dev/uorb/sensor_ots0`**.
- The firmware subscribes to `sensor_ots0` and dispatches crown events synchronously on the LVGL UI thread via **`msg_send(2, &payload, 1)`** (`MIWEAR_MSG_CROWN = 2`):

```c
typedef struct {
    uint32_t type;   // 17 = BEGIN, 18 = MOVE, 19 = END
    int32_t  delta;  // signed raw optical sensor ticks
} rw6_crown_payload_t;
```

- **`type == 17` (`CROWN_EVT_BEGIN`)**: fired **once** on first movement after idle (once accumulated `|delta| > 20`).
- **`type == 18` (`CROWN_EVT_MOVE`, @ `0x2C9E33B6`)**: fired **continuously on every optical tick** while turning. *(Handling only `17` causes tiny one-shot movement — handling both `17` and `18` gives smooth zero-lag continuous tracking!)* **[tested]**
- **`type == 19` (`CROWN_EVT_END`)**: fired after ~120 ms idle.
- **Sensitivity calibration**: Raw optical `delta` values are large; a multiplier around **`0.35`** (adjustable `0.15..1.50`) feels smooth and precise on the `432 x 514` screen (`1.5x` is much too sensitive) **[tested]**.
- **Subscribe / Unsubscribe**:
  - `msg_subscribe(2, cb, user_data, arg3)` = `0x1C131CA5` **[tested]**
  - `msg_unsubscribe(handle)` = `0x1C131D85` **[tested]**

---

## 4. Verified `3.200.085` Firmware Bindings

All bindings live in `platform/rw6/fw_3.200.085/miwear_system.h` and were verified on-device **[tested / firmware]**:

### Core & PackageManager / Launcher
- `syslog`: `0x2C4F2B9C | 1`
- `g_packagemanager_api`: `(struct packagemanager_api_s *)0x3C3BF328` (`install = 0x1C14EC8D`)
- `app_lookup(uint16_t app_id)`: `0x1C14E2B1`
- `app_launcher_add(uint16_t app_id)`: `0x2C7BB98C | 1`
- `launcher_page_update(const uint32_t *msg2)`: `0x2C7BBF7C | 1` — **must** be called with `uint32_t msg[2] = { 0x10000u, 0x3C3B08A0u }` after `app_launcher_add()` to rebuild the cached launcher UI so the new icon appears immediately without rebooting **[tested]**
- `miwear_app_t` (`0x40` bytes) and `miwear_page_t` (`0x74` bytes) match V2 layout byte-for-byte (verified vs `com.xiaomi.wear.media` @ `0x3C3B0A40`) **[tested]**

### NuttX Shell & POSIX stdio (extracted from Lua `loslib` / `liolib`)
- `nsh_system(const char *cmd)`: `0x0C61D9C0 | 1`
- `fw_fopen(path, mode)`: `0x0C4EE800 | 1`
- `fw_fclose(fp)`: `0x0C4EE8DC | 1`
- `fw_fread(ptr, sz, n, fp)`: `0x0C4EE9EC | 1`
- `fw_fwrite(ptr, sz, n, fp)`: `0x0C4EEE10 | 1`
- `fw_fflush(fp)`: `0x0C4EEF24 | 1`
- `fw_remove(path)`: `0x0C4EDCAC | 1`
- `fw_rename(oldp, newp)`: `0x0C8AD320 | 1`

### LVGL 9 Functions, Fonts & Style Property IDs
- **Functions**: `lv_obj_create` (`0x00387B7D`), `lv_label_create` (`0x0C7A75D5`), `lv_obj_delete` (`0x0037FF2D`), `lv_obj_clean` (`0x00385AB9`), `lv_obj_set_x` (`0x003786C9`), `lv_obj_set_y` (`0x00378701`), `lv_obj_set_width` (`0x00378795`), `lv_obj_set_height` (`0x003787CD`), `lv_obj_align` (`0x00378965`), `lv_obj_add_flag` (`0x00387B9D`), `lv_obj_clear_flag` (`0x00387C49`), `lv_obj_invalidate` (`0x003796A5`), `lv_obj_set_local_style_prop` (`0x0037E40D`), `lv_obj_add_event_cb` (`0x0038809D`), `lv_label_set_text` (`0x2C7A83A8 | 1`), `lv_label_set_text_static` (`0x0C7A848C | 1`), `lv_timer_create` (`0x0C75F228 | 1`), `lv_timer_delete` (`0x0C75F2BC | 1`) **[tested]**.
- **Built-in PSRAM Fonts** (zero RAM allocation, extracted from `luavgl` `BUILTIN_FONT` @ `0x2C9F0DF0..0x2C9F0E14`):
  - `LV_FONT_MONTSERRAT_14` = `0x3C1E1BB8` (`line_h = 16`)
  - `LV_FONT_MONTSERRAT_20` = `0x3C1E70E0` (`line_h = 22`)
  - `LV_FONT_MONTSERRAT_24` = `0x3C1EE0F8` (`line_h = 27`)
  - `LV_FONT_MONTSERRAT_48` = `0x3C205ACC` (`line_h = 52`)
- **Style Property IDs** (extracted from `luavgl` style table @ `0x3C328CDC..0x3C328FF0`):
  - `RADIUS=0x0C`, `PAD_TOP..RIGHT=0x10..0x13`, `BG_COLOR=0x1C`, `BG_OPA=0x1D`, `BG_GRAD_DIR=0x20` (`0=NONE, 1=VER, 2=HOR`), `BG_GRAD_COLOR=0x23`
  - `BORDER_WIDTH=0x30`, `BORDER_COLOR=0x31`, `BORDER_OPA=0x32`
  - `OUTLINE_WIDTH=0x38`, `OUTLINE_COLOR=0x39`, `OUTLINE_OPA=0x3A`, `OUTLINE_PAD=0x3B`
  - `TEXT_COLOR=0x58`, `TEXT_OPA=0x59`, `TEXT_FONT=0x5A`, `TEXT_LETTER_SPACE=0x5B`, `TEXT_LINE_SPACE=0x5C`, `TEXT_ALIGN=0x5E`, `OPA=0x5F`
  - `TRANSLATE_X=0x6A`, `TRANSLATE_Y=0x6B` (enables zero-cost container screen shake!)

---

## 5. Native Module Build Rules & Gotchas

1. **Must be relocatable `ET_REL` (`-r -T rw6.ld`), NEVER `ET_DYN`**: Loading an `ET_DYN` shared object reboots the watch; `ET_REL` loads cleanly via `insmod` **[tested]**.
2. **Zero external symbols**: `arm-none-eabi-nm -u <mod>.elf` must be completely empty (no libc, no libm, no `__aeabi_*`). Compile with `-fno-math-errno -ffreestanding -fno-common -fno-builtin -nostdlib -fno-jump-tables -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns` and use inline FPU `vsqrt.f32` / Taylor `sinf`/`cosf` **[tested]**.
3. **Zero `.rel.rodata` pointer tables**: Store string lookup tables as 2D char arrays (`const char T[N][M]`) instead of `const char *T[N]`, and assign `miwear_app_t` / `miwear_page_t` pointers at runtime inside `register_app()` **[tested]**.
4. **Defer UI registration onto the LVGL thread**: Inside `__attribute__((constructor)) module_initialize()`, schedule `register_app()` via a 350–400 ms `lv_timer_create()` rather than calling `packagemanager` directly from `insmod` **[tested]**.
5. **Never block the LVGL UI thread**: Blocking `os.execute()` / `nsh_system()` for >30s trips `/dev/watchdog0` and reboots the watch. Always run `curl` asynchronously via `sh /tmp/script.sh &` and poll a `.done` marker with a 200 ms LVGL timer **[tested]**.
6. **Never `rmmod` a module registered with `packagemanager`**: Unloading a module that passed static `&g_app`/`&g_page` pointers to `packagemanager` leaves dangling pointers. Instead, use the **Host + Hot-Reload Game ABI** below.
7. **Never call `os.execute()` with no arguments** in Lua (reboots the watch) and never use `2>&1` in NSH **[tested]**.

---

## 6. Zero-Watchface-Swap Architecture (Hot-Reload + Silent Daily Face Loader)

To eliminate both watch-face switching and watch reboots during native app development:

1. **Permanent Host Stub + Reloadable Game Module (`rw6_hotload.h`)**:
   - A tiny (~3.4 KB) permanent host (`cb_host.elf`) owns `packagemanager` registration and publishes a `rw6_app_hooks_t *` address to `/tmp/cb_hooks.ptr`.
   - The actual game (`cb_game.elf`, ~22 KB) never calls `packagemanager`; its constructor binds `on_create`/`on_destroy`/`on_signal` into the host's hooks struct, and its destructor clears them + persists settings/high score to `/data/native/cb.cfg`.
   - Because `cb_game` has zero dangling pointers in firmware structs, `rmmod cb_game` + `insmod /data/native/cb_game.elf cb_game` hot-reloads new builds in <1 second with **zero reboots**.
2. **Native Apps Store (`rw6_store.elf`, `APP_ID = 0xC3`)**:
   - Lives permanently in the App Menu and pulls a plain-text `catalog.txt` over HTTPS from `https://raw.githubusercontent.com/mrchrisster/redmi-watch-6-native-games/main/catalog.txt` (overridable via `/data/native/repo.txt`).
   - Downloads icon/host/game ELFs asynchronously via `curl -k -L`, verifies `\x7fELF` magic before loading, hot-reloads the game module, and appends new hosts to `/data/native/autoload.txt`.
3. **Silent Once-Per-Reboot Auto-Loader in Daily TideMoon Watch Faces**:
   - Injected into both `modern_night` (`FaceId 168000046`) and `modern_bauhaus` (`FaceId 168000036`) without altering visuals.
   - Guarded by `/tmp/rw6_al_ok` (tmpfs) and `ro.build.version == "3.200.085"`: runs once 600 ms after a watch reboot to auto-load `rw6_store` + `/data/native/autoload.txt`, and does zero shell work (<0.1 ms check) on every subsequent screen wake.
