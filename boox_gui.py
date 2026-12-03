#!/usr/bin/env python3
from collections import deque
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import threading
import time
import tkinter as tk
from tkinter import messagebox, simpledialog, ttk
import boox_overlay

IS_WINDOWS = (sys.platform == "win32")
APP_DIR = (
    os.path.dirname(os.path.realpath(sys.executable))
    if getattr(sys, "frozen", False)
    else os.path.dirname(os.path.realpath(__file__))
)
ENGINE_PATH = os.path.join(APP_DIR, "boox_engine.exe" if IS_WINDOWS else "boox_engine")
if IS_WINDOWS:
    CONFIG_DIR = os.path.join(os.environ.get("APPDATA", os.path.expanduser("~")), "boox-tablet")
else:
    CONFIG_DIR = os.path.expanduser("~/.config/boox-tablet")
CONFIG_FILE = os.path.join(CONFIG_DIR, "studio_v4.json")
OLD_V3_FILE = os.path.join(CONFIG_DIR, "studio_v3.json")


def _subproc_kwargs():
    if IS_WINDOWS:
        return {"creationflags": subprocess.CREATE_NO_WINDOW}
    return {}


def _enable_windows_dpi_awareness():
    if not IS_WINDOWS:
        return
    try:
        import ctypes
        user32 = ctypes.windll.user32
        try:
            user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
        except Exception:
            user32.SetProcessDPIAware()
    except Exception:
        pass

BOOX_LONG_MM = 209.66
BOOX_SHORT_MM = 157.25

THEMES = {
    "Dark (Catppuccin)": {
        "bg": "#181825", "card": "#1e1e2e", "ctrl": "#313244", "hover": "#45475a",
        "fg": "#cdd6f4", "muted": "#a6adc8", "accent": "#89b4fa",
        "canvas": "#11111b", "boox": "#dce0e8", "boox_txt": "#11111b",
        "green": "#a6e3a1", "red": "#f38ba8", "yellow": "#f9e2af", "peach": "#fab387"
    },
    "Midnight Blue": {
        "bg": "#0f172a", "card": "#1e293b", "ctrl": "#334155", "hover": "#475569",
        "fg": "#f1f5f9", "muted": "#94a3b8", "accent": "#38bdf8",
        "canvas": "#020617", "boox": "#e2e8f0", "boox_txt": "#0f172a",
        "green": "#4ade80", "red": "#fb7185", "yellow": "#facc15", "peach": "#fb923c"
    },
    "Light": {
        "bg": "#eff1f5", "card": "#e6e9ef", "ctrl": "#ccd0da", "hover": "#bcc0cc",
        "fg": "#4c4f69", "muted": "#6c6f85", "accent": "#1e66f5",
        "canvas": "#dce0e8", "boox": "#ffffff", "boox_txt": "#11111b",
        "green": "#40a02b", "red": "#d20f39", "yellow": "#df8e1d", "peach": "#fe640b"
    },
}

DEFAULT_SETTINGS = {
    "monitor_connector": "",
    "scr_x": 0.0, "scr_y": 0.0, "scr_w": 100.0, "scr_h": 100.0,
    "mode": 0,
    "rot": 90,
    "area_w": 96.0, "area_h": 54.0, "off_x": 30.6, "off_y": 22.0,
    "lock_ratio": True, "flip_x": False, "flip_y": False,
    "no_click": True, "out_hz": 0,
    "filter_type": 0, "filter_p1": 0.15, "filter_p2": 0.90,
    "btn1_act": 0, "p_gamma": 1.0, "tip_thresh": 0, "mouse_sens": 1.5,
    "adb_target": "AUTO",
    "theme": "Dark (Catppuccin)",
}

BUILTIN_PROFILES = {
    "osu! Màn 2 — Raw 0ms": {
        "mode": 0, "rot": 90, "area_w": 96.0, "area_h": 54.0, "off_x": 30.6, "off_y": 22.0,
        "lock_ratio": True, "no_click": True, "out_hz": 0,
        "filter_type": 0, "filter_p1": 0.15, "filter_p2": 0.90, "btn1_act": 0,
        "scr_x": 0.0, "scr_y": 0.0, "scr_w": 100.0, "scr_h": 100.0,
    },
    "osu! Màn 2 — Radial Follow": {
        "mode": 0, "rot": 90, "area_w": 96.0, "area_h": 54.0, "off_x": 30.6, "off_y": 22.0,
        "lock_ratio": True, "no_click": True, "out_hz": 0,
        "filter_type": 1, "filter_p1": 0.15, "filter_p2": 0.90, "btn1_act": 0,
        "scr_x": 0.0, "scr_y": 0.0, "scr_w": 100.0, "scr_h": 100.0,
    },
    "Vẽ / Krita — 1-Euro 4096": {
        "mode": 1, "rot": 0, "area_w": 209.6, "area_h": 117.9, "off_x": 0.0, "off_y": 19.0,
        "lock_ratio": True, "no_click": False, "out_hz": 0,
        "filter_type": 2, "filter_p1": 3.5, "filter_p2": 0.35, "btn1_act": 3,
        "p_gamma": 1.0, "tip_thresh": 20,
        "scr_x": 0.0, "scr_y": 0.0, "scr_w": 100.0, "scr_h": 100.0,
    },
    "Touchpad lớn (Mouse Mode)": {
        "mode": 2, "rot": 90, "no_click": False, "out_hz": 0,
        "filter_type": 3, "filter_p1": 0.10, "filter_p2": 0.0,
        "btn1_act": 1, "mouse_sens": 1.8, "tip_thresh": 40,
    },
    "Boox Note Air 2 — Wacom CTL-672 (OTD)": {
        "mode": 3, "rot": 0, "area_w": 209.6, "area_h": 135.0, "off_x": 0.0, "off_y": 0.0,
        "lock_ratio": False, "no_click": False, "out_hz": 0,
        "filter_type": 0, "filter_p1": 0.15, "filter_p2": 0.90, "btn1_act": 0,
        "p_gamma": 1.0, "tip_thresh": 0,
    },
}


def _find_usbip_exe():
    if not IS_WINDOWS:
        return None
    p = shutil.which("usbip")
    if p:
        return p
    for cand in (
        r"C:\Program Files\USBip\usbip.exe",
        r"C:\Program Files (x86)\USBip\usbip.exe",
    ):
        if os.path.exists(cand):
            return cand
    return None

HEAT_PALETTE = ["#22d3ee", "#4ade80", "#facc15", "#fb923c", "#f43f5e"]


def _detect_windows_monitors():
    mons = []
    if not IS_WINDOWS:
        return mons
    try:
        import ctypes
        from ctypes import wintypes

        _enable_windows_dpi_awareness()

        class MONITORINFOEXW(ctypes.Structure):
            _fields_ = [
                ("cbSize", wintypes.DWORD),
                ("rcMonitor", wintypes.RECT),
                ("rcWork", wintypes.RECT),
                ("dwFlags", wintypes.DWORD),
                ("szDevice", ctypes.c_wchar * 32),
            ]

        class DEVMODEW(ctypes.Structure):
            _fields_ = [
                ("dmDeviceName", ctypes.c_wchar * 32),
                ("dmSpecVersion", wintypes.WORD),
                ("dmDriverVersion", wintypes.WORD),
                ("dmSize", wintypes.WORD),
                ("dmDriverExtra", wintypes.WORD),
                ("dmFields", wintypes.DWORD),
                ("dmPositionX", wintypes.LONG),
                ("dmPositionY", wintypes.LONG),
                ("dmDisplayOrientation", wintypes.DWORD),
                ("dmDisplayFixedOutput", wintypes.DWORD),
                ("dmColor", ctypes.c_short),
                ("dmDuplex", ctypes.c_short),
                ("dmYResolution", ctypes.c_short),
                ("dmTTOption", ctypes.c_short),
                ("dmCollate", ctypes.c_short),
                ("dmFormName", ctypes.c_wchar * 32),
                ("dmLogPixels", wintypes.WORD),
                ("dmBitsPerPel", wintypes.DWORD),
                ("dmPelsWidth", wintypes.DWORD),
                ("dmPelsHeight", wintypes.DWORD),
                ("dmDisplayFlags", wintypes.DWORD),
                ("dmDisplayFrequency", wintypes.DWORD),
                ("dmICMMethod", wintypes.DWORD),
                ("dmICMIntent", wintypes.DWORD),
                ("dmMediaType", wintypes.DWORD),
                ("dmDitherType", wintypes.DWORD),
                ("dmReserved1", wintypes.DWORD),
                ("dmReserved2", wintypes.DWORD),
                ("dmPanningWidth", wintypes.DWORD),
                ("dmPanningHeight", wintypes.DWORD),
            ]

        user32 = ctypes.windll.user32
        MONITORENUMPROC = ctypes.WINFUNCTYPE(
            wintypes.BOOL, wintypes.HMONITOR, wintypes.HDC, ctypes.POINTER(wintypes.RECT), wintypes.LPARAM
        )

        def _enum_cb(hmon, _hdc, _rect, _lparam):
            mi = MONITORINFOEXW()
            mi.cbSize = ctypes.sizeof(MONITORINFOEXW)
            if user32.GetMonitorInfoW(hmon, ctypes.byref(mi)):
                x = int(mi.rcMonitor.left)
                y = int(mi.rcMonitor.top)
                w = max(1, int(mi.rcMonitor.right - mi.rcMonitor.left))
                h = max(1, int(mi.rcMonitor.bottom - mi.rcMonitor.top))
                dev_name = mi.szDevice
                conn = dev_name.replace("\\\\.\\", "") or f"DISP{len(mons)+1}"
                hz = 60.0
                dm = DEVMODEW()
                dm.dmSize = ctypes.sizeof(DEVMODEW)
                if user32.EnumDisplaySettingsW(dev_name, -1, ctypes.byref(dm)):
                    if dm.dmDisplayFrequency > 1:
                        hz = float(dm.dmDisplayFrequency)
                mons.append({
                    "connector": conn, "name": conn,
                    "x": x, "y": y, "w": w, "h": h,
                    "pw": w, "ph": h, "scale": 1.0, "hz": hz,
                    "primary": bool(mi.dwFlags & 1),
                })
            return True

        cb = MONITORENUMPROC(_enum_cb)
        user32.EnumDisplayMonitors(None, None, cb, 0)
    except Exception:
        pass
    return mons


