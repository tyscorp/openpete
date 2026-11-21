#!/usr/bin/env python3
"""The launcher's present rate: one present per display refresh while the window shows, none while it is
minimised or hidden, and a display change that rebuilds the swapchain at the new display's refresh.

One windowed run at 640x400 on the empty library's game page under a fresh virtual display (xvfb-run, the minimal
window manager tests/harness/xvfb_wm.c, lavapipe; check_launcher.launch) with
OPENPETE_LAUNCHER_PRESENT_LOG=1, which logs the presents of every second, and a scripted sequence
(OPENPETE_LAUNCHER_INPUT): shown, minimised, restored, hidden, shown, then display=75 (the refresh query
stubbed to 75 Hz and a synthetic SDL_EVENT_WINDOW_DISPLAY_CHANGED posted), then quit. Each step waits on
the log (check_launcher.Gate): a shown phase ends once it logged MIN_ROLLUPS refresh-paced rollups (the
changed phase counts from its second rollup, its first being transient), a stopped phase STOPPED_MS after
its stop line. A rollup is refresh-paced when its presents began, summed, under PACED_BEHIND_MS behind
their due instants (the rollup's "ms behind"); the rest measure the machine (lavapipe's draw outlasting the
period on a loaded host, or a late wake), so a loaded host lengthens the phases instead of failing them.
The window is small so that lavapipe's present (busy 13 to 36 ms at 1280x800 on a host at 1-minute load
55, none of 153 rollups refresh-paced; 6 to 14 ms at 640x400) fits the period.

Pass criteria:
  - no per-second rollup while shown is more than RATE_BOUND above the refresh in force (the swapchain's
    refresh, 60 Hz when the display reports none), and every refresh-paced one is within RATE_BOUND of it;
    every shown phase holds at least MIN_ROLLUPS refresh-paced rollups (no rollup at all is VACUOUS);
    a gate opened at its cap (GATE_CAP_S) fails;
  - each stop line is followed by a resume line with the same present count (no present while
    minimised or hidden), once for the minimise and once for the hide;
  - the display change logs a rebuild to 75 Hz and a swapchain created with a 20.0 ms acquire budget
    (1.5 periods of 75 Hz), and the rollups after it report that refresh.

usage: check_launcher_present.py [--build-dir DIR] [--out DIR]
Exit 0 PASS, 1 FAIL, 3 VACUOUS, 64 SKIP (binary, xvfb-run or the window manager missing).
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_launcher as cl  # noqa: E402

# A rollup's rate against the refresh in force: the pacer sleeps to each period's end on a surface that
# does not block (Xvfb), so a second holds the refresh's count give or take one present of jitter.
RATE_BOUND = 0.05
MIN_ROLLUPS = 2
STUB_HZ = 75
# How long a stopped phase is watched for presents after its stop line.
STOPPED_MS = 2500
# The longest a step waits for its line, from the step before it, before its gate opens anyway and the run
# fails.
GATE_CAP_S = 90.0
SCRIPT = (f"shown1+0:minimize,stop1+{STOPPED_MS}:restore,shown2+0:hide,stop2+{STOPPED_MS}:show,"
          f"shown3+0:display={STUB_HZ},changed+0:quit")

# A rollup is refresh-paced when its presents began, summed, under this many ms (1% of its second) behind
# their due instants; PACED matches such a rollup's line (one digit before the point).
PACED_BEHIND_MS = 10.0
ROLLUP = re.compile(r"launcher presents: (\d+) in ([\d.]+) ms \(([\d.]+) per s, refresh ([\d.]+) Hz, "
                    r"divisor 1, busy ([\d.]+) ms per present, (\d+) late, ([\d.]+) ms behind\)")
STOP = re.compile(r"window minimised or hidden: presents stop \((\d+) presents so far\)")
RESUME = re.compile(r"window shown: presents resume at the refresh \((\d+) presents so far\)")
CHANGE = re.compile(r"display change: refresh ([\d.]+) -> ([\d.]+) Hz, swapchain rebuild")
PACED = re.compile(ROLLUP.pattern.replace(r"([\d.]+) ms behind", r"(\d\.\d+) ms behind"))
BUDGET = re.compile(r"swapchain: \d+ image\(s\), acquire budget ([\d.]+) ms \(refresh ([\d.]+) Hz\)")


def gates():
    """The script's gates: each phase's end on the lines of the phase, chained in order."""
    r, c = PACED.pattern, GATE_CAP_S
    return [cl.Gate("shown1", r, count=MIN_ROLLUPS, cap=c),
            cl.Gate("stop1", STOP.pattern, after="shown1", cap=c),
            cl.Gate("resume1", RESUME.pattern, after="stop1", cap=c),
            cl.Gate("shown2", r, count=MIN_ROLLUPS, after="resume1", cap=c),
            cl.Gate("stop2", STOP.pattern, after="shown2", cap=c),
            cl.Gate("resume2", RESUME.pattern, after="stop2", cap=c),
            cl.Gate("shown3", r, count=MIN_ROLLUPS, after="resume2", cap=c),
            cl.Gate("change", CHANGE.pattern, after="shown3", cap=c),
            cl.Gate("transient", ROLLUP.pattern, after="change", cap=c),
            cl.Gate("changed", r, count=MIN_ROLLUPS, after="transient", cap=c)]


def phases(log):
    """Split the log at each stop, resume and display change: [(label, [rollup rate, refresh])...]."""
    out, label, rows = [], "shown-1", []
    marks = [(m.start(), "stop", m) for m in STOP.finditer(log)] + \
            [(m.start(), "resume", m) for m in RESUME.finditer(log)] + \
            [(m.start(), "change", m) for m in CHANGE.finditer(log)] + \
            [(m.start(), "rollup", m) for m in ROLLUP.finditer(log)]
    n = 1
    for _, kind, m in sorted(marks, key=lambda x: x[0]):
        if kind == "rollup":
            rows.append((float(m.group(3)), float(m.group(4)), float(m.group(5)), int(m.group(6)),
                         float(m.group(7))))
            continue
        out.append((label, rows))
        rows = []
        n += 1
        label = {"stop": "stopped", "resume": "shown", "change": "changed"}[kind] + f"-{n}"
    out.append((label, rows))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir", default=os.path.join(cl.ROOT, "build", "linux-release"))
    ap.add_argument("--out", default=None)
    a = ap.parse_args()
    binary = os.path.join(a.build_dir, "openpete")
    if not os.access(binary, os.X_OK):
        print(f"[launcher] SKIP: {binary} missing")
        return 64
    cl.enter_sandbox()
    out = a.out or os.path.join(a.build_dir, "launcher-tests")
    d = cl.case_dir(out, "present-rate")
    try:
        rc, log, bad = cl.gated_launch(binary, d, "present", ["--launcher-window", "640x400"],
                                       {"OPENPETE_LAUNCHER_PRESENT_LOG": "1", "OPENPETE_LAUNCHER_INPUT": SCRIPT},
                                       gates(), timeout=500)
    except cl.Skip as e:
        print(f"[launcher] SKIP: {e}")
        return 64
    drawbound, paced = [], []
    stops = [int(m.group(1)) for m in STOP.finditer(log)]
    resumes = [int(m.group(1)) for m in RESUME.finditer(log)]
    if len(stops) != 2 or len(resumes) != 2:
        bad.append(f"expected 2 stops and 2 resumes, got {stops} and {resumes}")
    for s_, r_ in zip(stops, resumes):
        if s_ != r_:
            bad.append(f"{r_ - s_} presents ran while the window could not show ({s_} -> {r_})")
    for label, rows in phases(log):
        if label.startswith("stopped"):
            if rows:
                bad.append(f"{label}: {len(rows)} rollups while the window could not show")
            continue
        steady = rows[1:] if label.startswith("changed") else rows   # the rebuild's second is transient
        if sum(1 for r in steady if r[4] < PACED_BEHIND_MS) < MIN_ROLLUPS:
            bad.append(f"{label}: {len(steady)} rollups, under {MIN_ROLLUPS} of them refresh-paced")
        for rate, hz, busy, late, behind in steady:
            want = hz if hz > 1.0 else 60.0
            if rate > want * (1 + RATE_BOUND):
                bad.append(f"{label}: {rate:.2f} presents per s above the {want:.3f} Hz refresh")
            # A rollup whose presents began behind their due instants (their own work, or the loop's, outlasted
            # the period, or the wake came late: lavapipe on a loaded machine) measures the machine, and only
            # the ceiling above applies to it.
            if behind >= PACED_BEHIND_MS:
                drawbound.append(label)
                continue
            paced.append(label)
            if abs(rate - want) > RATE_BOUND * want:
                bad.append(f"{label}: {rate:.2f} presents per s against a {want:.3f} Hz refresh "
                           f"(busy {busy:.2f} ms)")
        if label.startswith("changed") and any(abs(r[1] - STUB_HZ) > 0.01 for r in steady):
            bad.append(f"{label}: rollups after the display change report refresh {[r[1] for r in steady]}")
        print(f"[launcher] {label}: rollups {[(round(r[0], 2), round(r[2], 2), r[3], round(r[4], 2)) for r in rows]} "
              f"(rate, busy ms, late, ms behind) "
              f"at refresh {sorted({r[1] for r in rows})}")
    change = CHANGE.search(log)
    if not change or abs(float(change.group(2)) - STUB_HZ) > 0.01:
        bad.append(f"no display change rebuild to {STUB_HZ} Hz")
    budgets = [(float(m.group(1)), float(m.group(2))) for m in BUDGET.finditer(log)]
    want_ms = round(1.5e3 / STUB_HZ, 1)
    if not any(abs(hz - STUB_HZ) < 0.01 and abs(ms - want_ms) < 0.05 for ms, hz in budgets):
        bad.append(f"no swapchain at {STUB_HZ} Hz with a {want_ms} ms acquire budget (saw {budgets})")
    print(f"[launcher] stops {stops} resumes {resumes}; swapchains {budgets}; rc {rc}; log {d}/present.log")
    total = sum(len(rows) for _, rows in phases(log))
    if total == 0:
        print("[launcher] present-rate: VACUOUS (no rollup line: OPENPETE_LAUNCHER_PRESENT_LOG not honoured)")
        return 3
    print(f"[launcher] {len(paced)} rollups refresh-paced, {len(drawbound)} behind the schedule (the machine's lag, "
          f"held to the ceiling): {sorted(set(drawbound))}")
    for b in bad:
        print("[launcher] FAIL", b)
    print(f"[launcher] present-rate: {'FAIL' if bad else 'PASS'}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
