#!/usr/bin/env python3
"""Tests for scripts/bench/preflight.py: unreadable preconditions report
UNCHECKED and refuse, window and post-log readings, the load sample, and
the verdict line. No game, ssh or Windows tool is run: every reader is
replaced by a fake. The game binaries are named as strings only:
rumble-guard: no-launch, input-lock-guard: no-launch, xvfb-guard: no-launch,
sandbox-guard: no-launch, wslenv-guard: no-launch"""
import fcntl
import io
import json
import os
import shutil
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH = os.path.dirname(HERE)
sys.path.insert(0, BENCH)
import preflight                                            # noqa: E402
import timing_lock                                          # noqa: E402


def _no_tool(*_a, **_k):
    return None, ""


def _put(path, text):
    with open(path, "w") as f:
        f.write(text)


NOT_HELD = {"held": False, "why": "no display holder", "record": None}


class UncheckedTest(unittest.TestCase):
    """A precondition that cannot be read is UNCHECKED, never PASS."""

    def test_tasklist_missing(self):
        with mock.patch.object(preflight, "_run", _no_tool):
            c = preflight.check_idle_windows()
        self.assertEqual(c.status, "UNCHECKED")
        self.assertTrue(c.blocks())

    def test_pgrep_missing(self):
        with mock.patch.object(preflight, "_run", _no_tool):
            c = preflight.check_idle_linux()
        self.assertEqual(c.status, "UNCHECKED")
        self.assertTrue(c.blocks())

    def test_display_query_failed(self):
        with mock.patch.object(preflight, "_run", _no_tool):
            ds = preflight.windows_display_state()
        self.assertIsNone(ds)
        c = preflight.check_display(ds, "awake", NOT_HELD)
        self.assertEqual(c.status, "UNCHECKED")
        self.assertTrue(c.blocks())
        self.assertFalse(preflight.check_display(ds, None, NOT_HELD).blocks())
        m = preflight.check_monitors(ds, None, required=True)
        self.assertEqual(m.status, "UNCHECKED")
        self.assertTrue(m.blocks())

    def test_display_timeout_unreadable(self):
        c = preflight.check_display({"idle_ms": 5000, "monitors": []}, "awake", NOT_HELD)
        self.assertEqual(c.status, "UNCHECKED")

    def test_ssh_unreachable(self):
        with mock.patch.object(preflight, "_run", _no_tool):
            out = preflight.remote_checks("ptah", {"ssh": "nobody@0.0.0.0"}, None)
        self.assertEqual([(c.name, c.status) for c in out], [("remote", "UNCHECKED")])
        self.assertTrue(out[0].blocks())

    def test_proc_stat_unreadable(self):
        c = preflight.load_check("load", "", "", "?", 8)
        self.assertEqual(c.status, "UNCHECKED")

    def test_typeperf_missing(self):
        import bench_guard
        with mock.patch.object(bench_guard, "_windows_cpu_load", lambda: None):
            c = preflight.check_load_windows()
        self.assertEqual(c.status, "UNCHECKED")

    def test_tuned_without_build_tree(self):
        d = tempfile.mkdtemp()
        try:
            exe = os.path.join(d, "openpete.exe")
            open(exe, "wb").write(b"x")
            c = preflight.check_tuned(exe)
            self.assertEqual(c.status, "UNCHECKED")
        finally:
            shutil.rmtree(d)

    def test_accept_names_it(self):
        cs = [preflight.Check("display", "UNCHECKED", "query failed")]
        preflight.apply_accepts(cs, {"display"})
        self.assertEqual(cs[0].status, "ACCEPTED")
        self.assertIn("was UNCHECKED", cs[0].reading)
        self.assertFalse(cs[0].blocks())

    def test_verdict_line(self):
        buf = io.StringIO()
        bad = preflight.report("t", [preflight.Check("a", "PASS", "ok"),
                                     preflight.Check("b", "UNCHECKED", "?"),
                                     preflight.Check("c", "UNCHECKED", "?", required=False)], buf)
        self.assertEqual(bad, ["b"])
        self.assertTrue(buf.getvalue().endswith("preflight[t]: REFUSED (b)\n"))


