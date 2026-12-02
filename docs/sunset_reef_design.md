# Sunset Reef v4 — Game Design & Engineering Handoff

> **Target:** Xiaomi Redmi Watch 6 Global (`miwear.watch.p65gl`, fw `3.200.085`, BES2700iMP Cortex-M33 @ 280 MHz, 432×514 AMOLED, NuttX + LVGL 9 + VG-Lite)
> **App identity:** `id = sr`, `APP_ID = 0xC5`, `sr_host.elf` (permanent stub, unchanged since v1) + `sr_game.elf` (hot-reloadable game module)
> **Preview:** [`media/sunset_reef_v4_attract.mp4`](media/sunset_reef_v4_attract.mp4) (attract-mode tutorial with the real in-game mix) · music: [calm](media/sunset_reef_calm.mp3), [fight](media/sunset_reef_fight.mp3), [trophy fanfare](media/sunset_reef_catch.mp3)

---

## 1. Pillars

1. **One framebuffer, all pixel art.** A static `216×257` RGB565 buffer (108 KB BSS) is shown through a single `lv_image` scaled 2× nearest-neighbour (`scale 512`, antialias off) and invalidated once per frame. Every pixel is drawn in C each frame: Bayer-dithered gradient ramps, parametric fish, bending rod, UI panels. No heap.
2. **Two perspectives.** A side-view sailing cross-section to choose a spot, and a first-person over-the-bow view to cast, wait and fight.
3. **Crown-first controls with layered haptics.** The crown is tiller, casting whip, depth knob and reel. Haptic intensity tells you how close a fish is, how big it is, and when it is about to snap the line.
4. **Roguelike voyages.** Each voyage is seeded from `lv_tick_get()`: biome order, seabed, mystery trenches, fish population and weights are all new. The sun sets as the voyage runs; nightfall ends it.
5. **Authentic 16-bit sound, synthesized on the watch.** FM + pulse + noise chiptune rendered to WAV on first launch, then looped by the Audio DSP at zero AP cost.

---

## 2. Source layout

The game is a **single translation unit** — `src/rw6_fishing.c` `#include`s the `src/sr/*.h` modules — so every internal call is a PC-relative branch resolved by the assembler (no `R_ARM_THM_CALL`).

| File | Contents |
| :--- | :--- |
| `src/rw6_fishing.c` | State machine, casting/bite/fight physics, haptics, attract-mode bot, input hooks, LVGL lifecycle, hot-reload constructor/destructor. |
| `src/sr/sr_core.h` | Platform shim (firmware header or `sim/sim_fw.h`), libm-free math (`f_sin`, `f_sqrt` via `vsqrt.f32`, 1024-entry sine table), xorshift RNG, RGB565 primitives (alpha / additive blend, discs, glows, lines, framed panels), 5×7 font with outline text, formatting. |
| `src/sr/sr_audio.h` | Chiptune synthesizer, both music tracks, 9 SFX tables, incremental WAV generator, DSP playback (`media_uv_player_*`), volume. |
| `src/sr/sr_world.h` | Species table, biomes, `G` game state, roguelike world generator, fish AI, save/load. |
| `src/sr/sr_draw.h` | Renderer: sky, side view, POV view, rod, fish art, HUD, cards, menus, title overlays, tutorial captions. |
| `src/sr_splash_data.h` | 128-colour RLE title art (unchanged from v3). |
| `sim/sr_sim.c`, `sim/sim_fw.h` | Host simulator (see §9). |

### Persistence (`/data/native/`, YAFFS — never `/tmp`, which the DSP cannot see)
- `sr.cfg` — `CFG_MAGIC_V4 = 0x53520004`, 20 words: music, sfx, volume, haptics, total caught, voyages, species bitmask, best voyage ×10, crown sensitivity, best weight per species ×10. v1–v3 saves are migrated (settings + total caught).
- `sr4_calm.wav`, `sr4_fight.wav`, `sr4_{cast,bite,hook,catch,snap,splash,blip,mystery,escape}.wav` — 16 kHz mono PCM16.
- `sr_aud_v4.ok` — cache marker. **Bump the name (and the `sr4_` prefix) whenever synthesis changes** so watches regenerate. v1–v3 WAVs are deleted on first v4 launch (~0.7 MB freed).

---

## 3. Controls

