#!/usr/bin/env python3
"""Analyse the sim's serial log of the AI key-replay playback (mjp.ino).

Feed it the text of the Simbuino4Web #serial textbox, either as the raw
text file or as the JSON string that pw.js prints (`### Result "\"...\""`).
The log format is produced by the sketch's SIM_LOG lines (make all SERIAL=1):

  BOOT mjp
  SETUP opt=N
  STARTGAME T=<millis>
  SEARCH begin T=<millis> frame=<gb.frameCount>
  SEARCH ms=<dur> frames=<frames drawn> headroom=<B> fA=<frameCount> fB=<prev>
  AI pick act=A a=A b=B steps=<step kinds> picker=<0 Inv|1 Jack> tok=<tokensUsed>
  PLAN T=<millis> frame=<gb.frameCount> at=<p0,p1,...>  (planned fire ms per step)
  T=<millis> step<pos> k=<kind> v=<val> stage=<uiStage> tok0=<tok> picker=<p> frame=<gb.frameCount>
  human <btn>

Usage: tools/mjp_serial_analyze.py LOG [LOG ...]
Exit code 1 when a replay plan and the fired steps disagree, when a search
drew an impossible number of frames (stack corruption of gb.frameCount), or
when the minimum stack headroom is below --min-headroom.
"""
import json
import re
import sys
from collections import Counter

STEP_KINDS = {
    0: "Token",
    1: "Steps",
    2: "Tile",
    3: "Turns",
    4: "Tile2",
    5: "Joker",
    6: "Commit",
}


def load(path):
    raw = open(path, encoding="utf-8", errors="replace").read()
    # pw.js wraps the textbox value as a JSON string in a `### Result` block.
    m = re.search(r'### Result\n"((?:[^"\\]|\\.)*)"', raw, re.S)
    text = m.group(1) if m else raw
    if "\\n" in text:
        # The textbox value arrives as one JSON string with escaped newlines.
        text = json.loads('"' + text + '"')
    return text.split("\n")


