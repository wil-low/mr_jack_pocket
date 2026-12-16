---
description: One step of Ralph for Mr. Jack Pocket. Read AGENTS.md + doc/plan.md, implement the next incomplete plan step, build, test, commit, log, stop silently.
---

1. Read last 300 lines of `progress.txt` (if it exists).

2. Read `doc/plan.md`. The plan is a flat numbered list `1.` … `23.`; ground
   truth for all rules questions is `doc/rules.md`. Find the next incomplete
   step — the lowest-numbered step not marked done in `progress.txt`. If it
   is partially implemented, continue it instead of starting another.

3. Implement ONLY that step, following `AGENTS.md`:
   - `core.h`/`core.cpp` hold all game logic (no Arduino deps, compiled as-is
     into the sketch and the host tests); `mjp.ino` is only the Gamebuino UI
     layer (phase state machine, input, rendering).
   - `GameState` stays POD so AI search can snapshot with plain struct
     assignment; no floats; read-only tables/sprites/strings → PROGMEM
     (`progmem.h`, `bitmap.h`).
   - Respect the agreed design decisions already encoded in `core.h`
     (omniscient core with UI filtering, flip = identity, turn counter
     instead of token array, single hourglass counter, ring positions).
   - Strict literal rulebook reading; the plan's step 1 `TODO(confirm)` items
     (street masks, token pairing, turn-token hourglass worth, ring layout)
     must be resolved from the physical game and documented in
     `progress.txt` when picked.
   - Do NOT run clang-format; match existing style by hand.

4. Verify: `cd src/gamebuino && make all` must build clean. Once the test
   harness exists (plan step 11), also run `cd tests && ./run.sh` — must be
   green after any logic change. Simulator eyeball checks (plan steps 18,
   20, 21, 23 use `make sim`) are not available to you: implement everything
   implementable, note the pending eyeball check in `progress.txt`, and
   continue only if the plan allows.

5. Commit your changes with a message referencing the step number (e.g.
   "Step 4: initGame"). Stage only the specific files you changed — never
   `git add -A`. Do not commit progress.txt.

6. After completing the step, append to `progress.txt` (using `cat >>`):
   - Step number + title, marked done
   - Key decisions made and reasoning (especially rule interpretations and
     TODO(confirm) resolutions)
   - Files changed
   - Blockers, pending simulator checks, or notes for the next iteration
   Keep entries concise. Sacrifice grammar for the sake of concision. This
   file helps future iterations skip exploration.

ONLY DO ONE STEP AT A TIME. STOP AFTERWARDS.
