# Boox Tablet Studio (`boox-osu`)

Low-latency Linux (`uinput`) tablet bridge and studio GUI that turns an **Onyx Boox** E-Ink tablet (Wacom EMR digitizer) into a **0 ms osu! gaming tablet**, **4096-level pressure Artist stylus**, or **large relative trackpad** over **ADB USB** or **ADB Wi-Fi**.

---

## Why Direct `uinput` Absolute Pointer (and Not Spoofed Wacom)?

For **osu!** on Linux (Wayland / XWayland / X11), **Mode 0 (`osu! Gaming — Absolute`)** exposes a clean `uinput` absolute pointer (`Boox Note Air EMR Studio`, `ABS_X`/`ABS_Y` + `BTN_LEFT`/`BTN_RIGHT`/`BTN_MIDDLE`) instead of spoofing a Wacom `BTN_TOOL_PEN` tablet:

- **Zero `libinput` tablet smoothing:** Linux `libinput` automatically applies moving-average smoothing to `TABLET_TOOL` devices. A plain `uinput` absolute pointer bypasses tablet smoothing completely.
- **No compositor / `libwacom` double-mapping:** GNOME Mutter and `libwacom` apply their own monitor and aspect-ratio transforms to recognized Wacom devices, which conflicts with custom mm areas and wrist offsets.
- **Same output architecture as OpenTabletDriver:** On Linux, OpenTabletDriver itself outputs to a virtual `uinput` absolute pointer (`ABS_X`/`ABS_Y`), so Mode 0 already gives you the shortest possible path from `adb` to osu!.
- **Better game compatibility:** Avoids `zwp_tablet_v2` / Wine / SDL stylus quirks in osu!stable and osu!lazer.

> **Need pressure & tilt for drawing?** Switch to **Mode 1 (`Artist / Vẽ — Stylus`)**, which creates `Boox Note Air EMR Stylus` with `BTN_TOOL_PEN`, `BTN_TOOL_RUBBER`, `ABS_PRESSURE` (0–4095), `ABS_TILT_X`/`ABS_TILT_Y` (-63..63), and `ABS_DISTANCE`.

---

## Key Features

- **Low-Latency C Engine ([boox_engine.c](boox_engine.c)):**
  - Streams raw `input_event` packets from the Boox EMR node via `adb exec-out cat` with non-blocking `poll()`, batched `uinput` writes (`write()` once per frame), and `PR_SET_PDEATHSIG` child cleanup.
  - **Auto-detects the EMR `/dev/input/eventX` node** via `adb shell getevent -pl` (tested on Boox Note Air: `onyx_emp_Wacom I2C Digitizer` at `/dev/input/event2`).
  - **Hardware-timestamped DSP & immediate lift-off:** Uses kernel `ev.sec`/`ev.usec` deltas so coalesced USB bursts do not spike the 1-Euro filter, and resets immediately on `BTN_TOOL_PEN`/`BTN_TOOL_BRUSH`/`BTN_TOOL_RUBBER` proximity-out.
- **4 Kernel-Speed C DSP Filters:**
  - `0. Raw` — 0 ms passthrough.
  - `1. Radial Follow` — deadzone inside `r_in`, 0 ms snap beyond `r_out` (osu!).
  - `2. 1-Euro Filter` — speed-adaptive smoothing for drawing (Krita, GIMP, Inkscape).
  - `3. Anti-Chatter` — light hover-jitter suppression.
- **Multi-Monitor & Screen Sub-Area Mapping:**
  - Auto-detects displays on **GNOME Wayland** (`org.gnome.Mutter.DisplayConfig` / `gdctl`) and **X11** (`xrandr`).
  - Clickable monitor layout preview, percentage screen sub-regions, aspect-ratio lock, left/right-handed 180° flip, and X/Y axis invert.
- **Gaming Performance Optimizations ([boox_gui.py](boox_gui.py)):**
  - **Auto-pauses telemetry (`TELEM 0`) when minimized** so the GUI stops redrawing and emitting `POS`/`STAT` updates during osu! gameplay.
  - **In-place Tkinter canvas updates** (moves only the pen dot item and updates meter bars/heatmap cells incrementally instead of `delete("all")` at 20 Hz).
  - **Thread-safe `queue.Queue` bridge** between the engine reader, HTTP overlay server, and Tkinter main loop.
- **Live Area Guide & Touch Stream Deck ([boox_overlay.py](boox_overlay.py)):**
  - Hosts a local web page on `127.0.0.1:18420` forwarded to the Boox via `adb reverse`, pushed over **Server-Sent Events (`/events`)** so there is **zero periodic ADB polling** while playing.
  - Includes a **Touch Stream Deck** (Retry `~`, Hide HUD `Shift+Tab`, Random `F2`, Pause `Esc`, Undo/Redo, Brush Size, Profile Switcher) backed by a virtual `Boox Stream Deck Macro Pad` keyboard.
  - Also supports exporting a **1:1 PNG guide** (`1872×1404` / `1404×1872`) directly to `/sdcard/Pictures/BooxArea/boox_area.png` and `/sdcard/noteTemplate/boox_area.png`.
- **Jitter Lab & Live Heatmap:**
  - Real-time raw EMR Hz, true X/Y change Hz, output Hz, packet interval, jitter (`±ms`), spike max (`ms`), and 5 mm heatmap overlay.
- **ADB USB & ADB Wi-Fi:**
  - One-click switch between USB (recommended for osu!) and wireless ADB (`tcpip 5555`).

---

## Hardware & Protocol Specs (Boox Note Air)

