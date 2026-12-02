# Sunset Reef — Agent Handoff Prompt

You are building a flagship, showcase 16-bit retro fishing game natively in C for the **Xiaomi Redmi Watch 6 Global** (`miwear.watch.p65gl`, firmware `3.200.085`, BES2700iMP ARM Cortex-M33 @ 280 MHz, 432×514 AMOLED, NuttX + LVGL 9 + VG-Lite).

## 1. Repository, Toolchain & Build Rules
- **Public repo:** `mrchrisster/redmi-watch-6-native-games`
- **Reference files already in repo:**
  - `src/platform/rw6/fw_3.200.085/miwear_system.h` — verified firmware bindings (LVGL 9, `lv_image_*`, `lv_tick_get`, crown bus, hardware keys, haptics, `fw_go_home`, stdio/NSH).
  - `src/rw6_hotload.h` — host/game hot-reload ABI (`*_host.elf` stays permanently registered in MiWear PackageManager; `*_game.elf` hot-reloads via OTA from the on-watch Native Apps store).
  - `src/sr_host.c` & `src/rw6_fishing.c` — existing Sunset Reef host stub (`APP_ID = 0xC5`) and v3 baseline.
  - `docs/sunset_reef_design.md` — full firmware & architecture reference.
  - `Makefile` & `catalog.txt` — build targets and OTA catalog (bump version integer in `catalog.txt` to push an OTA update; `raw.githubusercontent.com` CDN caches ~1 min).
- **Strict NuttX `ET_REL` module constraints (build MUST pass all checks):**
  - Compiler flags: `-mcpu=cortex-m33 -mthumb -mfloat-abi=hard -mfpu=fpv5-sp-d16 -Os -Wall -Wextra -fno-math-errno -ffreestanding -fno-common -fno-builtin -nostdlib -fno-jump-tables -fno-stack-protector -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-tree-loop-distribute-patterns -fno-reorder-functions`
  - Link with `arm-none-eabi-ld -r -T src/rw6.ld`
  - **0 undefined symbols** (`arm-none-eabi-nm -u` must be empty — no libc/libm; implement self-contained math/formatting).
  - **0 `.rel.rodata` and 0 `R_ARM_THM_CALL` relocations** (`arm-none-eabi-objdump -r <elf> | grep -E "rel\.rodata|THM_CALL"` must be empty; put `__attribute__((constructor, used, section(".text")))` and `destructor` in `.text`).
  - Keep ELF size lean (well under 2 MB; ideally < 150 KB for fast Wi-Fi OTA).
  - **Filesystems:** `/tmp` is small per-core `tmpfs` (NOT visible to the Audio DSP core); `/data/native/` is persistent shared `YAFFS` flash (always write WAVs and `.cfg` files to `/data/native/`).

## 2. Verified Watch Hardware & Firmware APIs (`fw 3.200.085`)
- **60 FPS 16-Bit Pixel-Art Framebuffer (1 VG-Lite draw call):**
  - Render into a static `216×257` RGB565 pixel buffer (`uint16_t fb[216 * 257]`, 108 KB BSS) and display via a single `lv_image_create(root, 0)` with `lv_image_dsc_t` (`magic = 0x19`, `cf = 0x12` RGB565, `w = 216`, `h = 257`, `stride = 432`), `lv_image_set_scale(img, 512)` (crisp 2× → `432×514`), and `lv_image_set_antialias(img, 0)`. Call `lv_obj_invalidate(img)` once per frame.
  - Drive the loop with `lv_timer_create(cb, 12, NULL)` + `lv_tick_get()` (`0x2C79E191`) delta-time scaling (12 ms avoids the 16 ms vs 16.67 ms VSYNC beat-skip).
- **Dual-Channel Hardware Audio (`InMusic0` + `InMusic1` on Audio DSP):**
  - `void *loop = *(void * volatile *)0x3C4782B0u;`
  - `media_uv_player_open` (`0x1C03C1A1`), `prepare` (`0x1C03C361`), `set_loop` (`0x2C8AC8A9`, pass `-1` to loop seamlessly on DSP with 0 AP CPU), `start_auto` (`0x1C03C521`), `reset` (`0x2C8AACB9`), `close` (`0x2C8AD4C1`).
  - Use stream name `"Music"` (has 2 simultaneous hardware mixer channels: channel 0 for looping BGM, channel 1 for SFX).
  - Real-time hardware volume: `media_uv_policy_set_stream_volume(loop, "Music", vol_1_to_10, NULL, NULL)` at `0x2C8AD679`.
  - **Watch micro-speaker note:** physically rolls off below ~400 Hz — include harmonic overtones / 2nd harmonics so bass and low SFX remain clearly audible.
  - Always close both player handles in `page_on_destroy()`.
