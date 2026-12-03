import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import tkinter as tk
import unittest
import urllib.request

ROOT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if ROOT_DIR not in sys.path:
    sys.path.insert(0, ROOT_DIR)

import boox_gui
import boox_overlay


class BooxCrossPlatformTests(unittest.TestCase):
    def test_engine_path_realpath(self):
        expected_dir = os.path.realpath(ROOT_DIR)
        self.assertEqual(os.path.realpath(boox_gui.APP_DIR), expected_dir)
        expected_name = "boox_engine.exe" if sys.platform == "win32" else "boox_engine"
        self.assertEqual(os.path.realpath(boox_gui.ENGINE_PATH), os.path.join(expected_dir, expected_name))

    def test_engine_self_test(self):
        self.assertTrue(
            os.path.exists(boox_gui.ENGINE_PATH),
            f"Missing compiled engine binary: {boox_gui.ENGINE_PATH}",
        )
        res = subprocess.run(
            [boox_gui.ENGINE_PATH, "--self-test"],
            capture_output=True,
            text=True,
            timeout=10,
        )
        self.assertEqual(res.returncode, 0, msg=f"stderr={res.stderr}\nstdout={res.stdout}")
        self.assertIn("SELF_TEST_OK", res.stdout)

    def test_detect_monitors(self):
        mons, desk_box = boox_gui.detect_monitors()
        self.assertGreaterEqual(len(mons), 1)
        _, _, dw, dh = desk_box
        self.assertGreater(dw, 0)
        self.assertGreater(dh, 0)
        for m in mons:
            self.assertGreater(m["w"], 0)
            self.assertGreater(m["h"], 0)
            self.assertGreaterEqual(m["mx0"], -1e-6)
            self.assertGreaterEqual(m["my0"], -1e-6)
            self.assertLessEqual(m["mx0"] + m["mw"], 1.0 + 1e-6)
            self.assertLessEqual(m["my0"] + m["mh"], 1.0 + 1e-6)

    def test_generate_boox_png(self):
        with tempfile.TemporaryDirectory() as td:
            p_path = os.path.join(td, "portrait.png")
            out_p, pw, ph = boox_overlay.generate_boox_png(
                {"rot": 90, "off_x": 30.6, "off_y": 22.0, "area_w": 96.0, "area_h": 54.0},
                out_path=p_path,
            )
            self.assertEqual((pw, ph), (1404, 1872))
            self.assertTrue(os.path.exists(out_p))
            with open(out_p, "rb") as f:
                self.assertEqual(f.read(8), b"\x89PNG\r\n\x1a\n")

            l_path = os.path.join(td, "landscape.png")
            out_l, lw, lh = boox_overlay.generate_boox_png(
                {"rot": 0, "off_x": 20.0, "off_y": 20.0, "area_w": 96.0, "area_h": 54.0},
                out_path=l_path,
            )
            self.assertEqual((lw, lh), (1872, 1404))
            self.assertTrue(os.path.exists(out_l))

            # Dynamic 13.3" Boox PNG dimensions
            p13_path = os.path.join(td, "maxlumi.png")
            _, w13, h13 = boox_overlay.generate_boox_png(
                {
                    "rot": 0, "off_x": 10.0, "off_y": 10.0, "area_w": 96.0, "area_h": 54.0,
                    "boox_long_mm": 270.34, "boox_short_mm": 202.75,
                    "boox_long_px": 2200, "boox_short_px": 1650,
                },
                out_path=p13_path,
            )
            self.assertEqual((w13, h13), (2200, 1650))

    def test_parse_getevent_emr_models(self):
        sample_13 = """
add device 1: /dev/input/event4
  name:     "wacom_i2c"
  events:
    KEY (0001): BTN_TOOL_PEN BTN_TOUCH BTN_STYLUS
    ABS (0003): ABS_X        : value 0, min 0, max 27034, fuzz 0, flat 0, resolution 100
                ABS_Y        : value 0, min 0, max 20275, fuzz 0, flat 0, resolution 100
                ABS_PRESSURE : value 0, min 0, max 4095, fuzz 0, flat 0, resolution 0
"""
        info = boox_gui.parse_getevent_emr(sample_13, "Physical size: 1650x2200")
        self.assertEqual(info["dev"], "/dev/input/event4")
        self.assertEqual(info["name"], "wacom_i2c")
        self.assertEqual((info["raw_max_x"], info["raw_max_y"], info["raw_max_p"]), (27034, 20275, 4095))
        self.assertAlmostEqual(info["long_mm"], 270.34, places=2)
        self.assertAlmostEqual(info["short_mm"], 202.75, places=2)
        self.assertEqual((info["long_px"], info["short_px"]), (2200, 1650))

    def test_overlay_http_and_sse(self):
        actions = []
        evt = threading.Event()

        def on_action(act):
            actions.append(act)
            evt.set()

        state = {
            "rot": 90, "area_w": 96.0, "area_h": 54.0,
            "off_x": 30.6, "off_y": 22.0, "mode": 0, "profile": "ci-test",
        }
        boox_overlay.set_state_provider(lambda: dict(state))
        boox_overlay.set_action_callback(on_action)
        boox_overlay.ensure_server()
        base = f"http://127.0.0.1:{boox_overlay.OVERLAY_PORT}"

        try:
            with urllib.request.urlopen(f"{base}/", timeout=5) as r:
                self.assertEqual(r.status, 200)
                html = r.read().decode("utf-8")
                self.assertIn("EventSource", html)

            with urllib.request.urlopen(f"{base}/state.json", timeout=5) as r:
                self.assertEqual(r.status, 200)
                data = json.loads(r.read().decode("utf-8"))
                self.assertEqual(data["profile"], "ci-test")

            with urllib.request.urlopen(f"{base}/events", timeout=5) as r:
                self.assertEqual(r.status, 200)
                first = r.readline().decode("utf-8").strip()
                _ = r.readline()
                self.assertTrue(first.startswith("data: "))
                self.assertIn('"profile": "ci-test"', first)

                updated = dict(state, profile="ci-updated")
                boox_overlay.notify_state_changed(updated)
                second = r.readline().decode("utf-8").strip()
                self.assertTrue(second.startswith("data: "))
                self.assertIn('"profile": "ci-updated"', second)

            req = urllib.request.Request(
                f"{base}/action",
                data=json.dumps({"action": "OSU_RETRY"}).encode("utf-8"),
                headers={"Content-Type": "application/json"},
                method="POST",
            )
            with urllib.request.urlopen(req, timeout=5) as r:
                self.assertEqual(r.status, 200)
            self.assertTrue(evt.wait(timeout=2.0))
            self.assertEqual(actions, ["OSU_RETRY"])
        finally:
            boox_overlay.set_state_provider(None)
            boox_overlay.set_action_callback(None)

    def test_gui_headless_smoke(self):
        try:
            root = tk.Tk()
        except tk.TclError as e:
            self.skipTest(f"Tk display unavailable: {e}")
            return

        orig_dir = boox_gui.CONFIG_DIR
        orig_cfg = boox_gui.CONFIG_FILE
        orig_v3 = boox_gui.OLD_V3_FILE
        with tempfile.TemporaryDirectory() as td:
            boox_gui.CONFIG_DIR = td
            boox_gui.CONFIG_FILE = os.path.join(td, "studio_v4.json")
            boox_gui.OLD_V3_FILE = os.path.join(td, "studio_v3.json")
            try:
                app = boox_gui.BooxStudioV4(root)
                app.update_pos(50.0, 50.0, True, 1024, 10)
                app.update_pos(55.0, 52.0, True, 2048, 5)
                app.update_pos(55.0, 52.0, False, 0, 0)
                app.update_stats(300, 280, 280, 3.33, 0.25, 4.10)
                snap = app.get_overlay_state()
                self.assertIn("area_w", snap)
                root.after(150, app.on_close)
                root.mainloop()
                self.assertTrue(os.path.exists(boox_gui.CONFIG_FILE))
            finally:
                boox_gui.CONFIG_DIR = orig_dir
                boox_gui.CONFIG_FILE = orig_cfg
                boox_gui.OLD_V3_FILE = orig_v3

    def test_usbip_wacom_ctl672_protocol(self):
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]

        proc = subprocess.Popen(
            [boox_gui.ENGINE_PATH, "--test-usbip", str(port)],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            bufsize=1,
        )
        try:
            ready = proc.stdout.readline().strip()
            self.assertEqual(ready, f"USBIP_READY {port}")

            def recv_exact(sock, n):
                buf = bytearray()
                while len(buf) < n:
                    chunk = sock.recv(n - len(buf))
                    if not chunk:
                        raise AssertionError(f"EOF after {len(buf)}/{n} bytes")
                    buf.extend(chunk)
                return bytes(buf)

            def submit_urb(sock, seq, direction, ep, setup=b"\x00" * 8, out_data=b"", buf_len=None):
                blen = len(out_data) if (direction == 0 and buf_len is None) else (buf_len or 0)
                hdr = struct.pack(">IIIII", 1, seq, 0x00010002, direction, ep)
                hdr += struct.pack(">Iiiii", 0, blen, 0, 0, 0) + setup
                sock.sendall(hdr + out_data)
                rhdr = recv_exact(sock, 48)
                rcmd, rseq, _, _, _, rstatus, rlen = struct.unpack(">IIIIIii", rhdr[:28])
                self.assertEqual(rcmd, 3)
                self.assertEqual(rseq, seq)
                payload = recv_exact(sock, rlen) if (direction == 1 and rlen > 0) else b""
                return rstatus, payload

            # 1) OP_REQ_DEVLIST -> OP_REP_DEVLIST
            with socket.create_connection(("127.0.0.1", port), timeout=5) as s1:
                s1.sendall(struct.pack(">HHI", 0x0111, 0x8005, 0))
                rep = recv_exact(s1, 328)
                ver, cmd, st, ndev = struct.unpack(">HHII", rep[:12])
                self.assertEqual((ver, cmd, st, ndev), (0x0111, 0x0005, 0, 1))
                busid = rep[268:300].split(b"\x00", 1)[0]
                vid, pid = struct.unpack(">HH", rep[312:316])
                self.assertEqual(busid, b"1-1")
                self.assertEqual((vid, pid), (0x056A, 0x037B))

            # 2) OP_REQ_IMPORT -> URB enumeration + OTD SET_REPORT + Wacom report
            with socket.create_connection(("127.0.0.1", port), timeout=5) as s2:
                s2.sendall(struct.pack(">HHI32s", 0x0111, 0x8003, 0, b"1-1"))
                rep = recv_exact(s2, 320)
                ver, cmd, st = struct.unpack(">HHI", rep[:8])
                self.assertEqual((ver, cmd, st), (0x0111, 0x0003, 0))
                vid, pid = struct.unpack(">HH", rep[308:312])
                self.assertEqual((vid, pid), (0x056A, 0x037B))

                # GET_DESCRIPTOR(DEVICE)
                st, dev = submit_urb(s2, 1, 1, 0, setup=struct.pack("<BBHHH", 0x80, 0x06, 0x0100, 0, 18), buf_len=18)
                self.assertEqual(st, 0)
                self.assertEqual(len(dev), 18)
                d_vid, d_pid = struct.unpack("<HH", dev[8:12])
                self.assertEqual((d_vid, d_pid), (0x056A, 0x037B))

                # GET_DESCRIPTOR(CONFIGURATION)
                st, cfg = submit_urb(s2, 2, 1, 0, setup=struct.pack("<BBHHH", 0x80, 0x06, 0x0200, 0, 34), buf_len=34)
                self.assertEqual(st, 0)
                self.assertEqual(len(cfg), 34)
                rdesc_len = struct.unpack("<H", cfg[25:27])[0]
                self.assertEqual(rdesc_len, 228)
                self.assertEqual(cfg[29], 0x81)

                # GET_DESCRIPTOR(HID_REPORT)
                st, rdesc = submit_urb(s2, 3, 1, 0, setup=struct.pack("<BBHHH", 0x81, 0x06, 0x2200, 0, 228), buf_len=228)
                self.assertEqual(st, 0)
                self.assertEqual(len(rdesc), 228)
                self.assertTrue(rdesc.startswith(b"\x05\x01\x09\x02"))

                # OTD FeatureInitReport ["AgI="] -> SET_REPORT(0x02, 0x02)
                st, _ = submit_urb(
                    s2, 4, 0, 0,
                    setup=struct.pack("<BBHHH", 0x21, 0x09, 0x0302, 0, 2),
                    out_data=b"\x02\x02",
                )
                self.assertEqual(st, 0)

                # Interrupt IN on EP1 -> 10-byte Wacom CTL-672 report
                st, wrep = submit_urb(s2, 5, 1, 1, buf_len=10)
                self.assertEqual(st, 0)
                self.assertEqual(len(wrep), 10)
                self.assertEqual(wrep[0], 0x02)
                self.assertEqual(wrep[1] & 0xE1, 0xE1)
                wx, wy = struct.unpack("<HH", wrep[2:6])
                self.assertEqual((wx, wy), (10000, 5000))

                # CMD_UNLINK -> RET_UNLINK
                uhdr = struct.pack(">IIIII", 2, 6, 0x00010002, 0, 0) + struct.pack(">I", 99) + (b"\x00" * 24)
                s2.sendall(uhdr)
                urep = recv_exact(s2, 48)
                ucmd, useq = struct.unpack(">II", urep[:8])
                self.assertEqual((ucmd, useq), (4, 6))

            rc = proc.wait(timeout=5)
            self.assertEqual(rc, 0)
        finally:
            if proc.stdout:
                proc.stdout.close()
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=2)


if __name__ == "__main__":
    unittest.main()
