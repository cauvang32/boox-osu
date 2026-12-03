# Boox Tablet Studio (`boox-osu`)

[![CI/CD — Linux & Windows](https://github.com/cauvang32/boox-osu/actions/workflows/ci.yml/badge.svg)](https://github.com/cauvang32/boox-osu/actions/workflows/ci.yml)
[![Latest Release](https://img.shields.io/github/v/release/cauvang32/boox-osu)](https://github.com/cauvang32/boox-osu/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Low-latency **Linux & Windows** tablet bridge and Studio GUI that turns an **Onyx Boox** E-Ink tablet (Wacom EMR digitizer) into a **0 ms osu! gaming tablet**, **Windows Ink / evdev Artist stylus**, or **large relative trackpad** over **ADB USB** or **ADB Wi-Fi**.

---

## Platform Architecture Comparison

| Feature | Linux (`x86_64`) | Windows (`10 / 11 x86_64`) |
|---|---|---|
| **Mode 0: osu! Gaming (Absolute)** | `/dev/uinput` Absolute Pointer (`Boox Note Air EMR Studio`, `ABS_X`/`ABS_Y`) | `SendInput` (`MOUSEEVENTF_ABSOLUTE \| MOUSEEVENTF_VIRTUALDESK`) |
| **Mode 1: Artist / Drawing (Stylus)** | `/dev/uinput` Stylus (`4096` pressure, `±63` tilt, hover distance) | Windows Ink `CreateSyntheticPointerDevice(PT_PEN)` (`1024` pressure, tilt, barrel/eraser) |
| **Mode 2: Trackpad (Relative)** | `/dev/uinput` Relative Mouse (`REL_X`/`REL_Y`) | `SendInput` relative `MOUSEEVENTF_MOVE` |
| **Stream Deck Macros** | Virtual keyboard (`/dev/uinput` `Boox Stream Deck Macro Pad`) | `SendInput` (`INPUT_KEYBOARD`) |
| **Multi-Monitor Detection** | GNOME Wayland (`Mutter.DisplayConfig` / `gdctl`) & X11 (`xrandr`) | Win32 DPI-aware `EnumDisplayMonitors` + `EnumDisplaySettingsW` |
| **Config Storage** | `~/.config/boox-tablet/studio_v4.json` | `%APPDATA%\boox-tablet\studio_v4.json` |

---

## Why Direct Absolute Pointer for osu! (Instead of Spoofing a Wacom Device)?

- **Linux:** Spoofing a Wacom `BTN_TOOL_PEN` device on `uinput` causes `libinput` to turn on tablet smoothing and GNOME/`libwacom` to override your monitor/area mapping, while OpenTabletDriver still cannot read `uinput` (it requires raw `hidraw`/`libusb`). Outputting a plain `uinput` absolute pointer matches OpenTabletDriver's own Linux output layer and gives you the shortest path from `adb` to osu!.
- **Windows:** `SendInput` absolute virtual-desktop events give direct, zero-driver cursor positioning for **osu!lazer** and **osu!stable** (with **Raw Input disabled** in osu!stable), while Mode 1 uses Windows' native `PT_PEN` synthetic pointer injection for Krita, Photoshop, Clip Studio Paint, and OneNote.

---

## Key Features

- **Low-Latency C Engine ([boox_engine.c](boox_engine.c)):**
  - Streams raw 24-byte `input_event` structs from the Boox EMR node over `adb exec-out cat` with high-priority I/O (`poll()` + batched `uinput` writes on Linux; `THREAD_PRIORITY_HIGHEST` + `timeBeginPeriod(1)` + Job Object cleanup on Windows).
  - **Auto-detects the EMR `/dev/input/eventX` node** via `adb shell getevent -pl` (tested on Boox Note Air: `onyx_emp_Wacom I2C Digitizer` at `/dev/input/event2`).
  - **Hardware-timestamped DSP & immediate lift-off:** Uses Android kernel `ev.sec`/`ev.usec` deltas so coalesced USB bursts never spike the 1-Euro filter, and releases immediately on `BTN_TOOL_PEN`/`BTN_TOOL_BRUSH`/`BTN_TOOL_RUBBER` proximity-out.
- **4 Kernel-Speed C DSP Filters:**
  - `0. Raw` — 0 ms passthrough.
  - `1. Radial Follow` — deadzone inside `r_in`, 0 ms snap beyond `r_out` (osu!).
  - `2. 1-Euro Filter` — speed-adaptive smoothing for drawing.
  - `3. Anti-Chatter` — light hover-jitter suppression.
- **Gaming Performance Optimizations ([boox_gui.py](boox_gui.py)):**
  - **Auto-pauses telemetry (`TELEM 0`) when minimized** so the GUI stops redrawing and emitting `POS`/`STAT` lines while you play osu!.
  - **In-place Tkinter canvas updates** (moves only the pen dot and updates meter bars/heatmap cells incrementally).
  - **Thread-safe `queue.Queue` bridge** between the engine reader, overlay HTTP server, and Tkinter main thread.
- **Live Area Guide & Touch Stream Deck ([boox_overlay.py](boox_overlay.py)):**
  - Serves a local web page on `127.0.0.1:18420` via `adb reverse` using **Server-Sent Events (`/events`)** — **zero periodic ADB polling** during gameplay.
  - Includes a **Touch Stream Deck** (Retry `~`, Hide HUD `Shift+Tab`, Random `F2`, Pause `Esc`, Undo/Redo, Brush Size, Profile Switcher) and **1:1 PNG template export** (`/sdcard/Pictures/BooxArea/boox_area.png` & `/sdcard/noteTemplate/boox_area.png`).
- **Jitter Lab, Live Heatmap & ADB Wi-Fi:**
  - Real-time raw EMR Hz, true X/Y change Hz, output Hz, packet interval, jitter (`±ms`), spike max (`ms`), 5 mm heatmap overlay, and one-click ADB Wi-Fi switching.

---

## Quick Start (Pre-Built GitHub Releases)

Download the latest archive from **[GitHub Releases](https://github.com/cauvang32/boox-osu/releases)**:

- **Windows (`boox-osu-windows-x86_64.zip`):**
  1. Install Android Platform Tools (`adb`):
     ```powershell
     winget install Google.PlatformTools
     ```
     *(Or download [SDK Platform Tools](https://developer.android.com/tools/releases/platform-tools) and add its folder to `PATH`.)*
  2. Extract the zip and keep `BooxStudio.exe` and `boox_engine.exe` in the **same folder**.
  3. Enable USB Debugging on your Boox, connect via USB, accept the RSA prompt, and run **`BooxStudio.exe`**.

- **Linux (`boox-osu-linux-x86_64.tar.gz`):**
  1. Install runtime dependencies:
     ```bash
     sudo apt update && sudo apt install -y adb python3 python3-tk python3-gi
     ```
  2. Extract the tarball, set `/dev/uinput` permissions once (`make install-udev`, then log out/in), and run:
     ```bash
     python3 boox_gui.py
     ```

---

## Building from Source

### Linux
```bash
sudo apt update
sudo apt install -y build-essential adb python3 python3-tk python3-gi

git clone https://github.com/cauvang32/boox-osu.git
cd boox-osu
make
make install-udev     # Log out & log back in once after this
```
*(Optional for Mode 1 Artist drawing on Linux: run `make install-quirks` to disable `libinput` tablet smoothing.)*

### Windows (MSYS2 MinGW-w64 + Python 3.12+)
1. Install [MSYS2](https://www.msys2.org/), [Python 3.12+](https://www.python.org/downloads/) (with Tcl/Tk enabled), and ADB (`winget install Google.PlatformTools`).
2. In **MSYS2 MINGW64**:
   ```bash
   pacman -S --needed mingw-w64-x86_64-gcc
   gcc -O2 -Wall -Wextra -static -static-libgcc -o boox_engine.exe boox_engine.c -luser32 -lwinmm -lm
   ```
3. Launch the GUI from PowerShell / Command Prompt:
   ```powershell
   python boox_gui.py
   ```
4. *(Optional)* Build standalone `BooxStudio.exe`:
   ```powershell
   pip install pyinstaller
   pyinstaller --onefile --windowed --name BooxStudio --hidden-import boox_overlay boox_gui.py
   ```

---

## Boox & osu! Setup Guide

### 1. Prepare Your Boox Tablet
1. Open **Settings → System → Developer Options** and enable **USB Debugging**.
2. Connect the Boox to your PC via USB cable and tap **Allow** on the USB Debugging RSA dialog.
3. Open the Boox Control Center and **turn off Hand Touch** so your wrist/palm can rest on the glass without false touches.
4. *(Optional)* Click **🌐 Live + Deck Boox** (for live area borders + Touch Stream Deck) or **🖼 PNG 1:1** (for an offline static border image in Gallery/Notes).

### 2. Recommended osu! Settings
- **Studio GUI (Tab 1–3):**
  - **Tab 1:** Select the monitor running osu! (`Full 100%`).
  - **Tab 2:** Choose orientation (`90°` portrait or `0°` landscape), keep aspect-ratio lock enabled, and pick a comfortable area (e.g. `96 × 54 mm` or `75 × 42 mm`).
  - **Tab 3:**
    - Mode: `osu! Gaming — Absolute`
    - Output rate: `Raw (0ms trễ)`
    - DSP Filter: `0. Raw` (or `1. Radial Follow` for slight hover stabilization)
    - Pen side button: `Vô hiệu hóa (Khuyên dùng khi chơi osu!)`
    - Enable **Lock tip click (`Khóa click đầu bút`)** if you drag on the glass while tapping `Z`/`X`.
- **In osu! (Windows):**
  - **osu!stable:** **Disable `Raw Input`** in Options → Mouse so Windows absolute virtual-desktop coordinates map 1:1 to your selected monitor. Disable mouse acceleration in Windows (*Enhance pointer precision* OFF).
  - **osu!lazer:** Standard cursor mode works directly; disable Confine Mouse if needed when switching windows.
- **While playing:** Press **▶ BẮT ĐẦU KẾT NỐI BOOX**, then **minimize** the Boox Studio window — telemetry automatically pauses (`TELEM 0`) for zero UI overhead.

---

## Hardware & Protocol Specs (Tested on Boox Note Air)

| Property | Value |
|---|---|
| Digitizer | `onyx_emp_Wacom I2C Digitizer` (`/dev/input/event2`) |
| Active Area | `209.66 × 157.25 mm` (`20966 × 15725` raw units, `100 units/mm`) |
| Display Resolution | `1872 × 1404 px` |
| Pressure / Tilt | `0–4095` levels (scaled to `0–1024` in Windows Ink Mode 1) / `±63` tilt / `0–255` hover distance |
| Tool Events | `BTN_TOOL_BRUSH`, `BTN_TOOL_RUBBER`, `BTN_TOUCH`, `BTN_STYLUS`, `BTN_STYLUS2` |

Other Onyx Boox EMR tablets are auto-detected dynamically via `adb shell getevent -pl`.

---

## CLI Reference

### `boox_engine` / `boox_engine.exe`
```text
./boox_engine --self-test
./boox_engine <mode> <rot> <area_w> <area_h> <off_x> <off_y> \
              <mon_x0> <mon_y0> <mon_w> <mon_h> <no_click> \
              <filter_type> <filter_p1> <filter_p2> <out_hz> \
              <btn1_act> <p_gamma> <tip_thresh> <mouse_sens> \
              <flip_x> <flip_y> [adb_target] [event_dev]
```
Interactive `stdin` commands:
- `CFG <rot> <area_w> ... <flip_y>` — hot-reload parameters without restarting `adb` or `uinput`
- `MACRO <NAME>` — trigger virtual shortcut (`OSU_RETRY`, `OSU_HUD`, `OSU_RANDOM`, `OSU_PAUSE`, `UNDO`, `REDO`, `BRUSH_DN`, `BRUSH_UP`, `TOOL_PEN`, `TOOL_ERASER`, `SAVE`, `SPACE`, `VOL_UP`, `VOL_DN`)
- `TELEM 0|1` — pause/resume `POS` and `STAT` stdout telemetry
- `QUIT` — release pen/macros cleanly and exit

### `boox_tablet` (Minimal Linux CLI Bridge)
```bash
./boox_tablet --rot 90 --w 96 --h 54 --x 30.6 --y 22 --no-click
```

---

## Testing & CI/CD

Run the cross-platform test suite locally:
```bash
make test
```
Or on Windows:
```powershell
.\boox_engine.exe --self-test
python -m unittest discover -s tests -v
```

Every push/PR to `main` and every `v*` tag triggers [`.github/workflows/ci.yml`](.github/workflows/ci.yml):
1. **`build-linux` (`ubuntu-latest`):** compiles `boox_engine` & `boox_tablet`, runs `--self-test` + `unittest` under `xvfb-run`, and packages `boox-osu-linux-x86_64.tar.gz`.
2. **`build-windows` (`windows-latest`):** compiles static `boox_engine.exe` via MSYS2 MinGW-w64, runs `--self-test` + `unittest`, bundles `BooxStudio.exe` via PyInstaller, and packages `boox-osu-windows-x86_64.zip`.
3. **`release` (on `v*` tags):** publishes a GitHub Release with both archives and `SHA256SUMS.txt`.

---

## Troubleshooting

- **Windows — cursor jumps to a corner in osu!stable:** Disable **Raw Input** in osu!stable settings.
- **Windows — `adb_spawn_failed`:** Install Android Platform Tools (`winget install Google.PlatformTools`) and restart your terminal/app so `adb.exe` is on `PATH`.
- **Windows — Mode 1 pressure doesn't work in Krita:** Ensure **Windows Ink** is selected in Krita (`Settings → Configure Krita → Tablet Settings → Windows 8+ Pointer Input (Windows Ink)`).
- **Linux — `ERR uinput:Permission denied`:** Run `make install-udev`, log out and log back in, and verify `ls -l /dev/uinput`.
- **`adb_disconnected`:** Run `adb devices` to confirm USB debugging authorization, or click **Reset ADB** in Tab 5.
- **Jitter spikes during osu!:** Use a wired USB cable (`🔌 Về USB`), close extra ADB shells, and minimize the Studio GUI window during gameplay.

---

## License

[MIT](LICENSE)
