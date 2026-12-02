# Redmi Watch 6 Native Games (`miwear.watch.p65gl`, fw `3.200.085`)

Native 60 FPS ARM Cortex-M33 games and OTA **Native Apps** store for the Redmi Watch 6 with direct optical rotary crown input (`MIWEAR_MSG_CROWN` / `sensor_ots0`), synthesized arcade speaker audio, and hot-reloadable modules.

---

## Switching from Mi Fitness to Gadgetbridge

Before flashing watch faces or installing native apps with Gadgetbridge, you need your watch's 32-character BLE authentication token from Xiaomi Cloud.

### 1. Pair the watch in Mi Fitness first
- Install **Mi Fitness** on your phone, sign in to your Xiaomi account, and complete initial watch setup/pairing.
- **Important:** Do **not** unpair the watch from Mi Fitness after extracting the token — unpairing resets/invalidates the BLE key.

### 2. Extract the Auth Token on Windows
1. Download `token_extractor.exe` from **[Xiaomi Cloud Tokens Extractor Releases](https://github.com/PiotrMachowski/Xiaomi-cloud-tokens-extractor/releases)** and run it.
2. When asked how to log in, choose **`q`** (QR code).
3. Copy the **`https://...account.xiaomi.com/longPolling/login?...`** URL printed by the tool, open it in your browser, log in with your Xiaomi account, and approve authentication.
4. Back in the terminal, once it prints `Logged in.`, enter your Xiaomi region (e.g., `us`, `de`, `sg`, `cn` — or leave blank to scan all servers).
5. Copy the 32-character hex **`TOKEN`** listed under **`REDMI Watch 6`** (`miwear.watch.p65gl`).

Example output (identifiers redacted):

```text
                               Xiaomi Cloud
___ ____ _  _ ____ _  _ ____    ____ _  _ ___ ____ ____ ____ ___ ____ ____
 |  |  | |_/  |___ |\ | [__     |___  \/   |  |__/ |__| |     |  |  | |__/
 |  |__| | \_ |___ | \| ___]    |___ _/\_  |  |  \ |  | |___  |  |__| |  \
                                                        by Piotr Machowski


Please select a way to log in:
 p - using password
 q - using QR code
p/q: q

Please scan the following QR code to log in.
QR code URL: http://127.0.0.1:31415

Alternatively you can visit the following URL:
  https://sgp.account.xiaomi.com/longPolling/login?ticket=lp_<REDACTED>&dc=sgp&sid=xiaomiio&ts=<REDACTED>

Logged in.

Select server (one of: cn, de, us, ru, tw, sg, in, i2; Leave empty to check all available):
us


Devices found for server "us" @ home "<REDACTED_HOME_ID>":
   ---------
   NAME:     REDMI Watch 6
   ID:       <REDACTED_DEVICE_ID>
   MAC:      AA:BB:CC:DD:EE:FF
   TOKEN:    0123456789abcdef0123456789abcdef
   MODEL:    miwear.watch.p65gl
   ---------


Press ENTER to finish
```

### 3. Pair the Watch in Gadgetbridge
1. **Force-stop, disable, or uninstall Mi Fitness** on your phone so it doesn't hold onto the watch's Bluetooth connection *(remember: do not unpair the watch inside Mi Fitness first)*.
2. **Reboot the watch** before pairing in Gadgetbridge (clears the old BLE session so Gadgetbridge can connect cleanly).
3. Open **Gadgetbridge** (use [gadgetbridge-redmi-watch-6](https://github.com/mrchrisster/gadgetbridge-redmi-watch-6) if you want Net Proxy support for on-watch GitHub updates).
4. Tap **`+`** to discover devices and select **REDMI Watch 6**. Gadgetbridge will tell you the watch is **already bound** — click **OK**, then paste your 32-character hex **`TOKEN`** into the **Auth key** field to finish pairing.
5. *(For on-watch OTA updates via **Native Apps**)* Open the watch's Gadgetbridge settings → **Internet access** → enable it, reconnect the watch, and allow `raw.githubusercontent.com` in the Net Proxy firewall.

### Note for Redmi Watch 3 (Bluetooth Classic)
Some Xiaomi watches (such as **Redmi Watch 3**, `lchz.watch.m65sa`) use **Bluetooth Classic** instead of BLE, so normal Gadgetbridge discovery will time out on GATT connect. Instead:

1. Keep the watch paired in **Android Bluetooth Settings** (do **not** forget/unpair it), and uninstall/force-stop **Mi Fitness**.
2. In **Gadgetbridge**, open the left sidebar → **Debug** → **Add test device manually**.
3. Select **Redmi Watch 3**, enter the watch's **MAC address** from `token_extractor.exe`, and tap **Add**.
4. Tap the **three dots (`⋮`)** on the new watch card → **Device Specific Settings**:
   - **Authentication** → paste the 32-character hex **`TOKEN`**.
   - **Connection** → force Connection type to **Bluetooth Classic**.
5. Toggle phone **Bluetooth OFF → ON**, then tap **Connect** on the watch card. *(See also [Gadgetbridge Xiaomi Protobuf docs](https://gadgetbridge.org/basics/topics/xiaomi-protobuf/#multiple-connection-types).)*

---

## One-Time Native Loader Setup
1. Flash `builds/rw6_loader_168000070.bin` via Gadgetbridge *(or embed the silent auto-loader snippet into your daily Lua watch face)*.
2. Swipe to **RW6 Auto-Loader** for 1 second until it says **`READY!`** (automatically installs & loads **Native Apps** + **Crown Breaker**), then switch right back to your favorite watch face.
3. Open **App Menu → Native Apps** anytime (with Gadgetbridge Net Proxy active) to install or hot-update games directly from this repo with **zero watch-face changes and zero reboots**.

---

## Included Games
- **Crown Breaker (v4)**: 60 FPS sideways neon brick breaker with direct optical crown control (`0.50` default sensitivity, 8-step stepper `0.15–1.50` + live paddle preview), synthesized 16 kHz retro arcade `.wav` speaker sound (`SFX: ON/OFF`), dirty-tracked VG-Lite rendering with `FX: ON/OFF` toggle, 3D gradient bricks, shatter/shockwave particle VFX, comet ball trails, micro screen shake, mid-game pause/settings (`||`), and persisted high score & settings (`/data/native/cb.cfg`).

- **Sunset Reef (v4)**: 16-bit Sega CD / *Dave the Diver*-style fishing adventure in one 216x257 RGB565 framebuffer scaled 2x. Sail a side-view cross-section of a procedurally generated ocean (sand flats, coral reef, kelp forest, shipwreck, drop-off) hunting glowing **`?` mystery trenches**, then drop into a **first-person over-the-bow view**: spin the crown to whip-cast, set lure depth on the sonar, hook on the bite, reel CW / give line CCW through surges and leaps, and haul your trophy aboard. On-watch synthesized FM/pulse/noise chiptune ("Lantern Waltz" calm waltz that switches to the "Reel 'Em In" bluegrass breakdown when a fish is hooked), 9 SFX, multi-level haptics, attract-mode tutorial, golden-hour-to-nightfall voyages, 10 species with a persistent Fishing Log (`/data/native/sr.cfg`). Preview: [video with sound](docs/media/sunset_reef_v4_attract.mp4) · [GIF](docs/media/sunset_reef_v4_attract.gif) · [design doc](docs/sunset_reef_design.md).

  ![Sunset Reef attract mode](docs/media/sunset_reef_v4_attract.gif)

## Technical Docs
- See [`docs/native_apps_and_crown_3.200.085.md`](docs/native_apps_and_crown_3.200.085.md) for the verified firmware `3.200.085` memory map, `MIWEAR_MSG_CROWN` disassembly, LVGL 9 / audio / POSIX bindings, and hot-reload host/game ABI.