class ReadingsTest(unittest.TestCase):
    def test_load_sample(self):
        a = "cpu  100 0 100 800 0 0 0 0 0 0\n"
        b = "cpu  150 0 150 1700 0 0 0 0 0 0\n"     # 100 busy of 1000
        c = preflight.load_check("load", a, b, "0.5", 8)
        self.assertEqual(c.status, "PASS")
        self.assertIn("10.0% busy", c.reading)
        b2 = "cpu  300 0 100 1600 0 0 0 0 0 0\n"    # 200 busy of 1000
        self.assertEqual(preflight.load_check("load", a, b2, "0.5", 8).status, "FAIL")

    def test_hot_process_fails_a_quiet_machine(self):
        a = "cpu  100 0 100 800 0 0 0 0 0 0\n"
        b = "cpu  130 0 130 1740 0 0 0 0 0 0\n"     # 6% busy machine-wide
        st0 = "41 (python3) R 1 1 1 0 -1 0 0 0 0 0 100 50 0 0\n7 (my job) S 1 1 1 0 -1 0 0 0 0 0 1 1\n"
        st1 = "41 (python3) R 1 1 1 0 -1 0 0 0 0 0 290 54 0 0\n7 (my job) S 1 1 1 0 -1 0 0 0 0 0 400 1\n"
        hot = preflight.hot_processes(preflight.proc_ticks(st0), preflight.proc_ticks(st1),
                                      2.0, exclude={"7"}, hz=100)
        self.assertEqual([(round(v), p, c) for v, p, c in hot], [(97, "41", "python3")])
        c = preflight.load_check("load-linux", a, b, "0.9", 16, hot)
        self.assertEqual(c.status, "FAIL")
        self.assertIn("python3[41] 97%", c.reading)
        self.assertEqual(preflight.load_check("load-linux", a, b, "0.9", 16, []).status, "PASS")

    def test_display_states(self):
        awake = preflight.check_display({"idle_ms": 10000, "videoidle_ac": 900}, "awake", NOT_HELD)
        asleep = preflight.check_display({"idle_ms": 7200000, "videoidle_ac": 900}, "awake",
                                         NOT_HELD)
        self.assertEqual((awake.status, asleep.status), ("PASS", "FAIL"))

    def test_window_args(self):
        exe = "/x/build/linux-release/openpete"
        cw = preflight.check_window
        self.assertEqual(cw(exe, ["--headless"], {}).status, "PASS")
        self.assertEqual(cw(exe, ["--fullscreen", "1", "--background", "1"], {}).status, "FAIL")
        self.assertEqual(cw(exe, ["--fullscreen", "1"], {"OPENPETE_BACKGROUND": "1"}).status,
                         "FAIL")
        self.assertEqual(cw(exe, ["--fullscreen", "1", "--window", "640x448"], {}).status, "FAIL")
        self.assertEqual(cw(exe, ["--fullscreen", "0"], {}).status, "UNCHECKED")
        self.assertEqual(cw(exe, ["--fullscreen", "0", "--window", "1280x896"], {}).status, "PASS")

    def test_split_leg(self):
        exe, args, env = preflight.split_leg(
            ["env", "OPENPETE_BACKGROUND=1", "/mnt/c/op/openpete.exe", "--vsync", "0"])
        self.assertEqual(exe, "/mnt/c/op/openpete.exe")
        self.assertEqual(args, ["--vsync", "0"])
        self.assertEqual(env, {"OPENPETE_BACKGROUND": "1"})

    def test_windows_local(self):
        d = tempfile.mkdtemp()
        try:
            disc = os.path.join(d, "disc.cue")
            open(disc, "w").close()
            c = preflight.check_windows_local("/mnt/c/op/openpete.exe", ["--disc", disc])
            self.assertEqual(c.status, "FAIL")
            self.assertIn(disc, c.reading)
            self.assertEqual(preflight.check_windows_local(
                "/mnt/c/op/openpete.exe", ["--frame-limit", "100"]).status, "PASS")
            self.assertEqual(preflight.check_windows_local(
                "/home/u/build/windows-mingw/openpete.exe", []).status, "FAIL")
        finally:
            shutil.rmtree(d)

    def test_lock_check(self):
        d = tempfile.mkdtemp()
        old = os.environ.get("OPENPETE_BENCH_DIR"), os.environ.pop(timing_lock.TOKEN_ENV, None)
        os.environ["OPENPETE_BENCH_DIR"] = d
        try:
            self.assertEqual(preflight.check_lock(None).status, "FAIL")
            h = timing_lock.try_acquire("other")
            self.assertEqual(preflight.check_lock(None).status, "FAIL")
            os.environ[timing_lock.TOKEN_ENV] = h.token
            self.assertEqual(preflight.check_lock(None).status, "PASS")
            h.release()
        finally:
            os.environ.pop(timing_lock.TOKEN_ENV, None)
            if old[0] is None:
                os.environ.pop("OPENPETE_BENCH_DIR", None)
            else:
                os.environ["OPENPETE_BENCH_DIR"] = old[0]
            if old[1]:
                os.environ[timing_lock.TOKEN_ENV] = old[1]
            shutil.rmtree(d)

    def test_wait_never_launches_on_a_config_failure(self):
        calls = []

        def fake(*_a, **_k):
            calls.append(1)
            return [preflight.Check("window", "FAIL", "conflict")]
        with mock.patch.object(preflight, "run_checks", fake), \
                mock.patch.object(sys, "stdout", io.StringIO()):
            bad = preflight.preflight("local", wait=True)
        self.assertEqual(bad, ["window"])
        self.assertEqual(len(calls), 1, "a non-waitable failure refuses at once")

    def test_lock_waitable_only_when_held_by_another(self):
        free = preflight.Check("lock", "FAIL", "free: this job holds no window")
        held = preflight.Check("lock", "FAIL", "held by item (pid 1)")
        self.assertFalse(free.waitable())
        self.assertTrue(held.waitable())
        self.assertTrue(preflight.Check("idle-linux", "FAIL", "1 busy").waitable())