def parse(lines):
    picks = []  # {act, steps, picker, tok, dur, frames, headroom, fired[]}
    starts = []
    humans = []
    cur = None
    for line in lines:
        m = re.match(r"SEARCH begin T=(\d+) frame=(\d+)", line)
        if m:
            cur = {
                "t0": int(m.group(1)),
                "f0": int(m.group(2)),
                "steps": None,
                "fired": [],
            }
            continue
        m = re.match(
            r"SEARCH ms=(\d+)(?: frames=(\d+))?(?: headroom=(\d+))?(?: fA=(\d+))?(?: fB=(\d+))?",
            line,
        )
        if m and cur:
            cur["dur"] = int(m.group(1))
            cur["frames"] = int(m.group(2)) if m.group(2) else -1
            cur["headroom"] = int(m.group(3)) if m.group(3) else None
            cur["fA"] = int(m.group(4)) if m.group(4) else None
            continue
        m = re.match(
            r"AI pick act=(\d+) a=(\d+) b=(\d+) steps=(\d+) picker=(\d) tok=(\d+)",
            line,
        )
        if m and cur:
            cur.update(
                act=int(m.group(1)),
                steps=[int(c) for c in m.group(4)],
                picker=int(m.group(5)),
                tok=int(m.group(6)),
            )
            picks.append(cur)
            continue
        m = re.match(
            r"T=(\d+) step(\d+) k=(\d+)(?:.* frame=(\d+))?", line
        )
        if m and picks:
            picks[-1]["fired"].append(
                (int(m.group(1)), int(m.group(3)),
                 int(m.group(4)) if m.group(4) else None)
            )
            continue
        m = re.match(r"PLAN T=(\d+) frame=(\d+) at=([\d,]+)", line)
        if m and picks:
            picks[-1]["plan_t"] = int(m.group(1))
            picks[-1]["plan_frame"] = int(m.group(2))
            picks[-1]["plan_at"] = [
                int(x) for x in m.group(3).split(",") if x != ""
            ]
            continue
        m = re.match(r"STARTGAME T=(\d+)", line)
        if m:
            starts.append(int(m.group(1)))
            continue
        m = re.match(r"human (\d+)", line)
        if m:
            humans.append(int(m.group(1)))
    return picks, starts, humans


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    min_hr = 0
    for a in sys.argv[1:]:
        if a.startswith("--min-headroom="):
            min_hr = int(a.split("=")[1])
    bad = 0
    for path in args:
        picks, starts, humans = parse(load(path))
        print(f"== {path}")
        print(f"   picks={len(picks)}  games={len(starts)}  human keys={len(humans)}")
        if not picks:
            print("   NO COMPLETED SEARCH -> the sketch died inside a search")
            bad += 1
            continue
        dur = [p["dur"] for p in picks]
        fr = [p["frames"] for p in picks if p["frames"] >= 0]
        hr = [p.get("headroom") for p in picks if p.get("headroom") is not None]
        print(
            f"   search ms: mean {sum(dur)//len(dur)}  max {max(dur)}  "
            f"zero-frame searches {sum(1 for f in fr if f == 0)}/{len(fr)}"
        )
        # Stack corruption: more than 60 frames drawn inside one search is
        # impossible at 25 fps, and a wrapped delta (huge value) means
        # gb.frameCount moved backwards.
        wild = [p for p in picks if p["frames"] > 60]
        print(f"   impossible frame deltas (gb.frameCount corrupted): {len(wild)}")
        bad += len(wild)
        if hr:
            print(
                f"   stack headroom: min {min(hr)} B  mean {sum(hr)//len(hr)} B  "
                f"under 100 B: {sum(1 for h in hr if h < 100)}"
            )
            if min(hr) < min_hr:
                bad += 1
        if len(starts) > 1:
            per = [starts[i + 1] - starts[i] for i in range(len(starts) - 1)]
            print(f"   per-game ms: {per}  avg {round(sum(per)/len(per))}")
        mismatch = [p for p in picks if p["steps"] != [t[1] for t in p["fired"]]]
        print(f"   replay step-sequence mismatches: {len(mismatch)}")
        bad += len(mismatch)
        for p in mismatch[:5]:
            print(
                "     act",
                p["act"],
                "planned",
                [STEP_KINDS[k] for k in p["steps"]],
                "fired",
                [STEP_KINDS[k[1]] for k in p["fired"]],
            )
        drift = []
        fdelta0 = []   # frames from PLAN arm to first fired step
        fdelta = []    # frames between consecutive fired steps
        zero_gap = 0   # step intervals that drew no frame at all
        for p in picks:
            for (t, k, f), at in zip(p["fired"], p.get("plan_at", [])):
                drift.append(t - at)
            fs = [f for _, _, f in p["fired"] if f is not None]
            if p.get("plan_frame") is not None and fs:
                fdelta0.append(fs[0] - p["plan_frame"])
            for a, b in zip(fs, fs[1:]):
                fdelta.append(b - a)
                if b - a == 0:
                    zero_gap += 1
        if drift:
            print(
                f"   step drift (fired - planned ms): max {max(drift)}  "
                f"mean {sum(drift)//len(drift)}  late(>250): {sum(1 for d in drift if d > 250)}"
            )
        if fdelta:
            print(
                f"   frames between steps: min {min(fdelta)}  mean {sum(fdelta)//len(fdelta)}  "
                f"zero-frame intervals: {zero_gap}/{len(fdelta)}"
            )
            if fdelta0:
                print(
                    f"   frames arm->first step: min {min(fdelta0)}  "
                    f"mean {sum(fdelta0)//len(fdelta0)}"
                )
        gaps = Counter()
        gapmax = {}
        seq = []
        for p in picks:
            seq.append(("search", p["t0"]))
            for t, k, _f in p["fired"]:
                seq.append((STEP_KINDS[k], t))
        for i in range(1, len(seq)):
            key = (seq[i - 1][0], seq[i][0])
            g = seq[i][1] - seq[i - 1][1]
            gaps[key] += 1
            gapmax[key] = max(gapmax.get(key, 0), g)
        print("   gaps between consecutive events (n, max ms):")
        for key, n in sorted(gaps.items(), key=lambda kv: -gapmax[kv[0]])[:8]:
            print(f"     {key[0]:>7} -> {key[1]:<7} n={n:<4} max={gapmax[key]}")
    sys.exit(1 if bad else 0)


main()