| Context | Crown rotate | Crown click | Notes |
| :--- | :--- | :--- | :--- |
| Title | Cycle `SET SAIL / HOW TO PLAY / SETTINGS / FISHING LOG` | Pick | 15 s idle starts the tutorial. |
| Sailing (side view) | Thrust boat left/right | Fish here → POV. At the dock (far left): pause menu | Boat coasts with drag; camera leads in the direction of travel. |
| POV ready | Spin (either way) to wind up power; stop spinning to cast | Back to sailing | Full power auto-casts. |
| POV waiting | CW = reel lure up, CCW = let it sink (0.15 m per crown unit) | Reel in to recast. During nibbles: spooks the fish | Sonar shows seabed, fish blips and lure depth. |
| Bite (`!`) | — | **Hook it** within 1.25 s (−0.12 s per size tier) | |
| Fight | **CW reel in** (raises tension), **CCW give line** (drops tension, pays out line) | During a leap: "bow to the fish" (−12 % stamina). At ≤ 3 m: **haul aboard** | |
| Cards | — | Continue (back to POV ready at the same spot) | |
| Menu | Move / adjust | Select / toggle / enter-exit adjust | |

- **Power button short:** `fw_go_home(0)` from anywhere. All other keys return `0` (system menus keep working), except the one below.
- **Crown double-click** (`RW6_KEY_CROWN_DOUBLE`): pause menu in-game. The dock menu is the guaranteed path if the firmware does not deliver double-clicks.
- **Touch tap:** same as crown click.

### Crown units and sensitivity
Raw optical deltas are large (device notes: ~0.35 px per raw tick feels right for a paddle). All gameplay is tuned in **crown units** = `raw × crown_k()`, where a relaxed turn is roughly 30 units/s. `CROWN` sensitivity 1–5 in the settings menu maps to `k = 0.022 / 0.034 / 0.05 / 0.072 / 0.10` (default 3). **This is the first constant to tune on a real wrist.**

---

## 4. State machine

`ST_TITLE → ST_SAIL → ST_POV_READY → ST_POV_FLY → ST_POV_WAIT → ST_POV_BITE → ST_POV_FIGHT → ST_CATCH | ST_ESCAPE → ST_POV_READY …`, plus `ST_RECORDS` and `ST_VOYAGE_END`. View changes go through `go(state)`, a 0.52 s Bayer dissolve that calls `enter_state()` at its midpoint. The pause/settings menu is an overlay (`G.menu_open`) that freezes simulation.

### Waiting & bites
- Every 0.5 s, fish within `60 + 1.5×cast distance` px of the spot whose depth is within the **depth band** of the lure (8 m, 5 m in mystery trenches) may take interest: `p = (1 − diff/band) × (0.45 | 0.20 mystery) × (0.7 legendary) × jig bonus`.
- The candidate's shadow approaches the bobber; **proximity haptic ticks** (`vib 1`) speed up from 1.0 s to 0.16 s apart.
- Then 1–3 **nibbles** (2–4 in trenches): bobber twitch + `vib 2`. Clicking now spooks it ("TOO EARLY!").
- Then the **bite**: bobber dives, `!`, bite SFX, `vib 4` (`5` for big/legendary).

### Fight model (per frame, `dts` seconds)
- Effective strength `P = strength × (0.35 + 0.65 × stamina)`.
- **Reel CW** per unit: line −`0.075 / (0.45 + 0.55·P)` m, tension +`(0.30 + 0.42·P)` (×3.2 during a surge).
- **Give CCW** per unit: tension −2.4, line +`0.06 × (0.2 + 0.8·tension/100)` m.
- Tension always eases toward the fish's baseline `18 + 9·P` (rate 1.3/s idle, 0.5/s while cranking), so steady reeling is safe on small fish and too fast on big ones.
- **Surges:** after a cooldown (shorter for strong fish, longer for tired ones) the fish **thrashes for 0.5 s** (`vib 3`, foam) as a telegraph, then **surges** for ~1–2 s: `vib 6`, red screen edge, "GIVE LINE!", tension +`26·P`/s, fish takes line. `vib 5` repeats every 0.3 s while tension > 50.
- **Leaps** (leaper species / tier ≥ 2): 1.1 s jump out of the water; click during it for a stamina bonus, otherwise +16 tension on re-entry.
- Stamina drains faster under tension and while reeling. Fail states: tension 100 → **snap**, tension < 9 for 3.2 s → **hook thrown**, more than 40 m paid out → **snap**.
- **Reel haptics** scale with size: `vib 1 + tier` every `0.11 + 0.04·tier` s while cranking.
- Measured in the simulator with a cautious scripted angler: a 288 lb legendary Gold Marlin takes ~35 s; the tutorial's 31 lb mahi-mahi ~12 s.

### Haptics summary (`fw_vib_play`)
| Event | Effect |
| :--- | :--- |
| Fish approaching lure | `1`, accelerating |
| Nibble / lure lands / UI confirm | `2` |
| Thrash warning, catch | `3` |
| Bite (small/medium), leap | `4` |
| Bite (big/legendary), surge tension warning | `5` |
| Hook set on a big fish, surge start, line snap | `6` |