class WaitBeforeWindowTest(unittest.TestCase):
    """`leg --wait` waits holding no window, takes it once its waitable
    checks clear, and never holds it while waiting on a golden lock."""

    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="preflight-wait.")
        self.old = {k: os.environ.get(k) for k in ("OPENPETE_BENCH_DIR", timing_lock.TOKEN_ENV)}
        os.environ["OPENPETE_BENCH_DIR"] = self.dir
        os.environ.pop(timing_lock.TOKEN_ENV, None)
        self.golden = os.path.join(self.dir, "golden.lock")
        open(self.golden, "w").close()
        self.calls = []
        patches = [mock.patch.object(preflight, "run_checks", self._checks),
                   mock.patch.object(preflight, "WAIT_POLL_S", 0.05),
                   mock.patch.object(sys, "stdout", io.StringIO())]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)

    def tearDown(self):
        preflight._release_window()
        for k, v in self.old.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        shutil.rmtree(self.dir, ignore_errors=True)

    def _golden_held(self):
        fd = os.open(self.golden, os.O_RDONLY)
        try:
            fcntl.flock(fd, fcntl.LOCK_SH | fcntl.LOCK_NB)
            return False
        except OSError:
            return True
        finally:
            os.close(fd)

    def _checks(self, *_a, **_k):
        """The lock check and a golden-lock check read from a real flock;
        records whether the window was held at each read."""
        self.calls.append(timing_lock.state()["held"])
        held = self._golden_held() or getattr(self, "fail_when_held", False) and \
            timing_lock.state()["held"]
        return [preflight.check_lock(None),
                preflight.Check("golden-lock", "FAIL" if held else "PASS", "probe")]

    def test_waits_unheld_then_takes_the_window(self):
        fd = os.open(self.golden, os.O_RDWR)
        fcntl.flock(fd, fcntl.LOCK_EX)
        out = {}
        t = threading.Thread(target=lambda: out.setdefault("bad", preflight.preflight(
            "local", wait=True, take_window="test leg")))
        t.start()
        time.sleep(0.5)
        self.assertTrue(t.is_alive())
        self.assertFalse(timing_lock.state()["held"], "the window is held while waiting")
        self.assertGreater(len(self.calls), 2)
        self.assertNotIn(True, self.calls)
        fcntl.flock(fd, fcntl.LOCK_UN)
        os.close(fd)
        t.join(10)
        self.assertFalse(t.is_alive())
        self.assertEqual(out["bad"], [])
        st = timing_lock.state()
        self.assertTrue(st["held"] and st["mine"])
        self.assertEqual(st["lock"]["purpose"], "test leg")

    def test_recheck_failure_releases_and_is_bounded(self):
        self.fail_when_held = True
        bad = preflight.preflight("local", wait=True, take_window="test leg")
        self.assertEqual(bad, ["golden-lock"])
        self.assertEqual(self.calls.count(True), preflight.WINDOW_TRIES)
        self.assertFalse(timing_lock.state()["held"])
        self.assertIsNone(os.environ.get(timing_lock.TOKEN_ENV))

    def test_caller_held_window_refuses_golden_wait_at_once(self):
        h = timing_lock.try_acquire("runner")
        os.environ[timing_lock.TOKEN_ENV] = h.token
        fd = os.open(self.golden, os.O_RDWR)
        fcntl.flock(fd, fcntl.LOCK_EX)
        try:
            bad = preflight.preflight("local", wait=True, take_window="test leg")
        finally:
            os.close(fd)
            h.release()
        self.assertEqual(bad, ["golden-lock"])
        self.assertEqual(len(self.calls), 1)


MON_OUT = ("idle_ms=1200000\r\nvideoidle_ac=900\r\n"
           "monitor=\\\\.\\DISPLAY1|0|2560x1440|59|32|2560,0\r\n"
           "monitor=\\\\.\\DISPLAY2|1|2560x1440|480|32|0,0\r\n")
HELD = {"held": True, "why": "held since t by pid 1; last beat 3 s ago", "record": {}}


