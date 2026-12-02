# Sunset Reef — Game Design & Engineering Handoff Document

> **Target Platform:** Xiaomi Redmi Watch 6 Global (`miwear.watch.p65gl`, firmware `3.200.085`, BES2700iMP Cortex-M33 @ 280 MHz, 432×514 AMOLED, NuttX + LVGL 9 + VG-Lite)
> **App Identity:** `id = sr`, `APP_ID = 0xC5`, `sr_host.elf` (permanent stub) + `sr_game.elf` (hot-reloadable game module)
> **Source Files:** `src/sr_host.c`, `src/rw6_fishing.c`, `src/platform/rw6/fw_3.200.085/miwear_system.h`, `apps/sunset-reef/`

---

## 1. Vision & Design Pillars

**Sunset Reef** is a flagship 16-bit Sega CD / *Dave the Diver*-inspired arcade fishing game built natively in C for the Redmi Watch 6. It is designed around four core pillars:

1. **Authentic 16-Bit Pixel Art at 60 FPS**: Instead of flat LVGL UI rectangles, the entire game renders into a `216×257` RGB565 software pixel buffer scaled crisp 2× nearest-neighbor (`432×514`) via VG-Lite in a **single draw call**. Every sky band, ocean depth gradient, sunbeam, coral reef, kelp frond, wooden skiff, straw-hat angler, bending bamboo rod, and swimming fish is pixel-drawn with dithering, shading, and drop-shadowed 5×7 pixel typography.
2. **Dynamic "Meditative Country" Chiptune Audio**: Two procedurally synthesized 16-bit country tracks seamlessly switch on the hardware mixer — a relaxed Travis-picked banjo/acoustic + harmonica loop while sailing/waiting, and a fast 150 BPM bluegrass-country fiddle & banjo drive the instant a fish is hooked — plus 4 crisp SFX layered simultaneously on a second hardware channel.
3. **Tactile Crown & Multi-Level Haptic Feedback**: The watch's optical crown acts as a physical boat tiller, casting whip, and fishing reel (CW = reel in, CCW = give line). Multi-level haptics let the player *feel* fish approaching the hook (accelerating micro-ticks), feel fish weight while reeling, and feel dangerous surges (heavy buzz) that demand quick CCW line release before the line snaps.
4. **Roguelike Ocean & Risk/Reward Exploration**: Every voyage generates a fresh seabed heightmap, fish population, weight rolls, and 3 glowing **`?` Mystery Trenches** (fewer/shyer bites, deeper water, `1.25×–1.85×` weight multipliers, and exclusive spawns of the **Legendary Gold Marlin**).

---

## 2. Architecture & File Map

| File | Purpose |
| :--- | :--- |
| `src/sr_host.c` | Permanent ~3 KB NuttX kernel module (`APP_ID = 0xC5`). Registers Sunset Reef in MiWear PackageManager & Launcher once, exposes `/tmp/sr_hooks.ptr`, and loads `/data/native/sr_game.elf`. |
| `src/rw6_fishing.c` | Self-contained ~23 KB hot-reloadable game module: 16-bit RGB565 renderer, 5×7 pixel font, procedural pixel-art sprites, roguelike world generator, fishing physics, haptics, dynamic 2-track country audio synthesizer, and attract-mode tutorial. |
| `src/platform/rw6/fw_3.200.085/miwear_system.h` | Verified firmware bindings (LVGL 9 `lv_image_*`, `lv_tick_get`, `msg_subscribe`, `fw_vib_play`, `fw_go_home`, `RW6_KEY_*`, stdio/NSH). |
| `apps/sunset-reef/sr_host.elf` | Compiled host stub ELF (`ET_REL`). |
| `apps/sunset-reef/sr_game.elf` | Compiled game module ELF (`ET_REL`). |
| `apps/sunset-reef/icon.png` | 96×96 pixel-art launcher icon (`24×24` scaled 4×). |
| `catalog.txt` | Native Apps OTA catalog entry (`sr\|Sunset Reef\|<ver>\|sr_host\|sr_game\|...`). |