def detect_monitors():
    mons = _detect_windows_monitors() if IS_WINDOWS else []
    if not mons and not IS_WINDOWS:
        try:
            from gi.repository import Gio
            bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
            res = bus.call_sync(
                "org.gnome.Mutter.DisplayConfig",
                "/org/gnome/Mutter/DisplayConfig",
                "org.gnome.Mutter.DisplayConfig",
                "GetCurrentState",
                None, None, Gio.DBusCallFlags.NONE, -1, None
            )
            _, monitors, logical_monitors, props = res.unpack()
            layout_mode = props.get("layout-mode", 1)
            phys = {}
            for spec, modes, mprops in monitors:
                conn = spec[0]
                dname = mprops.get("display-name", conn)
                cw, ch, chz = 1920, 1080, 60.0
                for m in modes:
                    if m[6].get("is-current", False):
                        cw, ch, chz = int(m[1]), int(m[2]), float(m[3])
                        break
                phys[conn] = (cw, ch, chz, dname)
            for lm in logical_monitors:
                lx, ly, scale, transform, primary, mlist, _ = lm
                if not mlist:
                    continue
                conn = mlist[0][0]
                pw, ph, hz, dname = phys.get(conn, (1920, 1080, 60.0, conn))
                if transform in (1, 3, 5, 7):
                    pw, ph = ph, pw
                lw, lh = (pw, ph) if layout_mode == 2 else (int(round(pw / scale)), int(round(ph / scale)))
                mons.append({
                    "connector": conn, "name": dname,
                    "x": int(lx), "y": int(ly), "w": lw, "h": lh,
                    "pw": pw, "ph": ph, "scale": float(scale), "hz": hz, "primary": bool(primary),
                })
        except Exception:
            pass

    if not mons and not IS_WINDOWS:
        try:
            out = subprocess.check_output(["gdctl", "show"], text=True, stderr=subprocess.DEVNULL)
            cur = None
            for line in out.splitlines():
                lm = re.search(r"Logical monitor\s*\[(\d+)x(\d+)\+(-?\d+)\+(-?\d+)\]", line)
                if lm:
                    cur = {
                        "connector": "DISP", "name": "Display",
                        "w": int(lm.group(1)), "h": int(lm.group(2)),
                        "x": int(lm.group(3)), "y": int(lm.group(4)),
                        "pw": int(lm.group(1)), "ph": int(lm.group(2)),
                        "scale": 1.0, "hz": 60.0, "primary": ("primary" in line.lower()),
                    }
                    mons.append(cur)
                elif cur:
                    if "primary" in line.lower(): cur["primary"] = True
                    sm = re.search(r"Scale:\s*([\d.]+)", line)
                    if sm: cur["scale"] = float(sm.group(1))
                    cm = re.search(r"Monitor\s+([A-Za-z0-9_-]+)\s*\(([^)]+)\)", line)
                    if cm: cur["connector"], cur["name"] = cm.group(1), cm.group(2)
        except Exception:
            pass

    if not mons and not IS_WINDOWS:
        try:
            out = subprocess.check_output(["xrandr", "--listmonitors"], text=True, stderr=subprocess.DEVNULL)
            for line in out.splitlines()[1:]:
                m = re.search(r"(\S+)\s+(\d+)/\d+x(\d+)/\d+\+(-?\d+)\+(-?\d+)\s+(\S+)", line)
                if m:
                    flag, w, h, x, y, conn = m.groups()
                    mons.append({
                        "connector": conn, "name": conn,
                        "x": int(x), "y": int(y), "w": int(w), "h": int(h),
                        "pw": int(w), "ph": int(h), "scale": 1.0, "hz": 60.0, "primary": ("*" in flag),
                    })
        except Exception:
            pass

    if not mons:
        mons.append({
            "connector": "DEFAULT", "name": "Default",
            "x": 0, "y": 0, "w": 1920, "h": 1080,
            "pw": 1920, "ph": 1080, "scale": 1.0, "hz": 60.0, "primary": True,
        })

    mons.sort(key=lambda m: (not m["primary"], m["x"], m["y"]))
    min_x = min(m["x"] for m in mons)
    min_y = min(m["y"] for m in mons)
    max_x = max(m["x"] + m["w"] for m in mons)
    max_y = max(m["y"] + m["h"] for m in mons)
    desk_w = max(1, max_x - min_x)
    desk_h = max(1, max_y - min_y)

    for idx, m in enumerate(mons, 1):
        m["num"] = idx
        m["mx0"] = (m["x"] - min_x) / desk_w
        m["my0"] = (m["y"] - min_y) / desk_h
        m["mw"] = m["w"] / desk_w
        m["mh"] = m["h"] / desk_h
        role = "Chính" if m["primary"] else "Phụ"
        m["label"] = f"Màn {idx} ({role}): {m['connector']} — {m['pw']}x{m['ph']}@{m['hz']:.0f}Hz ({int(m['scale']*100)}%)"
    return mons, (min_x, min_y, desk_w, desk_h)


def default_boox_info():
    return {
        "dev": "/dev/input/event2",
        "name": "default /dev/input/event2",
        "raw_max_x": 20966,
        "raw_max_y": 15725,
        "raw_max_p": 4095,
        "raw_x_mm": BOOX_LONG_MM,
        "raw_y_mm": BOOX_SHORT_MM,
        "long_mm": BOOX_LONG_MM,
        "short_mm": BOOX_SHORT_MM,
        "long_px": 1872,
        "short_px": 1404,
    }


def parse_getevent_emr(getevent_text, wm_size_text=""):
    info = default_boox_info()
    blocks = []
    cur = None
    for line in getevent_text.splitlines():
        dm = re.match(r"^\s*add device\s+\d+:\s+(\S+)", line)
        if dm:
            cur = {"dev": dm.group(1), "name": "", "body": []}
            blocks.append(cur)
        elif cur is not None:
            nm = re.match(r'^\s*name:\s+"([^"]*)"', line)
            if nm:
                cur["name"] = nm.group(1)
            cur["body"].append(line)

    chosen = None
    name_re = re.compile(r"wacom|digitizer|onyx_emp|emr|stylus", re.IGNORECASE)
    for b in blocks:
        if name_re.search(b["name"]):
            chosen = b
            break
    if chosen is None:
        for b in blocks:
            txt = "\n".join(b["body"])
            if "ABS_PRESSURE" in txt and ("BTN_STYLUS" in txt or "BTN_TOOL_BRUSH" in txt or "BTN_TOOL_PEN" in txt):
                chosen = b
                break

    if chosen is not None:
        info["dev"] = chosen["dev"]
        info["name"] = chosen["name"] or chosen["dev"]
        txt = "\n".join(chosen["body"])
        mx_m = re.search(r"ABS_X\s*:[^\n]*?\bmax\s+(\d+)(?:[^\n]*?\bresolution\s+(\d+))?", txt)
        my_m = re.search(r"ABS_Y\s*:[^\n]*?\bmax\s+(\d+)(?:[^\n]*?\bresolution\s+(\d+))?", txt)
        mp_m = re.search(r"ABS_PRESSURE\s*:[^\n]*?\bmax\s+(\d+)", txt)
        if mx_m:
            val = int(mx_m.group(1))
            if val >= 1000:
                info["raw_max_x"] = val
        if my_m:
            val = int(my_m.group(1))
            if val >= 1000:
                info["raw_max_y"] = val
        if mp_m:
            val = int(mp_m.group(1))
            if val >= 100:
                info["raw_max_p"] = val
        res_x = int(mx_m.group(2)) if (mx_m and mx_m.group(2)) else 0
        res_y = int(my_m.group(2)) if (my_m and my_m.group(2)) else 0
        units_per_mm = float(res_x if res_x >= 20 else (res_y if res_y >= 20 else 100))
        info["raw_x_mm"] = round(info["raw_max_x"] / units_per_mm, 2)
        info["raw_y_mm"] = round(info["raw_max_y"] / units_per_mm, 2)
        info["long_mm"] = max(info["raw_x_mm"], info["raw_y_mm"])
        info["short_mm"] = min(info["raw_x_mm"], info["raw_y_mm"])

    wm_m = re.search(r"(?:Physical|Override)\s+size:\s*(\d+)x(\d+)", wm_size_text or "")
    if wm_m:
        w, h = int(wm_m.group(1)), int(wm_m.group(2))
        if w > 0 and h > 0:
            info["long_px"] = max(w, h)
            info["short_px"] = min(w, h)
    return info


def detect_emr_info(adb_target="AUTO"):
    base = ["adb"]
    if adb_target and adb_target != "AUTO":
        base.extend(["-s", adb_target])
    try:
        out = subprocess.check_output(base + ["shell", "getevent", "-pl"], text=True, stderr=subprocess.DEVNULL, timeout=2, **_subproc_kwargs())
    except Exception:
        return default_boox_info()
    wm_out = ""
    try:
        wm_out = subprocess.check_output(base + ["shell", "wm", "size"], text=True, stderr=subprocess.DEVNULL, timeout=1.5, **_subproc_kwargs())
    except Exception:
        pass
    return parse_getevent_emr(out, wm_out)


def detect_emr_device(adb_target="AUTO"):
    info = detect_emr_info(adb_target)
    return info["dev"], info["name"]