class DisplayAndMonitorTest(unittest.TestCase):
    def test_held_display_passes_past_the_timeout(self):
        """Last input 1200 s ago against a 900 s timeout: the inference says
        asleep, the hold record says held, and the check reads the hold."""
        ds = preflight.parse_display_state(MON_OUT)
        self.assertEqual(preflight.check_display(ds, "held", HELD).status, "PASS")
        self.assertEqual(preflight.check_display(ds, "awake", HELD).status, "PASS")
        self.assertEqual(preflight.check_display(ds, "awake", NOT_HELD).status, "FAIL")
        c = preflight.check_display(ds, "held", NOT_HELD)
        self.assertEqual(c.status, "FAIL")
        self.assertIn("not held", c.reading)
        self.assertFalse(preflight.check_display(ds, None, NOT_HELD).blocks())

    def test_monitor_parse(self):
        ds = preflight.parse_display_state(MON_OUT)
        self.assertEqual(preflight.primary_hz(ds), 480)
        self.assertEqual([m["hz"] for m in ds["monitors"]], ["59", "480"])

    def test_monitor_baseline(self):
        d = tempfile.mkdtemp()
        try:
            base = os.path.join(d, "base.json")
            ds = preflight.parse_display_state(MON_OUT)
            c = preflight.check_monitors(ds, base, True)
            self.assertEqual(c.status, "PASS")
            self.assertIn("recorded as the baseline", c.reading)
            self.assertEqual(preflight.check_monitors(ds, base, True).status, "PASS")
            changed = preflight.parse_display_state(MON_OUT.replace("|59|", "|144|"))
            c = preflight.check_monitors(changed, base, True)
            self.assertEqual(c.status, "FAIL")
            self.assertIn("differs", c.reading)
            fewer = preflight.parse_display_state(MON_OUT.split("monitor=\\\\.\\DISPLAY1")[0] +
                                                  "monitor=\\\\.\\DISPLAY2|1|2560x1440|480|32|0,0")
            self.assertEqual(preflight.check_monitors(fewer, base, True).status, "FAIL")
            self.assertEqual(preflight.check_monitors(ds, None, True).status, "FAIL")
            self.assertEqual(preflight.check_monitors(ds, None, False).status, "INFO")
        finally:
            shutil.rmtree(d)


# /sys/class/drm/card*-* as the remote probe prints it: connector, status,
# dpms, enabled.
DRM_LID_CLOSED = ["card0-DP-1 disconnected Off disabled",
                  "card0-HDMI-A-1 disconnected Off disabled",
                  "card0-eDP-1 connected Off disabled"]
DRM_PANEL_ON = ["card0-DP-1 disconnected Off disabled",
                "card0-eDP-1 connected On enabled"]
DRM_NONE_CONNECTED = ["card0-DP-1 disconnected Off disabled",
                      "card0-HDMI-A-1 disconnected On disabled"]


class DisplayOnTest(unittest.TestCase):
    EXE = "/x/build/linux-release/openpete"

    def test_dpms_off_refuses_a_windowed_leg(self):
        c = preflight.check_display_on(DRM_LID_CLOSED, self.EXE, ["--window", "1280x896"])
        self.assertEqual(c.status, "FAIL")
        self.assertTrue(c.blocks())
        self.assertIn("card0-eDP-1 connected dpms Off disabled", c.reading)
        self.assertIn("kscreen-doctor --dpms on", c.reading)
        self.assertIn("virtual KWin", c.reading)

    def test_dpms_on_passes(self):
        c = preflight.check_display_on(DRM_PANEL_ON, self.EXE, [])
        self.assertEqual((c.status, c.blocks()), ("PASS", False))
        self.assertIn("dpms On: card0-eDP-1", c.reading)

    def test_no_connected_connector_refuses(self):
        c = preflight.check_display_on(DRM_NONE_CONNECTED, self.EXE, [])
        self.assertEqual(c.status, "FAIL")
        self.assertEqual(preflight.check_display_on([], self.EXE, []).status, "FAIL")

    def test_headless_and_no_exe_unaffected(self):
        for exe, args in ((self.EXE, ["--headless"]), (None, [])):
            c = preflight.check_display_on(DRM_LID_CLOSED, exe, args)
            self.assertEqual((c.status, c.blocks()), ("INFO", False))

    def test_remote_checks_carry_it(self):
        d = {"golden": ["free"], "clk_tck": ["100"], "drm": DRM_LID_CLOSED}
        with mock.patch.object(preflight, "remote_readings", return_value=d):
            win = preflight.remote_checks("ptah", {"ssh": "x"}, self.EXE, ["--vsync", "1"])
            hl = preflight.remote_checks("ptah", {"ssh": "x"}, self.EXE, ["--headless"])
        self.assertEqual({c.name: c.status for c in win}["display-on"], "FAIL")
        self.assertEqual({c.name: c.status for c in hl}["display-on"], "INFO")