### Runtime Persistence Paths on Watch (`/data/native/` YAFFS)
- `/data/native/sr.cfg` — Binary save file (`CFG_MAGIC_SR = 0x53520001u`): `bgm_on`, `sfx_on`, `vol` (`1..10`), `best_lb * 10`, `total_caught`.
- `/data/native/sr_calm.wav` — 16.0 s seamless 16 kHz mono PCM16 "Meditative Country" loop.
- `/data/native/sr_fight.wav` — 4.8 s seamless 16 kHz mono PCM16 fast bluegrass-country fight loop.
- `/data/native/sr_cast.wav`, `sr_bite.wav`, `sr_catch.wav`, `sr_snap.wav` — Short synthesized SFX.
- `/data/native/sr_aud_v1.ok` — Cache marker; bump the suffix (e.g., `sr_aud_v2.ok`) whenever audio synthesis changes so the watch regenerates WAVs automatically on next launch.

---

## 3. Verified Firmware Bindings Used (`fw 3.200.085`)

All addresses below were verified directly from the full PSRAM + XIP Flash dump of `3.200.085`:

| Symbol | Address | Notes |
| :--- | :--- | :--- |
| `lv_image_create` | `0x2C7A6250 \| 1` | `lv_obj_t *(lv_obj_t *parent, void *data)` — pass `0` for `data`. |
| `lv_image_set_src` | `0x2C7A65E0 \| 1` | Takes `lv_image_dsc_t *` (`magic = 0x19`, `cf = 0x12` `RGB565`). |
| `lv_image_set_scale` | `0x2C7A6E70 \| 1` | `256` = 1×, `512` = 2× (`216×257` → `432×514`). |
| `lv_image_set_antialias` | `0x2C7A6EF0 \| 1` | Pass `0` for crisp nearest-neighbor pixel art. |
| `lv_tick_get` | `0x2C79E190 \| 1` | Millisecond monotonic clock for delta-time physics & RNG seeding. |
| `media_uv_player_open` | `0x1C03C1A1` | `void *(uv_loop, "Music", cb, cookie)` — `uv_loop = *(void **)0x3C4782B0`. |
| `media_uv_player_prepare` | `0x1C03C361` | `int (h, path, "", cb, a4, cookie)`. |
| `media_uv_player_set_loop` | `0x2C8AC8A9` | `int (h, -1, NULL, NULL)` — `-1` loops forever on Audio DSP (0 AP CPU). |
| `media_uv_player_start_auto` | `0x1C03C521` | `int (h, "Music", cb, cookie)`. |
| `media_uv_player_reset` | `0x2C8AACB9` | `int (h, NULL, NULL)` — fast reuse on SFX channel. |
| `media_uv_player_close` | `0x2C8AD4C1` | `int (h, 0, NULL)` — always close handles in `page_on_destroy`! |
| `media_uv_policy_set_stream_volume` | `0x2C8AD679` | `int (uv_loop, "Music", 1..10, NULL, NULL)` — instant hardware volume. |
| `fw_vib_play` | `0x2C84407C \| 1` | `void (uint8_t effect_id)`: `1` = `CROWN` micro-tick (lightest), `2–3` = medium tap, `4–6` = strong surge/warning buzz. |
| `fw_go_home` | `0x1C131761` | `void (int anim)` — pass `0` to cleanly exit app to watchface. |
| `page->on_keyevent` | `miwear_page_t + 0x6C` | Intercepts hardware keys; read `uint32_t key = **(uint32_t **)((uint8_t *)ev + 12)`. Return `1` to consume, `0` to pass to OS. |

> **Hardware Keycodes (`miwear_system.h`):**
> - `RW6_KEY_CROWN_SHORT` = `0x01000003u` (Crown push click)
> - `RW6_KEY_CROWN_DOUBLE` = `0x01000005u`
> - `RW6_KEY_CROWN_LONG` = `0x01000007u`
> - `RW6_KEY_POWER_SHORT` = `0x02000003u` (Lower side/power button click)
> - `RW6_KEY_POWER_LONG` = `0x02000007u` (Always return `0` so system power menu stays reachable!)

---

## 4. 16-Bit Pixel-Art Rendering Pipeline