class BooxStudioV4:
    def __init__(self, root):
        self.root = root
        self.root.title("Boox Tablet Studio v4.2 — Ultimate Edition")
        self.root.resizable(False, False)

        self.proc = None
        self.running_mode = None
        self.running_target = None
        self.drag_origin = None
        self.mon_hitboxes = []
        self.pen_mm = (0.0, 0.0, False)
        self.last_drawn_pen = (-999.0, -999.0, False)

        # Thread-safe messaging & overlay snapshot
        self.msg_q = queue.Queue()
        self._state_lock = threading.Lock()
        self._overlay_snapshot = {
            "rot": 90, "area_w": 96.0, "area_h": 54.0,
            "off_x": 30.6, "off_y": 22.0, "mode": 0, "profile": "osu!",
        }
        self._save_after_id = None
        self._telem_paused = False
        self._pen_dot_id = None
        self._heat_rect_ids = {}
        self._last_heat_refresh = 0.0
        self._last_heat_max = 1
        self._last_meter = None
        self._meter_items = {}
        self.boox_info = default_boox_info()
        self._detected_emr = (self.boox_info["dev"], self.boox_info["name"])

        # Heatmap & Telemetry buffers
        self.heat_cells = {}
        self.heat_max = 1
        self.heat_samples = 0
        self.hist_hz = deque([0] * 60, maxlen=60)
        self.hist_jit = deque([0.0] * 60, maxlen=60)
        self.hist_avg = deque([0.0] * 60, maxlen=60)

        self.monitors, self.desk_box = detect_monitors()
        self.cfg, self.profiles = self.load_storage()
        self.theme = THEMES.get(self.cfg.get("theme", "Dark (Catppuccin)"), THEMES["Dark (Catppuccin)"])

        self._setup_styles()
        self._build_ui()
        self.refresh_monitor_combo(initial=True)
        self.refresh_profile_combo()
        self.update_filter_ui_labels()
        self._sync_overlay_snapshot(notify=False)
        self.apply_theme(self.cfg.get("theme", "Dark (Catppuccin)"))
        self.redraw_boox_canvas()
        self.redraw_monitor_canvas()
        self.redraw_jitter_graph()
        self._update_area_spin_limits()
        self.check_diagnostics()

        boox_overlay.set_action_callback(lambda act: self.msg_q.put(("ACTION", act)))
        boox_overlay.set_state_provider(self.get_overlay_state)
        self.root.bind("<Unmap>", self._on_window_state_event)
        self.root.bind("<Map>", self._on_window_state_event)
        self.root.after(25, self._drain_engine_queue)
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)

    def load_storage(self):
        cfg = dict(DEFAULT_SETTINGS)
        profiles = {k: dict(v) for k, v in BUILTIN_PROFILES.items()}
        src_path = CONFIG_FILE if os.path.exists(CONFIG_FILE) else OLD_V3_FILE
        try:
            with open(src_path, "r", encoding="utf-8") as f:
                raw = json.load(f)
            act = raw.get("active", {})
            cfg.update(act)
            if "chatter" in act and "filter_type" not in act and act["chatter"] > 0.01:
                cfg["filter_type"] = 3
                cfg["filter_p1"] = act["chatter"]
            for k, v in raw.get("profiles", {}).items():
                if k not in BUILTIN_PROFILES:
                    profiles[k] = v
        except Exception:
            pass
        return cfg, profiles

    def collect_current_settings(self):
        m = self.get_selected_monitor()
        return {
            "monitor_connector": m["connector"] if m else "ALL",
            "scr_x": round(self.var_sx.get(), 1),
            "scr_y": round(self.var_sy.get(), 1),
            "scr_w": round(self.var_sw.get(), 1),
            "scr_h": round(self.var_sh.get(), 1),
            "mode": self.mode_map[self.var_mode.get()],
            "rot": self.rot_map[self.var_rot.get()],
            "area_w": round(self.var_w.get(), 1),
            "area_h": round(self.var_h.get(), 1),
            "off_x": round(self.var_x.get(), 1),
            "off_y": round(self.var_y.get(), 1),
            "lock_ratio": self.var_lock_ratio.get(),
            "flip_x": self.var_flip_x.get(),
            "flip_y": self.var_flip_y.get(),
            "no_click": self.var_no_click.get(),
            "out_hz": self.hz_map[self.var_out_hz.get()],
            "filter_type": self.filter_map[self.var_filter.get()],
            "filter_p1": round(self.var_fp1.get(), 2),
            "filter_p2": round(self.var_fp2.get(), 2),
            "btn1_act": self.btn1_map[self.var_btn1.get()],
            "p_gamma": round(self.var_gamma.get(), 2),
            "tip_thresh": int(self.var_thresh.get()),
            "mouse_sens": round(self.var_msens.get(), 2),
            "adb_target": self.var_adb_target.get().strip() or "AUTO",
            "theme": self.var_theme.get(),
            "boox_long_mm": self.boox_info["long_mm"],
            "boox_short_mm": self.boox_info["short_mm"],
            "boox_long_px": self.boox_info["long_px"],
            "boox_short_px": self.boox_info["short_px"],
        }

    def _sync_overlay_snapshot(self, notify=True):
        snap = {
            "rot": self.rot_map[self.var_rot.get()],
            "area_w": round(self.var_w.get(), 1),
            "area_h": round(self.var_h.get(), 1),
            "off_x": round(self.var_x.get(), 1),
            "off_y": round(self.var_y.get(), 1),
            "mode": self.mode_map[self.var_mode.get()],
            "profile": self.var_profile.get(),
            "boox_long_mm": self.boox_info["long_mm"],
            "boox_short_mm": self.boox_info["short_mm"],
            "boox_long_px": self.boox_info["long_px"],
            "boox_short_px": self.boox_info["short_px"],
        }
        with self._state_lock:
            changed = (snap != self._overlay_snapshot)
            self._overlay_snapshot = snap
        if notify and changed:
            boox_overlay.notify_state_changed(dict(snap))
        return snap

    def get_overlay_state(self):
        with self._state_lock:
            return dict(self._overlay_snapshot)

    def schedule_save(self, delay_ms=400):
        if self._save_after_id is not None:
            try:
                self.root.after_cancel(self._save_after_id)
            except Exception:
                pass
        self._save_after_id = self.root.after(delay_ms, self._flush_scheduled_save)

    def _flush_scheduled_save(self):
        self._save_after_id = None
        self.save_storage()

    def save_storage(self):
        if self._save_after_id is not None:
            try:
                self.root.after_cancel(self._save_after_id)
            except Exception:
                pass
            self._save_after_id = None
        os.makedirs(CONFIG_DIR, exist_ok=True)
        tmp_path = CONFIG_FILE + ".tmp"
        with open(tmp_path, "w", encoding="utf-8") as f:
            json.dump({"active": self.collect_current_settings(), "profiles": self.profiles}, f, indent=2)
        os.replace(tmp_path, CONFIG_FILE)

    def _setup_styles(self):
        self.style = ttk.Style()
        self.style.theme_use("clam")

    def apply_theme(self, name):
        t = THEMES.get(name, THEMES["Dark (Catppuccin)"])
        self.theme = t
        self.root.configure(bg=t["bg"])
        s = self.style
        s.configure(".", background=t["bg"], foreground=t["fg"], font=("Sans", 10))
        s.configure("TFrame", background=t["bg"])
        s.configure("Card.TFrame", background=t["card"])
        s.configure("TLabelframe", background=t["card"], foreground=t["accent"], borderwidth=1)
        s.configure("TLabelframe.Label", background=t["card"], foreground=t["accent"], font=("Sans", 10, "bold"))
        s.configure("TLabel", background=t["card"], foreground=t["fg"])
        s.configure("TCheckbutton", background=t["card"], foreground=t["fg"])
        s.configure("TNotebook", background=t["bg"], borderwidth=0)
        s.configure("TNotebook.Tab", background=t["ctrl"], foreground=t["fg"], padding=(10, 6), font=("Sans", 9, "bold"))
        s.map("TNotebook.Tab", background=[("selected", t["accent"])], foreground=[("selected", "#11111b")])
        s.configure("TButton", background=t["ctrl"], foreground=t["fg"], padding=5)
        s.map("TButton", background=[("active", t["hover"])])
        s.configure("Start.TButton", background=t["green"], foreground="#11111b", font=("Sans", 11, "bold"), padding=8)
        s.map("Start.TButton", background=[("active", t["accent"])])
        s.configure("Stop.TButton", background=t["red"], foreground="#11111b", font=("Sans", 11, "bold"), padding=8)

        self.boox_canvas.configure(bg=t["canvas"])
        self.mon_canvas.configure(bg=t["canvas"])
        self.lbl_hz.configure(bg=t["canvas"], fg=t["muted"])
        self.meter_canvas.configure(bg=t["canvas"])
        self.graph_canvas.configure(bg=t["canvas"])
        self.txt_diag.configure(bg=t["canvas"], fg=t["fg"])
        for sp in self.spinboxes:
            sp.configure(bg=t["ctrl"], fg=t["fg"], buttonbackground=t["hover"], insertbackground=t["fg"])
        self.redraw_boox_canvas()
        self.redraw_monitor_canvas()
        self._init_meter_canvas()
        self.redraw_meters(0, 0, False)
        self.redraw_jitter_graph()

    def _build_ui(self):
        self.spinboxes = []
        main = ttk.Frame(self.root, padding=12)
        main.pack(fill="both", expand=True)

        # ==================== CỘT TRÁI ====================
        left = ttk.LabelFrame(main, text="Boox Note Air — Vùng vẽ & Heatmap Live", padding=10)
        left.grid(row=0, column=0, sticky="ns", padx=(0, 12))

        self.boox_canvas = tk.Canvas(left, width=340, height=330, highlightthickness=0)
        self.boox_canvas.pack()
        self.boox_canvas.bind("<ButtonPress-1>", self.on_canvas_down)
        self.boox_canvas.bind("<B1-Motion>", self.on_canvas_drag)
        self.boox_canvas.bind("<ButtonRelease-1>", self.on_canvas_up)

        self.lbl_hz = tk.Label(left, text="EMR: -- Hz | X/Y thật: -- Hz | Xuất: -- Hz",
                               font=("Monospace", 9, "bold"), pady=5)
        self.lbl_hz.pack(fill="x", pady=(6, 4))

        self.meter_canvas = tk.Canvas(left, width=340, height=44, highlightthickness=0)
        self.meter_canvas.pack(fill="x", pady=(0, 6))

        # Boox Screen Overlay + Heatmap bar
        ovf = ttk.Frame(left, style="Card.TFrame")
        ovf.pack(fill="x", pady=(0, 6))
        ttk.Button(ovf, text="🌐 Live + Deck Boox", command=self.launch_boox_live).pack(side="left", fill="x", expand=True, padx=(0, 4))
        ttk.Button(ovf, text="🖼 PNG 1:1", command=self.export_boox_png).pack(side="left", padx=(0, 4))
        self.var_heatmap = tk.BooleanVar(value=True)
        ttk.Checkbutton(ovf, text="🔥 Heat", variable=self.var_heatmap, command=self.redraw_boox_canvas).pack(side="left")

        # Quick Profiles
        pf = ttk.Frame(left, style="Card.TFrame")
        pf.pack(fill="x", pady=(0, 8))
        ttk.Label(pf, text="Profile:").pack(side="left", padx=(0, 6))
        self.var_profile = tk.StringVar()
        self.cb_profile = ttk.Combobox(pf, textvariable=self.var_profile, state="readonly", width=21)
        self.cb_profile.pack(side="left", fill="x", expand=True)
        self.cb_profile.bind("<<ComboboxSelected>>", self.on_profile_selected)
        ttk.Button(pf, text="Lưu", width=4, command=self.save_custom_profile).pack(side="left", padx=(4, 0))

        self.btn_toggle = ttk.Button(left, text="▶ BẮT ĐẦU KẾT NỐI BOOX",
                                     style="Start.TButton", command=self.toggle_engine)
        self.btn_toggle.pack(fill="x")

        # ==================== CỘT PHẢI (5 TABS) ====================
        nb = ttk.Notebook(main)
        nb.grid(row=0, column=1, sticky="nsew")
        self.nb = nb

        t_mon = ttk.Frame(nb, padding=10, style="Card.TFrame")
        t_area = ttk.Frame(nb, padding=10, style="Card.TFrame")
        t_pen = ttk.Frame(nb, padding=10, style="Card.TFrame")
        t_lab = ttk.Frame(nb, padding=10, style="Card.TFrame")
        t_sys = ttk.Frame(nb, padding=10, style="Card.TFrame")
        self.t_lab = t_lab

        nb.add(t_mon, text="1. Màn hình")
        nb.add(t_area, text="2. Vùng vẽ")
        nb.add(t_pen, text="3. Bút & DSP")
        nb.add(t_lab, text="4. Jitter & Deck")
        nb.add(t_sys, text="5. Kết nối")
        nb.bind("<<NotebookTabChanged>>", self.on_tab_changed)

        # ---------- TAB 1: MÀN HÌNH ----------
        ttk.Label(t_mon, text="Bấm trực tiếp vào Màn 1 / Màn 2 bên dưới để khóa con trỏ:").pack(anchor="w")
        self.mon_canvas = tk.Canvas(t_mon, width=445, height=130, highlightthickness=0, cursor="hand2")
        self.mon_canvas.pack(pady=(6, 8))
        self.mon_canvas.bind("<Button-1>", self.on_monitor_canvas_click)

        row_m = ttk.Frame(t_mon, style="Card.TFrame")
        row_m.pack(fill="x", pady=(0, 10))
        self.var_mon = tk.StringVar()
        self.cb_mon = ttk.Combobox(row_m, textvariable=self.var_mon, state="readonly", width=43)
        self.cb_mon.pack(side="left", fill="x", expand=True)
        self.cb_mon.bind("<<ComboboxSelected>>", self.on_monitor_changed)
        ttk.Button(row_m, text="Quét lại", command=self.rescan_monitors).pack(side="left", padx=(6, 0))

        f_sub = ttk.LabelFrame(t_mon, text="Vùng xuất trên màn hình đã chọn (Screen Area %)", padding=8)
        f_sub.pack(fill="x")
        self.var_sx = tk.DoubleVar(value=self.cfg["scr_x"])
        self.var_sy = tk.DoubleVar(value=self.cfg["scr_y"])
        self.var_sw = tk.DoubleVar(value=self.cfg["scr_w"])
        self.var_sh = tk.DoubleVar(value=self.cfg["scr_h"])

        sg = ttk.Frame(f_sub, style="Card.TFrame")
        sg.pack(fill="x")
        self._add_spin(sg, 0, 0, "Trái X (%):", self.var_sx, 0, 90, 5, self.on_screen_sub_changed)
        self._add_spin(sg, 0, 1, "Trên Y (%):", self.var_sy, 0, 90, 5, self.on_screen_sub_changed)
        self._add_spin(sg, 1, 0, "Rộng W (%):", self.var_sw, 10, 100, 5, self.on_screen_sub_changed)
        self._add_spin(sg, 1, 1, "Cao H (%):", self.var_sh, 10, 100, 5, self.on_screen_sub_changed)

        sb = ttk.Frame(f_sub, style="Card.TFrame")
        sb.pack(fill="x", pady=(8, 0))
        ttk.Button(sb, text="Full 100%", command=lambda: self.set_screen_sub(0, 0, 100, 100)).pack(side="left", padx=(0, 5))
        ttk.Button(sb, text="Giữa 80%", command=lambda: self.set_screen_sub(10, 10, 80, 80)).pack(side="left", padx=(0, 5))
        ttk.Button(sb, text="Nửa trái", command=lambda: self.set_screen_sub(0, 0, 50, 100)).pack(side="left", padx=(0, 5))
        ttk.Button(sb, text="Nửa phải", command=lambda: self.set_screen_sub(50, 0, 50, 100)).pack(side="left")

        # ---------- TAB 2: VÙNG VẼ ----------
        self.rot_map = {
            "90° — Dựng dọc (Cáp USB ở trên)": 90,
            "270° — Dựng dọc (Xoay 180° / Tay trái)": 270,
            "0° — Đặt ngang": 0,
            "180° — Đặt ngang (Xoay 180° / Tay trái)": 180,
        }
        rot_rev = {v: k for k, v in self.rot_map.items()}
        self.var_rot = tk.StringVar(value=rot_rev.get(self.cfg["rot"], "90° — Dựng dọc (Cáp USB ở trên)"))

        r0 = ttk.Frame(t_area, style="Card.TFrame")
        r0.pack(fill="x", pady=(0, 8))
        ttk.Label(r0, text="Góc đặt Boox:").pack(side="left")
        cb_rot = ttk.Combobox(r0, textvariable=self.var_rot, values=list(self.rot_map.keys()), state="readonly", width=35)
        cb_rot.pack(side="right")
        cb_rot.bind("<<ComboboxSelected>>", lambda e: self.on_rot_changed())

        r_hand = ttk.Frame(t_area, style="Card.TFrame")
        r_hand.pack(fill="x", pady=(0, 10))
        ttk.Button(r_hand, text="⇄ Đảo Tay Trái / Tay Phải (180°)", command=self.flip_handedness).pack(side="left")
        self.var_flip_x = tk.BooleanVar(value=self.cfg["flip_x"])
        self.var_flip_y = tk.BooleanVar(value=self.cfg["flip_y"])
        ttk.Checkbutton(r_hand, text="Lật X", variable=self.var_flip_x, command=self.push_live_config).pack(side="right")
        ttk.Checkbutton(r_hand, text="Lật Y", variable=self.var_flip_y, command=self.push_live_config).pack(side="right", padx=(0, 8))

        f_mm = ttk.LabelFrame(t_area, text="Tọa độ chính xác trên mặt kính Boox (mm)", padding=8)
        f_mm.pack(fill="x", pady=(0, 10))
        self.var_w = tk.DoubleVar(value=self.cfg["area_w"])
        self.var_h = tk.DoubleVar(value=self.cfg["area_h"])
        self.var_x = tk.DoubleVar(value=self.cfg["off_x"])
        self.var_y = tk.DoubleVar(value=self.cfg["off_y"])

        ag = ttk.Frame(f_mm, style="Card.TFrame")
        ag.pack(fill="x")
        self.sp_w = self._add_spin(ag, 0, 0, "Rộng W (mm):", self.var_w, 20, 300, 1, self.on_width_changed)
        self.sp_h = self._add_spin(ag, 0, 1, "Cao H (mm):", self.var_h, 15, 300, 1, self.on_area_changed)
        self.sp_x = self._add_spin(ag, 1, 0, "Cách trái X:", self.var_x, 0, 280, 1, self.on_area_changed)
        self.sp_y = self._add_spin(ag, 1, 1, "Cách trên Y:", self.var_y, 0, 280, 1, self.on_area_changed)

        self.var_lock_ratio = tk.BooleanVar(value=self.cfg["lock_ratio"])
        ttk.Checkbutton(f_mm, text="Khóa tỷ lệ khung hình theo màn hình mục tiêu (Tránh méo tròn)",
                        variable=self.var_lock_ratio, command=self.on_width_changed).pack(anchor="w", pady=(6, 0))

        f_pre = ttk.LabelFrame(t_area, text="Preset nhanh", padding=8)
        f_pre.pack(fill="x")
        p1 = ttk.Frame(f_pre, style="Card.TFrame")
        p1.pack(fill="x", pady=(0, 6))
        ttk.Button(p1, text="80 × 45 mm", command=lambda: self.apply_area_preset(80, 45)).pack(side="left", padx=(0, 5))
        ttk.Button(p1, text="96 × 54 mm (osu!)", command=lambda: self.apply_area_preset(96, 54)).pack(side="left", padx=(0, 5))
        ttk.Button(p1, text="120 × 67.5 mm", command=lambda: self.apply_area_preset(120, 67.5)).pack(side="left")
        p2 = ttk.Frame(f_pre, style="Card.TFrame")
        p2.pack(fill="x")
        ttk.Button(p2, text="Đẩy lên trên (Kê cổ tay)", command=self.preset_top_wrist).pack(side="left", padx=(0, 5))
        ttk.Button(p2, text="Căn giữa", command=self.preset_center).pack(side="left", padx=(0, 5))
        ttk.Button(p2, text="Full màn Boox", command=self.preset_full).pack(side="left")

        # ---------- TAB 3: BÚT & BỘ LỌC DSP ----------
        self.mode_map = {
            "osu! Gaming — Absolute (Khóa màn hình, 0ms)": 0,
            "Artist / Vẽ — Stylus (4096 lực nhấn + Nghiêng)": 1,
            "Mouse / Trackpad — Tọa độ tương đối": 2,
            "Official Wacom CTL-672 — OpenTabletDriver / Native Wacom": 3,
        }
        mode_rev = {v: k for k, v in self.mode_map.items()}
        self.var_mode = tk.StringVar(value=mode_rev.get(self.cfg["mode"], "osu! Gaming — Absolute (Khóa màn hình, 0ms)"))

        rm = ttk.Frame(t_pen, style="Card.TFrame")
        rm.pack(fill="x", pady=(0, 6))
        ttk.Label(rm, text="Chế độ:").pack(side="left")
        cb_mode = ttk.Combobox(rm, textvariable=self.var_mode, values=list(self.mode_map.keys()), state="readonly", width=44)
        cb_mode.pack(side="right")
        cb_mode.bind("<<ComboboxSelected>>", self.on_mode_changed)

        self.hz_map = {
            "Raw (0ms trễ — Đẩy thẳng >300Hz gốc)": 0,
            "120 Hz (Nội suy đồng bộ 120Hz)": 120,
            "240 Hz (Nội suy 240Hz)": 240,
            "500 Hz (Nội suy 500Hz)": 500,
        }
        hz_rev = {v: k for k, v in self.hz_map.items()}
        self.var_out_hz = tk.StringVar(value=hz_rev.get(self.cfg["out_hz"], "Raw (0ms trễ — Đẩy thẳng >300Hz gốc)"))

        rh = ttk.Frame(t_pen, style="Card.TFrame")
        rh.pack(fill="x", pady=(0, 6))
        ttk.Label(rh, text="Tần số xuất:").pack(side="left")
        cb_hz = ttk.Combobox(rh, textvariable=self.var_out_hz, values=list(self.hz_map.keys()), state="readonly", width=36)
        cb_hz.pack(side="right")
        cb_hz.bind("<<ComboboxSelected>>", lambda e: self.push_live_config())

        # DSP Filter selector
        f_dsp = ttk.LabelFrame(t_pen, text="Bộ lọc DSP cấp nhân (C Engine — Áp dụng tức thì)", padding=8)
        f_dsp.pack(fill="x", pady=(2, 8))

        self.filter_map = {
            "0. Raw — Tắt bộ lọc (0ms tuyệt đối)": 0,
            "1. Radial Follow — Khử rung lõi, 0ms khi vẩy (osu!)": 1,
            "2. 1-Euro Filter — Mượt nét chậm, nhạy vẩy nhanh (Vẽ)": 2,
            "3. Anti-Chatter — Lọc rung Hover nhẹ": 3,
        }
        f_rev = {v: k for k, v in self.filter_map.items()}
        self.var_filter = tk.StringVar(value=f_rev.get(self.cfg["filter_type"], "0. Raw — Tắt bộ lọc (0ms tuyệt đối)"))

        cb_f = ttk.Combobox(f_dsp, textvariable=self.var_filter, values=list(self.filter_map.keys()), state="readonly", width=46)
        cb_f.pack(fill="x", pady=(0, 6))
        cb_f.bind("<<ComboboxSelected>>", self.on_filter_changed)

        self.var_fp1 = tk.DoubleVar(value=self.cfg["filter_p1"])
        self.var_fp2 = tk.DoubleVar(value=self.cfg["filter_p2"])

        rf1 = ttk.Frame(f_dsp, style="Card.TFrame")
        rf1.pack(fill="x", pady=2)
        self.lbl_fp1_name = ttk.Label(rf1, text="Tham số 1:", width=19)
        self.lbl_fp1_name.pack(side="left")
        self.lbl_fp1_val = ttk.Label(rf1, text="0.15", width=7, anchor="e")
        self.lbl_fp1_val.pack(side="right")
        self.sc_fp1 = ttk.Scale(rf1, from_=0.0, to=1.5, variable=self.var_fp1, command=self.on_fp_slide)
        self.sc_fp1.pack(side="right", fill="x", expand=True, padx=6)

        rf2 = ttk.Frame(f_dsp, style="Card.TFrame")
        rf2.pack(fill="x", pady=2)
        self.lbl_fp2_name = ttk.Label(rf2, text="Tham số 2:", width=19)
        self.lbl_fp2_name.pack(side="left")
        self.lbl_fp2_val = ttk.Label(rf2, text="0.90", width=7, anchor="e")
        self.lbl_fp2_val.pack(side="right")
        self.sc_fp2 = ttk.Scale(rf2, from_=0.2, to=3.0, variable=self.var_fp2, command=self.on_fp_slide)
        self.sc_fp2.pack(side="right", fill="x", expand=True, padx=6)

        # Stylus / Pressure / Mouse
        self.btn1_map = {
            "Vô hiệu hóa (Khuyên dùng khi chơi osu!)": 0,
            "Chuột phải / Stylus Button 1": 1,
            "Chuột giữa / Stylus Button 2": 2,
            "Chuyển nhanh sang Tẩy (Eraser)": 3,
        }
        b1_rev = {v: k for k, v in self.btn1_map.items()}
        self.var_btn1 = tk.StringVar(value=b1_rev.get(self.cfg["btn1_act"], "Vô hiệu hóa (Khuyên dùng khi chơi osu!)"))
        rb = ttk.Frame(t_pen, style="Card.TFrame")
        rb.pack(fill="x", pady=(0, 6))
        ttk.Label(rb, text="Nút thân bút:").pack(side="left")
        cb_b1 = ttk.Combobox(rb, textvariable=self.var_btn1, values=list(self.btn1_map.keys()), state="readonly", width=36)
        cb_b1.pack(side="right")
        cb_b1.bind("<<ComboboxSelected>>", lambda e: self.push_live_config())

        self.var_gamma = tk.DoubleVar(value=self.cfg["p_gamma"])
        self.var_thresh = tk.DoubleVar(value=self.cfg["tip_thresh"])
        self.var_msens = tk.DoubleVar(value=self.cfg["mouse_sens"])
        self.lbl_gamma = self._add_slider(t_pen, "Lực nhấn (Gamma):", self.var_gamma, 0.4, 2.5, "{:.2f}")
        self.lbl_thresh = self._add_slider(t_pen, "Ngưỡng chạm ngòi:", self.var_thresh, 0, 600, "{:.0f}")
        self.lbl_msens = self._add_slider(t_pen, "Tốc độ Mouse Mode:", self.var_msens, 0.3, 4.0, "{:.1f}x")

        self.var_no_click = tk.BooleanVar(value=self.cfg["no_click"])
        ttk.Checkbutton(t_pen, text="Khóa click đầu bút (Cho phép tì kính Drag 0ms không đè Z/X)",
                        variable=self.var_no_click, command=self.push_live_config).pack(anchor="w", pady=(6, 0))

        # ---------- TAB 4: JITTER LAB, HEATMAP & STREAM DECK ----------
        f_jit = ttk.LabelFrame(t_lab, text="Đo độ ổn định cáp USB / Wi-Fi (Real X/Y Hz & Jitter ms)", padding=8)
        f_jit.pack(fill="x", pady=(0, 8))

        self.graph_canvas = tk.Canvas(f_jit, width=425, height=130, highlightthickness=0)
        self.graph_canvas.pack()

        self.lbl_jit_stats = ttk.Label(
            f_jit, text="Khoảng gói TB: -- ms  |  Jitter: -- ms  |  Đỉnh gai: -- ms",
            font=("Monospace", 9, "bold")
        )
        self.lbl_jit_stats.pack(anchor="w", pady=(6, 0))

        f_hm = ttk.LabelFrame(t_lab, text="Bản đồ nhiệt vùng vẩy tay (Heatmap trên khung trái)", padding=8)
        f_hm.pack(fill="x", pady=(0, 8))
        hmr = ttk.Frame(f_hm, style="Card.TFrame")
        hmr.pack(fill="x")
        self.lbl_hm_count = ttk.Label(hmr, text="Đã ghi: 0 mẫu tọa độ")
        self.lbl_hm_count.pack(side="left")
        ttk.Button(hmr, text="🧹 Xóa Heatmap", command=self.clear_heatmap).pack(side="right")

        f_sd = ttk.LabelFrame(t_lab, text="Boox Touch Stream Deck (Thử phím ảo / Mở trên Boox)", padding=8)
        f_sd.pack(fill="x")
        ttk.Label(f_sd, text="Bấm 'Live + Deck Boox' để hiện dãy nút dưới vùng kê cổ tay.\nGiữ tắt Hand Touch, chỉ cần chấm đầu bút xuống nút để kích hoạt:",
                  font=("Sans", 9)).pack(anchor="w", pady=(0, 6))
        sdr = ttk.Frame(f_sd, style="Card.TFrame")
        sdr.pack(fill="x")
        ttk.Button(sdr, text="👁 Test Shift+Tab", command=lambda: self.send_macro("OSU_HUD")).pack(side="left", padx=(0, 4))
        ttk.Button(sdr, text="↩ Test Undo", command=lambda: self.send_macro("UNDO")).pack(side="left", padx=(0, 4))
        ttk.Button(sdr, text="🔄 Test Retry (~)", command=lambda: self.send_macro("OSU_RETRY")).pack(side="left", padx=(0, 4))
        ttk.Button(sdr, text="⇄ Đổi Profile", command=self.cycle_profile).pack(side="right")

        # ---------- TAB 5: KẾT NỐI (USB / WI-FI) & HỆ THỐNG ----------
        f_conn = ttk.LabelFrame(t_sys, text="Kết nối USB (0ms osu!) & ADB Wi-Fi (Vẽ không dây)", padding=8)
        f_conn.pack(fill="x", pady=(0, 8))

        rc1 = ttk.Frame(f_conn, style="Card.TFrame")
        rc1.pack(fill="x", pady=(0, 6))
        ttk.Label(rc1, text="Đích ADB:").pack(side="left", padx=(0, 6))
        self.var_adb_target = tk.StringVar(value=self.cfg.get("adb_target", "AUTO"))
        ent_adb = ttk.Entry(rc1, textvariable=self.var_adb_target, width=24)
        ent_adb.pack(side="left", fill="x", expand=True, padx=(0, 6))
        ttk.Button(rc1, text="🔌 Về USB", command=self.switch_to_usb).pack(side="right")

        rc2 = ttk.Frame(f_conn, style="Card.TFrame")
        rc2.pack(fill="x")
        ttk.Button(rc2, text="📡 Kích hoạt ADB Wi-Fi từ cáp USB", command=self.enable_adb_wifi).pack(side="left", fill="x", expand=True, padx=(0, 6))
        ttk.Button(rc2, text="Reset ADB", command=self.restart_adb).pack(side="right")

        rt = ttk.Frame(t_sys, style="Card.TFrame")
        rt.pack(fill="x", pady=(0, 8))
        ttk.Label(rt, text="Giao diện (Theme):").pack(side="left")
        self.var_theme = tk.StringVar(value=self.cfg.get("theme", "Dark (Catppuccin)"))
        cb_th = ttk.Combobox(rt, textvariable=self.var_theme, values=list(THEMES.keys()), state="readonly", width=26)
        cb_th.pack(side="right")
        cb_th.bind("<<ComboboxSelected>>", self.on_theme_changed)

        f_diag = ttk.LabelFrame(t_sys, text="Trạng thái hệ thống", padding=8)
        f_diag.pack(fill="both", expand=True)
        self.txt_diag = tk.Text(f_diag, height=8, width=50, font=("Monospace", 9), relief="flat", state="disabled")
        self.txt_diag.pack(fill="both", expand=True, pady=(0, 6))

        db = ttk.Frame(f_diag, style="Card.TFrame")
        db.pack(fill="x")
        ttk.Button(db, text="Kiểm tra lại", command=self.check_diagnostics).pack(side="left")
        btn_txt = "Copy lệnh cài ADB (winget)" if IS_WINDOWS else "Copy lệnh tắt làm mượt libinput"
        ttk.Button(db, text=btn_txt, command=self.copy_quirk_cmd).pack(side="right")

    def _add_spin(self, parent, r, c, label, var, lo, hi, inc, cmd):
        ttk.Label(parent, text=label).grid(row=r, column=c * 2, sticky="w", padx=(0, 4), pady=3)
        sp = tk.Spinbox(parent, from_=lo, to=hi, increment=inc, textvariable=var, width=7, relief="flat", command=cmd)
        sp.grid(row=r, column=c * 2 + 1, sticky="w", padx=(0, 14), pady=3)
        sp.bind("<Return>", lambda e: cmd())
        sp.bind("<FocusOut>", lambda e: cmd())
        self.spinboxes.append(sp)
        return sp

    def _add_slider(self, parent, label, var, lo, hi, fmt):
        row = ttk.Frame(parent, style="Card.TFrame")
        row.pack(fill="x", pady=2)
        ttk.Label(row, text=label, width=18).pack(side="left")
        lbl = ttk.Label(row, text=fmt.format(var.get()), width=6, anchor="e")
        lbl.pack(side="right")

        def on_move(_):
            lbl.config(text=fmt.format(var.get()))
            self.push_live_config()

        ttk.Scale(row, from_=lo, to=hi, variable=var, command=on_move).pack(side="right", fill="x", expand=True, padx=6)
        return lbl

    # ==================== DSP FILTER UI ====================
    def on_filter_changed(self, _=None):
        ft = self.filter_map[self.var_filter.get()]
        if ft == 1:
            self.var_fp1.set(0.15); self.var_fp2.set(0.90)
        elif ft == 2:
            self.var_fp1.set(4.00); self.var_fp2.set(0.35)
        elif ft == 3:
            self.var_fp1.set(0.20); self.var_fp2.set(0.00)
        self.update_filter_ui_labels()
        self.push_live_config()

    def update_filter_ui_labels(self):
        ft = self.filter_map[self.var_filter.get()]
        if ft == 0:
            self.lbl_fp1_name.config(text="Raw Mode (Tắt lọc):")
            self.lbl_fp2_name.config(text="Độ trễ thêm:")
            self.sc_fp1.config(state="disabled")
            self.sc_fp2.config(state="disabled")
            self.lbl_fp1_val.config(text="OFF")
            self.lbl_fp2_val.config(text="0 ms")
        elif ft == 1:
            self.lbl_fp1_name.config(text="Vùng tĩnh lõi (mm):")
            self.lbl_fp2_name.config(text="Ngưỡng bung 0ms (mm):")
            self.sc_fp1.config(state="normal", from_=0.0, to=1.2)
            self.sc_fp2.config(state="normal", from_=0.2, to=3.0)
            self.lbl_fp1_val.config(text=f"{self.var_fp1.get():.2f}")
            self.lbl_fp2_val.config(text=f"{self.var_fp2.get():.2f}")
        elif ft == 2:
            self.lbl_fp1_name.config(text="Mượt chậm (MinCut):")
            self.lbl_fp2_name.config(text="Nhạy vẩy (Beta):")
            self.sc_fp1.config(state="normal", from_=0.5, to=15.0)
            self.sc_fp2.config(state="normal", from_=0.0, to=1.5)
            self.lbl_fp1_val.config(text=f"{self.var_fp1.get():.1f}Hz")
            self.lbl_fp2_val.config(text=f"{self.var_fp2.get():.2f}")
        else:
            self.lbl_fp1_name.config(text="Mức khử rung Hover:")
            self.lbl_fp2_name.config(text="(Không dùng):")
            self.sc_fp1.config(state="normal", from_=0.0, to=1.0)
            self.sc_fp2.config(state="disabled")
            self.lbl_fp1_val.config(text=f"{self.var_fp1.get():.2f}")
            self.lbl_fp2_val.config(text="--")

    def on_fp_slide(self, _=None):
        ft = self.filter_map[self.var_filter.get()]
        if ft == 1 and self.var_fp2.get() < self.var_fp1.get() + 0.05:
            self.var_fp2.set(round(self.var_fp1.get() + 0.1, 2))
        self.update_filter_ui_labels()
        self.push_live_config()

    # ==================== MONITOR & SCREEN SUB-AREA ====================
    def refresh_monitor_combo(self, initial=False):
        labels = [m["label"] for m in self.monitors] + ["Tất cả màn hình (Full Desktop)"]
        self.cb_mon["values"] = labels
        target_idx = 0
        saved_conn = self.cfg.get("monitor_connector", "") if initial else ""
        if saved_conn == "ALL":
            target_idx = len(labels) - 1
        elif saved_conn:
            for i, m in enumerate(self.monitors):
                if m["connector"] == saved_conn:
                    target_idx = i
                    break
        elif len(self.monitors) >= 2:
            target_idx = 1
        self.cb_mon.current(target_idx)

    def rescan_monitors(self):
        self.monitors, self.desk_box = detect_monitors()
        self.refresh_monitor_combo(initial=False)
        self.on_monitor_changed()

    def get_selected_monitor(self):
        idx = self.cb_mon.current()
        return self.monitors[idx] if 0 <= idx < len(self.monitors) else None

    def get_effective_target_norm(self):
        m = self.get_selected_monitor()
        if m:
            bx0, by0, bw, bh = m["mx0"], m["my0"], m["mw"], m["mh"]
            pw, ph = m["w"], m["h"]
        else:
            bx0, by0, bw, bh = 0.0, 0.0, 1.0, 1.0
            _, _, pw, ph = self.desk_box
        sx = max(0.0, min(90.0, self.var_sx.get())) / 100.0
        sy = max(0.0, min(90.0, self.var_sy.get())) / 100.0
        sw = max(10.0, min(100.0 - sx * 100.0, self.var_sw.get())) / 100.0
        sh = max(10.0, min(100.0 - sy * 100.0, self.var_sh.get())) / 100.0
        return bx0 + sx * bw, by0 + sy * bh, sw * bw, sh * bh, (pw * sw) / max(1.0, ph * sh)

    def on_monitor_changed(self, _=None):
        if self.var_lock_ratio.get():
            self.on_width_changed()
        else:
            self.push_live_config()
        self.redraw_monitor_canvas()

    def on_monitor_canvas_click(self, ev):
        for x1, y1, x2, y2, idx in self.mon_hitboxes:
            if x1 <= ev.x <= x2 and y1 <= ev.y <= y2:
                self.cb_mon.current(idx)
                self.on_monitor_changed()
                return

    def set_screen_sub(self, x, y, w, h):
        self.var_sx.set(x); self.var_sy.set(y)
        self.var_sw.set(w); self.var_sh.set(h)
        self.on_screen_sub_changed()

    def on_screen_sub_changed(self):
        sx = max(0.0, min(90.0, self.var_sx.get()))
        sy = max(0.0, min(90.0, self.var_sy.get()))
        sw = max(10.0, min(100.0 - sx, self.var_sw.get()))
        sh = max(10.0, min(100.0 - sy, self.var_sh.get()))
        self.var_sx.set(round(sx, 1)); self.var_sy.set(round(sy, 1))
        self.var_sw.set(round(sw, 1)); self.var_sh.set(round(sh, 1))
        if self.var_lock_ratio.get(): self.on_width_changed()
        else: self.push_live_config()
        self.redraw_monitor_canvas()

    def redraw_monitor_canvas(self):
        c = self.mon_canvas
        c.delete("all")
        self.mon_hitboxes = []
        t = self.theme
        min_x, min_y, dw, dh = self.desk_box
        cw, ch = 445, 130
        s = min((cw - 28) / dw, (ch - 24) / dh)
        ox = (cw - dw * s) / 2.0
        oy = (ch - dh * s) / 2.0
        sel = self.get_selected_monitor()
        sx, sy, sw, sh = self.var_sx.get() / 100.0, self.var_sy.get() / 100.0, self.var_sw.get() / 100.0, self.var_sh.get() / 100.0

        for idx, m in enumerate(self.monitors):
            x1 = ox + (m["x"] - min_x) * s
            y1 = oy + (m["y"] - min_y) * s
            x2 = x1 + m["w"] * s
            y2 = y1 + m["h"] * s
            self.mon_hitboxes.append((x1, y1, x2, y2, idx))
            active = (sel is None) or (sel["connector"] == m["connector"])
            fill = t["accent"] if active else t["ctrl"]
            fg = "#11111b" if active else t["muted"]
            c.create_rectangle(x1 + 2, y1 + 2, x2 - 2, y2 - 2, fill=fill, outline=t["fg"], width=2 if active else 1)
            if sel is not None and sel["connector"] == m["connector"] and (sw < 0.999 or sh < 0.999):
                rx1, ry1 = x1 + sx * (x2 - x1), y1 + sy * (y2 - y1)
                c.create_rectangle(rx1, ry1, rx1 + sw * (x2 - x1), ry1 + sh * (y2 - y1), outline=t["green"], width=2, dash=(4, 2))
            c.create_text((x1 + x2) / 2, (y1 + y2) / 2,
                          text=f"Màn {m['num']} ({'Chính' if m['primary'] else 'Phụ'})\n{m['connector']}\n{m['pw']}×{m['ph']}@{m['hz']:.0f}Hz",
                          fill=fg, font=("Sans", 8, "bold"), justify="center")

    # ==================== BOOX CANVAS, HEATMAP & METERS ====================
    def boox_dims(self):
        rot = self.rot_map[self.var_rot.get()]
        rx = self.boox_info["raw_x_mm"]
        ry = self.boox_info["raw_y_mm"]
        return (ry, rx) if rot in (90, 270) else (rx, ry)

    def _update_area_spin_limits(self):
        bw, bh = self.boox_dims()
        if hasattr(self, "sp_w"):
            self.sp_w.config(to=round(bw, 1))
            self.sp_h.config(to=round(bh, 1))
            self.sp_x.config(to=round(max(0.0, bw - 10.0), 1))
            self.sp_y.config(to=round(max(0.0, bh - 10.0), 1))

    def flip_handedness(self):
        cur = self.rot_map[self.var_rot.get()]
        nxt = {90: 270, 270: 90, 0: 180, 180: 0}.get(cur, 90)
        for k, v in self.rot_map.items():
            if v == nxt: self.var_rot.set(k); break
        self.on_rot_changed()

    def on_rot_changed(self):
        self.clear_heatmap()
        self._update_area_spin_limits()
        self.clamp_area()
        self.redraw_boox_canvas()
        self.push_live_config()

    def on_width_changed(self):
        if self.var_lock_ratio.get():
            _, _, _, _, aspect = self.get_effective_target_norm()
            self.var_h.set(round(max(20.0, self.var_w.get()) / aspect, 1))
        self.on_area_changed()

    def on_area_changed(self):
        self.clamp_area()
        self.redraw_boox_canvas()
        self.push_live_config()

    def apply_area_preset(self, w, h):
        self.var_w.set(w)
        if self.var_lock_ratio.get(): self.on_width_changed()
        else: self.var_h.set(h); self.on_area_changed()
        self.preset_top_wrist()

    def preset_top_wrist(self):
        bw, _ = self.boox_dims()
        self.var_x.set(round(max(0.0, (bw - min(self.var_w.get(), bw)) / 2.0), 1))
        self.var_y.set(20.0)
        self.on_area_changed()

    def preset_center(self):
        bw, bh = self.boox_dims()
        self.var_x.set(round(max(0.0, (bw - self.var_w.get()) / 2.0), 1))
        self.var_y.set(round(max(0.0, (bh - self.var_h.get()) / 2.0), 1))
        self.on_area_changed()

    def preset_full(self):
        bw, bh = self.boox_dims()
        if self.var_lock_ratio.get():
            _, _, _, _, aspect = self.get_effective_target_norm()
            w, h = bw, bw / aspect
            if h > bh: h, w = bh, bh * aspect
            self.var_w.set(round(w, 1)); self.var_h.set(round(h, 1))
        else:
            self.var_w.set(round(bw, 1)); self.var_h.set(round(bh, 1))
        self.preset_center()

    def clamp_area(self):
        bw, bh = self.boox_dims()
        w = max(20.0, min(self.var_w.get(), bw))
        h = max(15.0, min(self.var_h.get(), bh))
        x = max(0.0, min(self.var_x.get(), bw - w))
        y = max(0.0, min(self.var_y.get(), bh - h))
        self.var_w.set(round(w, 1)); self.var_h.set(round(h, 1))
        self.var_x.set(round(x, 1)); self.var_y.set(round(y, 1))

    def canvas_transform(self):
        bw, bh = self.boox_dims()
        cw, ch = 340, 330
        s = min((cw - 40) / bw, (ch - 44) / bh)
        ox = (cw - bw * s) / 2.0
        oy = (ch - bh * s) / 2.0 + 6
        return bw, bh, s, ox, oy

    def clear_heatmap(self):
        self.heat_cells.clear()
        self.heat_max = 1
        self._last_heat_max = 1
        self.heat_samples = 0
        self._heat_rect_ids.clear()
        if hasattr(self, "lbl_hm_count"):
            self.lbl_hm_count.config(text="Đã ghi: 0 mẫu tọa độ")
        self.redraw_boox_canvas()

    def _heat_color(self, cnt):
        ratio = min(1.0, cnt / max(4, self.heat_max))
        return HEAT_PALETTE[min(len(HEAT_PALETTE) - 1, int(ratio * len(HEAT_PALETTE)))]

    def _refresh_heatmap_colors(self):
        c = self.boox_canvas
        for cell, rid in list(self._heat_rect_ids.items()):
            cnt = self.heat_cells.get(cell, 0)
            if cnt > 0:
                c.itemconfigure(rid, fill=self._heat_color(cnt))
        self._last_heat_max = self.heat_max
        self._last_heat_refresh = time.monotonic()

    def record_heatmap(self, mx, my):
        cell_mm = 5.0
        gx, gy = int(mx // cell_mm), int(my // cell_mm)
        val = self.heat_cells.get((gx, gy), 0) + 1
        self.heat_cells[(gx, gy)] = val
        if val > self.heat_max:
            self.heat_max = val
        self.heat_samples += 1
        if self.heat_samples % 15 == 0:
            self.lbl_hm_count.config(text=f"Đã ghi: {self.heat_samples:,} mẫu tọa độ")

        if not self.var_heatmap.get():
            return

        c = self.boox_canvas
        col = self._heat_color(val)
        rid = self._heat_rect_ids.get((gx, gy))
        if rid is not None:
            c.itemconfigure(rid, fill=col)
        else:
            bw, bh, s, ox, oy = self.canvas_transform()
            rx1 = ox + gx * cell_mm * s
            ry1 = oy + gy * cell_mm * s
            rx2 = min(ox + bw * s, rx1 + cell_mm * s)
            ry2 = min(oy + bh * s, ry1 + cell_mm * s)
            if not (rx1 < ox or ry1 < oy or rx1 >= ox + bw * s or ry1 >= oy + bh * s):
                rid = c.create_rectangle(rx1, ry1, rx2, ry2, fill=col, outline="", tags=("heat",))
                self._heat_rect_ids[(gx, gy)] = rid
                c.tag_lower(rid, "area_overlay")
                if self._pen_dot_id is not None:
                    c.tag_raise(self._pen_dot_id)

        now = time.monotonic()
        if (now - self._last_heat_refresh >= 0.5 and
                (self.heat_max > self._last_heat_max * 1.25 or self.heat_max - self._last_heat_max >= 5)):
            self._refresh_heatmap_colors()

    def redraw_boox_canvas(self):
        c = self.boox_canvas
        c.delete("all")
        self._heat_rect_ids.clear()
        self._pen_dot_id = None
        t = self.theme
        bw, bh, s, ox, oy = self.canvas_transform()

        c.create_rectangle(ox - 8, oy - 8, ox + bw * s + 8, oy + bh * s + 8, fill=t["ctrl"], outline=t["muted"], width=2)
        c.create_rectangle(ox, oy, ox + bw * s, oy + bh * s, fill=t["boox"], outline=t["muted"], width=1)
        c.create_text(ox + bw * s / 2, oy - 14, text=f"Mép trên Boox ({bw:.0f} × {bh:.0f} mm)", fill=t["muted"], font=("Sans", 8))

        # Heatmap overlay
        if self.var_heatmap.get() and self.heat_cells:
            cell_mm = 5.0
            for (gx, gy), cnt in self.heat_cells.items():
                rx1 = ox + gx * cell_mm * s
                ry1 = oy + gy * cell_mm * s
                rx2 = min(ox + bw * s, rx1 + cell_mm * s)
                ry2 = min(oy + bh * s, ry1 + cell_mm * s)
                if rx1 < ox or ry1 < oy or rx1 >= ox + bw * s or ry1 >= oy + bh * s:
                    continue
                rid = c.create_rectangle(rx1, ry1, rx2, ry2, fill=self._heat_color(cnt), outline="", tags=("heat",))
                self._heat_rect_ids[(gx, gy)] = rid
            self._last_heat_max = self.heat_max
            self._last_heat_refresh = time.monotonic()

        ax, ay, aw, ah = self.var_x.get(), self.var_y.get(), self.var_w.get(), self.var_h.get()
        x1, y1 = ox + ax * s, oy + ay * s
        x2, y2 = ox + (ax + aw) * s, oy + (ay + ah) * s

        c.create_rectangle(x1, y1, x2, y2, fill="#40a02b", stipple="gray12", outline="#1e66f5", width=2, tags=("area_overlay",))
        cx, cy = (x1 + x2) / 2, (y1 + y2) / 2
        c.create_line(cx - 5, cy, cx + 5, cy, fill="#1e66f5", width=2, tags=("area_overlay",))
        c.create_line(cx, cy - 5, cx, cy + 5, fill="#1e66f5", width=2, tags=("area_overlay",))
        c.create_text(cx, cy - 11, text=f"{aw:.1f} × {ah:.1f} mm", fill=t["boox_txt"], font=("Sans", 8, "bold"), tags=("area_overlay",))

        free_b = bh - (ay + ah)
        if free_b > 24:
            c.create_text(ox + bw * s / 2, oy + (ay + ah + free_b / 2) * s,
                          text=f"Vùng kê cổ tay & Stream Deck ({free_b:.0f} mm)", fill="#6c6f85", font=("Sans", 8), tags=("area_overlay",))

        pmx, pmy, pactive = self.pen_mm
        px, py = ox + pmx * s, oy + pmy * s
        self._pen_dot_id = c.create_oval(
            px - 5, py - 5, px + 5, py + 5,
            fill="#d20f39", outline="#ffffff", width=1.5,
            state="normal" if pactive else "hidden", tags=("pen_dot",)
        )

    def update_pen_dot_only(self, pmx, pmy, pactive):
        if self._pen_dot_id is None:
            self.redraw_boox_canvas()
            return
        c = self.boox_canvas
        if pactive:
            _, _, s, ox, oy = self.canvas_transform()
            px, py = ox + pmx * s, oy + pmy * s
            c.coords(self._pen_dot_id, px - 5, py - 5, px + 5, py + 5)
            c.itemconfigure(self._pen_dot_id, state="normal")
        else:
            c.itemconfigure(self._pen_dot_id, state="hidden")

    def _init_meter_canvas(self):
        c = self.meter_canvas
        c.delete("all")
        t = self.theme
        c.create_text(6, 11, text="Độ cao Hover:", anchor="w", fill=t["muted"], font=("Sans", 8))
        c.create_rectangle(88, 5, 300, 17, fill=t["ctrl"], outline="")
        bar_h = c.create_rectangle(88, 5, 88, 17, fill=t["green"], outline="", state="hidden")
        txt_h = c.create_text(334, 11, text="--", anchor="e", fill=t["fg"], font=("Monospace", 8))

        c.create_text(6, 32, text="Lực nhấn bút:", anchor="w", fill=t["muted"], font=("Sans", 8))
        c.create_rectangle(88, 26, 300, 38, fill=t["ctrl"], outline="")
        bar_p = c.create_rectangle(88, 26, 88, 38, fill=t["accent"], outline="", state="hidden")
        txt_p = c.create_text(334, 32, text="--", anchor="e", fill=t["fg"], font=("Monospace", 8))

        self._meter_items = {
            "bar_hover": bar_h, "txt_hover": txt_h,
            "bar_press": bar_p, "txt_press": txt_p,
        }
        self._last_meter = None

    def redraw_meters(self, pressure, dist, active):
        state = (pressure, dist, bool(active))
        if state == self._last_meter and self._meter_items:
            return
        if not self._meter_items:
            self._init_meter_canvas()
        self._last_meter = state

        c = self.meter_canvas
        t = self.theme
        it = self._meter_items
        if active:
            ratio = max(0.0, min(1.0, dist / 120.0))
            col = t["red"] if ratio > 0.78 else (t["yellow"] if ratio > 0.55 else t["green"])
            c.coords(it["bar_hover"], 88, 5, 88 + 212 * ratio, 17)
            c.itemconfigure(it["bar_hover"], fill=col, state="normal")
            c.itemconfigure(it["txt_hover"], text=f"{dist:3d}")
        else:
            c.itemconfigure(it["bar_hover"], state="hidden")
            c.itemconfigure(it["txt_hover"], text="--")

        if active and pressure > 0:
            c.coords(it["bar_press"], 88, 26, 88 + 212 * min(1.0, pressure / 4095.0), 38)
            c.itemconfigure(it["bar_press"], state="normal")
            c.itemconfigure(it["txt_press"], text=f"{pressure:4d}")
        else:
            c.itemconfigure(it["bar_press"], state="hidden")
            c.itemconfigure(it["txt_press"], text=f"{pressure:4d}" if active else "--")

    def redraw_jitter_graph(self):
        c = self.graph_canvas
        c.delete("all")
        t = self.theme
        W, H = 425, 130
        pad_l, pad_r, pad_t, pad_b = 34, 10, 14, 18
        gw, gh = W - pad_l - pad_r, H - pad_t - pad_b

        for frac, lbl in ((0.0, "400Hz"), (0.5, "200Hz"), (1.0, "0")):
            y = pad_t + frac * gh
            c.create_line(pad_l, y, W - pad_r, y, fill=t["ctrl"], dash=(2, 3))
            c.create_text(pad_l - 4, y, text=lbl, anchor="e", fill=t["muted"], font=("Monospace", 7))

        n = len(self.hist_hz)
        step = gw / max(1, n - 1)
        pts_hz, pts_jit = [], []
        for i, (hz, jit) in enumerate(zip(self.hist_hz, self.hist_jit)):
            x = pad_l + i * step
            y_hz = pad_t + gh - min(1.0, hz / 400.0) * gh
            y_jit = pad_t + gh - min(1.0, jit / 6.0) * gh
            pts_hz.extend([x, y_hz])
            pts_jit.extend([x, y_jit])

        if len(pts_hz) >= 4:
            c.create_line(*pts_hz, fill=t["green"], width=2, smooth=True)
            c.create_line(*pts_jit, fill=t["peach"], width=1.8, smooth=True)

        c.create_text(pad_l + 6, 7, text="━ X/Y Hz thật (0–400)", anchor="w", fill=t["green"], font=("Sans", 8, "bold"))
        c.create_text(W - pad_r, 7, text="━ Jitter ms (0–6ms)", anchor="e", fill=t["peach"], font=("Sans", 8, "bold"))

    def on_canvas_down(self, ev):
        _, _, s, ox, oy = self.canvas_transform()
        mx, my = (ev.x - ox) / s, (ev.y - oy) / s
        ax, ay, aw, ah = self.var_x.get(), self.var_y.get(), self.var_w.get(), self.var_h.get()
        if ax <= mx <= ax + aw and ay <= my <= ay + ah:
            self.drag_origin = (mx - ax, my - ay)
        else:
            self.var_x.set(round(mx - aw / 2, 1))
            self.var_y.set(round(my - ah / 2, 1))
            self.on_area_changed()
            self.drag_origin = (aw / 2, ah / 2)

    def on_canvas_drag(self, ev):
        if not self.drag_origin: return
        _, _, s, ox, oy = self.canvas_transform()
        mx, my = (ev.x - ox) / s, (ev.y - oy) / s
        dx, dy = self.drag_origin
        self.var_x.set(round(mx - dx, 1))
        self.var_y.set(round(my - dy, 1))
        self.on_area_changed()

    def on_canvas_up(self, _):
        self.drag_origin = None
        self.save_storage()

    # ==================== OVERLAY, STREAM DECK & PROFILES ====================
    def launch_boox_live(self):
        self.save_storage()
        target = self.var_adb_target.get().strip() or "AUTO"
        try:
            boox_overlay.open_live_overlay_on_boox(target)
            messagebox.showinfo(
                "Đã mở Khung Live + Stream Deck trên Boox",
                "Trình duyệt trên Boox đang mở khung vẽ & dãy phím Stream Deck (127.0.0.1:18420).\n\n"
                "• Bấm '⛶ Toàn màn hình' trên góc phải màn Boox.\n"
                "• Tắt Hand Touch trong Control Center của Boox để tì cổ tay thoải mái.\n"
                "• Khi cần bấm nút Stream Deck (Retry, Ẩn HUD, Undo...), chỉ cần chấm nhẹ đầu bút xuống nút!"
            )
        except Exception as e:
            messagebox.showerror("Lỗi ADB", f"Không mở được khung Live trên Boox:\n{e}")

    def export_boox_png(self):
        self.save_storage()
        target = self.var_adb_target.get().strip() or "AUTO"
        try:
            w, h = boox_overlay.push_png_to_boox(self.collect_current_settings(), target)
            messagebox.showinfo(
                "Đã đẩy ảnh khung 1:1 lên Boox",
                f"Đã xuất ảnh chuẩn {w}×{h} px tới:\n"
                "• /sdcard/Pictures/BooxArea/boox_area.png (Mở Fullscreen trong Gallery)\n"
                "• /sdcard/noteTemplate/boox_area.png (Template trong app Notes)"
            )
        except Exception as e:
            messagebox.showerror("Lỗi xuất PNG", f"Không đẩy được ảnh sang Boox:\n{e}")

    def handle_overlay_action(self, act):
        if act == "NEXT_PROFILE":
            self.cycle_profile()
        else:
            self.send_macro(act)

    def send_macro(self, name):
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.stdin.write(f"MACRO {name}\n")
                self.proc.stdin.flush()
            except Exception:
                pass
        else:
            self.lbl_hz.config(text="Hãy bấm BẮT ĐẦU kết nối trước khi dùng phím Stream Deck!", fg=self.theme["yellow"])

    def refresh_profile_combo(self):
        names = list(self.profiles.keys())
        self.cb_profile["values"] = names
        if names and self.var_profile.get() not in names:
            self.var_profile.set(names[0])

    def cycle_profile(self):
        names = list(self.profiles.keys())
        if not names: return
        cur = self.var_profile.get()
        idx = (names.index(cur) + 1) % len(names) if cur in names else 0
        self.var_profile.set(names[idx])
        self.on_profile_selected()

    def on_profile_selected(self, _=None):
        p = dict(self.profiles.get(self.var_profile.get()) or {})
        if not p: return
        if "filter_type" not in p and p.get("chatter", 0.0) > 0.01:
            p["filter_type"] = 3
            p["filter_p1"] = p["chatter"]
        for mapping, var, key in (
            (self.rot_map, self.var_rot, "rot"),
            (self.mode_map, self.var_mode, "mode"),
            (self.hz_map, self.var_out_hz, "out_hz"),
            (self.filter_map, self.var_filter, "filter_type"),
            (self.btn1_map, self.var_btn1, "btn1_act"),
        ):
            if key in p:
                for k, v in mapping.items():
                    if v == p[key]: var.set(k); break
        for var, key in (
            (self.var_w, "area_w"), (self.var_h, "area_h"),
            (self.var_x, "off_x"), (self.var_y, "off_y"),
            (self.var_sx, "scr_x"), (self.var_sy, "scr_y"),
            (self.var_sw, "scr_w"), (self.var_sh, "scr_h"),
            (self.var_lock_ratio, "lock_ratio"), (self.var_no_click, "no_click"),
            (self.var_fp1, "filter_p1"), (self.var_fp2, "filter_p2"),
            (self.var_gamma, "p_gamma"), (self.var_thresh, "tip_thresh"),
            (self.var_msens, "mouse_sens"),
        ):
            if key in p: var.set(p[key])
        self.lbl_gamma.config(text=f"{self.var_gamma.get():.2f}")
        self.lbl_thresh.config(text=f"{self.var_thresh.get():.0f}")
        self.lbl_msens.config(text=f"{self.var_msens.get():.1f}x")
        self.update_filter_ui_labels()
        self.clamp_area()
        self.redraw_boox_canvas()
        self.redraw_monitor_canvas()
        self._sync_overlay_snapshot()
        self.on_mode_changed()

    def save_custom_profile(self):
        name = simpledialog.askstring("Lưu Profile", "Nhập tên Profile mới (VD: osu! 3 sao):", parent=self.root)
        if name and name.strip():
            self.profiles[name.strip()] = self.collect_current_settings()
            self.refresh_profile_combo()
            self.var_profile.set(name.strip())
            self.save_storage()

    # ==================== ADB WI-FI & SYSTEM ====================
    def enable_adb_wifi(self):
        try:
            kw = _subproc_kwargs()
            out = subprocess.check_output(["adb", "shell", "ip", "-f", "inet", "addr", "show", "wlan0"], text=True, timeout=4, **kw)
            m = re.search(r"inet\s+(\d+\.\d+\.\d+\.\d+)/", out)
            if not m:
                out2 = subprocess.check_output(["adb", "shell", "ip", "route"], text=True, timeout=4, **kw)
                m = re.search(r"src\s+(\d+\.\d+\.\d+\.\d+)", out2)
            if not m:
                messagebox.showerror("Không thấy Wi-Fi trên Boox", "Hãy bật Wi-Fi trên Boox cùng mạng với laptop rồi thử lại.")
                return
            ip = m.group(1)
            subprocess.run(["adb", "tcpip", "5555"], check=True, timeout=5, **kw)
            time.sleep(1.2)
            res = subprocess.check_output(["adb", "connect", f"{ip}:5555"], text=True, timeout=5, **kw)
            target = f"{ip}:5555"
            self.var_adb_target.set(target)
            self.save_storage()
            self.check_diagnostics()
            messagebox.showinfo(
                "ADB Wi-Fi sẵn sàng!",
                f"Kết quả: {res.strip()}\n\n"
                f"Đã chuyển đích sang {target}. Sensei có thể rút cáp USB và bấm BẮT ĐẦU để vẽ/viết không dây.\n"
                "(Khi try hard osu!, nên cắm lại cáp và bấm '🔌 Về USB' để giữ Jitter thấp nhất.)"
            )
        except Exception as e:
            messagebox.showerror("Lỗi bật ADB Wi-Fi", f"Hãy cắm cáp USB Boox trước khi bấm kích hoạt:\n{e}")

    def switch_to_usb(self):
        self.var_adb_target.set("AUTO")
        self.save_storage()
        if self.proc and self.proc.poll() is None:
            self.stop_engine()
            self.root.after(120, self.start_engine)
        self.check_diagnostics()

    def on_theme_changed(self, _=None):
        self.apply_theme(self.var_theme.get())
        self.save_storage()

    def check_diagnostics(self):
        lines = []
        if IS_WINDOWS:
            lines.append("[OK] OS Backend: Windows SendInput + Windows Ink Pen Injection")
            usbip_bin = _find_usbip_exe()
            lines.append(f"[{'OK' if usbip_bin else 'INFO'}] usbip-win2 (Mode 3 Wacom/OTD): {usbip_bin or 'Chưa cài (cần nếu dùng Mode 3 OTD)'}")
        else:
            uinput_ok = os.access("/dev/uinput", os.W_OK)
            uhid_ok = os.access("/dev/uhid", os.W_OK)
            lines.append(f"[{'OK' if uinput_ok else 'LỖI'}] /dev/uinput: {'Sẵn sàng (Pointer + Stream Deck)' if uinput_ok else 'Chưa có quyền (make install-udev)'}")
            lines.append(f"[{'OK' if uhid_ok else 'CẢNH BÁO'}] /dev/uhid (Mode 3 Wacom/OTD): {'Sẵn sàng' if uhid_ok else 'Chưa có quyền (make install-udev)'}")
        lines.append(f"[{'OK' if os.path.exists(ENGINE_PATH) else 'LỖI'}] Engine v4: {ENGINE_PATH}")
        target = self.var_adb_target.get().strip() or "AUTO"
        lines.append(f"[OK] Đích ADB hiện tại: {target}")
        adb_bin = shutil.which("adb")
        if IS_WINDOWS and not adb_bin:
            lines.append("[LỖI] ADB: Chưa có adb.exe trong PATH (winget install Google.PlatformTools)")
        else:
            try:
                adb_out = subprocess.check_output(["adb", "devices"], text=True, timeout=3, **_subproc_kwargs())
                devs = [l.split()[0] for l in adb_out.splitlines()[1:] if "\tdevice" in l]
                lines.append(f"[{'OK' if devs else 'CẢNH BÁO'}] Thiết bị ADB ({len(devs)}): {', '.join(devs) if devs else 'Chưa thấy máy'}")
                if devs:
                    info = detect_emr_info(target)
                    self.boox_info = info
                    self._detected_emr = (info["dev"], info["name"])
                    self._update_area_spin_limits()
                    self.redraw_boox_canvas()
                    self._sync_overlay_snapshot()
                    lines.append(
                        f"[OK] EMR Node: {info['dev']} ({info['name']} · "
                        f"{info['long_mm']:.1f}×{info['short_mm']:.1f} mm · {info['raw_max_p']} lvl)"
                    )
            except Exception as e:
                lines.append(f"[LỖI] ADB: {e}")
        for m in self.monitors:
            lines.append(f"  • Màn {m['num']}: {m['connector']} ({m['w']}x{m['h']} logic @ {m['x']},{m['y']})")

        self.txt_diag.config(state="normal")
        self.txt_diag.delete("1.0", "end")
        self.txt_diag.insert("1.0", "\n".join(lines))
        self.txt_diag.config(state="disabled")

    def restart_adb(self):
        self.stop_engine()
        kw = _subproc_kwargs()
        subprocess.run(["adb", "kill-server"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **kw)
        subprocess.run(["adb", "start-server"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, **kw)
        self.check_diagnostics()

    def copy_quirk_cmd(self):
        if IS_WINDOWS:
            cmd = "winget install Google.PlatformTools"
            self.root.clipboard_clear()
            self.root.clipboard_append(cmd)
            messagebox.showinfo(
                "Đã copy lệnh cài ADB",
                "Đã copy 'winget install Google.PlatformTools' vào clipboard.\n\n"
                "Lưu ý khi chơi osu!stable trên Windows:\n"
                "Hãy TẮT 'Raw Input' trong cài đặt osu! để con trỏ Absolute từ Boox hoạt động chuẩn xác."
            )
            return
        cmd = (
            "sudo mkdir -p /etc/libinput && printf '[Boox Note Air EMR]\\n"
            "MatchName=Boox Note Air EMR*\\nAttrTabletSmoothing=0\\n' "
            "| sudo tee /etc/libinput/local-overrides.quirks"
        )
        self.root.clipboard_clear()
        self.root.clipboard_append(cmd)
        messagebox.showinfo("Đã copy lệnh", "Đã copy lệnh tắt libinput smoothing vào clipboard.")

    # ==================== ENGINE CONTROL ====================
    def build_cfg_args(self, include_head_tail=True):
        mx0, my0, mw, mh, _ = self.get_effective_target_norm()
        mid = [
            str(self.rot_map[self.var_rot.get()]),
            f"{self.var_w.get():.2f}", f"{self.var_h.get():.2f}",
            f"{self.var_x.get():.2f}", f"{self.var_y.get():.2f}",
            f"{mx0:.6f}", f"{my0:.6f}", f"{mw:.6f}", f"{mh:.6f}",
            "1" if self.var_no_click.get() else "0",
            str(self.filter_map[self.var_filter.get()]),
            f"{self.var_fp1.get():.3f}", f"{self.var_fp2.get():.3f}",
            str(self.hz_map[self.var_out_hz.get()]),
            str(self.btn1_map[self.var_btn1.get()]),
            f"{self.var_gamma.get():.2f}",
            str(int(self.var_thresh.get())),
            f"{self.var_msens.get():.2f}",
            "1" if self.var_flip_x.get() else "0",
            "1" if self.var_flip_y.get() else "0",
        ]
        if include_head_tail:
            target = self.var_adb_target.get().strip() or "AUTO"
            return [str(self.mode_map[self.var_mode.get()])] + mid + [target]
        return mid

    def on_mode_changed(self, _=None):
        self._sync_overlay_snapshot()
        self.save_storage()
        new_mode = self.mode_map[self.var_mode.get()]
        if self.proc and self.proc.poll() is None:
            if new_mode != self.running_mode:
                self.stop_engine()
                self.root.after(120, self.start_engine)
            else:
                self.push_live_config()

    def push_live_config(self):
        self._sync_overlay_snapshot()
        self.schedule_save()
        if self.proc and self.proc.poll() is None:
            try:
                line = "CFG " + " ".join(self.build_cfg_args(include_head_tail=False)) + "\n"
                self.proc.stdin.write(line)
                self.proc.stdin.flush()
            except Exception:
                pass

    def _is_lab_tab_active(self):
        try:
            return self.nb.select() == str(self.t_lab)
        except Exception:
            return False

    def on_tab_changed(self, _=None):
        if self._is_lab_tab_active():
            self.redraw_jitter_graph()

    def _set_engine_telem(self, enabled):
        self._telem_paused = not enabled
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.stdin.write(f"TELEM {1 if enabled else 0}\n")
                self.proc.stdin.flush()
            except Exception:
                pass

    def _on_window_state_event(self, ev):
        if ev.widget is not self.root:
            return
        try:
            st = self.root.state()
        except Exception:
            return
        minimized = st in ("iconic", "withdrawn")
        if minimized and not self._telem_paused:
            self._set_engine_telem(False)
        elif not minimized and self._telem_paused:
            self._set_engine_telem(True)
            self.redraw_boox_canvas()
            if self._is_lab_tab_active():
                self.redraw_jitter_graph()

    def toggle_engine(self):
        if self.proc and self.proc.poll() is None:
            self.stop_engine()
        else:
            self.start_engine()

    def start_engine(self):
        if not os.path.exists(ENGINE_PATH):
            messagebox.showerror("Thiếu boox_engine", f"Không tìm thấy {ENGINE_PATH}")
            return
        self._sync_overlay_snapshot()
        self.save_storage()
        boox_overlay.ensure_server()
        self.running_mode = self.mode_map[self.var_mode.get()]
        self.running_target = self.var_adb_target.get().strip() or "AUTO"
        info = detect_emr_info(self.running_target)
        self.boox_info = info
        self._detected_emr = (info["dev"], info["name"])
        self._update_area_spin_limits()
        dev_path = info["dev"]
        cmd = [ENGINE_PATH] + self.build_cfg_args(include_head_tail=True) + [
            dev_path,
            str(info["raw_max_x"]),
            str(info["raw_max_y"]),
            str(info["raw_max_p"]),
        ]
        try:
            proc = subprocess.Popen(
                cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT, text=True, bufsize=1, **_subproc_kwargs()
            )
            self.proc = proc
        except Exception as e:
            messagebox.showerror("Lỗi khởi chạy", str(e))
            return

        if self._telem_paused:
            self._set_engine_telem(False)
        self.btn_toggle.config(text="■ DỪNG KẾT NỐI", style="Stop.TButton")
        self.lbl_hz.config(text=f"Đang kết nối Boox ({self.running_target} · {dev_path})...", fg=self.theme["yellow"])
        threading.Thread(target=self.read_engine_loop, args=(proc,), daemon=True).start()

    def read_engine_loop(self, proc):
        try:
            for raw_line in proc.stdout:
                line = raw_line.strip()
                if line == "READY":
                    self.msg_q.put(("READY", None))
                elif line.startswith("POS "):
                    p = line.split()
                    if len(p) == 6:
                        self.msg_q.put(("POS", (float(p[1]), float(p[2]), p[3] == "1", int(p[4]), int(p[5]))))
                elif line.startswith("STAT "):
                    p = line.split()
                    if len(p) == 7:
                        self.msg_q.put(("STAT", (int(p[1]), int(p[2]), int(p[3]),
                                                 float(p[4]), float(p[5]), float(p[6]))))
                elif line.startswith("ERR "):
                    self.msg_q.put(("ERR", line[4:]))
        except Exception:
            pass
        self.msg_q.put(("STOPPED", proc))

    def _attach_usbip_win(self, usbip_bin):
        time.sleep(0.15)
        try:
            res = subprocess.run(
                [usbip_bin, "attach", "-r", "127.0.0.1", "-b", "1-1"],
                capture_output=True, text=True, timeout=6, **_subproc_kwargs()
            )
            msg = (res.stdout or res.stderr or "").strip()
            self.msg_q.put(("USBIP_ATTACHED", (res.returncode == 0, msg)))
        except Exception as e:
            self.msg_q.put(("USBIP_ATTACHED", (False, str(e))))

    def _detach_usbip_win(self):
        usbip_bin = _find_usbip_exe()
        if not usbip_bin:
            return
        kw = _subproc_kwargs()
        ports = []
        try:
            out = subprocess.check_output([usbip_bin, "port"], text=True, stderr=subprocess.STDOUT, timeout=3, **kw)
            cur_port = None
            for line in out.splitlines():
                pm = re.match(r"^\s*Port\s+(\d+)\s*:", line, re.IGNORECASE)
                if pm:
                    cur_port = pm.group(1)
                elif cur_port is not None and ("056a:037b" in line.lower() or "1-1" in line):
                    ports.append(cur_port)
                    cur_port = None
        except Exception:
            ports = ["0"]
        for port in ports:
            try:
                subprocess.run([usbip_bin, "detach", "-p", port], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=3, **kw)
            except Exception:
                pass

    def _drain_engine_queue(self):
        latest_pos = None
        latest_stat = None
        while True:
            try:
                kind, payload = self.msg_q.get_nowait()
            except queue.Empty:
                break
            if kind == "POS":
                latest_pos = payload
            elif kind == "STAT":
                latest_stat = payload
            elif kind == "READY":
                if self.running_mode == 3:
                    if IS_WINDOWS:
                        usbip_bin = _find_usbip_exe()
                        if usbip_bin:
                            self.lbl_hz.config(
                                text="Đang gắn Wacom CTL-672 ảo qua usbip-win2...",
                                fg=self.theme["yellow"]
                            )
                            threading.Thread(target=self._attach_usbip_win, args=(usbip_bin,), daemon=True).start()
                        else:
                            self.lbl_hz.config(
                                text="Wacom CTL-672 USB/IP server chạy tại 127.0.0.1:3240 (Cần usbip-win2 để attach)",
                                fg=self.theme["yellow"]
                            )
                    else:
                        self.lbl_hz.config(
                            text="Đã kết nối Wacom CTL-672 (/dev/uhid)! Sẵn sàng cho OpenTabletDriver / Wacom.",
                            fg=self.theme["green"]
                        )
                else:
                    self.lbl_hz.config(
                        text="Đã kết nối v4! Rê bút trên Boox để xem Hz & Heatmap.",
                        fg=self.theme["green"]
                    )
            elif kind == "USBIP_ATTACHED":
                ok, msg = payload
                if ok:
                    self.lbl_hz.config(
                        text="Đã gắn Wacom CTL-672 (056a:037b)! Sẵn sàng cho OpenTabletDriver.",
                        fg=self.theme["green"]
                    )
                else:
                    self.lbl_hz.config(
                        text=f"Lỗi usbip attach ({msg or 'chạy với Admin nếu cần'})",
                        fg=self.theme["yellow"]
                    )
            elif kind == "ERR":
                self.handle_engine_error(payload)
            elif kind == "ACTION":
                self.handle_overlay_action(payload)
            elif kind == "STOPPED":
                self.on_engine_stopped(payload)

        if latest_pos is not None:
            self.update_pos(*latest_pos)
        if latest_stat is not None:
            self.update_stats(*latest_stat)
        self.root.after(25, self._drain_engine_queue)

    def update_pos(self, pmx, pmy, pact, pressure, dist):
        self.pen_mm = (pmx, pmy, pact)
        if pact:
            self.record_heatmap(pmx, pmy)
        lx, ly, la = self.last_drawn_pen
        if pact != la or abs(pmx - lx) >= 0.25 or abs(pmy - ly) >= 0.25:
            self.last_drawn_pen = (pmx, pmy, pact)
            self.update_pen_dot_only(pmx, pmy, pact)
        self.redraw_meters(pressure, dist, pact)

    def update_stats(self, rhz, xyhz, ohz, avg_ms, jit_ms, max_ms):
        fg = self.theme["green"] if xyhz > 0 else self.theme["accent"]
        self.lbl_hz.config(text=f"EMR: {rhz:3d} Hz | X/Y thật: {xyhz:3d} Hz | Xuất: {ohz:3d} Hz", fg=fg)
        self.hist_hz.append(xyhz)
        self.hist_jit.append(jit_ms)
        self.hist_avg.append(avg_ms)
        self.lbl_jit_stats.config(text=f"Khoảng gói TB: {avg_ms:4.2f} ms  |  Jitter: ±{jit_ms:4.2f} ms  |  Đỉnh gai: {max_ms:4.2f} ms")
        if self._is_lab_tab_active():
            self.redraw_jitter_graph()

    def handle_engine_error(self, err):
        if err.startswith("uinput:"):
            messagebox.showerror("Chưa có quyền /dev/uinput", f"Lỗi: {err}\n\nSensei hãy chạy 'make install-udev' và Log out/Log in lại Ubuntu 1 lần.")
        elif err.startswith("uhid:"):
            messagebox.showerror("Chưa có quyền /dev/uhid", f"Lỗi: {err}\n\nMode 3 (Official Wacom CTL-672 / OTD) cần quyền /dev/uhid.\nHãy chạy 'make install-udev' và mở lại app.")
        elif err == "usbip_bind_failed":
            messagebox.showerror("Lỗi cổng USB/IP 3240", "Không mở được cổng 127.0.0.1:3240 cho Wacom CTL-672 ảo. Hãy kiểm tra xem có tiến trình USB/IP nào khác đang chạy không.")
        elif err == "adb_spawn_failed":
            messagebox.showerror("Thiếu adb", "Không chạy được adb.exe — hãy cài Android Platform Tools (winget install Google.PlatformTools) và thêm vào PATH.")
            self.lbl_hz.config(text="Thiếu adb trong PATH", fg=self.theme["red"])
        elif err == "adb_disconnected":
            self.lbl_hz.config(text="Mất kết nối ADB — Kiểm tra cáp USB / Wi-Fi trên Boox", fg=self.theme["red"])
        else:
            self.lbl_hz.config(text=f"Lỗi: {err}", fg=self.theme["red"])

    def stop_engine(self):
        if IS_WINDOWS and self.running_mode == 3:
            self._detach_usbip_win()
        proc = self.proc
        self.proc = None
        if proc and proc.poll() is None:
            try:
                proc.stdin.write("QUIT\n")
                proc.stdin.flush()
            except Exception:
                pass
            try:
                proc.wait(timeout=1.0)
            except Exception:
                proc.terminate()
        self.on_engine_stopped(proc)

    def on_engine_stopped(self, proc=None):
        if proc is not None and self.proc is not None and proc is not self.proc:
            return
        self.proc = None
        self.running_mode = None
        self.pen_mm = (0.0, 0.0, False)
        self.last_drawn_pen = (-999.0, -999.0, False)
        self.btn_toggle.config(text="▶ BẮT ĐẦU KẾT NỐI BOOX", style="Start.TButton")
        self.update_pen_dot_only(0.0, 0.0, False)
        self.redraw_meters(0, 0, False)

    def on_close(self):
        self.save_storage()
        self.stop_engine()
        self.root.destroy()


if __name__ == "__main__":
    _enable_windows_dpi_awareness()
    root = tk.Tk()
    app = BooxStudioV4(root)
    root.mainloop()