class ClassTest(unittest.TestCase):
    def test_no_class_refuses(self):
        self.assertTrue(preflight.check_class(None, False, [], {}).blocks())

    def test_cost(self):
        cc = preflight.check_class
        self.assertEqual(cc("cost", False, ["--vsync", "0", "--render-fps", "9999"], {}).status,
                         "PASS")
        self.assertEqual(cc("cost", False, ["--vsync", "1", "--render-fps", "9999"], {}).status,
                         "FAIL")
        self.assertEqual(cc("cost", False, ["--vsync", "0"], {}).status, "FAIL")
        self.assertEqual(cc("cost", False, ["--vsync", "0", "--render-fps", "600"], {}).status,
                         "FAIL")
        self.assertEqual(cc("cost", False, ["--render-fps", "9999"],
                            {"OPENPETE_PRESENT_MODE": "immediate"}).status, "PASS")
        self.assertEqual(cc("cost", True, ["--headless"], {}).status, "PASS")
        self.assertEqual(cc("cost", False, ["--headless", "--vsync", "0",
                                            "--render-fps", "9999"], {}).status, "FAIL")

    def test_cadence(self):
        cc = preflight.check_class
        self.assertEqual(cc("cadence", False, ["--vsync", "1"], {}, 480).status, "PASS")
        self.assertEqual(cc("cadence", False, [], {}, 480).status, "PASS")
        self.assertEqual(cc("cadence", False, ["--vsync", "0"], {}, 480).status, "FAIL")
        self.assertEqual(cc("cadence", False, ["--render-fps", "240"], {}, 480).status, "FAIL")
        self.assertEqual(cc("cadence", False, ["--render-fps", "480"], {}, 480).status, "PASS")
        self.assertEqual(cc("cadence", False, [], {"OPENPETE_PRESENT_MODE": "mailbox"},
                            480).status, "FAIL")

    def test_boot_and_display_need(self):
        self.assertEqual(preflight.check_class("boot", False, ["--headless"], {}).status, "PASS")
        self.assertEqual(preflight.display_need("cadence", False), "held")
        self.assertEqual(preflight.display_need("cost", False), "awake")
        self.assertIsNone(preflight.display_need("cost", True))
        self.assertIsNone(preflight.display_need("boot", False))

    def test_pixels(self):
        cp = preflight.check_pixels
        self.assertEqual(cp("cost", False, ["--window", "1280x720"], None).status, "PASS")
        self.assertEqual(cp("cost", False, ["--ssaa", "2"], None).status, "FAIL")
        self.assertEqual(cp("cost", False, ["--resolution", "1920x1080"], None).status, "FAIL")
        self.assertEqual(cp("cost", False, ["--ssaa", "2"], "2560x1440").status, "PASS")
        self.assertEqual(cp("cost", False, [], "big").status, "FAIL")
        self.assertEqual(cp("cadence", False, ["--ssaa", "4"], None).status, "INFO")


class NeighbourTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.exe = os.path.join(self.d, "openpete.exe")
        open(self.exe, "wb").close()
        os.makedirs(os.path.join(self.d, "assets", "music"))

    def tearDown(self):
        shutil.rmtree(self.d)

    def _st(self, args=(), staged=(), env=None):
        return preflight.check_neighbours(self.exe, list(args), env or {}, set(staged))

    def test_clean_folder(self):
        c = self._st()
        self.assertEqual(c.status, "PASS")
        self.assertIn("assets/: music", c.reading)

    def test_texture_pack(self):
        os.makedirs(os.path.join(self.d, "assets", "textures"))
        self.assertEqual(self._st().status, "PASS", "an empty textures dir is no pack")
        open(os.path.join(self.d, "assets", "textures", "a.png"), "wb").close()
        self.assertEqual(self._st().status, "FAIL")
        self.assertEqual(self._st(staged=["texpack"]).status, "PASS")
        self.assertEqual(self._st(["--texpack-dir", "/x"]).status, "FAIL")

    def test_config_and_mods(self):
        _put(os.path.join(self.d, "openpete.toml"), "fullscreen = true\n")
        self.assertEqual(self._st().status, "FAIL")
        self.assertEqual(self._st(["--no-config"]).status, "PASS")
        self.assertEqual(self._st(staged=["config"]).status, "PASS")
        os.makedirs(os.path.join(self.d, "mods"))
        _put(os.path.join(self.d, "mods", "enabled.txt"), "# none\n")
        self.assertEqual(self._st(["--no-config"]).status, "PASS")
        _put(os.path.join(self.d, "mods", "enabled.txt"), "crt-beans\n")
        self.assertEqual(self._st(["--no-config"]).status, "FAIL")
        self.assertEqual(self._st(["--no-config", "--mods", ""]).status, "PASS")
        self.assertEqual(self._st(["--no-config"], staged=["mods"]).status, "PASS")

    def test_declared_but_absent_and_retired(self):
        self.assertEqual(self._st(staged=["texpack"]).status, "FAIL")
        open(os.path.join(self.d, "openpete.opts"), "w").close()
        c = self._st()
        self.assertEqual(c.status, "PASS")
        self.assertIn("openpete.opts present, not read", c.reading)


