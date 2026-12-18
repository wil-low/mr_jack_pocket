# Handoff: AI-turn stalls, "lost keypresses", and the stack-overflow bug

Status: **resolved on device (2026-12-18)** — the device-side stalls had an
external root cause (GBUC emulator core bug, fixed + verified); the sim-side
findings below (F1–F3) still inform cadence/UX decisions. This document is
the complete diagnostic record; see §0 for the resolution. Everything below
§0 is measured on the Simbuino4Web emulator (real-time ATmega328), not
estimated, with the shipped AI config `{2, 2}`. Read `AGENTS.md` →
`doc/rules.md` (logic ground truth), `doc/architecture.md` (layers, quirks),
`.pi/skills/simbuino/SKILL.md` (sim driving) before touching code. The
running log of decisions is `progress.txt` (gitignored).

## 0. Resolution (2026-12-18)

- **Device-side stalls ("AI turn stuck ~10 s" on the NextUI handheld running
  the GBUC emulator core): root cause was external to this repo.** The GBUC
  libretro core passed SBIW's borrow formula as ADIW's C flag, so the Arduino
  core's 32-bit `millis()` increment (`adiw r24,2; adc …`) consumed the
  inverse carry out of bit 15 → word-boundary corruption of the guest counter
  (+65538/−65534 jumps) → `aiStepDue()` and the appeal/game-over timeouts
  misfired. Fixed in gamebuino-classic-libretro `3145ac9` (flaws §F23);
  verified end-to-end (run-tests rc=0 + golden unmoved, cpu_test 475/0,
  monotonic millis probes, MJP analyzer rc=0) and **confirmed by the user on
  the physical console — no more stalls**. Repro/diagnosis: that repo's
  `doc/HANDOFF-millis-corruption.md` + this repo's `src/gamebuino/millisprobe*/`
  sketches (AIBATTLE=1 headless runs via their hostview).
- **F4 (AI stack reaching the globals): neutralized.** W1 slimming + the
  Move→1-byte-ID refactor. Post-refactor headroom (GBUC hostview, 4096-frame
  AIBATTLE runs + the analyzer): LEVEL=2 min **474 B** (mean 496), LEVEL=3
  min **355 B** (mean 386) — both above the 300 B target (previously: 29 B
  in the debug build, LEVEL=3 crashing the device).
- **W3 (cooperative search): done** (v2, flicker-free — §7). **W1: done.**
  All of it since committed (latest: `575afe8` probes + AIBATTLE switch).
- **W2 (cadence): still an open UX call** — the shipped 100/500/2000 ms
  values stand until the user signs off (§7/§8).
- The sim-side findings F1–F3 (cadence arithmetic, blocking search, dropped
  taps) were measured on Simbuino4Web and still apply to the sim UX; the
  device stalls were never about those.

## 1. Symptom as reported by the user

"AI turn looks stuck for ~10 s where nothing is happening on the screen, as
if some keypresses are lost or out of sync." Only on the AI's turn. The human
is not pressing keys during the AI's turn. Never stuck indefinitely — it
always resumes.

## 2. What the replay code does (all verified in the current tree)

| Code | File:lines | Role |
|------|-----------|------|
| cadence defines | `mjp.ino:686-696` | `AI_KEY_DELAY_MS 500`, `AI_THINK_PAUSE_MS 100`, `AI_STEP_QUEUE 4` (overridden by `-DMJP_FAST_SIM`) |
| `buildAiSteps()` | `mjp.ino:733` | compiles a `Move` into 1-4 steps (Token, Steps/Tile/Turns/Tile2/Joker, Commit) |
| `applyAiStep()` | `mjp.ino:783` | applies one step to the pick state machine; `Commit` → `commitMove()` |
| `aiEnsureSteps()` | `mjp.ino:832` | per frame: 100 ms think pause → **blocking `aiChooseMove()`** → build steps → arm `aiStepNextMs = millis() + AI_KEY_DELAY_MS`; fallback `applyMove` if a queue ends without consuming a token |
| `aiStepDue()` | `mjp.ino:897` | fires one step index per `AI_KEY_DELAY_MS` |
| loop gate | `mjp.ino:1209` | `if (aiStepActive || aiTurns())` → step path, else `nextKey()` → `handlePick()`; real buttons are gated out during the AI's turn |
| `AI_AUTO_MS 2000` | `mjp.ino:56-60` | appeal-result icon auto-dismiss and game-over auto-restart in AI-battle mode |

**The queue itself is clean.** 11 bot games / 219 picks: every planned step
fired in the planned order (0 real mismatches), no `FALLBACK direct apply`,
no wedge, `tokensUsed` advanced on every pick. So "lost keypresses" is NOT a
queue/replay-logic bug.

## 3. Measured numbers (shipped cadence, AI `{2,2}`, AI-battle mode)