| Property | Value |
|---|---|
| Digitizer | `onyx_emp_Wacom I2C Digitizer` |
| Active Area | `209.66 × 157.25 mm` (`20966 × 15725` raw units, `100 units/mm`) |
| Display Resolution | `1872 × 1404 px` |
| Pressure / Tilt | `0–4095` levels / `±63` X & Y tilt / `0–255` hover distance |
| Tool Events | `BTN_TOOL_BRUSH`, `BTN_TOOL_RUBBER`, `BTN_TOUCH`, `BTN_STYLUS`, `BTN_STYLUS2` |

Other Onyx Boox EMR tablets are auto-detected dynamically via `adb shell getevent -pl`.

---

## Requirements

- **OS:** Linux with `/dev/uinput` (tested on Ubuntu / GNOME Wayland)
- **Build & Runtime:**
  - `gcc`, `make`
  - `adb` (`android-tools-adb`)
  - `python3` with `tkinter` (`python3-tk`)
  - Optional (GNOME Wayland monitor detection): `python3-gi` (PyGObject) or `gdctl` / `xrandr`

On Ubuntu/Debian:
```bash
sudo apt update
sudo apt install build-essential adb python3 python3-tk python3-gi
```

---

## Installation

1. **Clone and build:**
   ```bash
   git clone https://github.com/cauvang32/boox-osu.git
   cd boox-osu
   make
   ```

2. **Grant `/dev/uinput` permission (one-time setup):**
   ```bash
   make install-udev
   ```
   Log out and log back in (or reboot) once so your user picks up the `uinput` group.

3. **Enable USB Debugging on your Boox:**
   - Enable Developer Options on the Boox and turn on **USB Debugging**.
   - Connect via USB cable and accept the RSA debugging prompt (`adb devices` should list `<serial> device`).

4. **(Optional) Disable `libinput` tablet smoothing for Artist Mode (Mode 1):**
   ```bash
   make install-quirks
   ```
   *(Not needed for Mode 0 osu! Gaming, which already bypasses `libinput` tablet smoothing.)*

---

## Usage

### Studio GUI (Recommended)
```bash
python3 boox_gui.py
```

#### Recommended osu! Setup
1. **Tab 1 (Màn hình):** Click the monitor running osu! (Full `100%`).
2. **Tab 2 (Vùng vẽ):** Choose orientation (`90°` portrait with USB on top or `0°` landscape), enable aspect-ratio lock, and pick an area preset (e.g. `96 × 54 mm` or `75 × 42 mm`).
3. **Tab 3 (Bút & DSP):**
   - Mode: `osu! Gaming — Absolute`
   - Output rate: `Raw (0ms trễ)`
   - DSP Filter: `0. Raw` (or `1. Radial Follow` if your pen tip shakes)
   - Pen side button: `Vô hiệu hóa (Khuyên dùng khi chơi osu!)`
   - Enable **Lock tip click (`Khóa click đầu bút`)** if you drag on the glass while tapping `Z`/`X` on keyboard.
4. **On your Boox:** Turn off **Hand Touch** in Control Center so your palm can rest freely on the glass, optionally open **🌐 Live + Deck Boox** (or **🖼 PNG 1:1**), then press **▶ BẮT ĐẦU KẾT NỐI BOOX**.
5. **Minimize the Studio GUI window** while playing osu! — it automatically pauses `POS`/`STAT` telemetry (`TELEM 0`) to eliminate background UI overhead.

---

## CLI Usage

### `boox_engine`
```text
./boox_engine <mode> <rot> <area_w> <area_h> <off_x> <off_y> \
              <mon_x0> <mon_y0> <mon_w> <mon_h> <no_click> \
              <filter_type> <filter_p1> <filter_p2> <out_hz> \
              <btn1_act> <p_gamma> <tip_thresh> <mouse_sens> \
              <flip_x> <flip_y> [adb_target] [event_dev]
```
Interactive `stdin` commands supported at runtime:
- `CFG <rot> <area_w> ... <flip_y>` — hot-reload parameters without restarting `uinput` or `adb`
- `MACRO <NAME>` — emit virtual macro key (`OSU_RETRY`, `OSU_HUD`, `OSU_RANDOM`, `OSU_PAUSE`, `UNDO`, `REDO`, `BRUSH_DN`, `BRUSH_UP`, `TOOL_PEN`, `TOOL_ERASER`, `SAVE`, `SPACE`, `VOL_UP`, `VOL_DN`)
- `TELEM 0|1` — pause/resume `POS` and `STAT` stdout telemetry
- `QUIT` — release pen/macros cleanly and exit

### `boox_tablet` (Minimal Standalone CLI Bridge)
```bash
./boox_tablet --rot 90 --w 96 --h 54 --x 30.6 --y 22 --no-click
```

---

## Troubleshooting

- **`ERR uinput:Permission denied`:** Run `make install-udev`, then log out and log back in. Verify with `ls -l /dev/uinput`.
- **`adb_disconnected` or `Chưa thấy máy`:** Check `adb devices`. If unauthorized, accept the USB debugging dialog on the Boox or click **Reset ADB** in Tab 5.
- **Wrong input device after reboot / Bluetooth accessory:** Check Tab 5 (`EMR Node: /dev/input/eventX`). `boox_gui.py` auto-detects the EMR node via `adb shell getevent -pl`, or you can pass `[event_dev]` explicitly to `./boox_engine`.
- **Jitter spikes during osu!:** Use a wired USB cable (`🔌 Về USB`), close unneeded background ADB sessions, and minimize the Studio GUI while playing.

---

## License

[MIT](LICENSE)