RR = ("[render-res] why=live value=window B=2560x1440 T={t} V=0,0,2560x1440 C={c} wf=1.2444 "
      "wf'=1.2444 crop=0.000 filter=x:copy,y:copy scene_rect=0,0,1,1 scene_grid=512,240,224,1 "
      "composes=0 base_composes=0 rq_passes=0\n")


def _pace(path, env, rate, seconds=12.0, not_live_s=1.0):
    """A pace log presenting `rate` per second for `seconds`, the first
    `not_live_s` flagged not-live."""
    import pacelog
    n = int(rate * seconds)
    recs = [(pacelog.PRESENT, 64 if i / rate < not_live_s else 0, 0, i, int(i * 1e9 / rate))
            for i in range(n)]
    pacelog.write(path, env, recs)


class PostTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.log = os.path.join(self.d, "leg.log")
        self.pace = os.path.join(self.d, "leg.oppl")
        sys.path.insert(0, os.path.join(preflight.ROOT, "scripts", "pacing"))

    def tearDown(self):
        shutil.rmtree(self.d)

    def _post(self, decl, rate, env=None, t="2560x1440", c="2560x1440", expect=None,
              static=False):
        with open(self.log, "w") as f:
            f.write("[rhi/vk] swapchain: 3 image(s), acquire budget 4.0 ms (refresh 479.990 Hz)\n")
            f.write(RR.format(t=t, c=c))
        e = {"present_mode": "fifo", "refresh_mhz": "479990", "fullscreen": "0",
             "render_fps": "480"}
        e.update(env or {})
        _pace(self.pace, e, rate)
        return {k.name: k for k in preflight.post_checks(self.log, decl, expect, self.pace, static)}

    def test_main_exe_log_window_and_pixels(self):
        """The main exe's own lines: [render-res] C is the window, T the
        render target; no `present mode:` or `(swapchain WxH)` line needed."""
        cs = self._post(preflight.Decl("cadence"), 480, expect="2560x1440")
        self.assertEqual(cs["window-actual"].status, "PASS")
        self.assertEqual(cs["present-mode-actual"].status, "PASS")
        cs = self._post(preflight.Decl("cadence"), 480, c="1280x720", expect="2560x1440")
        self.assertEqual(cs["window-actual"].status, "FAIL")
        cs = self._post(preflight.Decl("cadence", pixels="5120x2880"), 480, t="5120x2880")
        self.assertEqual(cs["pixels-actual"].status, "PASS")
        cs = self._post(preflight.Decl("cadence", pixels="2560x1440"), 480, t="5120x2880")
        self.assertEqual(cs["pixels-actual"].status, "FAIL")

    def test_cadence_static_rate(self):
        ok = self._post(preflight.Decl("cadence"), 479.99, static=True)["steady-rate"]
        self.assertEqual(ok.status, "PASS", ok.reading)
        low = self._post(preflight.Decl("cadence"), 458, static=True)["steady-rate"]
        self.assertEqual(low.status, "FAIL")
        self.assertIn("458.0 presents/s", low.reading)
        self.assertNotIn("steady-rate", self._post(preflight.Decl("cadence"), 458))
        mode = self._post(preflight.Decl("cadence"), 480, env={"present_mode": "immediate"})
        self.assertEqual(mode["present-mode-actual"].status, "FAIL")

    def test_cost_post(self):
        imm = {"present_mode": "immediate", "render_fps": "10000"}
        cs = self._post(preflight.Decl("cost"), 1500, env=imm)
        self.assertEqual(cs["present-mode-actual"].status, "PASS")
        self.assertEqual(cs["cap-headroom"].status, "PASS")
        self.assertEqual(cs["pixels-actual"].status, "PASS")
        capped = self._post(preflight.Decl("cost"), 1500, env={"present_mode": "immediate",
                                                               "render_fps": "1600"})
        self.assertEqual(capped["cap-headroom"].status, "FAIL")
        ss = self._post(preflight.Decl("cost"), 1500, env=imm, t="5120x2880")
        self.assertEqual(ss["pixels-actual"].status, "FAIL")
        fifo = self._post(preflight.Decl("cost"), 480)
        self.assertEqual(fifo["present-mode-actual"].status, "FAIL")

    def test_missing_pace_log(self):
        with open(self.log, "w") as f:
            f.write(RR.format(t="640x480", c="640x480"))
        cs = {c.name: c for c in preflight.post_checks(self.log, preflight.Decl("cadence"))}
        self.assertTrue(cs["pace-log"].blocks())
        cs = {c.name: c for c in preflight.post_checks(self.log, preflight.Decl("boot"))}
        self.assertFalse(cs["pace-log"].blocks())

    def test_windows_pace_path(self):
        self.assertEqual(preflight.linux_path("C:\\Users\\a\\x.oppl"), "/mnt/c/Users/a/x.oppl")
        self.assertEqual(preflight.linux_path("/tmp/x"), "/tmp/x")


