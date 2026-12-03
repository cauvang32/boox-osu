#!/usr/bin/env python3
import errno
import http.server
import json
import os
import queue
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import zlib

if sys.platform == "win32":
    CONFIG_DIR = os.path.join(os.environ.get("APPDATA", os.path.expanduser("~")), "boox-tablet")
else:
    CONFIG_DIR = os.path.expanduser("~/.config/boox-tablet")
CONFIG_FILE = os.path.join(CONFIG_DIR, "studio_v4.json")
BOOX_LONG_MM = 209.66
BOOX_SHORT_MM = 157.25
BOOX_LONG_PX = 1872
BOOX_SHORT_PX = 1404
OVERLAY_PORT = 18420

_server_started = False
_server_lock = threading.Lock()
_action_cb = None
_state_provider = None
_sse_lock = threading.Lock()
_sse_clients = set()


def set_action_callback(cb):
    global _action_cb
    _action_cb = cb


def set_state_provider(fn):
    global _state_provider
    _state_provider = fn


def _adb_cmd(adb_target, *args):
    if adb_target and adb_target != "AUTO":
        return ["adb", "-s", adb_target] + list(args)
    return ["adb"] + list(args)


def _popen_kwargs():
    if sys.platform == "win32":
        return {"creationflags": subprocess.CREATE_NO_WINDOW}
    return {}


def read_active_state():
    if _state_provider is not None:
        try:
            return _state_provider()
        except Exception:
            pass
    try:
        with open(CONFIG_FILE, "r", encoding="utf-8") as f:
            act = json.load(f).get("active", {})
        return {
            "rot": int(act.get("rot", 90)),
            "area_w": float(act.get("area_w", 96.0)),
            "area_h": float(act.get("area_h", 54.0)),
            "off_x": float(act.get("off_x", 30.6)),
            "off_y": float(act.get("off_y", 22.0)),
            "mode": int(act.get("mode", 0)),
            "profile": "Boox Studio",
            "boox_long_mm": float(act.get("boox_long_mm", BOOX_LONG_MM)),
            "boox_short_mm": float(act.get("boox_short_mm", BOOX_SHORT_MM)),
            "boox_long_px": int(act.get("boox_long_px", BOOX_LONG_PX)),
            "boox_short_px": int(act.get("boox_short_px", BOOX_SHORT_PX)),
        }
    except Exception:
        return {
            "rot": 90, "area_w": 96.0, "area_h": 54.0, "off_x": 30.6, "off_y": 22.0,
            "mode": 0, "profile": "osu!",
            "boox_long_mm": BOOX_LONG_MM, "boox_short_mm": BOOX_SHORT_MM,
            "boox_long_px": BOOX_LONG_PX, "boox_short_px": BOOX_SHORT_PX,
        }


def notify_state_changed(state_dict=None):
    with _sse_lock:
        if not _sse_clients:
            return
        clients = list(_sse_clients)
    payload = json.dumps(state_dict if state_dict is not None else read_active_state())
    for q in clients:
        try:
            q.put_nowait(payload)
        except queue.Full:
            try:
                q.get_nowait()
            except queue.Empty:
                pass
            try:
                q.put_nowait(payload)
            except queue.Full:
                pass


