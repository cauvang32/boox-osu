# Boox Tablet Studio (`boox-osu`)

[![CI/CD — Linux & Windows](https://github.com/cauvang32/boox-osu/actions/workflows/ci.yml/badge.svg)](https://github.com/cauvang32/boox-osu/actions/workflows/ci.yml)
[![Latest Release](https://img.shields.io/github/v/release/cauvang32/boox-osu)](https://github.com/cauvang32/boox-osu/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Low-latency **Linux & Windows** tablet bridge and Studio GUI that turns an **Onyx Boox** E-Ink tablet (Wacom EMR digitizer) into a **0 ms osu! gaming tablet**, **Windows Ink / evdev Artist stylus**, or **large relative trackpad** over **ADB USB** or **ADB Wi-Fi**.

---

## Table of Contents

1. [Platform Architecture & Why Not Spoofed Wacom?](#platform-architecture--why-not-spoofed-wacom)
2. [Part 1 — Prepare Your Onyx Boox Tablet (Required)](#part-1--prepare-your-onyx-boox-tablet-required)
3. [Part 2 — Windows 10 & 11 Step-by-Step Installation](#part-2--windows-10--11-step-by-step-installation)
4. [Part 3 — Linux Step-by-Step Installation (Ubuntu, Fedora, Arch)](#part-3--linux-step-by-step-installation-ubuntu-fedora-arch)
5. [Part 4 — First Run, osu! Tuning, Stream Deck & ADB Wi-Fi](#part-4--first-run-osu-tuning-stream-deck--adb-wi-fi)
6. [Hardware Specs, CLI Reference, Testing & Troubleshooting](#hardware-specs-cli-reference-testing--troubleshooting)

---

## Platform Architecture & Why Not Spoofed Wacom?

| Feature | Linux (`x86_64`) | Windows (`10 / 11 x86_64`) |
|---|---|---|
| **Mode 0: osu! Gaming (Absolute)** | `/dev/uinput` Absolute Pointer (`Boox Note Air EMR Studio`, `ABS_X`/`ABS_Y`) | `SendInput` (`MOUSEEVENTF_ABSOLUTE \| MOUSEEVENTF_VIRTUALDESK`) |
| **Mode 1: Artist / Drawing (Stylus)** | `/dev/uinput` Stylus (`4096` pressure, `±63` tilt, hover distance) | Windows Ink `CreateSyntheticPointerDevice(PT_PEN)` (`1024` pressure, tilt, barrel/eraser) |
| **Mode 2: Trackpad (Relative)** | `/dev/uinput` Relative Mouse (`REL_X`/`REL_Y`) | `SendInput` relative `MOUSEEVENTF_MOVE` |
| **Mode 3: Official Wacom CTL-672 (OTD)** | `/dev/uhid` Virtual USB HID (`0x056A:0x037B` `Wacom One by Wacom M Pen`, `228B` descriptor) | Built-in USB/IP v1.1.1 server (`127.0.0.1:3240`) + `usbip-win2` (`0x056A:0x037B` `CTL-672`) |
| **Stream Deck Macros** | Virtual keyboard (`/dev/uinput` `Boox Stream Deck Macro Pad`) | `SendInput` (`INPUT_KEYBOARD`) |
| **Multi-Monitor Detection** | GNOME Wayland (`Mutter.DisplayConfig` / `gdctl`) & X11 (`xrandr`) | Win32 DPI-aware `EnumDisplayMonitors` + `EnumDisplaySettingsW` |
| **Config Storage** | `~/.config/boox-tablet/studio_v4.json` | `%APPDATA%\boox-tablet\studio_v4.json` |

### Why Mode 0 vs Mode 3 (Official Wacom CTL-672)?
- **Mode 0 (Direct Absolute Pointer — Fastest Raw Latency):** Outputs directly to `/dev/uinput` (Linux) or `SendInput` (Windows) with zero extra driver hops.
- **Mode 3 (Official Wacom CTL-672 — Full OpenTabletDriver & Native Wacom Support):** Emulates an authentic **Wacom One by Wacom Medium (`CTL-672`, `VID 0x056A / PID 0x037B`)** at the HID/USB level (`/dev/uhid` on Linux, USB/IP virtual USB device via `usbip-win2` on Windows) so **OpenTabletDriver**, **osu!lazer's built-in tablet driver**, and **native Wacom/Linux kernel `wacom` drivers** recognize your **Boox Note Air 2** as a real Wacom CTL-672 with 1:1 physical millimeter mapping (`100 units/mm`).

---

## Part 1 — Prepare Your Onyx Boox Tablet (Required)

Follow these steps on your Boox tablet before connecting to either Windows or Linux:

### 1. Enable USB Debugging
- **On Boox Firmware 3.5 / 4.x (most Note Air / Tab / Go models):**
  1. Tap the **Apps** tab in the bottom navigation bar.
  2. Tap the **menu icon (`☰`, three horizontal lines)** in the top-right corner.
  3. Tap **App Management**.
  4. Toggle **USB debug mode** to **On**.
- **Fallback (older Boox firmware / native Android Settings):**
  1. Open **Settings → Apps** (or App Management), locate the system **Settings** app info, and tap **Open** to launch Android Settings.
  2. Go to **About Tablet** and tap **Build Number** 7 times until *"You are now a developer"* appears.
  3. Go back to **System → Developer Options** and toggle **USB Debugging** to **On**.

### 2. Connect via Data-Capable USB-C Cable & Authorize
1. Connect your Boox to your PC using a **USB data cable** (avoid charge-only cables; prefer a direct USB port on your PC/motherboard rather than an unpowered hub).
2. Watch the Boox screen for the **"Allow USB debugging?"** dialog.
3. Check **"Always allow from this computer"** and tap **Allow** (or **OK**).

### 3. Disable Hand Touch While Playing
- Swipe down from the top-right corner to open the Boox **Control Center** and turn **Hand Touch OFF** (`Touch` icon). Your stylus remains active while your palm/wrist rests freely on the glass.

---

## Part 2 — Windows 10 & 11 Step-by-Step Installation

### Step 1: Install Android Platform Tools (`adb`)
1. Open **PowerShell** or **Command Prompt** (standard user).
2. Install Google's official ADB package using `winget`:
   ```powershell
   winget install Google.PlatformTools
   ```
   *(Alternative manual install: download the official [Android SDK Platform-Tools for Windows ZIP](https://developer.android.com/tools/releases/platform-tools), extract it to `C:\platform-tools`, and add `C:\platform-tools` to your Windows User **Path** environment variable.)*
3. **Close and reopen** PowerShell/Command Prompt so `PATH` refreshes, then verify:
   ```powershell
   adb version
   ```

### Step 2: Connect Your Boox & Verify `adb devices` (Install Google USB Driver if Needed)
1. Plug in your Boox with **USB debug mode ON** and run:
   ```powershell
   adb devices
   ```
2. **Expected output:** You see a serial number followed by `device` (or `unauthorized` until you tap **Allow** on the Boox screen).
3. **If `adb devices` shows an empty list:** Windows needs the **Google USB Driver** mapped to the ADB interface:
   1. Download and extract the official [Google USB Driver ZIP](https://developer.android.com/studio/run/win-usb) (`android_winusb.inf`).
   2. Right-click the Windows **Start** button and open **Device Manager**.
   3. Look under **Other devices** (or **Portable Devices**) for an entry with a yellow warning icon (e.g., `Boox`, `Android`, or `Unknown Device`).
   4. Right-click it → **Update driver** → **Browse my computer for drivers** → **Let me pick from a list of available drivers on my computer**.
   5. Click **Have Disk...** → **Browse...**, select **`android_winusb.inf`** from the extracted driver folder, and click **OK**.
   6. Select **Android Composite ADB Interface** (or **Android ADB Interface**), click **Next**, and confirm **Yes / Install** if prompted.
   7. Re-run `adb devices` in PowerShell and tap **Allow** on your Boox screen.

### Step 3: Download & Run Boox Tablet Studio
1. Download **`boox-osu-windows-x86_64.zip`** (and optionally `SHA256SUMS.txt`) from the **[GitHub Releases](https://github.com/cauvang32/boox-osu/releases)** page.
2. *(Optional integrity check in PowerShell)*:
   ```powershell
   Get-FileHash .\boox-osu-windows-x86_64.zip -Algorithm SHA256
   ```
3. Extract the zip to a permanent folder (e.g. `C:\Tools\BooxStudio\`).
   > **Important:** Keep **`BooxStudio.exe`** and **`boox_engine.exe`** in the **same folder**!
4. Double-click **`BooxStudio.exe`**.
   - If Windows SmartScreen appears (*"Windows protected your PC"*), click **More info → Run anyway** (the binaries are unsigned open-source builds compiled cleanly by GitHub Actions).

### Step 4: Configure Windows, osu!, & Krita
- **Windows Mouse Settings:** Open *Settings → Bluetooth & devices → Mouse → Additional mouse settings → Pointer Options* and **uncheck "Enhance pointer precision"** (disables mouse acceleration).
- **osu!stable:** Open *Options → Input / Mouse* and **DISABLE `Raw Input`** so osu! reads Windows absolute virtual-desktop coordinates 1:1. Keep in-game sensitivity at `1.0x`.
- **osu!lazer:** Works directly out of the box with no Raw Input conflict.
- **Krita (Mode 1 Artist Stylus):** Go to *Settings → Configure Krita → Tablet Settings* and select **Windows 8+ Pointer Input (Windows Ink)**.

### Optional: Build from Source on Windows (MSYS2 UCRT64 + Python 3.13+)
1. Install [MSYS2](https://www.msys2.org/) and [Python 3.13+](https://www.python.org/downloads/) (with **tcl/tk** checked).
2. In the **MSYS2 UCRT64** terminal:
   ```bash
   pacman -S --needed mingw-w64-ucrt-x86_64-gcc
   git clone https://github.com/cauvang32/boox-osu.git
   cd boox-osu
   gcc -O2 -Wall -Wextra -static -static-libgcc -o boox_engine.exe boox_engine.c -luser32 -lwinmm -lws2_32 -lm
   ./boox_engine.exe --self-test
   ```
3. Run from source (`python boox_gui.py`) or build standalone `BooxStudio.exe`:
   ```powershell
   pip install pyinstaller
   pyinstaller --onefile --windowed --name BooxStudio --hidden-import boox_overlay boox_gui.py
   ```

---

## Part 3 — Linux Step-by-Step Installation (Ubuntu, Fedora, Arch)

### Step 1: Install System Packages
- **Ubuntu / Debian:**
  ```bash
  sudo apt update
  sudo apt install -y build-essential adb android-sdk-platform-tools-common python3 python3-tk python3-gi
  ```
- **Fedora:**
  ```bash
  sudo dnf install -y gcc make android-tools python3 python3-tkinter python3-gobject
  ```
- **Arch Linux:**
  ```bash
  sudo pacman -S --needed base-devel android-tools android-udev python tk python-gobject
  ```

### Step 2: Clone & Compile (or Download Release Tarball)
- **From source (recommended on Linux):**
  ```bash
  git clone https://github.com/cauvang32/boox-osu.git
  cd boox-osu
  make
  ```
- **Or from GitHub Releases:** download and extract `boox-osu-linux-x86_64.tar.gz`, then `cd boox-osu-linux-x86_64`.

### Step 3: Grant `/dev/uinput` Permissions (One-Time Setup)
`boox_engine` creates a virtual tablet pointer and Stream Deck macro keyboard through `/dev/uinput`:
```bash
make install-udev
```
This configures `/etc/modules-load.d/uinput.conf`, loads `uinput`, creates `/etc/udev/rules.d/60-boox-uinput.rules` (`TAG+="uaccess", MODE="0660", GROUP="uinput"`), adds your user to the `uinput` group, and reloads udev rules.
> **Important:** **Log out and log back in** (or reboot) once if `ls -l /dev/uinput` does not immediately allow your user write access.

### Step 4: Configure Android ADB USB Udev Rules
If `adb devices` prints `no permissions (verify udev rules)`:
- **Ubuntu / Debian:** `android-sdk-platform-tools-common` handles standard rules; also add yourself to `plugdev`:
  ```bash
  sudo usermod -aG plugdev "$USER"
  ```
- **Arch Linux:** `android-udev` handles rules; add yourself to `adbusers`:
  ```bash
  sudo usermod -aG adbusers "$USER"
  ```
- **Fedora (or any distro manually):**
  1. Find your Boox's USB Vendor ID with `lsusb` (e.g., `18d1` for `Google Inc. Nexus/Pixel Device (MTP + debug)`).
  2. Create `/etc/udev/rules.d/51-android.rules`:
     ```bash
     echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="18d1", MODE="0666", GROUP="plugdev"' | sudo tee /etc/udev/rules.d/51-android.rules
     sudo chmod a+r /etc/udev/rules.d/51-android.rules
     sudo udevadm control --reload-rules && sudo udevadm trigger
     adb kill-server && adb start-server
     ```
  3. Verify `adb devices` shows `<serial> device`.

### Step 5: Install App Launcher & CLI Command
```bash
make install
```
This links `~/.local/bin/boox-gui` and installs `~/.local/share/applications/boox-tablet-studio.desktop`. You can now launch **Boox Tablet Studio** from your desktop application menu or run:
```bash
boox-gui
```

### Step 6 (Optional): Disable `libinput` Smoothing for Artist Drawing Mode
Only needed if you use **Mode 1 (`Artist / Vẽ — Stylus`)** on Linux — Mode 0 (`osu! Gaming`) already bypasses `libinput` tablet smoothing:
```bash
make install-quirks
```

---

## Part 4 — First Run, osu! Tuning, Stream Deck & ADB Wi-Fi

### 1. Recommended osu! Settings
1. **Tab 1 (Màn hình):** Click the monitor running osu! (`Full 100%`).
2. **Tab 2 (Vùng vẽ):**
   - Pick your orientation (`90°` portrait with USB cable on top, or `0°` landscape).
   - Keep **Khóa tỷ lệ khung hình** (Aspect Ratio Lock) checked so circles stay round.
   - Start with `96 × 54 mm` or `75 × 42 mm` and drag the area toward the top of the glass so your wrist rests comfortably below it.
3. **Tab 3 (Bút & DSP):**
   - **Chế độ:** `osu! Gaming — Absolute (Khóa màn hình, 0ms)`
   - **Tần số xuất:** `Raw (0ms trễ — Đẩy thẳng >300Hz gốc)`
   - **Bộ lọc DSP:** `0. Raw` for 0 ms passthrough, or `1. Radial Follow` (`r_in=0.15 mm`, `r_out=0.90 mm`) if your pen tip jitters while hovering.
   - **Nút thân bút:** `Vô hiệu hóa (Khuyên dùng khi chơi osu!)` to prevent accidental right-clicks.
   - **Khóa click đầu bút:** Check this if you drag the pen tip on the glass while tapping `Z`/`X` on your keyboard.
4. Click **▶ BẮT ĐẦU KẾT NỐI BOOX**, then **minimize the Studio window** while playing — minimizing automatically sends `TELEM 0` to `boox_engine` so background UI updates drop to zero.

### 2. Live Area Guide & Touch Stream Deck
Click **🌐 Live + Deck Boox** to open the live area outline and Touch Stream Deck directly in your Boox browser (`127.0.0.1:18420` via `adb reverse`, pushed via Server-Sent Events with zero ADB polling overhead):
- Tap **⛶ Toàn màn hình** on the Boox, keep Hand Touch off, and tap any macro button (`Retry ~`, `Hide HUD Shift+Tab`, `Random F2`, `Pause Esc`, `Undo`, `Redo`, `Switch Profile`) with the pen tip.
- Or click **🖼 PNG 1:1** to export an offline static `1872×1404` / `1404×1872` guide image to `/sdcard/Pictures/BooxArea/boox_area.png` and `/sdcard/noteTemplate/boox_area.png`.

### 3. Official Wacom CTL-672 Mode (OpenTabletDriver & Native Wacom — Boox Note Air 2)

Select the built-in profile **`Boox Note Air 2 — Wacom CTL-672 (OTD)`** (or Mode **`3. Official Wacom CTL-672`**) to expose your Boox as a real **Wacom CTL-672 (`0x056A:0x037B`, `216 × 135 mm` at `100 units/mm`)**:
- **1:1 Boox Note Air 2 Calibration:** Your Note Air 2's active digitizer (`209.66 × 157.25 mm` at `100 units/mm`) maps directly 1:1 in physical millimeters into the CTL-672 coordinate space (`0..21600 × 0..13500`), so every mm you configure in OpenTabletDriver (or osu!lazer) matches real ruler millimeters on the Boox glass!
- **Setup on Linux:**
  1. Ensure `make install-udev` has been run once (unlocks `/dev/uhid` and `hidraw` for `056A:037B`).
  2. Start **Mode 3** in Boox Tablet Studio (`boox-gui`), then open **OpenTabletDriver** (or **osu!lazer** with built-in tablet support) — it detects **`Wacom CTL-672`** automatically!
  3. *(Note: On Linux, follow [OpenTabletDriver's Linux guide](https://opentabletdriver.net/Wiki/Install/Linux) to blacklist the `wacom` kernel module if using OTD; if you keep `wacom` loaded instead of OTD, Linux/GNOME treats the Boox as a native Wacom tablet with pressure & GNOME Wacom settings.)*
- **Setup on Windows 10 / 11:**
  1. Install **`usbip-win2`** once from [vadimgrn/usbip-win2 Releases](https://github.com/vadimgrn/usbip-win2/releases) (`USBip-x64.exe` — signed UDE virtual USB client driver).
  2. Start **Mode 3** in `BooxStudio.exe` (`boox_engine.exe` starts a built-in USB/IP server on `127.0.0.1:3240` and `BooxStudio.exe` automatically runs `usbip attach -r 127.0.0.1 -b 1-1`).
  3. Open **OpenTabletDriver** (or **osu!lazer** / **Wacom drivers**) — Windows sees a genuine USB **`Wacom CTL-672`** (`VID 0x056A / PID 0x037B`)! *(On Windows, if OTD asks for WinUSB or HID permissions, follow OTD's standard Windows instructions; no Zadig is needed when using standard HID/OTD unless OTD prompts for WinUSB.)*

### 4. Wireless Drawing with ADB Wi-Fi
For casual drawing/trackpad without a cable:
1. Connect your Boox to the same Wi-Fi network as your PC and plug in USB once.
2. Open **Tab 5 (Kết nối)** and click **📡 Kích hoạt ADB Wi-Fi từ cáp USB**.
3. Unplug the USB cable and click **▶ BẮT ĐẦU KẾT NỐI BOOX**.
4. When playing osu!, plug the cable back in and click **🔌 Về USB** for the lowest jitter.

---

## Hardware Specs, CLI Reference, Testing & Troubleshooting

### Digitizer Specs (Tested on Onyx Boox Note Air)
| Property | Value |
|---|---|
| Digitizer | `onyx_emp_Wacom I2C Digitizer` (`/dev/input/event2`) |
| Active Area | `209.66 × 157.25 mm` (`20966 × 15725` raw units, `100 units/mm`) |
| Display Resolution | `1872 × 1404 px` |
| Pressure / Tilt | `0–4095` levels (`0–1024` in Windows Ink Mode 1) / `±63` tilt / `0–255` hover distance |
| Tool Events | `BTN_TOOL_BRUSH`, `BTN_TOOL_RUBBER`, `BTN_TOUCH`, `BTN_STYLUS`, `BTN_STYLUS2` |

Other Onyx Boox EMR tablets are auto-detected dynamically via `adb shell getevent -pl`.

### CLI Reference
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
- `MACRO <NAME>` — emit virtual shortcut (`OSU_RETRY`, `OSU_HUD`, `OSU_RANDOM`, `OSU_PAUSE`, `UNDO`, `REDO`, `BRUSH_DN`, `BRUSH_UP`, `TOOL_PEN`, `TOOL_ERASER`, `SAVE`, `SPACE`, `VOL_UP`, `VOL_DN`)
- `TELEM 0|1` — pause/resume `POS` and `STAT` stdout telemetry
- `QUIT` — release pen/macros cleanly and exit

Minimal Linux-only CLI bridge:
```bash
./boox_tablet --rot 90 --w 96 --h 54 --x 30.6 --y 22 --no-click
```

### Testing & CI/CD
```bash
make test
```
Or on Windows:
```powershell
.\boox_engine.exe --self-test
python -m unittest discover -s tests -v
```

### Troubleshooting
- **Windows — cursor jumps to a corner in osu!stable:** Disable **Raw Input** in osu!stable mouse settings.
- **Windows — `adb devices` is empty:** Reinstall the Google USB Driver (`android_winusb.inf`) in Device Manager (Part 2, Step 2).
- **Windows — `adb_spawn_failed`:** Run `winget install Google.PlatformTools` and restart PowerShell / `BooxStudio.exe`.
- **Windows — Mode 1 pressure missing in Krita:** Enable **Windows 8+ Pointer Input (Windows Ink)** in Krita tablet settings.
- **Linux — `ERR uinput:Permission denied`:** Run `make install-udev`, log out and back in, and verify `ls -l /dev/uinput`.
- **Linux — `adb` shows `no permissions`:** Add your user to `plugdev` / `adbusers` or add `/etc/udev/rules.d/51-android.rules` (Part 3, Step 4).
- **`adb_disconnected`:** Try a shorter/higher-quality USB-C data cable, connect directly to the motherboard USB port, or click **Reset ADB** in Tab 5.

---

## License

[MIT](LICENSE)