| Quantity | Measured |
|----------|----------|
| wall time per AI turn | **8.0 – 8.8 s** |
| wall time per game (8 turns) | **44.2 s** (avg 5.5 s/turn) |
| `aiChooseMove` per pick | mean **145 ms**, max **909 ms** |
| search-tree nodes per pick (host, depth 2) | mean 385-523, max 2523 |
| `aiEvaluate` probes per Investigator pick | mean 1803, max 22104 |
| frames drawn **during** a search | **0 in 117 of 219** searches |
| appeal icon (AI-battle auto-dismiss) | **2000 ms** |
| dead time before a pick's first step | **500 ms** (`aiStepNextMs` armed after the search) |

Per-turn arithmetic: 4 picks × (100 ms think + 500 ms pre-step + 2-3 × 500 ms
steps) ≈ 6.0-6.5 s + 2000 ms appeal + ~460-1090 ms search ≈ **8-9 s**. That is
the "10 s of nothing". It is by-design timing, not desync.

## 4. Four findings

**F1 — Cadence arithmetic dominates.** The replay fires one step per 500 ms,
plus a 500 ms delay before the *first* step of every pick (armed after the
search returns), plus a 100 ms think pause, plus 2000 ms of appeal icon. A
pick with 3 sub-stages therefore costs ~2.1 s of screen time.

**F2 — The search blocks the UI loop.** `aiChooseMove()` runs inside `loop()`
with no `gb.update()` (see `aiEnsureSteps`, `mjp.ino:832`). Measured: 117/219
searches drew **zero** frames; the 909 ms first pick of a game drew zero
frames. Consequence: blink (`(millis()>>8)&1`), HUD, cursor and board are
frozen for the whole search — visually indistinguishable from a hang.

**F3 — Real taps are dropped by the library during those windows.**
`Buttons::pressed()` (`~/Arduino/libraries/Gamebuino/Buttons.cpp`) returns
true only on the frame where the state counter is exactly `1`, and
`Buttons::update()` runs only inside `gb.update()`. A ~120 ms tap that starts
and ends inside a frame-less window is never seen — it is lost, not queued.
Separately, the loop gate (`mjp.ino:1209`) *intentionally* swallows buttons
while `aiStepActive || aiTurns()`. Both effects read as "keypresses lost /
out of sync" at the human↔AI boundary.

**F4 — LATENT BUG, real: the AI stack reaches the globals.**
Probe (`-DMJP_SP_PROBE`, `SP=1`) records the lowest `SP - &__heap_start`
seen inside `aiSearch`:

* Debug build (`make all FAST=1 SP=1 SERIAL=1`): globals **1237 B**, 811 B
  for locals → **headroom 29 B** at the deepest frame.
* Shipping build (`make all`): globals **856 B**, 1192 B for locals →
  headroom ≈ **410 B** (29 + the 381 B of Serial/Print globals the debug
  build adds).

`.bss` layout (from `avr-nm -S build/mjp.ino.elf`, addresses ascending; the
stack descends from `0x8008ff`, so it hits the **highest** globals first):

```
0x800290  512 B  _displayBuffer
0x800490   33 B  gameState          <-- game state
0x8004b1  157 B  Serial             <-- serial dies
0x80054e  135 B  gb                 <-- buttons, display, frameCount  <-- HIT FIRST
0x8005d5         __heap_start
```

Proof, reproduced 3×:

* `SEARCH ms=909 frames=8628 headroom=29 fA=8784 fB=156` — 8628 frames drawn
  during a 909 ms search is impossible at 25 fps ⇒ `gb.frameCount` was
  corrupted (the Timer/UART ISRs push 10-30 B at the deepest point and land
  in `gb`). Both such runs then **wedged**: serial stops after the first pick.
* `make all LEVEL=3 SP=1 SERIAL=1 FAST=1` (AI level 3): the sketch **dies
  inside the first search** — `SEARCH begin` logged, no return, no further
  output at all.

Each extra AI ply costs ~200 B (`aiSearch` frame = `Move[76]` 152 B +
`GameState` child 32 B + locals); `aiChooseMove`'s own frame is ~350 B
(`moves[76]` 152 + `bestMoves[76]` 152 + child). `AI_MAX_DEPTH` is 6 and
`tests/run.sh` runs level 4/5, so **the depth is one tuning change away from
crashing the device**, and the corruption mode is exactly "buttons/state
garbled, screen stuck, keys out of sync".

## 5. Debug switches that now exist (shipped behaviour unchanged)

```sh
cd src/gamebuino
make all                              # shipping: 19288 B flash / 856 B RAM
make all FAST=1 SP=1 SERIAL=1         # sim-debug: 21346 B / 1237 B, AI pauses 120/30/500 ms
make all FAST=1 SP=1 SERIAL=1 LEVEL=3 # deeper search, same probe
```