- **Logical resolution:** `FB_W = 216`, `FB_H = 257` (`111,024` bytes static BSS `g_fb[]`, 0 heap allocations).
- **Waterline:** `WATER_Y = 90` (`y = 0..89` sky, `y = 90..256` underwater cross-section).
- **World width:** `WORLD_W = 1280.0f` logical px (~6 full screens wide) with smooth camera tracking (`G.cam_x`).
- **Back-to-front draw order (`render_scene()`):**
  1. 6-stop sunset sky gradient with 2×2 Bayer ordered dithering (`(x ^ y) & 1`).
  2. Concentric pixel sun (`r = 24, 18, 12`) with parallax drift.
  3. Drifting shaded cumulus clouds, 0.25× parallax volcanic island silhouette, and 2-frame flapping seagulls.
  4. 6-stop underwater turquoise → cobalt → abyssal indigo depth gradient with Bayer dithering.
  5. 4 swaying diagonal translucent sunbeams (god-rays) via 4-bit alpha `blend565()`.
  6. Sine-wave ocean surface crest + shimmering golden sun reflection column.
  7. Mystery `?` trenches: translucent purple/gold light column + bobbing framed golden `?` marker above surface.
  8. Procedural seabed heightmap (`G.seabed[160]`) with lit sand crest, textured dirt, swaying kelp fronds, and coral fans.
  9. Rising translucent air bubbles.
  10. Swimming multi-frame pixel-art fish (`draw_pixel_fish()`): forked wagging tail, dorsal fin, species stripes, 1px dark outline, marlin bill, weight-scaled size, and dark silhouettes for unhooked mystery monsters.
  11. Bobbing wooden skiff with bow lantern glow, tackle box, straw-hat Captain (leans back under tension), and 7-segment dynamically bending bamboo rod (`draw_boat_and_angler()`).
  12. Fishing line (turns red above 70% tension), red/white bobber, shiny lure/hook, and parabolic splash particles.
  13. 16-bit framed pixel-font HUD / Attract Tutorial / Bite Alert / Fight Gauges / Trophy Catch Card.
- **Timer:** `lv_timer_create(on_frame_timer, 12u, NULL)` with `lv_tick_get()` delta-time (`dt = clamp(dt_ms * 0.06f, 0.4f, 2.2f)`), avoiding the 16 ms vs 16.67 ms VSYNC beat-skip.

---

## 5. Game State Machine, Controls & Haptics

| State | Crown Rotate | Crown Click (or Tap) | Power Button | Haptics & Audio |
| :--- | :--- | :--- | :--- | :--- |
| `ST_ATTRACT` | — | Start fresh roguelike voyage → `ST_SAIL` | Quit (`fw_go_home(0)`) | Calm country BGM; autonomous 3-step visual tutorial loop (`SAIL` → `CAST` → `FIGHT`). |
| `ST_SAIL` | Sail boat left/right (`boat_vx`) | Lock fishing spot → `ST_CAST` | Quit | Calm country BGM. Shows `? MYSTERY TRENCH ?` banner when positioned over a `?` zone. |
| `ST_CAST` | Spin crown to charge cast power (`0..1`); auto-launches on pause/full | Immediate cast → `ST_WAIT` | Quit | Cast whoosh/plop SFX (`sr_cast.wav`). Cast power controls horizontal distance and sink depth (`32..148`). |
| `ST_WAIT` | Gently jig/adjust hook depth | Cancel & reel back → `ST_SAIL` | Quit | `fw_vib_play(1)` micro-ticks accelerate as a fish swims within `34` → `16` px of hook. |
| `ST_BITE` | — | **Hook fish!** → `ST_FIGHT` (1.65 s reaction window) | Quit | Bite chime (`sr_bite.wav`) + `fw_vib_play(2 + size_tier)`. |
| `ST_FIGHT` | **CW (`+`)**: Reel in (`fish_dist--`, `tension++`). **CCW (`-`)**: Give line (`tension--`, `fish_dist++`). | When `fish_dist <= 16`: **Haul out!** → `ST_CATCH` | Quit | **Switches to exciting fight BGM (`sr_fight.wav`)!** Size-scaled ticks (`1 + size_tier`) while reeling; heavy **`4`/`5` buzz** during surges (`is_surging` or `tension > 72%`). `tension >= 100%` → `ST_ESCAPE` (`sr_snap.wav`, `vib=6`). |
| `ST_CATCH` | — | Return to `ST_SAIL` | Quit | Back to calm BGM + fanfare (`sr_catch.wav`) + `vib=3`. Displays 2.6× fish portrait, weight, rarity stars, `NEW RECORD!`. |
| `ST_ESCAPE` | — | Return to `ST_SAIL` | Quit | Back to calm BGM; reminds player to give line (CCW) on strong buzz. |

---

## 6. Roguelike Species & Mystery `?` System

