# Boox Tablet Studio (`boox-osu`)

[![CI/CD — Linux & Windows](https://github.com/cauvang32/boox-osu/actions/workflows/ci.yml/badge.svg)](https://github.com/cauvang32/boox-osu/actions/workflows/ci.yml)
[![Latest Release](https://img.shields.io/github/v/release/cauvang32/boox-osu)](https://github.com/cauvang32/boox-osu/releases)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Low-latency **Linux & Windows** tablet bridge and Studio GUI that turns an **Onyx Boox** E-Ink tablet (Wacom EMR digitizer) into a **0 ms osu! gaming tablet**, **Official Wacom CTL-672 (OpenTabletDriver / native Wacom)**, **Windows Ink / evdev Artist stylus**, or **large relative trackpad** over **ADB USB** or **ADB Wi-Fi**.

---

## Table of Contents

1. [Supported Onyx Boox Models](#supported-onyx-boox-models)
2. [Platform Architecture & Mode Comparison](#platform-architecture--mode-comparison)
3. [Part 1 — Prepare Your Onyx Boox Tablet (Required)](#part-1--prepare-your-onyx-boox-tablet-required)
4. [Part 2 — Windows 10 & 11 Step-by-Step Installation](#part-2--windows-10--11-step-by-step-installation)
5. [Part 3 — Linux Step-by-Step Installation (Ubuntu, Fedora, Arch)](#part-3--linux-step-by-step-installation-ubuntu-fedora-arch)
6. [Part 4 — Official Wacom CTL-672 Mode (OpenTabletDriver & Native Wacom)](#part-4--official-wacom-ctl-672-mode-opentabletdriver--native-wacom)
7. [Part 5 — First Run, osu! Tuning, Stream Deck & ADB Wi-Fi](#part-5--first-run-osu-tuning-stream-deck--adb-wi-fi)
8. [Hardware Specs, CLI Reference, Testing & Troubleshooting](#hardware-specs-cli-reference-testing--troubleshooting)

---

## Supported Onyx Boox Models

`boox_gui.py` automatically inspects your connected tablet via `adb shell getevent -pl` and `adb shell wm size` to detect:
- the exact EMR `/dev/input/eventX` device node (no hardcoded `event2`),
- physical digitizer bounds (`ABS_X` max, `ABS_Y` max, and `ABS_PRESSURE` max, passed dynamically to `boox_engine`), and
- screen pixel resolution (for 1:1 PNG guides and the Live SVG overlay).

| Boox Category | Examples | Support Status | Notes |
|---|---|---|---|
| **10.3" Wacom EMR** | Note Air, **Note Air 2 / 2 Plus**, Note Air 3 / 3C, Note 2 / 3 / 5, Go 10.3, Tab Ultra / C / C Pro | **Fully Supported** | Tested directly on Note Air / Note Air 2 (`209.66 × 157.25 mm`, `4095` pressure). |
| **7.8" Wacom EMR** | Nova Air, Nova Air C, Nova 2 / 3 / Pro | **Supported (Auto-Scaled)** | Digitizer bounds and overlay dimensions scale automatically from `getevent -pl`. |
| **13.3" Wacom EMR** | Max Lumi, Max Lumi 2, Tab X, Note Max | **Supported (Auto-Scaled)** | Digitizer bounds scale automatically; in Mode 3 (CTL-672), active area beyond `216 × 135 mm` clamps to CTL-672 bounds. |
| **Newer Non-EMR Active Stylus Models** | Note Air 4 C / Tab X C / Go 7 (newer USI/capacitive pen models) | **Verify First** | Only standard Linux `evdev` pen nodes emitting `ABS_X`/`ABS_Y`/`ABS_PRESSURE` over `getevent -pl` work. Check yours with `adb shell getevent -pl`. |
| **No-Stylus E-Readers** | Poke, Page, Leaf, Palma series | **Not Supported** | No active pen digitizer hardware. |

---

## Platform Architecture & Mode Comparison

| Mode | Linux (`x86_64`) | Windows (`10 / 11 x86_64`) |
|---|---|---|
| **Mode 0: osu! Gaming (Absolute)** | `/dev/uinput` Absolute Pointer (`Boox Note Air EMR Studio`, `ABS_X`/`ABS_Y`) | `SendInput` (`MOUSEEVENTF_ABSOLUTE \| MOUSEEVENTF_VIRTUALDESK`) |
| **Mode 1: Artist / Drawing (Stylus)** | `/dev/uinput` Stylus (`4096` pressure, `±63` tilt, hover distance) | Windows Ink `CreateSyntheticPointerDevice(PT_PEN)` (`1024` pressure, tilt, barrel/eraser) |
| **Mode 2: Trackpad (Relative)** | `/dev/uinput` Relative Mouse (`REL_X`/`REL_Y`) | `SendInput` relative `MOUSEEVENTF_MOVE` |
| **Mode 3: Official Wacom CTL-672 (OTD)** | `/dev/uhid` Virtual USB HID (`0x056A:0x037B`, `228B` descriptor) | Built-in USB/IP v1.1.1 server (`127.0.0.1:3240`) + `usbip-win2` (`0x056A:0x037B`) |
| **Stream Deck Macros** | Virtual keyboard (`/dev/uinput` `Boox Stream Deck Macro Pad`) | `SendInput` (`INPUT_KEYBOARD`) |
| **Multi-Monitor Detection** | GNOME Wayland (`Mutter.DisplayConfig` / `gdctl`) & X11 (`xrandr`) | Win32 DPI-aware `EnumDisplayMonitors` + `EnumDisplaySettingsW` |
| **Config Storage** | `~/.config/boox-tablet/studio_v4.json` | `%APPDATA%\boox-tablet\studio_v4.json` |

### Why Choose Mode 0 vs Mode 3?
- **Use Mode 0 (`osu! Gaming — Absolute`)** for the **lowest possible latency** without installing any extra drivers (bypassing `libinput` tablet smoothing on Linux and using direct `SendInput` on Windows).
- **Use Mode 3 (`Official Wacom CTL-672`)** when you want **OpenTabletDriver** (Hawku/Devocub/Radial filters, plugins, OTD profiles), **osu!lazer's built-in tablet driver**, or **official Wacom / Linux `wacom` driver** recognition.

---

## Part 1 — Prepare Your Onyx Boox Tablet (Required)

Follow these steps on your Boox tablet before connecting to Windows or Linux:

### 1. Enable USB Debugging
- **On Boox Firmware 3.5 / 4.x (most Note Air / Tab / Go models):**
  1. Tap the **Apps** tab in the bottom navigation bar.
  2. Tap the **menu icon (`☰`, three horizontal lines)** in the top-right corner.
  3. Tap **App Management**.
  4. Toggle **USB debug mode** to **On**.
- **Fallback (older Boox firmware / native Android Settings):**
  1. Open **Settings → Apps** (or App Management), locate the system **Settings** app info, and tap **Open** to launch native Android Settings.
  2. Go to **About Tablet** and tap **Build Number** 7 times until *"You are now a developer"* appears.
  3. Go back to **System → Developer Options** and toggle **USB Debugging** to **On**.

### 2. Connect via Data-Capable USB-C Cable & Authorize
1. Connect your Boox to your PC using a **USB data cable** (not a charge-only cable; plug directly into a PC/motherboard USB port rather than an unpowered hub).
2. Watch the Boox screen for **"Allow USB debugging?"**.
3. Check **"Always allow from this computer"** and tap **Allow** (or **OK**).

### 3. Disable Hand Touch While Playing
- Swipe down from the top-right corner to open the Boox **Control Center** and turn **Hand Touch OFF** (`Touch` icon). Your stylus remains active while your wrist rests on the glass.

---

## Part 2 — Windows 10 & 11 Step-by-Step Installation

### Step 1: Install Android Platform Tools (`adb`)
1. Open **PowerShell** or **Command Prompt** (standard user).
2. Install Google's official ADB package using `winget`:
   ```powershell
   winget install Google.PlatformTools
   ```
   *(Alternative manual install: download [Android SDK Platform-Tools for Windows](https://developer.android.com/tools/releases/platform-tools), extract to `C:\platform-tools`, and add `C:\platform-tools` to your Windows User **Path** environment variable.)*
3. **Close and reopen** PowerShell/Command Prompt so `PATH` refreshes, then verify:
   ```powershell
   adb version
   ```

### Step 2: Connect Your Boox & Verify `adb devices` (Google USB Driver if Needed)
1. Plug in your Boox with **USB debug mode ON** and run:
   ```powershell
   adb devices
   ```
2. **Expected output:** A serial number followed by `device` (or `unauthorized` until you tap **Allow** on your Boox screen).
3. **If `adb devices` prints an empty list:** Install the **Google USB Driver**:
   1. Download and extract the official [Google USB Driver ZIP](https://developer.android.com/studio/run/win-usb) (`android_winusb.inf`).
   2. Right-click Windows **Start** → open **Device Manager**.
   3. Look under **Other devices** (or **Portable Devices**) for an entry with a yellow warning icon (`Boox`, `Android`, or `Unknown Device`).
   4. Right-click it → **Update driver** → **Browse my computer for drivers** → **Let me pick from a list of available drivers on my computer**.
   5. Click **Have Disk...** → **Browse...**, pick **`android_winusb.inf`** from the extracted driver folder, and click **OK**.
   6. Select **Android Composite ADB Interface** (or **Android ADB Interface**), click **Next**, and confirm **Yes / Install**.
   7. Re-run `adb devices` in PowerShell and tap **Allow** on your Boox.

### Step 3: Download & Run Boox Tablet Studio
1. Download **`boox-osu-windows-x86_64.zip`** (and optionally `SHA256SUMS.txt`) from **[GitHub Releases](https://github.com/cauvang32/boox-osu/releases)**.
2. *(Optional integrity check)*:
   ```powershell
   Get-FileHash .\boox-osu-windows-x86_64.zip -Algorithm SHA256
   ```
3. Extract the zip to a permanent folder (e.g. `C:\Tools\BooxStudio\`).
   > **Important:** Keep **`BooxStudio.exe`** and **`boox_engine.exe`** in the **same folder**.
4. Double-click **`BooxStudio.exe`**.
   - If Windows SmartScreen appears (*"Windows protected your PC"*), click **More info → Run anyway** (unsigned open-source binary built by GitHub Actions).

### Step 4: Configure Windows, osu!, & Krita (Modes 0 & 1)
- **Windows Mouse Settings:** *Settings → Bluetooth & devices → Mouse → Additional mouse settings → Pointer Options* → uncheck **"Enhance pointer precision"**.
- **osu!stable (Mode 0):** *Options → Input / Mouse* → **DISABLE `Raw Input`** so osu! reads absolute virtual-desktop coordinates 1:1. Keep sensitivity at `1.0x`.
- **osu!lazer (Mode 0):** Works directly out of the box.
- **Krita (Mode 1 Artist Stylus):** *Settings → Configure Krita → Tablet Settings* → select **Windows 8+ Pointer Input (Windows Ink)**.

### Optional: Build from Source on Windows (MSYS2 UCRT64 + Python 3.13+)
1. Install [MSYS2](https://www.msys2.org/) and [Python 3.13+](https://www.python.org/downloads/) (with **tcl/tk** enabled).
2. In **MSYS2 UCRT64**:
   ```bash
   pacman -S --needed mingw-w64-ucrt-x86_64-gcc
   git clone https://github.com/cauvang32/boox-osu.git
   cd boox-osu
   gcc -O2 -Wall -Wextra -static -static-libgcc -o boox_engine.exe boox_engine.c -luser32 -lwinmm -lws2_32 -lm
   ./boox_engine.exe --self-test
   ```
3. Run `python boox_gui.py`, or bundle standalone `BooxStudio.exe`:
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

### Step 2: Clone & Compile (or Extract Release Tarball)
- **From source (recommended on Linux):**
  ```bash
  git clone https://github.com/cauvang32/boox-osu.git
  cd boox-osu
  make
  ```
- **Or from GitHub Releases:** download & extract `boox-osu-linux-x86_64.tar.gz`, then `cd boox-osu-linux-x86_64`.

### Step 3: Grant `/dev/uinput` & `/dev/uhid` Permissions (One-Time Setup)
`boox_engine` uses `/dev/uinput` (Modes 0/1/2 + Stream Deck) and `/dev/uhid` (Mode 3 Official Wacom CTL-672):
```bash
make install-udev
```
This configures `/etc/modules-load.d/uinput.conf` (`uinput` + `uhid`), loads both kernel modules, creates `/etc/udev/rules.d/60-boox-uinput.rules` (`TAG+="uaccess", MODE="0660", GROUP="uinput"` for `/dev/uinput`, `/dev/uhid`, and `hidraw` `056A:037B`), adds your user to `uinput`, and reloads udev.
> **Important:** **Log out and log back in** (or reboot) once if `ls -l /dev/uinput /dev/uhid` does not yet allow your user read/write access.

### Step 4: Configure Android ADB USB Udev Rules
If `adb devices` prints `no permissions (verify udev rules)`:
- **Ubuntu / Debian:**
  ```bash
  sudo usermod -aG plugdev "$USER"
  ```
- **Arch Linux:**
  ```bash
  sudo usermod -aG adbusers "$USER"
  ```
- **Fedora (or any distro manually):**
  1. Find your Boox's USB Vendor ID with `lsusb` (e.g. `18d1` for `Google Inc. Nexus/Pixel Device (MTP + debug)`).
  2. Add `/etc/udev/rules.d/51-android.rules`:
     ```bash
     echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="18d1", MODE="0666", GROUP="plugdev"' | sudo tee /etc/udev/rules.d/51-android.rules
     sudo chmod a+r /etc/udev/rules.d/51-android.rules
     sudo udevadm control --reload-rules && sudo udevadm trigger
     adb kill-server && adb start-server
     ```

### Step 5: Install App Launcher & CLI Command
```bash
make install
```
Launch **Boox Tablet Studio** from your desktop application menu or run `boox-gui`.

### Step 6 (Optional): Disable `libinput` Smoothing for Mode 1 Artist Drawing
Mode 0 already bypasses `libinput` tablet smoothing; only needed for Mode 1 (`Artist / Vẽ — Stylus`) on Linux:
```bash
make install-quirks
```

---

## Part 4 — Official Wacom CTL-672 Mode (OpenTabletDriver & Native Wacom)

Mode 3 emulates an authentic **Wacom One by Wacom Medium (`CTL-672`, `VID 0x056A / PID 0x037B`)** at the HID/USB level so **OpenTabletDriver (OTD)**, **osu!lazer's built-in tablet driver**, and **native Wacom / Linux `wacom` drivers** recognize your Boox Note Air 2 (or other EMR Boox) as a true Wacom tablet.

### 1:1 Physical Millimeter Calibration (Boox Note Air 2)
- CTL-672 reports `216 × 135 mm` at `100 units/mm` (`0..21600` × `0..13500`, `2047` pressure levels).
- Boox Note Air 2's digitizer is `209.66 × 157.25 mm` at `100 units/mm`.
- In **Mode 3 (`rot = 0` landscape)**, `boox_engine` maps physical millimeters **1:1** (`1 Boox mm = 1 CTL-672 mm`), leaving the bottom ~22 mm (`135..157.25 mm`) free for your wrist.
- **Avoid double-filtering:** In Boox Studio Tab 3, keep **Bộ lọc DSP = `0. Raw`** and **Tần số xuất = `Raw`** so OpenTabletDriver receives clean raw packets and applies your OTD filters/area alone.

---

### Option A — Linux + OpenTabletDriver (or Native Linux `wacom`)

#### 1. Ensure `/dev/uhid` and `hidraw` Permissions Are Active
```bash
cd ~/boox-tablet   # or your cloned boox-osu folder
make install-udev
ls -l /dev/uhid    # verify your user or uinput group has rw access
```

#### 2. Install OpenTabletDriver
- **Ubuntu / Debian:** Download the latest `.deb` from [OpenTabletDriver Releases](https://github.com/OpenTabletDriver/OpenTabletDriver/releases) and install:
  ```bash
  sudo apt update
  sudo apt install ./opentabletdriver_*_x64.deb
  ```
- **Fedora:** Download the `.rpm` and install:
  ```bash
  sudo dnf install ./opentabletdriver-*.x86_64.rpm
  ```
- **Arch Linux:**
  ```bash
  yay -S opentabletdriver
  ```

#### 3. Blacklist & Unload Kernel `wacom` (Required for OTD)
*(Skip this step if you do NOT want OpenTabletDriver and prefer the built-in Linux `wacom` kernel driver + GNOME Wacom Settings instead.)*

OTD's package drops a modprobe blacklist file, but you must unload `wacom` and refresh initramfs so the kernel doesn't claim the virtual CTL-672 before OTD:
```bash
sudo rmmod hid_uclogic hid_digimend_uclogic wacom 2>/dev/null
```
Regenerate your initramfs once:
- **Ubuntu / Debian:** `sudo update-initramfs -u`
- **Fedora:** `sudo dracut --regenerate-all --force`
- **Arch Linux:** `sudo mkinitcpio -P`

#### 4. Start the OpenTabletDriver Daemon
Run as your normal user (**do not** use `sudo`):
```bash
systemctl --user daemon-reload
systemctl --user enable opentabletdriver --now
systemctl --user status opentabletdriver.service
```

#### 5. Connect Boox in Mode 3 & Configure OTD
1. Launch **Boox Tablet Studio** (`boox-gui`).
2. Select profile **`Boox Note Air 2 — Wacom CTL-672 (OTD)`** (Mode 3) and click **▶ BẮT ĐẦU KẾT NỐI BOOX**.
   - Status bar shows: `Đã kết nối Wacom CTL-672 (/dev/uhid)! Sẵn sàng cho OpenTabletDriver / Wacom.`
3. Minimize Boox Tablet Studio (`TELEM 0`).
4. Open **OpenTabletDriver** GUI (or **osu!lazer** with built-in tablet support — close standalone OTD if using osu!lazer's built-in driver):
   - OTD detects **`Wacom CTL-672`** automatically.
   - Set your **Tablet Area** in OTD (e.g., `96 × 54 mm` centered at `X=104.8, Y=55`) — these are exact ruler millimeters on your Boox glass!
   - Pick **Absolute Mode** (osu!) or **Artist Mode** (pressure), add any OTD plugins, and click **Apply** + **Save**.

> **Alternative — Native Linux `wacom` Driver (No OTD):** If you skip Step 3 (keep the `wacom` kernel module loaded) and do not run `otd-daemon`, starting Mode 3 binds Linux's built-in `wacom` driver directly so **GNOME Settings → Wacom Tablet**, KDE Wacom KCM, Krita, and GIMP recognize it as a genuine **Wacom One by Wacom M**.

---

### Option B — Windows 10 & 11 + OpenTabletDriver (via `usbip-win2`)

#### 1. Install `usbip-win2` (One-Time Setup)
`usbip-win2` uses signed Windows UDE virtual USB drivers — **Windows Test Mode is NOT required**.
1. Download the latest **`USBip-x64.exe`** installer from **[vadimgrn/usbip-win2 Releases](https://github.com/vadimgrn/usbip-win2/releases)** and run it.
2. *(If using a manual zip instead of the installer)*: open **PowerShell as Administrator**, `cd` to the extracted folder (`C:\Program Files\USBip`), and run:
   ```powershell
   .\usbip.exe install
   ```

#### 2. Install OpenTabletDriver on Windows
1. Download and extract **[OpenTabletDriver for Windows](https://opentabletdriver.net/)** (install the .NET Desktop Runtime if prompted).
2. *(If you previously installed official Wacom drivers and want OTD instead, uninstall Wacom's driver first so it doesn't conflict with OTD.)*

#### 3. Start Mode 3 in `BooxStudio.exe`
1. Connect your Boox via USB (`adb devices` shows `device`).
2. Launch **`BooxStudio.exe`** *(right-click → **Run as administrator** if `usbip attach` prompts for elevation on your PC)*.
3. Select profile **`Boox Note Air 2 — Wacom CTL-672 (OTD)`** (Mode 3) and click **▶ BẮT ĐẦU KẾT NỐI BOOX**.
4. `boox_engine.exe` starts a local USB/IP v1.1.1 virtual USB server at `127.0.0.1:3240` (`busid 1-1`), and `BooxStudio.exe` automatically runs `usbip attach -r 127.0.0.1 -b 1-1`.
   - Status bar shows: `Đã gắn Wacom CTL-672 (056a:037b)! Sẵn sàng cho OpenTabletDriver.`
5. *(Manual PowerShell check/attach if needed)*:
   ```powershell
   # List virtual tablet exported by boox_engine.exe:
   usbip.exe list -r 127.0.0.1
   # Manually attach / inspect / detach:
   usbip.exe attach -r 127.0.0.1 -b 1-1
   usbip.exe port
   usbip.exe detach -p 0
   ```

#### 4. Open OpenTabletDriver (or osu!lazer)
1. Launch **`OpenTabletDriver.UX.Wpf.exe`** — it detects **`Wacom CTL-672`** (`VID 0x056A / PID 0x037B`) automatically!
2. Configure your area (`96 × 54 mm`), output mode (`Absolute Mode` / `Windows Ink`), and plugins, then click **Apply** + **Save**.
3. Minimize `BooxStudio.exe` while playing osu!.
4. **If OTD does not pick up the attached device:**
   - First check **Device Manager** to confirm **`Wacom`** / **`HID-compliant vendor-defined device`** (`VID_056A&PID_037B`) appeared.
   - If OTD shows a HID access error, follow [OTD's Windows Zadig guide](https://opentabletdriver.net/Wiki/Install/Windows): open **Zadig** → **Options → Show All Devices** → select the attached **`CTL-672`** interface → set target driver to **`WinUSB`** → click **Replace Driver**, then restart OpenTabletDriver.
   - If using **osu!lazer's built-in tablet driver**, close standalone OpenTabletDriver first so two OTD instances do not compete for the same device.

---

## Part 5 — First Run, osu! Tuning, Stream Deck & ADB Wi-Fi

### 1. Recommended osu! Settings (Mode 0 — Direct Zero-Driver)
1. **Tab 1 (Màn hình):** Click the monitor running osu! (`Full 100%`).
2. **Tab 2 (Vùng vẽ):**
   - Pick orientation (`90°` portrait with USB cable on top, or `0°` landscape).
   - Keep **Khóa tỷ lệ khung hình** (Aspect Ratio Lock) checked so circles stay round.
   - Start with `96 × 54 mm` or `75 × 42 mm` and drag the area toward the top of the glass so your wrist rests comfortably below it.
3. **Tab 3 (Bút & DSP):**
   - **Chế độ:** `osu! Gaming — Absolute (Khóa màn hình, 0ms)`
   - **Tần số xuất:** `Raw (0ms trễ — Đẩy thẳng >300Hz gốc)`
   - **Bộ lọc DSP:** `0. Raw` for 0 ms passthrough, or `1. Radial Follow` (`r_in=0.15 mm`, `r_out=0.90 mm`) for slight hover stabilization.
   - **Nút thân bút:** `Vô hiệu hóa (Khuyên dùng khi chơi osu!)` to prevent accidental right-clicks.
   - **Khóa click đầu bút:** Check this if you drag the pen tip on the glass while tapping `Z`/`X` on keyboard.
4. Click **▶ BẮT ĐẦU KẾT NỐI BOOX**, then **minimize the Studio window** (`TELEM 0` automatically pauses UI updates during gameplay).

### 2. Live Area Guide & Touch Stream Deck
Click **🌐 Live + Deck Boox** to open the live area outline and Touch Stream Deck in your Boox browser (`127.0.0.1:18420` via `adb reverse`, pushed over Server-Sent Events with zero ADB polling overhead):
- Tap **⛶ Toàn màn hình** on the Boox, keep Hand Touch off, and tap any button (`Retry ~`, `Hide HUD Shift+Tab`, `Random F2`, `Pause Esc`, `Undo`, `Redo`, `Switch Profile`) with the pen tip.
- Or click **🖼 PNG 1:1** to export an offline static guide image to `/sdcard/Pictures/BooxArea/boox_area.png` and `/sdcard/noteTemplate/boox_area.png`.

### 3. Wireless Drawing with ADB Wi-Fi
1. Connect your Boox to the same Wi-Fi network as your PC and plug in USB once.
2. Open **Tab 5 (Kết nối)** and click **📡 Kích hoạt ADB Wi-Fi từ cáp USB**.
3. Unplug the USB cable and click **▶ BẮT ĐẦU KẾT NỐI BOOX**.
4. When playing osu!, plug the cable back in and click **🔌 Về USB** for the lowest jitter.

---

## Hardware Specs, CLI Reference, Testing & Troubleshooting

### Digitizer Specs (Tested on Onyx Boox Note Air / Note Air 2)
| Property | Value |
|---|---|
| Digitizer | `onyx_emp_Wacom I2C Digitizer` (`/dev/input/event2`) |
| Active Area | `209.66 × 157.25 mm` (`20966 × 15725` raw units, `100 units/mm`) |
| Display Resolution | `1872 × 1404 px` |
| Pressure / Tilt | `0–4095` levels (`0–2047` in CTL-672 Mode 3, `0–1024` in Windows Ink Mode 1) / `±63` tilt / `0–255` hover distance |
| Tool Events | `BTN_TOOL_BRUSH`, `BTN_TOOL_RUBBER`, `BTN_TOUCH`, `BTN_STYLUS`, `BTN_STYLUS2` |

### CLI Reference
```text
./boox_engine --self-test
./boox_engine --test-usbip <port>
./boox_engine <mode> <rot> <area_w> <area_h> <off_x> <off_y> \
              <mon_x0> <mon_y0> <mon_w> <mon_h> <no_click> \
              <filter_type> <filter_p1> <filter_p2> <out_hz> \
              <btn1_act> <p_gamma> <tip_thresh> <mouse_sens> \
              <flip_x> <flip_y> [adb_target] [event_dev] \
              [raw_max_x] [raw_max_y] [raw_max_p]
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
- **Mode 3 (Linux) — `ERR uhid:Permission denied`:** Run `make install-udev`, log out and back in, and verify `ls -l /dev/uhid`.
- **Mode 3 (Linux) — OpenTabletDriver does not detect `Wacom CTL-672`:** Ensure `wacom` kernel module is unloaded (`sudo rmmod wacom`) and blacklisted (Part 4, Option A Step 3), and check `journalctl --user-unit opentabletdriver.service -f`.
- **Mode 3 (Windows) — `usbip attach` fails or needs elevation:** Install `usbip-win2` (`USBip-x64.exe`), run `BooxStudio.exe` as **Administrator**, or run `usbip.exe attach -r 127.0.0.1 -b 1-1` in an Admin PowerShell. Check `ERR usbip_bind_failed` if another process is already bound to TCP port `3240`.
- **Mode 3 — Cursor freezes or stutters when both OTD and osu!lazer are open:** Close standalone OpenTabletDriver if using osu!lazer's built-in tablet driver (or disable osu!lazer's built-in tablet support when using standalone OTD).
- **Windows Mode 0 — cursor jumps to a corner in osu!stable:** Disable **Raw Input** in osu!stable mouse settings.
- **Windows — `adb devices` is empty:** Reinstall the Google USB Driver (`android_winusb.inf`) in Device Manager (Part 2, Step 2).
- **Windows — `adb_spawn_failed`:** Run `winget install Google.PlatformTools` and restart PowerShell / `BooxStudio.exe`.
- **Windows Mode 1 — pressure missing in Krita:** Enable **Windows 8+ Pointer Input (Windows Ink)** in Krita tablet settings.
- **Linux — `ERR uinput:Permission denied`:** Run `make install-udev`, log out and back in, and verify `ls -l /dev/uinput`.
- **Linux — `adb` shows `no permissions`:** Add your user to `plugdev` / `adbusers` or add `/etc/udev/rules.d/51-android.rules` (Part 3, Step 4).
- **`adb_disconnected`:** Try a shorter/higher-quality USB-C data cable, connect directly to the motherboard USB port, or click **Reset ADB** in Tab 5.

---

## License

[MIT](LICENSE)