Reel ticks use `1 + tier`. Haptics can be disabled in settings and are muted in the tutorial.

---

## 5. World

- `WORLD_W = 1600` px, seabed sampled every 8 px (`SEABED_N = 200`), side-view scale `M2PX = 2.6` px/m, waterline `WATER_Y = 88`.
- Dock and harbour at the far left, then 8 shuffled biome segments (150–230 px each) and an open-ocean shelf at the far right:

| Biome | Depth | Decor |
| :--- | :--- | :--- |
| Sand flats | 5–11 m | seagrass, starfish |
| Coral reef | 7–17 m | fan, brain, tube corals, anemones |
| Kelp forest | 15–28 m | swaying kelp, rocks |
| Shipwreck | 24–34 m | wreck hull lying on the terrain, broken mast |
| Drop-off | 38–56 m | rocks |

- **3 mystery trenches** per voyage carve +14 m into the seabed. Each starts with 3 resident fish from tiers 1–3 (legendaries only spawn here) with a ×1.25–1.85 weight bonus. Fish there are shy (narrow depth band, lower bite chance, more nibbles). Finding one plays a chime and a toast.
- 28 fish total; caught fish respawn elsewhere (25 % into a trench).

### Species
| # | Species | lb | Depth (m) | Strength | Tier | Notes |
| :-: | :--- | :-: | :-: | :-: | :-: | :--- |
| 0 | Sun Perch | 0.6–2.6 | 2–16 | 0.50 | 0 | |
| 1 | Copper Snapper | 1.5–7 | 5–26 | 0.75 | 0 | |
| 2 | Royal Angel | 2–8 | 6–28 | 0.90 | 1 | tall body |
| 3 | Parrotfish | 4–14 | 4–22 | 1.00 | 1 | |
| 4 | Barracuda | 6–22 | 10–38 | 1.30 | 1 | leaper |
| 5 | Mahi Mahi | 10–40 | 8–34 | 1.55 | 2 | leaper |
| 6 | Red Grouper | 15–60 | 20–54 | 1.75 | 2 | |
| 7 | Bluefin Tuna | 40–140 | 28–60 | 2.15 | 2 | leaper |
| 8 | Gold Marlin | 120–420 | 20–56 | 2.60 | 3 | trench only, leaper |
| 9 | Ghost Angler | 60–260 | 36–64 | 2.35 | 3 | trench only, glowing lure |

### Voyage
`VOYAGE_SEC = 540`. `G.dusk` (0→1) lerps the sky and sea palettes from golden hour to night, sinks the sun and brings out stars. At nightfall (while sailing, ready to cast, or waiting with nothing interested) the **Nightfall** card shows the bag and updates the best-voyage record; click starts a fresh seed. `END VOYAGE` in the pause menu ends it early.

---

## 6. Rendering

- **Sky (both views):** 8-colour ramp per frame (`SKY_GOLD` → `SKY_DUSK`), ordered dither, banded "slit" sun with additive glow, lit cloud banks, gulls, twinkling stars at dusk.
- **Side view:** per-column wave surface + seabed heights, depth-ramped dithered water, god rays clipped to water pixels, sun glint, layered sediment (strata, pebbles, caustic crest), biome decor, mystery light columns with floating `?` signs and sparkles, fish (colour, or dark silhouettes inside trenches), sailing skiff (sail fills with speed, pennant, captain, lantern), wake and bubbles, plumb line to the seabed when stopped.
- **POV:** horizon at y≈94 with camera bob. Water rows map to distance `z = 520 / (y − horizon)`; wave bands roll toward the viewer and are warped laterally via sine-table lookups (no per-pixel `sin`); sun glitter path; bow deck with converging planks, rails, lantern, rope coil, tackle box; rod drawn as a quadratic Bézier from a cork grip to the tip, bent toward the fish by tension, with reel, spinning crank and gloved hands; sagging line; bobber with ripples; approaching fish shadow; fight foam, V-wake, underwater fish silhouette when close, leaps. The hooked fish sits at `z = 4 + 0.7 × line` and is clamped laterally so it never leaves the screen.
- **UI:** framed 16-bit panels, outlined 5×7 font, animated crown icons (CW / CCW / click / spin), sonar, power and tension meters, trophy card with sunburst and count-up weight, escape card with a tip, Fishing Log, Nightfall card, settings/pause menu, toasts, flashes, Bayer dissolve transitions.
- **Title:** decodes the v3 RLE art each frame and adds a logo shine sweep, lagoon sun shimmer, gulls, water sparkles, lantern flicker, bubbles, and a crown-driven menu. While WAVs are being generated it shows a "TUNING THE BANJO..." progress bar.

