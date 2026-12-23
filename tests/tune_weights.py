#!/usr/bin/env python3
"""CEM driver for offline eval-weight tuning (track 1, doc/strategy.md §
"ML feasibility"). Plays candidate-vs-baseline mirror games through
tests/ai_tune.cpp (built with -DMJP_EVAL_TUNABLE): the candidate seat uses
the sampled weight set, the baseline seat the shipped defaults, so the
fitness signal is "does this weight set beat the shipped eval", both seats,
fixed seeds.

Search space: the five scalar eval weights (the shield table stays at the
shipped defaults for this pass — see doc/strategy.md).

Usage:
  python3 tune_weights.py [--level 4] [--tune-games 128] [--val-games 256]
                          [--pop 12] [--elite 3] [--iters 12] [--jobs 8]
                          [--seed 12345] [--tune-seed 1000] [--val-seed 5000]
                          [--out results.txt]

Prints the per-iteration best fitness and, at the end, the validation
verdict: the best candidate must beat the baseline (50%) on held-out seeds
to be worth adopting. Writes the best weight file to --out.
"""
import argparse
import concurrent.futures
import math
import random
import subprocess
import sys
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, "src", "gamebuino", "mjp")

# (name, default, lo, hi) — ranges around the shipped defaults (2026-12-23
# re-tune after bc4061a's appeal no-peek fix: 89 / 2 / 19 / 3 / 1; the
# 2026-12-19 pass moved hourglassW 60 -> 77, distW 8 -> 1, paceW 3 -> 7 —
# see doc/ai-matrix-results.md). The harness clamps nothing, sampling
# stays inside.
PARAMS = [
    ("hourglassW", 89, 55, 130),
    ("distW", 2, 0, 6),
    ("clusterW", 19, 10, 28),
    ("groupW", 3, 0, 8),
    ("paceW", 1, 0, 8),
]
SHIELD_DEFAULT = [0, 30, 85, 130, 165, 195, 218, 234, 243, 250]
NAMES = [p[0] for p in PARAMS]


def build_binary():
    out = "/tmp/mjp_ai_tune"
    cmd = [
        "g++", "-O2", "-std=c++17", "-Wall", "-Wextra",
        "-DMJP_EVAL_TUNABLE", f"-I{SRC}",
        os.path.join(HERE, "ai_tune.cpp"),
        os.path.join(SRC, "core.cpp"),
        os.path.join(SRC, "ai.cpp"),
        os.path.join(SRC, "nn.cpp"),
        os.path.join(SRC, "nnfeat.cpp"),
        "-o", out,
    ]
    subprocess.run(cmd, check=True)
    return out


def write_weights(path, vec):
    vals = [int(round(v)) for v in vec[:5]] + SHIELD_DEFAULT
    with open(path, "w") as f:
        f.write(" ".join(map(str, vals)) + "\n")


def run_eval(binary, vec, level, games, seed_base, swap, tag):
    """One ai_tune invocation; returns (wins, losses, timeouts)."""
    wpath = f"/tmp/mjp_tune_w_{tag}_{swap}.txt"
    write_weights(wpath, vec)
    r = subprocess.run(
        [binary, wpath, str(level), str(games), str(swap), str(seed_base)],
        capture_output=True, text=True, check=True,
    )
    # "CAND wins=W losses=L timeouts=T games=G"
    parts = dict(kv.split("=") for kv in r.stdout.split()[1:])
    return int(parts["wins"]), int(parts["losses"]), int(parts["timeouts"])