* `FAST=1` → `-DMJP_FAST_SIM` (user-approved fast-test cadence: `AI_KEY_DELAY_MS
  120`, `AI_THINK_PAUSE_MS 30`, `AI_AUTO_MS 500`; shipped 500/100/2000 are the
  `#else` branch).
* `SP=1` → `-DMJP_SP_PROBE`: `mjpProbeSp()` in `core.cpp:697` (`aiSearch`
  entry) tracks the worst headroom; `mjp.ino` logs it after each search.
* `SERIAL=1` → `-DMJP_SIM_SERIAL`: playback logs to the sim serial console.
* `LEVEL=n` → `-DAI_LEVEL=n` for `AI_JACK`/`AI_INVESTIGATOR`.
* Flags reach the compiler via `--build-property build.extra_flags`.
  `build/flags.stamp` is a `force`-dependent target that, on a flag change,
  deletes arduino-cli's cached objects — **a reused `build/` dir silently
  keeps the previous flags** (this bit us once; the size report is the tell:
  856 vs 1237 globals).

`tools/mjp_serial_analyze.py LOG [--min-headroom=300]` parses the serial log
and reports: per-pick search ms, frames drawn during searches, headroom,
impossible frame deltas (⇒ `gb.frameCount` corruption), per-game wall ms,
and **planned-vs-fired step sequences**. Exit code ≠ 0 on any of those.

## 6. Reproducing in the simulator

```sh
cd src/gamebuino && make all FAST=1 SP=1 SERIAL=1 && cp build/mjp.ino.hex ~/Arduino/Simbuino4Web-patched/hex/
# fresh, cache-busted load (the profile caches the hex!):
PW=$(bash .pi/skills/simbuino/scripts/pwjs.sh)
node "$PW" open "http://localhost:8000/Index.html?hex=hex/mjp.ino.hex&cb=$(date +%s)"
```

Key sequence (canvas must have focus; `K`=A, `L`=B, `D`=down):
`K` (title splash) → `K` (Play → setup menu) → `D` `D` (AI battle) → `K`
(bots play both sides). Expect `BOOT mjp`, `SETUP opt=2`, `STARTGAME T=…`.
Read logs with `document.getElementById("serial").value`; sample ≥ 120 s for
10 games. Run 1 game ≈ 14 s with `FAST=1`, ≈ 44 s at shipped cadence.

Gotchas (all hit during this session): the first press after a page load can
be dropped; `gb.menu()` is blocking and eats a queued `A`; log truncation at
the sampling cutoff looks exactly like a dropped step (check that the
`AI pick` line is not the last line before blaming the queue); this session's
model cannot read screenshots ⇒ trust the serial console.

## 7. Fix plan (agreed direction: stack first, then cadence, then yield)

**W1 — Stack slimming (kills F4; do first).**
1. `aiChooseMove` (`core.cpp:759`): drop `Move bestMoves[AI_MAX_MOVES]`
   (152 B) — keep tie candidates as indices (`uint8_t bestIdx[76]`, 76 B) or
   count ties and pick the k-th with a second pass. Keep the move *order*
   identical (tie-break is `nextRandom`-driven ⇒ determinism tests).
2. `aiSearch` (`core.cpp:697`): remove the array from every frame —
   enumerate one move at a time (index → `Move` mapping over the present
   faces, `isLegalMove`-filtered) instead of `Move moves[76]`.
3. Kill the deepest frame (`.pi/../arduino-optimizations` skill §6): when
   `ply + 1 >= depth`, score children inline with a small leaf helper
   (`peek ? aiEvaluate : aiEvaluateExpected`) instead of recursing in.
4. Target: **headroom ≥ 300 B in the `SP=1 SERIAL=1` build** (i.e. ≥ 680 B
   shipping), verified with `tools/mjp_serial_analyze.py --min-headroom=300`
   over ≥ 10 bot games at LEVEL=2; document the worst-case chain + budget in
   `doc/architecture.md` (step 23 section).
5. Optional cheap safety net in the shipping build: write a 16-bit sentinel
   at `&__heap_start` in `setup()`, check it once per frame in `loop()`, and
   on mismatch draw a marker / restart the pick — makes overflow visible
   instead of silent.

**W2 — Cadence (kills F1; UX values need user sign-off).**
* Arm the first step immediately (`mjp.ino:880` `aiStepNextMs = millis()`,
  not `+ AI_KEY_DELAY_MS`) — the 500 ms pre-step dead zone is pure loss.
* `AI_KEY_DELAY_MS` 500 → ~250; `AI_AUTO_MS` 2000 → ~800.
* Expected result ≈ 4 s per AI turn; re-measure with the analyzer.

