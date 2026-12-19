#!/usr/bin/env python3
"""Summarise a floating-bar drag recorded with XEROTOP_DRAG_TRACE.

    XEROTOP_DRAG_TRACE=/tmp/drag.csv xerotop-qt      # drag the bar, then quit
    tools/analyze_drag_trace.py /tmp/drag.csv
    tools/analyze_drag_trace.py --selftest

The question it answers: is the shake caused by pointer samples that were
computed against a different surface position than the app assumed ("stale
pairing")? Every sample is surface-local, so the pointer's position is
reconstructed as (position the app believes it committed) + (local position).
When the compositor had not yet applied the previous commit, that sum jumps by
exactly the commanded step and jumps back on the next sample.
"""

import argparse
import csv
import random
import statistics
import sys
import tempfile
from pathlib import Path

COLUMNS = ["t_us", "kind", "ev_ms", "lx", "ly", "cx", "cy", "ax", "ay", "px", "py", "n"]


def load(path):
    rows = []
    with open(path, newline="") as handle:
        for raw in csv.reader(handle):
            if not raw or raw[0] == "t_us":
                continue
            row = dict(zip(COLUMNS, raw))
            for key in COLUMNS:
                if key != "kind":
                    row[key] = int(row[key])
            rows.append(row)
    return rows


def split_drags(rows):
    drags, current = [], None
    for row in rows:
        if row["kind"] == "press":
            current = []
        if current is not None:
            current.append(row)
        if row["kind"] == "release" and current is not None:
            drags.append(current)
            current = None
    if current:
        drags.append(current)
    return drags


def pct(values, q):
    if not values:
        return float("nan")
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(round(q * (len(ordered) - 1))))]


def describe(values, scale=1.0, unit="ms"):
    if not values:
        return "n/a"
    v = [x / scale for x in values]
    return f"p50 {pct(v, .5):.1f}  p95 {pct(v, .95):.1f}  max {max(v):.1f} {unit}"


def median_excluding(values, index, radius=3):
    window = [values[i] for i in range(max(0, index - radius), min(len(values), index + radius + 1))
              if i != index]
    return statistics.median(window) if window else 0


def classify_windows(drag):
    """Label, for every margin request, whether the newest pointer sample before the
    next one is relative to the OLD surface position (stale) or the new one.

    Each sample is surface-local, so its pointer position is (surface position) +
    (local). The surface is either where it was before the request or where we asked
    it to go; pick whichever keeps the reconstructed pointer path continuous. This is
    a heuristic: it is reliable when the pointer moves less per sample than the
    commanded step, and unreliable during fast flicks."""
    events = [r for r in drag if r["kind"] in ("margin", "move", "paint")]
    press = drag[0]
    committed = [press["cx"]]
    windows, current = [], None
    for r in events:
        if r["kind"] == "margin":
            committed.append(r["px"])
            current = {"t": r["t_us"], "old": committed[-2], "new": committed[-1],
                       "moves": [], "paints": 0}
            windows.append(current)
        elif current is not None and r["kind"] == "move":
            current["moves"].append(r)
        elif current is not None and r["kind"] == "paint":
            current["paints"] += 1
    previous = None
    for k, w in enumerate(windows):
        labels = []
        for s in w["moves"]:
            go, gn = w["old"] + s["lx"], w["new"] + s["lx"]
            if previous is None or abs(gn - previous) <= abs(go - previous):
                previous, stale = gn, False
            else:
                previous, stale = go, True
            labels.append(stale)
        w["newest_stale"] = labels[-1] if labels else None
        w["gap_ms"] = (windows[k + 1]["t"] - w["t"]) / 1000 if k + 1 < len(windows) else None
    return windows