def fitness(binary, vec, level, games, seed_base, tag):
    """Candidate score summed over both seats (wins - losses; ai_tune
    counts a timeout separately — treated as a loss here)."""
    w = l = t = 0
    for swap in (0, 1):
        wins, losses, timeouts = run_eval(
            binary, vec, level, games, seed_base, swap, tag)
        w += wins
        l += losses + timeouts
    return w - l, w, l


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--level", type=int, default=4)
    ap.add_argument("--tune-games", type=int, default=128,
                    help="games per seat on the tuning seeds")
    ap.add_argument("--val-games", type=int, default=256,
                    help="games per seat on the held-out validation seeds")
    ap.add_argument("--pop", type=int, default=12)
    ap.add_argument("--elite", type=int, default=3)
    ap.add_argument("--iters", type=int, default=12)
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--seed", type=int, default=12345,
                    help="CEM sampling RNG seed")
    ap.add_argument("--tune-seed", type=int, default=1000)
    ap.add_argument("--val-seed", type=int, default=5000)
    ap.add_argument("--out", default="/tmp/mjp_best_weights.txt")
    ap.add_argument("--results", default=os.path.join(HERE, "tune_results.txt"))
    args = ap.parse_args()

    rng = random.Random(args.seed)
    binary = build_binary()

    # baseline anchor: defaults on the tuning seeds (sanity ~50%)
    defaults = [p[1] for p in PARAMS]
    bf, bw, bl = fitness(binary, defaults, args.level, args.tune_games,
                         args.tune_seed, "base")
    print(f"baseline (defaults) tuning-seed score: {bf} "
          f"({bw}W/{bl}L of {2 * args.tune_games})", flush=True)

    sigma = [(p[3] - p[2]) * 0.25 for p in PARAMS]
    elite_mean = [(p[2] + p[3]) / 2 for p in PARAMS]
    best_vec, best_f = defaults, bf
    log = open(args.results, "w")
    log.write(f"# CEM eval-weight tuning, level {args.level}, "
              f"tune seeds {args.tune_seed}.., {args.tune_games} games/seat\n")

    for it in range(args.iters):
        lo_hi = [(p[2], p[3]) for p in PARAMS]
        cands = []
        for _ in range(args.pop):
            vec = []
            for i, (lo, hi) in enumerate(lo_hi):
                v = rng.gauss(elite_mean[i], sigma[i])
                vec.append(min(hi, max(lo, v)))
            cands.append(vec)
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
            futs = [ex.submit(fitness, binary, v, args.level,
                              args.tune_games, args.tune_seed,
                              f"it{it}_c{i}")
                    for i, v in enumerate(cands)]
            scores = [f.result() for f in futs]
        order = sorted(range(len(cands)), key=lambda i: -scores[i][0])
        elites = [cands[i] for i in order[:args.elite]]
        elite_mean = [sum(e[i] for e in elites) / len(elites)
                      for i in range(len(PARAMS))]
        it_best = scores[order[0]]
        print(f"iter {it}: best {it_best[0]} ({it_best[1]}W/{it_best[2]}L)  "
              + "  ".join(f"{n}={elite_mean[i]:.1f}"
                          for i, n in enumerate(NAMES)), flush=True)
        log.write(f"iter {it}: best={it_best[0]} W={it_best[1]} L={it_best[2]} "
                  f"elite_mean={[round(x,1) for x in elite_mean]}\n")
        if it_best[0] > best_f:
            best_f, best_vec = it_best[0], cands[order[0]]
        sigma = [s * 0.75 for s in sigma]  # anneal

    # held-out validation: best candidate vs baseline on fresh seeds
    print(f"\nvalidation on seeds {args.val_seed}.. "
          f"({args.val_games} games/seat, level {args.level}):", flush=True)
    vf, vw, vl = fitness(binary, best_vec, args.level, args.val_games,
                         args.val_seed, "val_best")
    print(f"  best candidate: {vf} ({vw}W/{vl}L)", flush=True)
    # like-for-like baseline number on the same validation seeds
    bf2, bw2, bl2 = fitness(binary, defaults, args.level, args.val_games,
                            args.val_seed, "val_base")
    print(f"  baseline:       {bf2} ({bw2}W/{bl2}L)", flush=True)

    write_weights(args.out, best_vec)
    verdict = "IMPROVES" if vf > bf2 else "no clear improvement"
    print(f"\nbest weights: {dict(zip(NAMES, [int(round(v)) for v in best_vec]))}"
          f"\nvalidation verdict: {verdict} "
          f"({vf} vs baseline {bf2})\nwritten to {args.out}")
    log.write(f"best={best_vec} tune_score={best_f} "
              f"val_best={vf} val_base={bf2} verdict={verdict}\n")
    log.close()


if __name__ == "__main__":
    main()