- **Optical Crown & Hardware Buttons:**
  - Rotation: `msg_subscribe(MIWEAR_MSG_CROWN, cb, NULL, NULL)` (`CROWN_EVT_BEGIN = 17`, `CROWN_EVT_MOVE = 18`, signed `cp->delta`).
  - Push buttons: bind `((miwear_page_t *)page)->on_keyevent = (void *)page_on_keyevent;` in `page_on_create()` and clear to `NULL` in `page_on_destroy()`.
  - Inside `int page_on_keyevent(void *page, void *ev)`: read **`uint32_t key = *(const uint32_t *)ev;`** (direct pointer — do NOT double-dereference).
    - `RW6_KEY_CROWN_SHORT = 0x01000003u` → dedicated game action button (return `1` to consume).
    - `RW6_KEY_POWER_SHORT = 0x02000003u` → call `fw_go_home(0)` (`0x1C131761`) for clean quit to watchface (return `1`).
    - Return `0` for all other keys (e.g., long-press power) so system emergency menus keep working.
- **Multi-Level Haptics:**
  - `fw_vib_play(uint8_t effect_id)` (`0x2C84407D`): `1` = `CROWN` micro-tick (lightest), `2–3` = medium tactile pulse, `4–6` = strong surge/warning buzz.

## 3. Game Design & Functional Requirements
Go all out on game feel, art direction, and audio craft:

1. **High-Detail 16-Bit Splash Screen & Attract Mode Tutorial:**
   - Dedicated, gorgeous, colorful 16-bit pixel-art splash screen reminiscent of **Sega CD** and ***Dave the Diver*** (rich dithering, vibrant palette, crisp pixel art, live animated overlays like sparkles/seagulls/pulsing prompt).
   - Cycles into an **attract mode** that doubles as a quick visual tutorial showing how to sail, cast, hook, reel in, and give line.
2. **Authentic 16-Bit "Meditative Country" Chiptune Music (Dynamic 2-Track):**
   - Must genuinely sound like **16-bit hardware chiptune** (e.g., Sega Genesis YM2612 FM twang / SNES-style pulse, triangle, FM pluck, and crisp noise percussion — NOT plain raw sine waves).
   - **Calm meditative country** track while exploring/waiting, smoothly switching to an **exciting, driving country/bluegrass** track the moment a fish is hooked, then back to calm after the catch/escape.
   - Include clean SFX (cast splash, bite alert, trophy fanfare, line snap) and an accessible in-game **MUSIC / SFX / VOL (1–10)** setting.
3. **Two Distinct Visual Perspectives / Modes:**
   - **Mode A — Sideways Exploration View:** See the wooden boat bobbing on the sunset waves and the underwater cross-section (reefs, swaying kelp, swimming fish silhouettes) underneath. Rotate the crown to sail and pick your fishing spot.
   - **Mystery `?` Hotspots:** Procedural areas marked with a glowing `?` that have fewer/shyer bites but much higher rewards (bigger fish & rare legendaries).
   - **Mode B — First-Person POV Fishing Perspective:** Once you select your spot, transition into a **POV over-the-bow perspective** looking out across the water toward the sunset horizon! Spin the crown to whip-cast the hook forward into the water, watch the bobber/line in front of you, and fight the hooked fish in dramatic POV (foreshortened bending rod, surging splashes, leaping fish!).
4. **Crown & Button Controls:**
   - **Crown rotate:** Sail boat (Sideways mode) → Spin to cast hook (POV Cast) → Reel in (CW) / Give line (CCW) during fight.
   - **Crown click:** Select spot / hook fish on bite (`!`) / haul fish out when close / confirm.
   - **Power button:** Clean quit to watchface.
   - Strong fish take longer to reel in. If tension builds during a surge, the player must react quickly and spin the opposite direction to give line, or the line snaps and the fish escapes.
5. **Multi-Level Haptics:**
   - Subtle proximity vibration pulses as a fish approaches the hook.
   - Different vibration intensities during reeling depending on the **size/tier of the fish**.
   - Distinct **strong warning vibration** when the fish surges and the player must give line immediately.
6. **Roguelike World & Trophy Weights:**
   - Procedurally generated ocean layout, seabed/reef biomes, `?` spots, and fish species/weights each voyage (seeded from `lv_tick_get()`), with big/legendary trophy fish biting when you find the right spot and depth. Persist personal records and settings in `/data/native/`.