| ID | Species | Weight (lb) | Depth Range | Strength | Size Tier | Mystery `?` Only |
| :-: | :--- | :---: | :---: | :---: | :---: | :---: |
| 0 | **Sun Perch** | 0.8 – 2.8 | 25 – 75 | 0.55 | 0 (Small) | No |
| 1 | **Coral Snapper** | 2.2 – 6.5 | 40 – 105 | 0.80 | 0 (Small) | No |
| 2 | **Royal Angel** | 3.0 – 8.5 | 35 – 100 | 0.90 | 1 (Med) | No |
| 3 | **Barracuda** | 5.5 – 15.0 | 55 – 125 | 1.25 | 1 (Med) | No |
| 4 | **Mahi Mahi** | 12.0 – 32.0 | 65 – 138 | 1.55 | 2 (Big) | No |
| 5 | **Red Grouper** | 18.0 – 48.0 | 85 – 148 | 1.75 | 2 (Big) | No |
| 6 | **Abyssal Tuna** | 35.0 – 88.0 | 95 – 152 | 2.10 | 2 (Big) | No |
| 7 | **Gold Marlin** | 85.0 – 220.0 | 100 – 154 | 2.55 | 3 (Legend) | **Yes** |

- **Mystery `?` Spots (`MAX_MYSTERY = 3`)**: Placed randomly across the ocean each run, carving deeper trenches (`+18` depth) in `G.seabed[]`. Fish in `?` spots have a tighter attract radius (`48` vs `62` — fewer/shyer bites), roll from tiers 4–7 (32% Legendary Gold Marlin!), and get a `1.25×–1.85×` roguelike weight multiplier.

---

## 7. Build, Verification & OTA Deployment Rules

### Strict NuttX Loadable Module Constraints
1. **0 undefined symbols** (`arm-none-eabi-nm -u` must be empty) — no libc/libm (`f_sin`, `f_sqrt`, `fmt_i` are self-contained).
2. **0 `.rel.rodata` and 0 `R_ARM_THM_CALL` relocations** (`-fno-jump-tables`, constructors/destructors marked `section(".text")`, linked with `-r -T src/rw6.ld`).
3. **Never touch `sr_host.elf` after initial install** unless changing `APP_ID` or launcher metadata; all game updates go strictly into `sr_game.elf` + bumping the version integer in `catalog.txt`.
4. **Always clean up in `page_on_destroy`**: set `page->on_keyevent = NULL`, delete `g_frame_timer`, unsubscribe `g_crown_sub`, and close both `g_bgm_h` and `g_sfx_h`.

### Build & Verify Commands (macOS Homebrew ARM Toolchain)
```bash
make CC=/opt/homebrew/bin/arm-none-eabi-gcc \
     LD=/opt/homebrew/bin/arm-none-eabi-ld \
     NM=/opt/homebrew/bin/arm-none-eabi-nm all

/opt/homebrew/bin/arm-none-eabi-objdump -r \
     apps/sunset-reef/sr_host.elf apps/sunset-reef/sr_game.elf \
     | grep -E "rel\.rodata|THM_CALL" | wc -l
# Must print 0
```

---

## 8. Roadmap / Ideas for Future Agents

1. **In-Game Pause / Audio Menu**: Add a pause menu (e.g., via double-clicking crown or a top-right gear icon) with `MUSIC: ON/OFF`, `SFX: ON/OFF`, and `VOL 1–10` stepper (the `apply_vol()` / `G.vol` / `save_cfg()` plumbing is already built into `rw6_fishing.c`!).
2. **Fishpedia / Catch Log & Roguelike Upgrades**: Track discovered species (`8/8`) and let caught fish award coins to upgrade **Line Strength**, **Lure Attract Radius**, and **Deep-Sea Sonar** between voyages.
3. **Dynamic Weather & Time-of-Day Biomes**: Cycle each roguelike run between *Golden Sunset*, *Bioluminescent Midnight Reef* (glowing jellyfish & lanternfish), and *Tropical Storm* (choppy waves, rain streaks, higher legendary spawn rates).
4. **Even Richer Sega CD Pixel Art**: Add handcrafted indexed-color sprite bitmaps for each fish (distinct fins, patterns, jaws), sunken shipwrecks & animated sea turtles in the background, and a splashy water-leap animation when hauling a trophy fish out of the sea.
5. **Boss Fight Mechanics**: Give the **Legendary Gold Marlin** a dramatic mid-fight surface jump (requiring a timed Crown Click to keep tension from going slack!).