**W3 — Cooperative search (kills F2/F3).**
* Yield to `gb.update()` **between root moves only** (never inside the
  recursion) so frames keep drawing and taps register during the search.
  Keep `core.cpp` UI-free: pass a yield callback in `AIConfig`/a small
  `AIHooks { void *ctx; void (*yieldFn)(void *); }` struct in `core.h`;
  `mjp.ino` implements it as `gb.update(); drawBoard(); drawCursor();` plus
  a "thinking" marker (the move-marker underline already blinks for the AI).
* Slice budget ~40-60 ms per slice; determinism must not change (no RNG in
  the yield path; tests `tests/run.sh` must stay green, per-seed results
  identical).

**W3 v2 (flicker-free re-fix).** The first W3 (commit 9d77e96, reverted) called
`gb.update()` on *every* yield while redrawing only every 40 ms. The display
frame-end path (`Gamebuino::update()` → `Display::update()` + `clear()`)
transfers the buffer **and clears it**, so a frame-end landing without a
fresh draw in between puts a blank (cleared) buffer on screen — the blank
flash the user saw as flicker. v2 invariant: **`gb.update()` runs only
immediately after a redraw** (same 40 ms throttle), so every transferred
buffer was drawn by that very call; throttled yields do nothing at all.
Verified (60 s sim, 2 bot games): 0 blank frames over 395 canvas samples,
every search > 40 ms draws frames (12 zero-frame searches remain, all
< 40 ms), headroom min 361 B, step drift max 76 ms, frames between steps
min 10, tests green. Shipping build 861 B RAM.

**W3 v3 (in-recursion yield; 2026-12-18).** User: yield more often.
`aiSearchBranch` now calls the published hook every `AI_YIELD_NODES` (64)
branch visits (core.cpp), on top of the between-root-moves yields. The
yield draw chain sits on top of the deepest branch frame: same-seed
hostview A/B at LEVEL=4 measured min headroom 240 → 196 B (chain ≈ 44 B),
zero-frame searches 12/49 → 0/43, move sequences identical, tests green.
Platform note: the browser sim's AtmelProcessor enters an emulated-CPU
TypeError loop on this sketch at LEVEL=4 (pure HEAD included) — measure
via `~/prj/nextui/gamebuino-classic-libretro` `tests/hostview` with
`--opts "gbuc_logging=On"` (serial TX mirrored to stderr).

**Verification checklist after each workstream**
`cd src/gamebuino && make all` (clean, sizes recorded) → `cd tests && ./run.sh`
(matrix thresholds green) → `make all FAST=1 SP=1 SERIAL=1 [LEVEL=3]` + sim
run + `tools/mjp_serial_analyze.py --min-headroom=300` → eyeball a normal
human-vs-AI game in the sim for key responsiveness. Update `progress.txt`
(never committed) and, if numbers change, the step-23 notes in
`doc/architecture.md` / `doc/strategy.md`.

## 8. Open items

* Cadence/appeal values (W2) are a UX call — the current shipped values are
  user-chosen (the 100 ms think pause and the 500 ms-per-step cadence were
  explicit user requests), so confirm before changing them.
* `MJP_FAST_SIM`/`MJP_SP_PROBE`/`AI_LEVEL` are permanent debug switches; the
  probe costs 2 B of globals in the shipping build (`g_mjpMinHeadroom`).
* `AI_MAX_DEPTH 6` is unreachable on-device today (level 3 already crashes);
  W1 is what makes level 3+ testable at all.
* Nothing from this session is committed; the tree has: `Makefile` switches +
  flags stamp, `mjp.ino` switches/logs, `core.cpp` probe, `progress.txt`
  entry, this document, `tools/mjp_serial_analyze.py`.

## 9. Appendix — raw evidence

```
BOOT mjp / SETUP opt=2 / STARTGAME T=7842
SEARCH begin T=7945 frame=156
SEARCH ms=909 frames=8628 headroom=29 fA=8784 fB=156   <- gb.frameCount corrupted
AI pick act=7 a=0 b=0 steps=6 picker=0 tok=0            <- then wedged, no more output

LEVEL=3: SEARCH begin T=7894 frame=155                  <- never returned (crash)

Shipped cadence, per-turn gaps: last Commit -> next SEARCH begin = 2154 / 2151 / 2144 ms
  (appeal icon, AI-battle auto-dismiss 2000 ms)
FAST cadence gap classes: Token->Tile 137 ms max, Commit->search 1069 ms max
Sizes: shipping 19288 B flash / 856 B RAM; debug 21346 B / 1237 B
Host depth-2 cost per pick: nodes mean 385 (Inv) / 523 (Jack), max 2523;
  aiEvaluate probes mean 1803 (Inv), max 22104; host time mean 0.09 ms max 1.06 ms
```