def analyse(drag):
    moves = [r for r in drag if r["kind"] == "move"]
    frames = [r for r in drag if r["kind"] == "frame"]
    paints = [r for r in drag if r["kind"] == "paint"]
    margins = [r for r in drag if r["kind"] == "margin"]
    out = {}
    out["duration_s"] = (drag[-1]["t_us"] - drag[0]["t_us"]) / 1e6
    out["moves"], out["frames"], out["margins"] = len(moves), len(frames), len(margins)

    out["frame_ms"] = [(b["t_us"] - a["t_us"]) for a, b in zip(frames, frames[1:])]
    out["samples_per_frame"] = [f["n"] for f in frames]
    out["paint_us"] = [p["n"] for p in paints]
    ev = [b["ev_ms"] - a["ev_ms"] for a, b in zip(moves, moves[1:])]
    out["event_gap_ms"] = [e for e in ev if e >= 0]

    latency = []
    paint_ends = [p["t_us"] for p in paints]
    for m in margins:
        later = [e for e in paint_ends if e >= m["t_us"]]
        if later:
            latency.append(later[0] - m["t_us"])
    out["margin_to_paint_us"] = latency

    # Dominant axis of the drag.
    if len(moves) >= 3:
        travel_x = sum(abs(b["cx"] + b["lx"] - a["cx"] - a["lx"]) for a, b in zip(moves, moves[1:]))
        travel_y = sum(abs(b["cy"] + b["ly"] - a["cy"] - a["ly"]) for a, b in zip(moves, moves[1:]))
        axis = "x" if travel_x >= travel_y else "y"
        pos = [m["c" + axis] + m["l" + axis] for m in moves]
        committed = [m["c" + axis] for m in moves]
        dP = [b - a for a, b in zip(pos, pos[1:])]
        dS = [b - a for a, b in zip(committed, committed[1:])]
        steps = suspects = 0
        for i, step in enumerate(dS):
            if abs(step) < 2:
                continue
            steps += 1
            residual = dP[i] - median_excluding(dP, i)
            if abs(residual) >= max(2.0, 0.5 * abs(step)):
                suspects += 1
        # A jump that is undone by the next sample: the signature of one sample
        # computed against the old surface position between two fresh ones.
        commanded = [abs(s) for s in dS if abs(s) >= 2]
        threshold = max(2.0, 0.5 * (statistics.median(commanded) if commanded else 0))
        residuals = [dP[i] - median_excluding(dP, i) for i in range(len(dP))]
        zigzags = sum(1 for a, b in zip(residuals, residuals[1:])
                      if abs(a) >= threshold and abs(b) >= threshold and a * b < 0)
        out.update(axis=axis, steps=steps, suspects=suspects, zigzags=zigzags)

        cmd = [m["p" + axis] for m in margins]
        net = (cmd[-1] - cmd[0]) if len(cmd) > 1 else 0
        out["backward"] = sum(1 for a, b in zip(cmd, cmd[1:]) if (b - a) * net < 0)
        out["commanded_steps"] = max(0, len(cmd) - 1)
    return out


def report(index, drag):
    a = analyse(drag)
    print(f"drag {index}: {a['duration_s']:.2f}s, {a['moves']} samples, {a['frames']} frames, "
          f"{a['margins']} margin requests")
    print(f"  frame interval      {describe(a['frame_ms'], 1000)}")
    print(f"  samples per frame   p50 {pct(a['samples_per_frame'], .5):.0f}  max {max(a['samples_per_frame'] or [0])}"
          f"  (frames with none: {sum(1 for n in a['samples_per_frame'] if n == 0)})")
    print(f"  pointer event gap   {describe(a['event_gap_ms'], 1)}")
    print(f"  paint time          {describe(a['paint_us'], 1000)}")
    print(f"  margin -> paint end {describe(a['margin_to_paint_us'], 1000)}")
    if "steps" not in a:
        print("  too few samples to judge\n")
        return None
    jump_frac = a["suspects"] / a["steps"] if a["steps"] else 0.0
    frac = jump_frac
    windows_for_verdict = [w for w in classify_windows(drag) if w["newest_stale"] is not None]
    if len(windows_for_verdict) >= 20:
        frac = sum(1 for w in windows_for_verdict if w["newest_stale"]) / len(windows_for_verdict)
    print(f"  stale-sample test ({a['axis']} axis): {a['suspects']} of {a['steps']} commanded steps "
          f"({jump_frac:.0%}) were followed by a pointer jump matching the step; "
          f"{a['zigzags']} jump-and-return pairs")
    print(f"  commanded steps against the drag direction: {a['backward']} of {a['commanded_steps']}")
    windows = [w for w in classify_windows(drag) if w["newest_stale"] is not None and w["gap_ms"]]
    if windows:
        stale = sum(1 for w in windows if w["newest_stale"])
        print(f"  frames whose newest sample was relative to the OLD position: {stale} of "
              f"{len(windows)} ({stale / len(windows):.0%})   [continuity heuristic]")
        print("  by time from one margin request to the next (the frame spacing):")
        for name, lo, hi in (("under 7 ms", 0, 7), ("7-10 ms", 7, 10), ("10-14 ms", 10, 14),
                             ("over 14 ms", 14, 1e9)):
            sel = [w for w in windows if lo <= w["gap_ms"] < hi]
            if sel:
                bad = sum(1 for w in sel if w["newest_stale"])
                print(f"    {name:>10}: {len(sel):>4} frames, stale {bad:>4} ({bad / len(sel):.0%})")
        plain = [w["gap_ms"] for w in windows if w["paints"] <= 1]
        extra = [w["gap_ms"] for w in windows if w["paints"] > 1]
        if plain and extra:
            print(f"  frame spacing p50: {statistics.median(plain):.1f} ms when the step painted once, "
                  f"{statistics.median(extra):.1f} ms when something else also painted "
                  f"({len(extra)} such steps)")
    if frac >= 0.25:
        verdict = ("MANY samples are relative to a surface position the app did not expect. "
                   "Stale pairing is a major source of the shake.")
    elif frac >= 0.10:
        verdict = "Some stale pairing is present; it contributes but may not be the only cause."
    else:
        verdict = ("Stale pairing is rare in this recording. Look at frame pacing "
                   "(frame interval, margin -> paint end) instead.")
    print(f"  verdict: {verdict}\n")
    return frac