---

## 7. Audio

**Synth voices** (`voice_t`, 12 voices, 16 kHz): `I_GTR` (1:1 FM pluck), `I_BANJO` (3:1 FM, fast decay), `I_BASS` (1:1 FM with a high index floor + octave, so its 2nd–4th harmonics carry on the micro-speaker), `I_LEAD` (DC-balanced pulse 25 % / 12.5 %, one-pole filter, delayed vibrato, semitone slide-in like a pedal steel), `I_BELL` (3.5:1 inharmonic FM), `I_NOISE` (15-bit LFSR clocked at note frequency), `I_KICK` (pitch-dropping FM thump), `I_BRASS` (FM with index swell). A feedback echo line with a low-pass in the loop gives the SNES-style space. Output goes through a cubic soft clip.

| Track | Feel | Spec | Size |
| :--- | :--- | :--- | :--- |
| `sr4_calm.wav` "Lantern Waltz" | Meditative country waltz in G | 3/4, 96 BPM, 16 bars, 30 s. FM bass on the one, Travis-style rolling FM guitar, pedal-steel pulse melody, brushed noise "pah-pah", music-box bell turnarounds, eighth-note echo | 960 KB |
| `sr4_fight.wav` "Reel 'Em In Breakdown" | Driving bluegrass in A minor | 4/4, 150 BPM, 8 bars, 12.8 s. FM kick + noise snare boom-chick, slap bass root/fifth with a walk-up, 3-3-2 banjo forward roll, mandolin chops, sawing 12.5 % pulse fiddle | 410 KB |

Loops are rendered after a **one-bar pre-roll of the last bar**, so note tails and echo carry across the loop point. Generation is **incremental**: one SFX or one bar per frame (~35 frames total), so no LVGL callback blocks for long and the title keeps animating. Music switches calm → fight on hook-set and back on catch/escape; the hardware volume dips 3 steps and swells back over 0.45 s to smooth the cut. Measured levels: music peaks −0.9 dBFS, RMS −13 to −15 dBFS.

SFX (channel 1, cut-on-retrigger): cast (whoosh, line zip, plop at 0.6 s matching the bobber landing), bite (two FM dings), hook (rising zing + splash), catch (G-B-D-G run into a brass/bell G chord + banjo sparkle), snap (crack + falling twang), splash, menu blip, mystery chime, escape (sad brass wah-wah).

---

## 8. Build & deploy

```bash
make            # arm-none-eabi toolchain; plain `make` works (make's CC/LD defaults are overridden)
make check      # 0 undefined symbols AND 0 .rel.rodata / R_ARM_THM_CALL for every module
```
- `sr_game.elf` ≈ 91 KB (text 78 KB, BSS 136 KB). Rules that keep it loadable: single TU, no libc/libm, every float literal suffixed `f` (the FPU is single precision; doubles pull in `__aeabi_d*`), no pointer tables in `const` data (use `char name[N]` fields / `switch`), constructor and destructor in `.text`.
- **Never rebuild/redeploy `sr_host.elf`** unless `APP_ID` or launcher metadata changes. Release = new `sr_game.elf` + bump the `sr` version in `catalog.txt` (GitHub raw CDN caches ~1 min). Rebuilding with a different GCC changes the bytes of the other modules too; only commit the ELFs whose sources changed.

---

## 9. Host simulator

`make sim && build/sr_sim <outdir> tour|demo|audio` compiles the exact game source against `sim/sim_fw.h` stubs (files map to `<outdir>`, audio/haptic calls are logged to `sim_log.txt`, frames dump as PPM):
- `audio` — synthesize all WAVs.
- `tour` — scripted run through every screen (23 screenshots), including a full legendary fight driven by a reactive scripted angler; the log records every haptic, sound and fight snapshot.
- `demo` — runs the attract tutorial and saves every 3rd frame (`gif_*.ppm`) for GIF/MP4 encoding.

The sim validates logic, art and audio; it cannot measure on-watch frame time or the feel of real crown tick rates.

---

## 10. Open items / next steps
1. **On-wrist tuning:** crown sensitivity default, fight constants (§4), haptic strengths, music level vs SFX.
2. Frame time on the BES2700 is unmeasured; the heaviest frames are POV water + sun glow + title RLE decode. If it drops below ~40 fps, render the water at half vertical resolution or cache the sky.
3. Ideas: bait/lure upgrades bought with catch value, weather (storm runs with higher legendary odds), bioluminescent night species, a second legendary boss phase for the marlin.
