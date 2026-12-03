import json
import os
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


if __name__ == "__main__":
    unittest.main()
