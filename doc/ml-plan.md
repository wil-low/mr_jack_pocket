# ML Plan — NN Policy Head (track 2, variant A)

Step-by-step plan for the 8-bit policy network: a net pretrained on the
host that predicts the next move from the game state, distilled from the
shipped depth-4 search (search distillation / expert iteration — see
`doc/strategy.md` § "ML feasibility", § "Policy-network design estimate"
and § "Search distillation and expert iteration"; rules ground truth is
`doc/rules.md`).

Starting point is **variant A**: compact bit input (128) → 32 hidden → 74
move logits, ~6,570 B of int8 weights/biases in PROGMEM, activations in
`.bss`. Variant B (one-hot input) and deeper labels are later A/B options
(step 12), not the starting path.

Binding constraints (from `doc/strategy.md` § Platform constraints):

- ATmega328: 32 KB flash (~21.3 KB used after the `-mrelax` trims), 2 KB
  SRAM, no FPU; weights are 1 byte each, streamed via `pgm_read_byte`.
- Stack headroom is 234 B min at LEVEL=4 — inference must run in a
  non-recursive frame with static buffers, never growing the `aiSearch`
  chain (`doc/architecture.md` § "AI stack budget").
- No-peek: Investigator-seat inputs carry public info only — the secret
  block (`jackIdentity`, Jack's hourglass total) is zeroed for that seat.
- The appeal stays a forced truthful transition (V2): the net is called
  once per pick, never after the 4th token, exactly like `aiChooseMove`.

Working agreement: one step at a time; `cd src/gamebuino && make all`
after every source change (must build clean) and `cd tests && ./run.sh`
green before moving on; commit each completed step; append decisions to
`progress.txt`.

1. **Input encoder, shared host/device** (`src/gamebuino/mjp/nnfeat.h` +
   `nnfeat.cpp`, no Arduino dependencies — compiled into both the sketch
   and the host tests, like `core.h`/`ai.cpp`): `GameState` + seat flag →
   128-byte input vector in the compact bit encoding from
   `doc/strategy.md` § Policy-network design estimate (tiles 9×7 bits,
   detectives 3×4, turn/picker, tokenUp/tokensUsed/rotatedSlot (encoded
   as a one-hot 9-bit mask), hourglass fields, suspects-up count, LOS mask,
   flags, jackIdentity).
   For the Investigator seat the encoder zeroes the secret block itself
   (`jackIdentity`, `hourglasses`) — the single place no-peek is enforced
   on the input side. Unit tests in `tests/test_core.cpp` (or a new
   `tests/test_nnfeat.cpp` wired into `tests/run.sh`): fixture-state
   encoding is deterministic and round-trips the documented fields, the
   secret block is zero for the Investigator seat and present for the
   Mr. Jack seat, and two encodes of the same state are identical.

2. **Root-score capture hook (host)**: expose the depth-4 root scores for
   all legal moves so the data harness can record them. The root search
   already computes them (`scores[AI_MAX_MOVES]` in the root loop of
   `ai.cpp`); add a test-only entry point following the existing
   `MJP_EVAL_TESTS` pattern (e.g. `#ifdef MJP_NN_DATA` or a plain
   `mjpAiRootScores(state, config, Move *out, int16_t *scores,
   uint8_t *count)` in `ai.h`) — never defined in the sketch build. The
   hook must respect the no-peek seat rule (same public/secret split as
   `aiChooseMove`). Unit test: the score list covers exactly the legal
   moves of a fixture state, and in a position with a unique best move
   the hook's argmax equals what `aiChooseMove` picks.

3. **Data-generation harness** (`tests/nn_data.cpp`, built by
   `tests/run.sh` or a sibling script): mirror `tests/ai_matrix.cpp`'s
   `playGame` loop; play N games per seat assignment with the depth-4
   teacher on both sides (fixed seed range, reproducible). At every pick,
   record one dataset row: the encoded input (step 1), the picking seat,
   the root scores + move list (step 2), and the teacher's chosen move.
   Write rows to a binary dataset file (fixed-width records, magic header
   with the encoding version so old datasets are detectable). Rough
   budget: ~32 picks/game, ~0.1–0.3 s/pick host search → ~10k games ≈ one
   overnight run; support parallel shards (one process per seed range,
   concatenated afterwards). Sanity check the output: row count ≈ games ×
   picks, score vectors non-empty, no invalid moves recorded.

4. **Training script** (`tools/nn_train.py`): load a dataset file; train
   the variant-A MLP (128 → 32 → 74, tanh or ReLU hidden — pick one and
   record it) with soft-label cross-entropy against the teacher's root
   scores (invalid/masked moves get sentinel scores, softmax over the
   legal set only). Hold out whole games (never states) for validation;
   report validation top-1 agreement with the teacher's argmax and top-3
   coverage. Python framework: numpy if sufficient, PyTorch if installed —
   decide at the start of this step and note it in `progress.txt`. Save a
   checkpoint (host floats) for step 5.

5. **Quantization + export**: per-tensor symmetric int8 quantization of
   W1/b1/W2/b2 (record the scales; if a tensor degrades validation, try
   per-channel and note the deviation). `tools/nn_export.py` (or a flag
   on `nn_train.py`) emits `src/gamebuino/mjp/nn_weights.h`: int8 arrays
   ready for PROGMEM (`PROGMEM`/`RPROGMEM`-style constants per the
   existing `progmem.h` patterns), plus scale constants and the encoding
   version. Assert the total size equals the budget (6,570 B for variant
   A) and that the exported integers reproduce the quantized host model
   bit-exactly (small host-side check in the same step).

6. **Device inference** (`src/gamebuino/mjp/nn.h` + `nn.cpp`):
   `void nnInfer(const uint8_t *input, int8_t *out)` — integer-only
   forward pass, weights via `pgm_read_byte`, activations in static
   `.bss` buffers (128 B input + 32 B hidden + 74 B output ≈ 234 B),
   non-recursive, no heap, no float, `__attribute__((noinline))` on the
   heavy loops if needed to keep frames slim. Host-mirror test: compile
   the same `nnInfer` for the host against the quantized weights and
   assert it reproduces the exported model's outputs exactly (integer
   arithmetic is platform-independent; this catches encoding mistakes).