# 2026-12-01T19:47:32.160-06:00, a Kernel-PnP 1010 removal of the living-room
# TV read from the Windows event log.
TV_MS = 1796176052160
TV = "DISPLAY\\GSM82CD\\5&1ca07395&1&UID4352"
TV_LINE = ("event=%d|1010|2026-12-01T19:47:32.160-06:00|Device %s has been surprise removed "
           "as it is reported as missing on the bus. Count of devices removed: 1"
           % (TV_MS, TV))
MONITORS = ["DISPLAY\\ACI27EC\\5&1CA07395&1&UID4355", "DISPLAY\\AUS2740\\5&1CA07395&1&UID4357"]


def _fake_powershell(events=(), monitors=MONITORS, calls=None):
    """A _run stand-in answering the hotplug and monitor queries: `events`
    are event= lines the event query prints whatever its window (the real
    filter is second-granular and the check applies the exact window)."""
    def run(argv, timeout=30, **_k):
        script = argv[-1]
        if calls is not None:
            calls.append((argv[0], timeout, script))
        if "Get-WinEvent" in script:
            return 0, "\r\n".join(list(events) + ["end=1"]) + "\r\n"
        return 0, "".join("monitor=%s\r\n" % m for m in monitors) + "end=1\r\n"
    return run


class HotplugTest(unittest.TestCase):
    """display-hotplug and display-arrival: a display removal or a monitor
    device change inside the leg refuses it, a failed query is UNCHECKED."""

    def _check(self, start_ms, end_ms, events=(TV_LINE,)):
        calls = []
        with mock.patch.object(preflight, "_run", _fake_powershell(events, calls=calls)):
            ev = preflight.windows_hotplug_events(start_ms / 1000.0, end_ms / 1000.0)
        return preflight.check_display_hotplug(ev, start_ms / 1000.0, end_ms / 1000.0), calls

    def test_tv_removal_refuses(self):
        """A leg spanning 19:47:32.160 is refused, naming the device and time."""
        c, calls = self._check(TV_MS - 60000, TV_MS + 60000)
        self.assertEqual(c.status, "FAIL")
        self.assertTrue(c.blocks())
        self.assertIn(TV, c.reading)
        self.assertIn("2026-12-01T19:47:32.160-06:00", c.reading)
        self.assertIn("event 1010", c.reading)
        # The query window is widened by the slack on both sides, in epoch ms.
        script = calls[0][2]
        self.assertIn("FromUnixTimeMilliseconds(%d)" % (TV_MS - 62000), script)
        self.assertIn("FromUnixTimeMilliseconds(%d)" % (TV_MS + 62000), script)
        self.assertIn("Id=@(1010)", script)
        self.assertLessEqual(calls[0][1], preflight.HOTPLUG_TIMEOUT_S)

    def test_pad_edges(self):
        """The 1 s pad: a leg ending 0.96 s before the event or starting
        0.94 s after it is refused; 1.16 s before it passes."""
        self.assertEqual(self._check(TV_MS - 30000, TV_MS - 960)[0].status, "FAIL")
        self.assertEqual(self._check(TV_MS + 940, TV_MS + 30000)[0].status, "FAIL")
        c = self._check(TV_MS - 30000, TV_MS - 1160)[0]
        self.assertEqual(c.status, "PASS", c.reading)
        self.assertFalse(c.blocks())

    def test_no_event_passes(self):
        c = self._check(TV_MS - 30000, TV_MS + 30000, events=())[0]
        self.assertEqual(c.status, "PASS", c.reading)

    def test_non_display_device_ignored(self):
        usb = "event=%d|1010|t|Device USB\\VID_046D&PID_C52B\\x has been surprise removed." % TV_MS
        self.assertEqual(self._check(TV_MS - 1000, TV_MS + 1000, events=[usb])[0].status,
                         "PASS")

    def test_query_failure_is_unchecked(self):
        """powershell.exe missing, timed out (_run gives None), failed (rc 1)
        or cut short (no end=1): UNCHECKED and refused."""
        for run in (_no_tool, lambda *a, **k: (1, "Get-WinEvent : access denied\r\n"),
                    lambda *a, **k: (0, TV_LINE + "\r\n")):
            with mock.patch.object(preflight, "_run", run):
                ev = preflight.windows_hotplug_events(TV_MS / 1000.0 - 5, TV_MS / 1000.0 + 5)
                pre = preflight.windows_monitor_devices()
            self.assertIsNone(ev)
            c = preflight.check_display_hotplug(ev, TV_MS / 1000.0 - 5, TV_MS / 1000.0 + 5)
            self.assertEqual(c.status, "UNCHECKED")
            self.assertTrue(c.blocks())
            a = preflight.check_display_arrival(pre, MONITORS)
            self.assertEqual(a.status, "UNCHECKED")
            self.assertTrue(a.blocks())

    def test_timeout_reaches_unchecked(self):
        import subprocess

        def raise_timeout(*_a, **_k):
            raise subprocess.TimeoutExpired("powershell.exe", preflight.HOTPLUG_TIMEOUT_S)
        with mock.patch.object(preflight.subprocess, "run", raise_timeout):
            self.assertIsNone(preflight.windows_hotplug_events(0, 1))

    def test_arrival(self):
        same = preflight.check_display_arrival(MONITORS, list(reversed(MONITORS)))
        self.assertEqual(same.status, "PASS")
        came = preflight.check_display_arrival(MONITORS, MONITORS + [TV])
        self.assertEqual(came.status, "FAIL")
        self.assertIn("joined " + TV, came.reading)
        went = preflight.check_display_arrival(MONITORS + [TV], MONITORS)
        self.assertIn("left " + TV, went.reading)

    def test_other_targets_unchecked_by_design(self):
        self.assertEqual(preflight.hotplug_post_checks("local", 0, 1, None), [])
        self.assertEqual(preflight.hotplug_post_checks("ptah", 0, 1, None), [])

    def test_post_without_snapshot_skips_arrival(self):
        with mock.patch.object(preflight, "_run", _fake_powershell(())):
            cs = preflight.hotplug_post_checks("windows", 0, 1)
        self.assertEqual([c.name for c in cs], ["display-hotplug"])

    def test_leg_refuses_after_cmd(self):
        """`leg --target windows` of every class runs both checks after CMD
        with no --log; an event inside the leg's span exits 65 even though
        CMD exited 0, and the record carries the post checks."""
        rec = os.path.join(tempfile.mkdtemp(), "leg.json")
        self.addCleanup(shutil.rmtree, os.path.dirname(rec))
        for cls in preflight.CLASSES:
            for evt, mons_after, want in ((False, MONITORS, 0), (True, MONITORS, 65),
                                          (False, MONITORS + [TV], 65)):
                state = {"t": None, "after": False}

                def call(_cmd):
                    state["t"] = int(time.time() * 1000)
                    state["after"] = True
                    return 0

                def run(argv, timeout=30, **_k):
                    if "Get-WinEvent" in argv[-1]:
                        line = TV_LINE.replace(str(TV_MS), str(state["t"])) if evt else ""
                        return 0, line + "\r\nend=1\r\n"
                    mons = mons_after if state["after"] else MONITORS
                    return 0, "".join("monitor=%s\r\n" % m for m in mons) + "end=1\r\n"
                out = io.StringIO()
                with mock.patch.object(preflight, "preflight", lambda *a, **k: []), \
                        mock.patch.object(preflight.subprocess, "call", call), \
                        mock.patch.object(preflight, "_run", run), \
                        mock.patch.object(preflight.time, "sleep", lambda s: None), \
                        mock.patch.object(preflight.report, "__defaults__", (out,)):
                    rc = preflight.main(["leg", "--target", "windows", "--class", cls,
                                         "--record", rec, "--", "true"])
                self.assertEqual(rc, want, (cls, evt, out.getvalue()))
                self.assertIn("preflight[windows post] display-hotplug:", out.getvalue())
                self.assertIn("preflight[windows post] display-arrival:", out.getvalue())
                with open(rec) as f:
                    names = [c[0] for c in json.load(f)["post"]]
                self.assertEqual(names, ["display-hotplug", "display-arrival"])

    def test_accept_names_the_check(self):
        c = preflight.check_display_hotplug(None, 0, 1)
        preflight.apply_accepts([c], {"display-hotplug"})
        self.assertEqual(c.status, "ACCEPTED")
        self.assertFalse(c.blocks())

    def test_post_command_window(self):
        out = io.StringIO()
        with mock.patch.object(preflight, "_run", _fake_powershell([TV_LINE])), \
                mock.patch.object(preflight.report, "__defaults__", (out,)):
            rc = preflight.main(["post", "--target", "windows", "--leg-start",
                                 str((TV_MS - 5000) / 1000.0), "--leg-end",
                                 str((TV_MS + 5000) / 1000.0)])
        self.assertEqual(rc, 65, out.getvalue())
        self.assertIn("REFUSED (display-hotplug)", out.getvalue())


if __name__ == "__main__":
    unittest.main(verbosity=2)