# ---------------------------------------------------------------------------
# Self-test: synthetic traces from the control loop in the drag handler.

def synth(path, stale, speed=12, frames=300, seed=3):
    rnd = random.Random(seed)
    grab = 40
    pointer = 500
    surface = pointer - grab
    previous = surface
    lines = ["t_us,kind,ev_ms,lx,ly,cx,cy,ax,ay,px,py,n"]
    t = 0
    lines.append(f"{t},press,0,{grab},5,{surface},10,{surface},10,{surface},10,0")
    applied = surface
    for _ in range(frames):
        t += 16667
        per_frame = 2
        for k in range(per_frame):
            pointer += speed / per_frame
            ref = previous if rnd.random() < stale else surface
            local = round(pointer - ref)
            lines.append(f"{t - 9000 + k * 4000},move,{(t - 9000 + k * 4000) // 1000},{local},5,"
                         f"{applied},10,{applied},10,{applied},10,{k + 1}")
        target = applied + (local - grab)
        lines.append(f"{t},frame,0,{local},5,{applied},10,{applied},10,{target},10,{per_frame}")
        lines.append(f"{t + 5},margin,0,0,0,{target},10,{applied},10,{target},10,0")
        lines.append(f"{t + 900},paint,0,0,0,0,0,0,0,0,0,850")
        previous, surface, applied = surface, target, target
    lines.append(f"{t + 20000},release,0,{local},5,{applied},10,{applied},10,{applied},10,0")
    Path(path).write_text("\n".join(lines) + "\n")


def selftest():
    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        for stale, expect_many in ((0.0, False), (0.3, True)):
            path = Path(tmp) / f"s{stale}.csv"
            synth(path, stale)
            drags = split_drags(load(path))
            a = analyse(drags[0])
            frac = a["suspects"] / a["steps"] if a["steps"] else 0
            ok = (frac >= 0.15) if expect_many else (frac < 0.05)
            print(f"selftest stale={stale:.0%}: suspects {frac:.0%} -> {'ok' if ok else 'FAIL'}")
            failures += 0 if ok else 1
            if expect_many and not a["zigzags"]:
                print("  FAIL: expected jump-and-return pairs")
                failures += 1
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("trace", nargs="?")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        sys.exit(1 if selftest() else 0)
    if not args.trace:
        parser.error("give a trace file or --selftest")
    drags = split_drags(load(args.trace))
    if not drags:
        sys.exit("no complete drag in the trace (needs a press ... release)")
    for index, drag in enumerate(drags, 1):
        report(index, drag)


if __name__ == "__main__":
    main()