7. **Wire the policy level into `aiChooseMove`**: new level constant
   (e.g. `AI_LEVEL_NN`; keep numeric levels 0–6 untouched) — when
   selected, encode the state (step 1, seat from `currentPicker`), run
   `nnInfer`, mask the 74 logits with `isLegalMove` (per-state reachable
   set ≤ 67), argmax the logits, tie-break via `nextRandom` for seed
   reproducibility. The recursion path stays untouched: no change to
   `aiSearch`/`forEachLegalAction`. UI/menu plumbing for the new level is
   a separate concern (only if the user wants it selectable in-game).

8. **Budget verification**: `make all` — flash must stay within the 32 KB
   budget (expected ≈ 21.3 KB + 6.4 KB ≈ 27.7 KB; record actual sizes)
   and the build must stay warning-clean. Then `make all LEVEL=<nn> SP=1`
   + sim `AIBATTLE` + `tools/mjp_serial_analyze.py`: stack headroom
   (must not drop below the LEVEL=4 baseline of 234 B), per-pick
   inference time (expect ~1–2 ms), zero frame corruptions. Record the
   numbers in `doc/strategy.md` § Budget and `progress.txt`.

9. **Host strength matrix**: NN level vs level 0 (random baseline) and
   vs level 4, both seats, fixed seeds — extend `tests/ai_matrix.cpp`
   (or a dedicated driver) so the NN level can be selected. Append the
   full result table to `doc/ai-matrix-results.md` with the commit hash
   of the code under test (append-only rule; A/B runs list both trees).
   This is the go/no-go measurement against the shipped L4 strength.

10. **Sim + device verification**: `make sim` with the NN seat — full
    games both sides via the simbuino skill: no stalls, appeal flow and
    tile flips correct, game-over screens reached. Hand the device build
    to the user for a physical-device pass (the accepted workflow for
    AI changes). Fix anything found before proceeding.

11. **Expert iteration, round 1**: regenerate the dataset from the NN's
    own play — the net plays the games (state distribution = the net's),
    the depth-4 teacher labels every pick — retrain (steps 4–5), rebuild,
    re-measure (steps 8–10). Repeat while validation and the matrix keep
    improving; stop when a round regresses. This is the path beyond the
    teacher's ceiling (`doc/strategy.md` § Search distillation).

12. **Variants and deeper labels (later A/B)**: variant B (one-hot input,
    234 → 24 → 74, ~7.3 KB) and/or depth-5/6 teacher labels (note: cost
    grows per ply, the V2 appeal breaks the ply/pick mapping across the
    appeal, and `AI_MAX_DEPTH 6` caps the shipped search — host-only
    deeper config needed). Each is a full A/B against the adopted variant
    in `doc/ai-matrix-results.md`; adopt only on matrix evidence.