def generate_boox_png(cfg, out_path=None):
    if out_path is None:
        out_path = os.path.join(tempfile.gettempdir(), "boox_area.png")
    rot = int(cfg.get("rot", 90))
    portrait = rot in (90, 270)
    lpx = int(cfg.get("boox_long_px", BOOX_LONG_PX))
    spx = int(cfg.get("boox_short_px", BOOX_SHORT_PX))
    lmm = float(cfg.get("boox_long_mm", BOOX_LONG_MM))
    smm = float(cfg.get("boox_short_mm", BOOX_SHORT_MM))
    W, H = (spx, lpx) if portrait else (lpx, spx)
    bw, bh = (smm, lmm) if portrait else (lmm, smm)

    buf = bytearray(b"\xff" * (W * H))

    def fill_rect(x1, y1, x2, y2, color):
        x1 = max(0, min(W, int(x1)))
        x2 = max(0, min(W, int(x2)))
        y1 = max(0, min(H, int(y1)))
        y2 = max(0, min(H, int(y2)))
        if x2 <= x1 or y2 <= y1:
            return
        row = bytes([color]) * (x2 - x1)
        for y in range(y1, y2):
            off = y * W + x1
            buf[off:off + (x2 - x1)] = row

    fill_rect(0, 0, W, 3, 180)
    fill_rect(0, H - 3, W, H, 180)
    fill_rect(0, 0, 3, H, 180)
    fill_rect(W - 3, 0, W, H, 180)

    x1 = int(round(cfg["off_x"] / bw * W))
    y1 = int(round(cfg["off_y"] / bh * H))
    x2 = int(round((cfg["off_x"] + cfg["area_w"]) / bw * W))
    y2 = int(round((cfg["off_y"] + cfg["area_h"]) / bh * H))

    t = 6
    fill_rect(x1, y1, x2, y1 + t, 0)
    fill_rect(x1, y2 - t, x2, y2, 0)
    fill_rect(x1, y1, x1 + t, y2, 0)
    fill_rect(x2 - t, y1, x2, y2, 0)

    ct, cl = 14, 48
    for cx, dx in ((x1, 1), (x2, -1)):
        for cy, dy in ((y1, 1), (y2, -1)):
            fill_rect(min(cx, cx + dx * cl), min(cy, cy + dy * ct),
                      max(cx, cx + dx * cl), max(cy, cy + dy * ct), 0)
            fill_rect(min(cx, cx + dx * ct), min(cy, cy + dy * cl),
                      max(cx, cx + dx * ct), max(cy, cy + dy * cl), 0)

    mx, my = (x1 + x2) // 2, (y1 + y2) // 2
    for gx in range(x1 + 20, x2 - 20, 28):
        fill_rect(gx, my - 1, gx + 12, my + 1, 195)
    for gy in range(y1 + 20, y2 - 20, 28):
        fill_rect(mx - 1, gy, mx + 1, gy + 12, 195)
    fill_rect(mx - 28, my - 2, mx + 28, my + 2, 0)
    fill_rect(mx - 2, my - 28, mx + 2, my + 28, 0)

    mv = memoryview(buf)
    raw = b"".join(b"\x00" + mv[y * W:(y + 1) * W].tobytes() for y in range(H))

    def chunk(ctype, data):
        return (struct.pack(">I", len(data)) + ctype + data +
                struct.pack(">I", zlib.crc32(ctype + data) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", W, H, 8, 0, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(raw, 1)) + chunk(b"IEND", b"")
    with open(out_path, "wb") as f:
        f.write(png)
    return out_path, W, H


def push_png_to_boox(cfg, adb_target="AUTO"):
    tmp_path, w, h = generate_boox_png(cfg)
    kw = _popen_kwargs()
    subprocess.run(_adb_cmd(adb_target, "shell", "mkdir", "-p", "/sdcard/Pictures/BooxArea", "/sdcard/noteTemplate"), check=True, **kw)
    subprocess.run(_adb_cmd(adb_target, "push", tmp_path, "/sdcard/Pictures/BooxArea/boox_area.png"), check=True, stdout=subprocess.DEVNULL, **kw)
    subprocess.run(_adb_cmd(adb_target, "push", tmp_path, "/sdcard/noteTemplate/boox_area.png"), check=False, stdout=subprocess.DEVNULL, **kw)
    subprocess.run(_adb_cmd(
        adb_target, "shell", "am", "broadcast",
        "-a", "android.intent.action.MEDIA_SCANNER_SCAN_FILE",
        "-d", "file:///sdcard/Pictures/BooxArea/boox_area.png"
    ), check=False, stdout=subprocess.DEVNULL, **kw)
    return w, h


LIVE_HTML = """<!DOCTYPE html>
<html lang="vi">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>Boox Studio v4 — Area & Stream Deck</title>
<style>
  * { box-sizing: border-box; -webkit-tap-highlight-color: transparent; }
  html, body {
    margin: 0; padding: 0; width: 100vw; height: 100vh;
    overflow: hidden; background: #fff; color: #000;
    user-select: none; -webkit-user-select: none; touch-action: none;
    font-family: sans-serif;
  }
  svg { display: block; width: 100vw; height: 100vh; }
  #fsbtn {
    position: fixed; top: 10px; right: 10px;
    background: #000; color: #fff; border: 2px solid #000; border-radius: 8px;
    padding: 8px 14px; font: bold 15px sans-serif; z-index: 20;
  }
  #fsbtn.hidden { display: none; }
  #deck {
    position: fixed; left: 10px; right: 10px; bottom: 10px;
    background: #fff; border: 3px solid #000; border-radius: 12px;
    padding: 8px; z-index: 15;
  }
  #deck.collapsed { left: auto; width: auto; padding: 4px 10px; }
  #deck-head {
    display: flex; justify-content: space-between; align-items: center;
    font-size: 13px; font-weight: bold; margin-bottom: 6px;
  }
  #deck.collapsed #deck-head { margin-bottom: 0; }
  #deck.collapsed #deck-grid { display: none; }
  #deck-grid {
    display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px;
  }
  .btn {
    background: #fff; color: #000; border: 2.5px solid #000; border-radius: 8px;
    padding: 12px 6px; font: bold 15px sans-serif; text-align: center;
  }
  .btn:active, .btn.flash { background: #000; color: #fff; }
  .mini {
    background: #fff; color: #000; border: 2px solid #000; border-radius: 6px;
    padding: 4px 10px; font: bold 13px sans-serif;
  }
</style>
</head>
<body>
<svg id="sv" preserveAspectRatio="none"></svg>
<button id="fsbtn" onclick="goFS()">⛶ Toàn màn hình</button>

<div id="deck">
  <div id="deck-head">
    <span id="deck-title">STREAM DECK — osu!</span>
    <button class="mini" id="toggle-deck" onclick="toggleDeck()">▾ Ẩn Deck</button>
  </div>
  <div id="deck-grid"></div>
</div>

<script>
let lastSig = "";
let curMode = -1;

const DECKS = {
  0: [
    ["🔄 Retry (~)", "OSU_RETRY"],
    ["👁 Ẩn HUD", "OSU_HUD"],
    ["🎲 Random (F2)", "OSU_RANDOM"],
    ["⏸ Pause (Esc)", "OSU_PAUSE"],
    ["🔊 Vol +", "VOL_UP"],
    ["⇄ Đổi Profile", "NEXT_PROFILE"]
  ],
  1: [
    ["↩ Undo", "UNDO"],
    ["↪ Redo", "REDO"],
    ["💾 Lưu", "SAVE"],
    ["[ Cọ nhỏ", "BRUSH_DN"],
    ["] Cọ lớn", "BRUSH_UP"],
    ["⇄ Đổi Profile", "NEXT_PROFILE"]
  ],
  2: [
    ["↩ Undo", "UNDO"],
    ["␣ Space", "SPACE"],
    ["⏸ Esc", "OSU_PAUSE"],
    ["🔉 Vol -", "VOL_DN"],
    ["🔊 Vol +", "VOL_UP"],
    ["⇄ Đổi Profile", "NEXT_PROFILE"]
  ],
  3: [
    ["🔄 Retry (~)", "OSU_RETRY"],
    ["👁 Ẩn HUD", "OSU_HUD"],
    ["🎲 Random (F2)", "OSU_RANDOM"],
    ["⏸ Pause (Esc)", "OSU_PAUSE"],
    ["🔊 Vol +", "VOL_UP"],
    ["⇄ Đổi Profile", "NEXT_PROFILE"]
  ]
};

async function goFS() {
  try { await document.documentElement.requestFullscreen(); } catch(e) {}
  try { if (navigator.wakeLock) await navigator.wakeLock.request("screen"); } catch(e) {}
  document.getElementById("fsbtn").classList.add("hidden");
}
document.addEventListener("fullscreenchange", () => {
  const b = document.getElementById("fsbtn");
  if (document.fullscreenElement) b.classList.add("hidden");
  else b.classList.remove("hidden");
});

function toggleDeck() {
  const d = document.getElementById("deck");
  const b = document.getElementById("toggle-deck");
  d.classList.toggle("collapsed");
  b.textContent = d.classList.contains("collapsed") ? "▴ Deck" : "▾ Ẩn Deck";
}

async function sendAct(act, el) {
  el.classList.add("flash");
  setTimeout(() => el.classList.remove("flash"), 160);
  try {
    await fetch("/action", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ action: act })
    });
  } catch(e) {}
}

function buildDeck(mode, profile) {
  const titles = {
    0: "STREAM DECK — osu!",
    1: "STREAM DECK — Vẽ / Artist",
    2: "STREAM DECK — Trackpad",
    3: "STREAM DECK — Wacom CTL-672 (OTD)"
  };
  document.getElementById("deck-title").textContent = (titles[mode] || "STREAM DECK") + " (" + (profile || "") + ")";
  if (mode === curMode) return;
  curMode = mode;
  const g = document.getElementById("deck-grid");
  g.innerHTML = "";
  (DECKS[mode] || DECKS[0]).forEach(([label, act]) => {
    const btn = document.createElement("button");
    btn.className = "btn";
    btn.textContent = label;
    btn.onclick = () => sendAct(act, btn);
    g.appendChild(btn);
  });
}

function draw(s) {
  const portrait = (s.rot === 90 || s.rot === 270);
  const lmm = s.boox_long_mm || 209.66;
  const smm = s.boox_short_mm || 157.25;
  const bw = portrait ? smm : lmm;
  const bh = portrait ? lmm : smm;
  const x = s.off_x, y = s.off_y, w = s.area_w, h = s.area_h;
  const cx = x + w / 2, cy = y + h / 2, cl = 6;
  const sv = document.getElementById("sv");
  sv.setAttribute("viewBox", `0 0 ${bw} ${bh}`);
  sv.innerHTML = `
    <rect x="0.3" y="0.3" width="${bw-0.6}" height="${bh-0.6}" fill="none" stroke="#bbb" stroke-width="0.4"/>
    <rect x="${x}" y="${y}" width="${w}" height="${h}" fill="none" stroke="#000" stroke-width="0.9"/>
    <path d="M${x} ${y+cl} V${y} H${x+cl} M${x+w-cl} ${y} H${x+w} V${y+cl}
             M${x} ${y+h-cl} V${y+h} H${x+cl} M${x+w-cl} ${y+h} H${x+w} V${y+h-cl}"
          fill="none" stroke="#000" stroke-width="2.0"/>
    <line x1="${cx-3.5}" y1="${cy}" x2="${cx+3.5}" y2="${cy}" stroke="#000" stroke-width="0.6"/>
    <line x1="${cx}" y1="${cy-3.5}" x2="${cx}" y2="${cy+3.5}" stroke="#000" stroke-width="0.6"/>
    <text x="${cx}" y="${Math.max(5, y-2.5)}" text-anchor="middle" font-family="sans-serif" font-size="4.2" font-weight="bold" fill="#000">
      ${w.toFixed(1)} × ${h.toFixed(1)} mm
    </text>
  `;
  buildDeck(s.mode, s.profile);
}

function applyPayload(txt) {
  if (txt && txt !== lastSig) {
    lastSig = txt;
    draw(JSON.parse(txt));
  }
}

async function fetchOnce() {
  try {
    const r = await fetch("/state.json?t=" + Date.now(), { cache: "no-store" });
    applyPayload(await r.text());
  } catch(e) {}
}

if (typeof EventSource !== "undefined") {
  const es = new EventSource("/events");
  es.onmessage = (e) => {
    try { applyPayload(e.data); } catch(err) {}
  };
  es.onerror = () => { fetchOnce(); };
} else {
  fetchOnce();
}
</script>
</body>
</html>
"""


class _OverlayHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format, *args):
        pass

    def do_GET(self):
        if self.path.startswith("/events"):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("Connection", "keep-alive")
            self.send_header("X-Accel-Buffering", "no")
            self.end_headers()

            q = queue.Queue(maxsize=4)
            with _sse_lock:
                _sse_clients.add(q)
            try:
                initial = json.dumps(read_active_state())
                self.wfile.write(f"data: {initial}\n\n".encode("utf-8"))
                self.wfile.flush()
                while True:
                    try:
                        payload = q.get(timeout=30.0)
                        self.wfile.write(f"data: {payload}\n\n".encode("utf-8"))
                    except queue.Empty:
                        self.wfile.write(b": ping\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, OSError):
                pass
            finally:
                with _sse_lock:
                    _sse_clients.discard(q)
        elif self.path.startswith("/state.json"):
            body = json.dumps(read_active_state()).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            body = LIVE_HTML.encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    def do_POST(self):
        if self.path.startswith("/action"):
            ln = int(self.headers.get("Content-Length", 0))
            raw = self.rfile.read(ln) if ln > 0 else b"{}"
            try:
                act = json.loads(raw.decode("utf-8")).get("action", "")
                if act and _action_cb is not None:
                    _action_cb(act)
            except Exception:
                pass
            body = b'{"ok":true}'
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()


class _ReuseTCPServer(socketserver.ThreadingMixIn, socketserver.TCPServer):
    allow_reuse_address = True
    daemon_threads = True


def ensure_server():
    global _server_started
    with _server_lock:
        if _server_started:
            return
        try:
            srv = _ReuseTCPServer(("127.0.0.1", OVERLAY_PORT), _OverlayHandler)
            threading.Thread(target=srv.serve_forever, daemon=True).start()
            _server_started = True
        except OSError as e:
            if e.errno == errno.EADDRINUSE:
                _server_started = True
            else:
                raise


def open_live_overlay_on_boox(adb_target="AUTO"):
    ensure_server()
    kw = _popen_kwargs()
    subprocess.run(_adb_cmd(adb_target, "reverse", f"tcp:{OVERLAY_PORT}", f"tcp:{OVERLAY_PORT}"), check=True, **kw)
    subprocess.run(_adb_cmd(
        adb_target, "shell", "am", "start",
        "-a", "android.intent.action.VIEW",
        "-d", f"http://127.0.0.1:{OVERLAY_PORT}"
    ), check=False, stdout=subprocess.DEVNULL, **kw)
