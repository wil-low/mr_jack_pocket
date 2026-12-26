#include "ai.h"

// NN policy head (ml-plan step 7): compiled only under MJP_NN. The
// shipped game excludes it by default (sketch: `make all NN=1`; the host
// tests always define it — see tests/run.sh).
#ifdef MJP_NN
#include "nn.h"
#include "nnfeat.h"
#endif
#include "progmem.h" // TOKEN_PAIRING, RING_LOOK_*, EVAL_SUSPECT_SHIELD
                     // (PROGMEM; host-safe)

// AI implementation (plan step 15) — search, evaluation and move choice
// on top of the core rules. Split out of core.cpp; see ai.h for the
// contracts and doc/strategy.md for the design. No Arduino dependencies;
// compiled into the sketch and the host-side tests.

// TEMP stack-headroom probe (AVR only): lowest SP seen inside the AI
// recursion, minus the end of .data/.bss. 0 = the stack reached the
// globals. Defined unconditionally (mjp.ino reads it for the headroom
// log); only the probe function is SP=1-gated.
uint16_t g_mjpMinHeadroom = 0xFFFF;
#ifdef MJP_SP_PROBE
#include <avr/io.h>
extern char __heap_start;
extern "C" {
void mjpProbeSp() {
    uint16_t hr = (uint16_t)SP - (uint16_t)&__heap_start;
    if (hr < g_mjpMinHeadroom)
        g_mjpMinHeadroom = hr;
}
}
#endif

// --- Plan step 15: AI skeleton (rules §5.1/§5.2 pick structure, §7/§8) ----

// Search budget. One ply = one pick. The appeal is NOT a ply: the shipped
// game makes no claim decision there (startAppeal takes isJackVisible —
// always truthful), so it is a forced transition that ENDS the line — the
// moment the 4th token is consumed it is applied to the child and the
// post-appeal position is scored, never searched further (V2). Depth is
// capped so the
// recursion stays small on the ATmega328 (plan step 23 re-checks the stack).
// The search frames stay small (handoff W1): moves are enumerated one at a
// time through forEachLegalAction — no Move[AI_MAX_MOVES] scratch array in
// the recursion — and children at the depth horizon are scored inline via
// aiLeafScore instead of recursing into a leaf frame.
#define AI_MAX_DEPTH 6
#define AI_MAX_MOVES                                                           \
    67 // Tokens are double-sided (TOKEN_PAIRING): at most
       // 4 faces are up at once (one side per token,
       // Rotation deduped). Worst up-set: MoveX 2 + MoveX
       // 2 + Exchange C(9,2) 36 + Rotation 9x3 27 = 67
       // (verified exhaustively on the host).

// Terminal scores dominate the heuristics; ply-adjusted so the AI prefers
// fast wins and slow losses.
#define AI_WIN_SCORE 10000
#define AI_INF 30000

// Heuristic weights (Mr Jack's perspective, positive = good for him).
// Integer only, no floats. The five scalars were tuned offline 2026-12-19
// (CEM over candidate-vs-baseline mirror games, tests/ai_tune.cpp +
// tests/tune_weights.py — see doc/ai-matrix-results.md) and re-tuned
// 2026-12-23 after the no-peek appeal fix (same harness; held-out
// +538 W−L over 101,376 L4 games, z ≈ 3.4); the shield table in
// progmem.h is still an initial value. EVAL_DEF_* are the shipped
// defaults — the single source for both builds: the sketch uses them
// directly, the host tuning harness (MJP_EVAL_TUNABLE) copies them into a
// swappable runtime weight set (mjpEvalTuningInit).
#define EVAL_DEF_HOURLASS_W 89 // base value per hourglass (pacing adds more)
#define EVAL_DEF_DIST_W 2      // per ring step of detective proximity
#define EVAL_DEF_CLUSTER_W 19  // per unit of LOS exposure min(k, n-k)
#define EVAL_DEF_GROUP_W 3     // per ring step of detective spread
#define EVAL_DEF_PACE_W 1      // hourglass pacing-bonus scale
// §8 continuation endgame (n == 1, hourglasses >= 6): the only win
// left for the Investigator is a visible appeal before turn 8, so a
// post-appeal position with the sole suspect in the line of sight is
// worth this much to the Investigator (negative for Mr Jack). Sized
// above the combined distance+grouping range (66 + 54), so visibility
// dominates those terms in this state; appeal-terminal scores still
// dominate it. Fixed (not part of the tuned five scalars).
#define EVAL_CONT_VIS_W 128

#ifdef MJP_EVAL_TUNABLE
// Tunable build (tests/ai_tune.cpp): the EVAL_* names resolve through the
// active weight set; the harness swaps g_evalTuning per seat.
EvalTuning *g_evalTuning;
static EvalTuning s_evalDefaults;
void mjpEvalTuningInit(void) {
    s_evalDefaults.hourglassW = EVAL_DEF_HOURLASS_W;
    s_evalDefaults.distW = EVAL_DEF_DIST_W;
    s_evalDefaults.clusterW = EVAL_DEF_CLUSTER_W;
    s_evalDefaults.groupW = EVAL_DEF_GROUP_W;
    s_evalDefaults.paceW = EVAL_DEF_PACE_W;
    for (uint8_t i = 0; i < 10; i++) {
        s_evalDefaults.shield[i] = pgm_read_byte(&EVAL_SUSPECT_SHIELD[i]);
    }
    g_evalTuning = &s_evalDefaults;
}
#define EVAL_HOURLASS_W g_evalTuning->hourglassW
#define EVAL_DIST_W g_evalTuning->distW
#define EVAL_CLUSTER_W g_evalTuning->clusterW
#define EVAL_GROUP_W g_evalTuning->groupW
#define EVAL_PACE_W g_evalTuning->paceW
#else
#define EVAL_HOURLASS_W EVAL_DEF_HOURLASS_W
#define EVAL_DIST_W EVAL_DEF_DIST_W
#define EVAL_CLUSTER_W EVAL_DEF_CLUSTER_W
#define EVAL_GROUP_W EVAL_DEF_GROUP_W
#define EVAL_PACE_W EVAL_DEF_PACE_W
#endif

// Circular ring distance between two ring positions (clockwise steps
// either way round the ring, 0..RING_POSITIONS/2). The modulo is done
// with compare/subtract instead of `%`: -Os compiles `% RING_POSITIONS`
// to a __divmodhi4 call — two software 16-bit divisions per ringGap,
// six per aiGroupTerm, i.e. per leaf eval (x86 -O2 strength-reduces the
// constant division, so host profiles never showed it). b +
// RING_POSITIONS - a is 1..23, so one conditional subtract is the exact
// modulo. Bit-identical for all 144 position pairs.
static uint8_t ringGap(uint8_t a, uint8_t b) {
    uint8_t d = (uint8_t)(b + RING_POSITIONS - a);
    if (d >= RING_POSITIONS)
        d -= RING_POSITIONS;
    if (d > RING_POSITIONS / 2)
        d = (uint8_t)(RING_POSITIONS - d);
    return d;
}

// Hourglass value + pacing. `hg` is the count this evaluation may
// legitimately use: Mr Jack's true total in his own tree, the public
// hourglassesSeen in the Investigator's (no-peek — see aiEvaluateExpected).
// Base weight per hourglass, plus a bonus when the six-hourglass goal is
// close (hg >= 4; hg == 6 is terminal and never reaches the eval): the
// sooner Mr Jack converts, the better — before the Investigator thins the
// suspects or turn 8 ends (rules §7/§8).
static int hourglassTerm(const GameState &state, uint8_t hg) {
    int score = (int)hg * EVAL_HOURLASS_W;
    if (hg >= JACK_GOAL_HOURLASSES - 2) {
        uint8_t turnsLeft = (uint8_t)(MAX_TURNS - state.turn + 1); // 1..8
        score += EVAL_PACE_W * (int)hg * (int)turnsLeft;
    }
    return score;
}

// Convex suspect shield: the value of the face-up suspect count, from a
// table whose marginal grows as the count shrinks — one remaining suspect
// is the Investigator's goal (rules §7), so the last suspects are worth
// the most (the old linear x40 mispriced the endgame). Takes the count
// directly (plan step 3): shield and exposure share one countUpSuspects
// scan per leaf.
static int aiShieldTerm(uint8_t n) {
#ifdef MJP_EVAL_TUNABLE
    return (int)g_evalTuning->shield[n];
#else
    return (int)pgm_read_byte(&EVAL_SUSPECT_SHIELD[n]);
#endif
}

// Detective proximity given a known Jack slot: each detective's
// clockwise ring steps to the nearest ring position that looks at that
// slot (close detectives pressure him). The per-(ringPos, slot) minimum
// is precomputed in MIN_RING_STEPS (progmem.h, derived from
// RING_LOOK_SLOT; test_ringLookTable re-derives every entry): one table
// lookup per detective instead of a 12-position scan — bit-identical
// scores, ~12x fewer inner iterations on the hottest eval path. 0xFF =
// no ring position looks at the slot -> the detective contributes 0
// (slot 4 is never looked at).
static int aiDistTermSlot(const GameState &state, uint8_t jackSlot) {
    int score = 0;
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        uint8_t steps =
            pgm_read_byte(&MIN_RING_STEPS[state.detectives[d]][jackSlot]);
        if (steps != 0xFF)
            score += (int)steps * EVAL_DIST_W;
    }
    return score;
}

// Same, with the slot found by scanning the board for jackIdentity — the
// caller decides who may peek (no-peek, plan step 15). Used where the
// slot is not already known: Mr Jack's own tree and the test hook. The
// expected-case loop passes its loop variable instead (see
// aiEvaluateExpected — the face-up board view is public there).
static int aiDistTerm(const GameState &state) {
    uint8_t jackSlot = 0xFF;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspect == state.jackIdentity)
            jackSlot = s;
    }
    if (jackSlot == 0xFF)
        return 0;
    return aiDistTermSlot(state, jackSlot);
}

// LOS exposure (player-strategy notes, doc/strategy.md): k = face-up
// suspects in the union line of sight. At the appeal the flipped set is
// k (Mr Jack claims not visible) or n-k (visible claim), so his shield
// loss peaks near k = n/2 — penalise min(k, n-k). Mr Jack's tree steers
// away from it (scatter the suspects, "one in each street, not in a
// line"); the Investigator's minimisation steers towards it ("half light,
// half dark"). Los and count are passed in (plan step 3) — the caller
// computes visibleSuspects/countUpSuspects once per leaf and shares them
// with aiShieldTerm.
static int aiExposureTerm(const GameState &state, uint16_t los, uint8_t n) {
    // Running bit instead of `1u << s`: AVR has no barrel shifter, a
    // variable shift compiles to a loop of adds (s is monotonic here).
    uint16_t faceUp = 0;
    uint16_t bit = 1;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspectUp != 0)
            faceUp |= bit;
        bit += bit;
    }
    uint8_t k = 0;
    bit = 1;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if ((los & bit) && (faceUp & bit)) {
            k++;
        }
        bit += bit;
    }
    uint8_t spread = (k < (uint8_t)(n - k)) ? k : (uint8_t)(n - k);
    return -(int)EVAL_CLUSTER_W * (int)spread;
}

// Detective grouping (player-strategy notes): penalise the pairwise
// clockwise-ring spread — Mr Jack prefers the detectives grouped (they
// cover fewer streets and one rotation can dodge them all), the
// Investigator's minimisation prefers them spread.
static int aiGroupTerm(const GameState &state) {
    uint8_t gap = 0;
    for (uint8_t a = 0; a < DETECTIVE_COUNT; a++) {
        for (uint8_t b = (uint8_t)(a + 1); b < DETECTIVE_COUNT; b++) {
            gap += ringGap(state.detectives[a], state.detectives[b]);
        }
    }
    return -(int)EVAL_GROUP_W * (int)gap;
}

// §8 continuation visibility: when both goals are met (continuing),
// only one suspect remains, so that tile IS Mr Jack publicly — its
// line-of-sight status is public information, no peek needed. The
// exposure term is dead at n == 1 (min(k, n-k) == 0) and the distance
// term is wall-blind, so without this term a visible sole suspect and
// a wall-blocked one scored identically, although the next appeal is
// the only remaining win. Penalise visibility (bad for Mr Jack).
static int aiContinuingTerm(const GameState &state, uint16_t los, uint8_t n) {
    if (!state.continuing || n != 1)
        return 0;
    uint16_t bit = 1;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspectUp != 0) {
            if (los & bit)
                return -EVAL_CONT_VIS_W;
            return 0;
        }
        bit += bit;
    }
    return 0;
}

// Evaluation core (Mr Jack's perspective, positive = good for him): the
// four board terms above, over the PUBLIC state plus jackIdentity (the
// caller decides who may peek — see aiSearch). The hourglass/pacing terms
// are added by the caller with the hourglass count the seat may know
// (hourglassTerm) — keeping them out of the core lets the Investigator's
// expected-case evaluation use the public part only (no-peek, plan step 15).
//
// noinline (LTO insurance, top_cap pattern): -Os -flto must never inline
// the evaluation chain into aiSearch/aiSearchBranch — a fat leaf frame
// merged into the recursion would be paid per level. The chain is separate
// symbols today; the attribute pins that against future LTO decisions.
static __attribute__((noinline)) int aiEvaluateCore(const GameState &state,
                                                     uint8_t n) {
    uint16_t los = visibleSuspects(state);
    return aiShieldTerm(n) + aiDistTerm(state) + aiExposureTerm(state, los, n) +
           aiGroupTerm(state) + aiContinuingTerm(state, los, n);
}

// Mr Jack's own evaluation: his tree may use his true hourglass total.
// noinline: see aiEvaluateCore.
static __attribute__((noinline)) int aiEvaluate(const GameState &state,
                                                 uint8_t n) {
    return aiEvaluateCore(state, n) + hourglassTerm(state, state.hourglasses);
}

// Expected-case evaluation for the Investigator's search: the mean of
// aiEvaluateCore over every still face-up suspect as Mr Jack, plus the
// hourglass/pacing terms on the PUBLIC part (hourglassesSeen). jackIdentity
// is never read directly — the search stays within the public information
// (plan step 15); in particular Mr Jack's secret Alibi draws (which live
// in state.hourglasses) must not leak into this seat's leaves. Zero
// face-up suspects (Mr Jack unmasked via a lie) scores as a lost game
// for him. noinline: see aiEvaluateCore — the probe GameState copy must
// stay out of the recursion's frame.
static __attribute__((noinline)) int
aiEvaluateExpected(const GameState &state, uint8_t n) {
    int total = 0;
    GameState probe = state;
    // Shield, exposure and grouping never read jackIdentity — hoist them
    // out of the per-suspect loop (plan step 2). Integer sum is
    // order/associativity invariant, so the leaf scores stay identical;
    // only the per-probe work drops to aiDistTermSlot (with the slot
    // passed in — see below). Los is computed here; the caller supplies
    // the count once per node/leaf (plan step 3), shared with aiShieldTerm.
    // n doubles as the probe count (countUpSuspects counts exactly the
    // suspectUp != 0 tiles the loop iterates).
    uint16_t los = visibleSuspects(state);
    int shared = aiShieldTerm(n) + aiExposureTerm(state, los, n) +
                 aiGroupTerm(state) + aiContinuingTerm(state, los, n);
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (probe.board[s].suspectUp == 0)
            continue;
        probe.jackIdentity = probe.board[s].suspect;
        // Pass the probe tile's slot — the loop variable, public (the
        // face-up board view) — so aiDistTermSlot skips the jackIdentity
        // board scan. No-peek safe (plan step 15): the loop already
        // reads board[s].suspect, and suspect ids are unique on the
        // board (Fisher-Yates setup; flips/exchanges never duplicate
        // them), so the scan would have found exactly slot s.
        total += shared + aiDistTermSlot(probe, s);
    }
    if (n == 0)
        return -AI_WIN_SCORE;
    return total / (int)n + hourglassTerm(state, state.hourglassesSeen);
}

#ifdef MJP_EVAL_TESTS
// Test-only hooks (tests/run.sh defines MJP_EVAL_TESTS; the sketch never
// does). mjpTestEval is the full leaf score for a seat; mjpTestEvalTerms
// breaks it into terms — for the Investigator seat the distance term uses
// the state's jackIdentity as-is (the real evaluation averages over the
// face-up suspects, see aiEvaluateExpected).
struct MjpEvalTerms mjpTestEvalTerms(const GameState *state, bool jackSeat) {
    struct MjpEvalTerms t;
    uint16_t los = visibleSuspects(*state);
    uint8_t n = countUpSuspects(*state);
    t.shield = aiShieldTerm(n);
    t.hourglasses = hourglassTerm(*state, jackSeat ? state->hourglasses
                                                   : state->hourglassesSeen);
    t.distance = aiDistTerm(*state);
    t.exposure = aiExposureTerm(*state, los, n);
    t.grouping = aiGroupTerm(*state);
    t.visibility = aiContinuingTerm(*state, los, n);
    return t;
}

int mjpTestEval(const GameState *state, bool jackSeat) {
    uint8_t n = countUpSuspects(*state);
    return jackSeat ? aiEvaluate(*state, n) : aiEvaluateExpected(*state, n);
}
#endif // MJP_EVAL_TESTS

// Visitor-driven move enumeration. One entry per distinct
// (action, targetA, targetB): the two Rotation slots share their face, so
// each Rotation target is listed once, and Exchange uses unordered slot
// pairs (order is irrelevant to the effect). Legality is re-checked
// through isLegalMove, which enforces the §5.1/§5.2 pick structure (faces
// up, tokens unconsumed, Joker pass ownership, same-tile rotation ban).
//
// The enumeration order is FIXED (MoveX, Joker, Rotation, Exchange, Alibi)
// — tie-breaks and reproducibility depend on it. The visitor returns false
// to stop early (handoff W1: the AI recursion iterates moves one at a
// time instead of filling a Move[AI_MAX_MOVES] scratch array per frame).
// Exchange pairs that would be a no-op swap (mjpExchangeNoOp) are pruned —
// see that function for the rule and its degenerate-position fallback.
typedef bool (*MoveVisitor)(const Move &move, void *ctx);

// True when the tile is a crossing: suspect #2 with its Empty side up —
// streets open on all four sides, wallDir meaningless (rules §1).
static bool mjpIsCrossing(const Tile &tile) {
    return tile.suspect == CROSSING_SUSPECT && tile.suspectUp == 0;
}

// True when swapping tiles a and b would not change the board in any
// meaningful way (2026-12-19 user request: prune no-op exchanges from the
// AI enumeration — the human UI still offers every pair). The rule:
//   - the face-up state must match;
//   - Empty-side-up tiles compare by wallDir only — the hidden suspect
//     identity is NOT compared (swapping such tiles only moves hidden
//     information);
//   - the crossing is the exception: suspect #2's Empty side has no wall
//     (streets open on all four sides), so its wallDir is meaningless, and
//     whether a tile is the crossing changes the street layout — a
//     crossing is never interchangeable with an ordinary Empty-side tile;
//   - a face-up swap is never a no-op: suspects are unique per tile, so
//     two distinct face-up tiles always trade visible suspects between
//     areas.
static bool mjpExchangeNoOp(Tile a, Tile b) {
    if (a.suspectUp != b.suspectUp)
        return false;
    if (a.suspectUp == 0) {
        bool aCross = (a.suspect == CROSSING_SUSPECT);
        bool bCross = (b.suspect == CROSSING_SUSPECT);
        if (aCross != bCross)
            return false;
        if (aCross)
            return true; // both crossings — impossible, wallDir moot
        return a.wallDir == b.wallDir;
    }
    return false;
}

static void forEachLegalAction(const GameState &state, MoveVisitor visit,
                               void *ctx) {
    bool faceUp[TOKEN_COUNT]; // which faces the unconsumed tokens show
    for (uint8_t t = 0; t < TOKEN_COUNT; t++)
        faceUp[t] = false;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if ((state.tokensUsed >> t) & 1u)
            continue;
        faceUp[t] = true;
    }
    // Map faces to action kinds present among the unconsumed tokens.
    bool has[ActionAlibi + 1];
    for (uint8_t k = 0; k <= ActionAlibi; k++)
        has[k] = false;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if (!faceUp[t])
            continue;
        has[tokenFace(state.tokenUp, t)] = true;
    }
#define TRY_MOVE(act, a, b)                                                    \
    do {                                                                       \
        Move m = mjpMoveEncode((act), (a), (b));                               \
        if (isLegalMove(state, m) && !visit(m, ctx))                           \
            return;                                                            \
    } while (0)
    if (has[ActionMoveHolmes]) {
        TRY_MOVE(ActionMoveHolmes, Holmes, 1);
        TRY_MOVE(ActionMoveHolmes, Holmes, 2);
    }
    if (has[ActionMoveWatson]) {
        TRY_MOVE(ActionMoveWatson, Watson, 1);
        TRY_MOVE(ActionMoveWatson, Watson, 2);
    }
    if (has[ActionMoveToby]) {
        TRY_MOVE(ActionMoveToby, Toby, 1);
        TRY_MOVE(ActionMoveToby, Toby, 2);
    }
    if (has[ActionJoker]) {
        // One pass for the whole action (Mr Jack only — legality decides;
        // targetA is ignored for passes, so use the UI's canonical 0
        // instead of emitting one duplicate pass per detective), plus one
        // move per detective.
        TRY_MOVE(ActionJoker, 0, 0); // pass
        for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
            TRY_MOVE(ActionJoker, d, 1); // exactly one space (§5.3)
        }
    }
    if (has[ActionRotation]) {
        // Prune crossing rotations (2026-12-19 user request): the crossing
        // has no wall, so rotating it changes nothing — streets stay open
        // on all four sides and no evaluation term reads its wallDir. Skip
        // it only when another tile can still be rotated; if the crossing
        // is the sole Rotation target, keep it so the action stays
        // playable.
        bool anyOther = false;
        for (uint8_t slot = 0; slot < TILE_COUNT && !anyOther; slot++) {
            if (mjpIsCrossing(state.board[slot]))
                continue;
            if (state.rotatedSlot == slot)
                continue;
            anyOther = true;
        }
        for (uint8_t slot = 0; slot < TILE_COUNT; slot++) {
            if (anyOther && mjpIsCrossing(state.board[slot]))
                continue;
            for (uint8_t turns = 1; turns <= 3; turns++) {
                TRY_MOVE(ActionRotation, slot, turns);
            }
        }
    }
    if (has[ActionExchange]) {
        // Prune no-op exchanges (mjpExchangeNoOp): enumerate only the
        // pairs that change the board. If EVERY pair is a no-op (all
        // nine tiles mutually interchangeable), keep one so Exchange
        // stays playable in the degenerate position.
        bool anyDistinct = false;
        for (uint8_t a = 0; a < TILE_COUNT && !anyDistinct; a++) {
            for (uint8_t b = (uint8_t)(a + 1); b < TILE_COUNT && !anyDistinct;
                 b++) {
                if (!mjpExchangeNoOp(state.board[a], state.board[b]))
                    anyDistinct = true;
            }
        }
        if (anyDistinct) {
            for (uint8_t a = 0; a < TILE_COUNT; a++) {
                for (uint8_t b = (uint8_t)(a + 1); b < TILE_COUNT; b++) {
                    if (mjpExchangeNoOp(state.board[a], state.board[b]))
                        continue;
                    TRY_MOVE(ActionExchange, a, b);
                }
            }
        } else {
            TRY_MOVE(ActionExchange, 0, 1);
        }
    }
    if (has[ActionAlibi])
        TRY_MOVE(ActionAlibi, 0, 0);
#undef TRY_MOVE
}

// Terminal, but only once the appeal has run. Mid-turn, a dual goal
// (<= 1 suspect AND >= 6 hourglasses) is NOT decided: rules §7/§8 judge
// the goals after the appeal, and the appeal's visibility sets the
// continuing flag (first dual-goal appeal always continues, even when
// visible). Treating it as terminal mid-turn scored every remaining
// move -AI_WIN_SCORE+ply (probe: all 21 root scores identical) and
// discarded the picks that decide visibility. Post-appeal states have
// tokensUsed == 0 (appealForWitnesses resets it); search states never
// do (they are incomplete-turn children), so tokensUsed distinguishes
// them. Single-goal mid-turn states stay terminal: the appeal cannot
// unflip a suspect or un-take hourglasses.
static bool aiTerminalState(const GameState &state, uint8_t n) {
    if (!gameFinishedWithCount(state, n))
        return false;
    if (state.tokensUsed != 0 && n <= 1 &&
        state.hourglasses >= JACK_GOAL_HOURLASSES)
        return false;
    return true;
}

// One post-appeal branch of a completed-turn leaf: terminal check first
// (rules §7 judges the goals after the appeal), then the evaluation.
// The Investigator's branches score through the expected-case evaluation
// (no-peek); Mr Jack's own tree scores through the leaf's shared tail.
static int aiLeafBranchScore(GameState &branch, uint8_t ply, bool peek) {
    uint8_t n = countUpSuspects(branch);
    if (aiTerminalState(branch, n)) {
        if (winnerWithCount(branch, n) == MrJack)
            return AI_WIN_SCORE - (int)ply;
        return -(AI_WIN_SCORE - (int)ply);
    }
    return peek ? aiEvaluate(branch, n) : aiEvaluateExpected(branch, n);
}

// The forced truthful appeal (V2) resolved under no-peek (V2.1).
//
// Whether Mr Jack is in the line of sight is secret, and the appeal's
// flip pattern differs between the two possible outcomes — so a leaf
// that applied `isJackVisible` (the omniscient claim) leaked jackIdentity
// into the Investigator's search: the post-appeal board it evaluated
// encoded where Jack really was (probe: public-identical states with
// different hidden identities chose different moves). The two outcomes
// are the only possibilities given the public board:
//   visible claim    (Jack in LOS): flip the OUT-of-LOS tiles, no token;
//   not-visible claim (Jack out):   flip the IN-LOS tiles, token to Jack.
// Weight each outcome by the number of face-up suspects on its side of
// the LOS — the same uniform-over-face-up-suspects prior
// aiEvaluateExpected uses — and score each branch's terminal/eval
// separately. When Mr Jack's own tile was flipped face-down by an Alibi
// draw the prior is approximate (his tile no longer counts as a
// candidate); that matches the evaluation's existing assumption and stays
// no-peek. Zero face-up suspects scores the plain mean of the
// two branches. Determinism: each branch runs on a copy and is
// discarded, so the RNG throws inside appealForWitnesses never reach
// the live state.
//
// noinline: the branch GameState copy rides THIS frame, never
// aiLeafScore's — the leaf chain must stay within the handoff W1 stack
// budget at the deepest point.
static __attribute__((noinline)) int aiLeafAppealExpected(GameState *state,
                                                          uint8_t ply) {
    uint16_t los = visibleSuspects(*state);
    uint8_t n = 0;
    uint8_t cIn = 0;
    uint16_t bit = 1; // running bit: AVR has no barrel shifter
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state->board[s].suspectUp != 0) {
            n++;
            if (los & bit)
                cIn++;
        }
        bit += bit;
    }
    GameState branch = *state;
    // Visible branch: Jack in LOS -> flip the complement.
    appealForWitnessesWithLos(&branch, true, los, true);
    int visible = aiLeafBranchScore(branch, ply, false);
    // Not-visible branch: Jack out of LOS -> flip the LOS set, token to Jack.
    branch = *state;
    appealForWitnessesWithLos(&branch, false, los, true);
    int hidden = aiLeafBranchScore(branch, ply, false);
    if (n == 0)
        return (visible + hidden) / 2;
    return ((int)cIn * visible + (int)(n - cIn) * hidden) / (int)n;
}

// Score a node that would otherwise be reached by recursing one ply past
// the depth horizon: the terminal check first (a finished game scores the
// ply-adjusted win regardless of ply), then the evaluation. Calling this
// at ply + 1 == depth removes the deepest aiSearch frame (handoff W1).
//
// The appeal (V2): when the move scored here is the 4th token of the turn,
// the forced truthful appeal is applied FIRST — it is not a decision and
// not a ply, so the line ends here — and the post-appeal position is what
// gets terminal-checked and evaluated (rules §7 judges the goals after the
// appeal; §8's continuation bit is set by it). Callers that would
// otherwise recurse into aiSearch route completed-turn children here
// instead (aiSearchBranch / aiChooseMove root loop), so aiSearch never
// sees tokensUsed == 0xF. `state` is mutated in place — every caller
// passes a local child snapshot.
//
// The appeal claim (V2.1): Mr Jack's own tree reads isJackVisible (he
// knows where he is); the Investigator's tree resolves the claim through
// the expected-case appeal (aiLeafAppealExpected) — jackIdentity is never
// read outside his tree (no-peek, plan step 15; doc/strategy.md "Hidden
// information").
// noinline (LTO insurance, top_cap pattern): the recursion must call this,
// never absorb it — see aiEvaluateCore.
static __attribute__((noinline)) int aiLeafScore(GameState &state, uint8_t ply,
                                                 bool peek) {
#ifdef MJP_SP_PROBE
    mjpProbeSp(); // deepest function on every path (handoff W1)
#endif
    if (state.tokensUsed == 0xF) { // all 4 tokens consumed
        if (peek) {
            uint16_t los = visibleSuspects(state);
            appealForWitnessesWithLos(
                &state, isJackVisibleWithLos(state, los), los, true);
        } else {
            return aiLeafAppealExpected(&state, ply);
        }
    }
    return aiLeafBranchScore(state, ply, peek);
}

// Forward declaration: the branch visitor below calls back into the
// recursion (defined after the visitor helpers).
static int aiSearch(GameState *state, uint8_t ply, uint8_t depth, int alpha,
                    int beta, bool peek);

// One aiSearch node's move-loop context (handoff W1): the node state and
// search parameters plus pointers to the live alpha/beta, which the
// branch visitor folds in place.
struct AiBranchCtx {
    const GameState *state;
    uint8_t ply;
    uint8_t depth;
    bool peek;
    bool maximizing;
    int *alpha;
    int *beta;
};

// Cooperative in-recursion yield (2026-12-18 user request: yield more
// often than per-root-move). aiChooseMove publishes the hook for the
// duration of its root loop; every AI_YIELD_NODES branch visits calls it,
// so the screen keeps drawing while one root move's subtree runs. Same
// contract as AIHooks.yieldFn: must not touch state or RNG (the search
// stays deterministic); the UI callback throttles its own draws.
// STACK: the callback's draw chain lands on top of this frame — the
// deepest point the SP probe sees (doc/architecture.md "AI stack budget").
#ifndef AI_YIELD_NODES
#define AI_YIELD_NODES 1024
#endif
static void (*s_yieldFn)(void *ctx);
static void *s_yieldCtx;
static uint16_t s_yieldTick;

// Search-only move application with the no-peek Alibi correction
// (2026-12-23 user decision): the pile's ORDER is face-down (rules §2.3)
// — hidden from both seats — so Mr Jack's Alibi draws enter the tree at
// their expected value, a flat +1 hourglass (the true next-draw
// expectation is 0.75..1.0 depending on his own card — deck values
// 0,0,1,1,1,1,1,1,2, sum 8; 1 keeps it simple). The real game keeps the
// exact card: applyMove itself (the UI path) is untouched. The
// Investigator's own draws flip tiles (public, board-visible) — no
// correction there. The deckPos guard: a draw the engine rejected (pile
// exhausted — unreachable in real play) adds nothing, so the expectation
// must not fire either.
static bool applySearchMove(GameState *state, const Move &move) {
    uint8_t picker = currentPicker(*state);
    uint8_t hgBefore = state->hourglasses;
    uint8_t deckPosBefore = state->deckPos;
    if (!applyMove(state, move))
        return false;
    uint8_t action, a, b;
    mjpMoveDecode(move, &action, &a, &b);
    if (picker == MrJack && action == ActionAlibi &&
        state->deckPos != deckPosBefore) {
        state->hourglasses = hgBefore + 1;
    }
    return true;
}

// Apply one legal child move, score it (inline leaf at the depth horizon
// or on a completed turn — no deepest aiSearch frame, handoff W1) and fold
// it into alpha/beta. Returns false on cutoff, true to continue the
// enumeration.
static bool aiSearchBranch(const Move &move, void *ctxp) {
    if (s_yieldFn && ++s_yieldTick >= AI_YIELD_NODES) {
        s_yieldTick = 0;
        s_yieldFn(s_yieldCtx);
    }
    AiBranchCtx *ctx = (AiBranchCtx *)ctxp;
    GameState child = *ctx->state; // POD snapshot (design decision)
    if (!applySearchMove(&child, move))
        return true; // enumerated legal
    int score;
    // Completed turn (4th token) OR the depth horizon: score inline —
    // aiLeafScore applies the forced truthful appeal for a completed turn
    // and the line ends there (V2: the appeal is not a ply, nothing is
    // searched past it). Only incomplete-turn children recurse.
    if ((uint8_t)(ctx->ply + 1) >= ctx->depth || child.tokensUsed == 0xF) {
        score = aiLeafScore(child, (uint8_t)(ctx->ply + 1), ctx->peek);
    } else {
        score = aiSearch(&child, (uint8_t)(ctx->ply + 1), ctx->depth,
                         *ctx->alpha, *ctx->beta, ctx->peek);
    }
    if (ctx->maximizing) {
        if (score > *ctx->alpha) {
            *ctx->alpha = score;
            if (*ctx->alpha >= *ctx->beta)
                return false;
        }
    } else {
        if (score < *ctx->beta) {
            *ctx->beta = score;
            if (*ctx->alpha >= *ctx->beta)
                return false;
        }
    }
    return true;
}

// aiChooseMove's collector: fills the root Move[] list (the only place a
// move array may live — one instance, not per recursion frame).
struct AiCollectCtx {
    Move *moves;
    uint8_t maxMoves;
    uint8_t count;
};

static bool aiCollectMove(const Move &move, void *ctxp) {
    AiCollectCtx *ctx = (AiCollectCtx *)ctxp;
    if (ctx->count >= ctx->maxMoves)
        return false;
    ctx->moves[ctx->count++] = move;
    return true;
}

// Alpha-beta minimax over single picks. `peek` allows reading jackIdentity
// — only Mr Jack's own search may set it; the Investigator's tree
// evaluates leaves through aiEvaluateExpected instead. The appeal is not
// a node here: aiSearchBranch routes completed-turn children (4th token)
// to aiLeafScore, which applies the forced truthful appeal and ends the
// line — this function never sees tokensUsed == 0xF (V2). Returns
// the score from Mr Jack's perspective.
static int aiSearch(GameState *state, uint8_t ply, uint8_t depth, int alpha,
                    int beta, bool peek) {
#ifdef MJP_SP_PROBE
    mjpProbeSp();
#endif
    uint8_t n = countUpSuspects(*state);
    if (aiTerminalState(*state, n)) {
        if (winnerWithCount(*state, n) == MrJack)
            return AI_WIN_SCORE - (int)ply;
        return -(AI_WIN_SCORE - (int)ply);
    }
    if (ply >= depth) {
        return peek ? aiEvaluate(*state, n) : aiEvaluateExpected(*state, n);
    }
    // Move loop via the visitor — one move at a time, no scratch array in
    // this frame (handoff W1). alpha/beta are folded in place by the
    // branch visitor; the returned value is the final alpha (maximising)
    // or beta (minimising), exactly the tracked best of the old loop.
    AiBranchCtx ctx;
    ctx.state = state;
    ctx.ply = ply;
    ctx.depth = depth;
    ctx.peek = peek;
    ctx.maximizing = (currentPicker(*state) == MrJack);
    ctx.alpha = &alpha;
    ctx.beta = &beta;
    forEachLegalAction(*state, aiSearchBranch, &ctx);
    return ctx.maximizing ? alpha : beta;
}

// Root move ordering (ai-performance plan step 6): one child score per
// root move, best-first for the seat to move, stable sort so equal scores
// keep enumeration order. depth=1 is the shipped static ordering; the
// CAND prototype uses depth=2 for its public shortlist. Search-efficiency
// only — the alpha-beta result and the nextRandom tie-break are untouched
// (equal scores still tie in the root loop and break through nextRandom).
//
// noinline is a STACK requirement, not LTO insurance: the score array
// (2 x AI_MAX_MOVES bytes) plus the child snapshot must not live in
// aiChooseMove's frame while the recursion runs — handoff W1's headroom
// is measured at the deepest frame, and this pass finishes and releases
// its frame before alpha-beta starts. Scores fit int16_t: eval terms are
// small integers, win scores are bounded by AI_WIN_SCORE, AI_INF clamps.
static __attribute__((noinline)) void aiOrderRootMoves(Move *moves,
                                                       uint8_t count,
                                                       const GameState *state,
                                                       bool peek,
                                                       uint8_t depth) {
#ifdef MJP_SP_PROBE
    mjpProbeSp(); // same pattern as aiLeafScore/aiSearch (handoff W1)
#endif
    int16_t scores[AI_MAX_MOVES];
    for (uint8_t i = 0; i < count; i++) {
        GameState child = *state;
        if (!applySearchMove(&child, moves[i])) {
            // Unreachable through forEachLegalAction (enumerated legal);
            // sink the move defensively so it orders last.
            scores[i] = peek ? (int16_t)-AI_INF : (int16_t)AI_INF;
            continue;
        }
        int s;
        if (depth <= 1 || child.tokensUsed == 0xF) {
            s = aiLeafScore(child, 1, peek);
        } else {
            s = aiSearch(&child, 1, depth, -AI_INF, AI_INF, peek);
        }
        if (s > AI_INF)
            s = AI_INF;
        if (s < -AI_INF)
            s = -AI_INF;
        scores[i] = (int16_t)s;
    }
    // Stable insertion sort, best-first: descending for Mr Jack (he
    // maximises), ascending for the Investigator (he minimises).
    for (uint8_t i = 1; i < count; i++) {
        Move m = moves[i];
        int16_t s = scores[i];
        uint8_t j = i;
        while (j > 0) {
            bool shift = peek ? (scores[j - 1] < s) : (scores[j - 1] > s);
            if (!shift)
                break;
            moves[j] = moves[j - 1];
            scores[j] = scores[j - 1];
            j--;
        }
        moves[j] = m;
        scores[j] = s;
    }
}

#ifdef MJP_NN
// NN policy level (ml-plan step 7): encode -> nnInfer -> mask with
// isLegalMove -> argmax, ties through nextRandom (same reproducibility
// contract as the search levels). The activation buffers are static
// .bss — the plan's ~234 B activation budget (128 input + 32 hidden in
// nn.cpp + 74 logits): they must never ride aiChooseMove's frame, which
// is live for the whole search chain in the search levels (the SP probe
// baseline is measured there). Safe: aiChooseMove is never reentrant
// and the NN path never runs concurrently with itself.
static uint8_t s_nnInput[MJP_NN_INPUT_SIZE];
static int8_t s_nnLogits[MJP_MOVE_COUNT];

static void aiChooseMoveNN(GameState *state, Move *out) {
    // Seat from the picking side; the encoder zeroes the secret block
    // for the Investigator (no-peek, nnfeat.h).
    mjpNnEncode(*state, currentPicker(*state), s_nnInput);
    nnInfer(s_nnInput, s_nnLogits);
    // Mask the 74 logits with isLegalMove (the state-reachable set; the
    // enumeration-level pruning of no-op exchanges / crossing rotations
    // does not apply here — the net scores every legal move). First-max
    // in move-id order; every tied best goes into the tie list and
    // nextRandom picks among them.
    int8_t best = -128;
    uint8_t bestMoves[MJP_MOVE_COUNT];
    uint8_t bestCount = 0;
    for (uint8_t m = 0; m < MJP_MOVE_COUNT; m++) {
        if (!isLegalMove(*state, (Move)m))
            continue;
        int8_t logit = s_nnLogits[m];
        if (logit > best) {
            best = logit;
            bestCount = 0;
        }
        if (logit == best && bestCount < MJP_MOVE_COUNT) {
            bestMoves[bestCount++] = m;
        }
    }
    if (bestCount == 0) {
        // No legal move — same contract as the search path's count == 0
        // (the appeal ends the turn; callers replaying it are no-ops).
        *out = MJP_MOVE_INVALID;
        return;
    }
    *out = bestMoves[nextRandom(state) % bestCount];
}
#endif // MJP_NN

#ifdef MJP_CANDIDATE_ROLLOUT
// Experimental per-candidate Investigator rollout. Each
// possible Jack identity gets its own simulated world through the rest of
// the current turn. Nested policies use ordinary search levels, so they
// cannot recursively enter this path.
#ifndef AI_CANDIDATE_JACK_DEPTH
#define AI_CANDIDATE_JACK_DEPTH 3
#endif
#ifndef AI_CANDIDATE_INV_DEPTH
#define AI_CANDIDATE_INV_DEPTH 1
#endif
// The expensive rollout is late-game only. Its root shortlist is ranked
// by a depth-2 public expected-case search (peek=false), so neither ranking
// nor rollout reads jackIdentity or the secret hourglass total. Set the
// limit to AI_MAX_MOVES to retain every root move.
#ifndef AI_CANDIDATE_ROOT_LIMIT
#define AI_CANDIDATE_ROOT_LIMIT 32
#endif
#ifndef AI_CANDIDATE_OPENING_DEPTH
#define AI_CANDIDATE_OPENING_DEPTH 4
#endif
#define AI_CANDIDATE_LATE_SUSPECTS 4
static void aiChooseMoveCandidate(GameState *state, const AIConfig &config,
                                  Move *out, const AIHooks *hooks);
#endif

// AI move choice (plan step 15). See ai.h for the contract: one action
// for the current pick; level 0 = uniform random (via nextRandom);
// level AI_LEVEL_NN = the int8 policy net (ml-plan step 7, no search);
// level >= 1 = alpha-beta to depth = config.depth (or config.level when
// depth is 0, capped at AI_MAX_DEPTH). Only Mr Jack's own search peeks at
// jackIdentity; the Investigator's tree uses the expected-case evaluation.
// Ties are broken through nextRandom, so games stay reproducible from the
// seed; state->rng is advanced.
void aiChooseMove(GameState *state, const AIConfig &config, Move *out,
                  const AIHooks *hooks) {
#ifdef MJP_NN
    if (config.level == AI_LEVEL_NN) {
        // NN policy level (ml-plan step 7). No yield hook: inference is
        // one non-recursive pass (~ms), no search tree to interleave.
        aiChooseMoveNN(state, out);
        return;
    }
#endif
#ifdef MJP_CANDIDATE_ROLLOUT
    if (config.level == AI_LEVEL_CANDIDATE &&
        currentPicker(*state) == Investigator) {
        if (countUpSuspects(*state) < AI_CANDIDATE_LATE_SUSPECTS) {
            aiChooseMoveCandidate(state, config, out, hooks);
        } else {
            // The candidate rollout is expensive at the opening. Keep the
            // ordinary depth-4 search until the late-game regime; the
            // recursive call uses a normal level and cannot re-enter it.
            AIConfig opening = config;
            opening.level = AI_CANDIDATE_OPENING_DEPTH;
            opening.depth = AI_CANDIDATE_OPENING_DEPTH;
            aiChooseMove(state, opening, out, hooks);
        }
        return;
    }
#endif
    Move moves[AI_MAX_MOVES];
    AiCollectCtx ctx;
    ctx.moves = moves;
    ctx.maxMoves = AI_MAX_MOVES;
    ctx.count = 0;
    forEachLegalAction(*state, aiCollectMove, &ctx);
    uint8_t count = ctx.count;
    if (count == 0) {
        // Nothing legal: the Manhunt is complete — the appeal ends the
        // turn (rules §5). Hand back the invalid marker: isLegalMove
        // rejects it, so callers that replay it are harmless no-ops.
        *out = MJP_MOVE_INVALID;
        return;
    }
    if (config.level == 0) {
        // Random-play baseline: uniformly among the legal actions.
        *out = moves[nextRandom(state) % count];
        return;
    }
    uint8_t depth = config.depth ? config.depth : config.level;
    if (depth > AI_MAX_DEPTH)
        depth = AI_MAX_DEPTH;
    bool peek = (currentPicker(*state) == MrJack);
    bool maximizing = peek; // Mr Jack maximises, Investigator minimises
    if (depth > 1) {
        // Order the root moves best-first so alpha-beta prunes earlier
        // (ai-performance plan step 6). Skipped at depth 1: no tree to
        // prune — the loop below scores every child regardless, and the
        // ordering would only add a duplicate scoring pass.
        aiOrderRootMoves(moves, count, state, peek, 1);
    }
    int best = maximizing ? -AI_INF : AI_INF;
    uint8_t bestCount = 0;
    // Tie candidates as indices into moves[] (handoff W1: 67 B instead of
    // the 152 B Move[] copy — same order, same tie-break).
    uint8_t bestIdx[AI_MAX_MOVES];
    // Publish the yield hook for the root loop: between root moves (here)
    // AND every AI_YIELD_NODES branch visits inside the recursion
    // (aiSearchBranch). Cleared before the tie-break return.
    s_yieldFn = hooks ? hooks->yieldFn : nullptr;
    s_yieldCtx = hooks ? hooks->ctx : nullptr;
    s_yieldTick = 0;
    for (uint8_t i = 0; i < count; i++) {
        // Cooperative yield (handoff W3): between root moves; the
        // in-recursion yields (aiSearchBranch) cover the subtree time.
        // No RNG on this path: determinism holds.
        if (hooks && hooks->yieldFn && i != 0)
            hooks->yieldFn(hooks->ctx);
        GameState child = *state;
        if (!applySearchMove(&child, moves[i]))
            continue;
        int score;
        // ply 1 already at the horizon, OR the root move completed the
        // turn: score inline — aiLeafScore applies the forced truthful
        // appeal for a completed turn and the line ends there (V2). Only
        // incomplete-turn children recurse into aiSearch.
        if (depth <= 1 || child.tokensUsed == 0xF) {
            score = aiLeafScore(child, 1, peek);
        } else if (best == (maximizing ? -AI_INF : AI_INF)) {
            // First child: full window (no bound to narrow against yet).
            score = aiSearch(&child, 1, depth, -AI_INF, AI_INF, peek);
        } else {
            // Root narrowing (plan step 6): search the child in the
            // width-2 window (best-1, best+1) around the current best.
            // With a full window no cutoff can fire inside the subtree at
            // all; the tight two-sided window is where the pruning comes
            // from (the static ordering of moves[] makes early children
            // near-best, so best rises fast and fail-high re-searches
            // stay rare). Fail-soft soundness gives a clean three-way
            // split: r == best is EXACT (a true tie — kept for the
            // nextRandom tie-break); r > best (maximiser) / r < best
            // (minimiser) is a strict improvement — re-searched
            // full-window for the exact score; the opposite fail means
            // strictly worse and falls through the tie/best checks
            // harmlessly. aiSearch never mutates *state, so child is
            // reusable for the re-search.
            score = aiSearch(&child, 1, depth, best - 1, best + 1, peek);
            bool improved = maximizing ? (score > best) : (score < best);
            if (improved) {
                score = aiSearch(&child, 1, depth, -AI_INF, AI_INF, peek);
            }
        }
        bool better = maximizing ? (score > best) : (score < best);
        if (better || score == best) {
            if (better) {
                best = score;
                bestCount = 0;
            }
            if (bestCount < AI_MAX_MOVES)
                bestIdx[bestCount++] = i;
        }
    }
    s_yieldFn = nullptr;
    // Tie-break through nextRandom — reproducible (design decision).
    *out = moves[bestIdx[nextRandom(state) % bestCount]];
}

#ifdef MJP_CANDIDATE_ROLLOUT
// Roll out the rest of the current turn for one candidate world. Jack knows
// the candidate identity in this simulation; the nested Investigator policy
// remains no-peek because aiChooseMove selects evaluation by currentPicker.
static int aiCandidateRolloutScore(GameState *state, const AIHooks *hooks) {
    GameState s = *state;
    for (uint8_t step = 0; step < 8; step++) {
        if (s.tokensUsed == 0xF) {
            uint16_t los = visibleSuspects(s);
            appealForWitnessesWithLos(
                &s, isJackVisibleWithLos(s, los), los, true);
            break;
        }
        // A dual-goal mid-turn state must still reach the appeal. Single-goal
        // terminal states can stop here, as in aiTerminalState.
        uint8_t n = countUpSuspects(s);
        if (aiTerminalState(s, n))
            break;
        AIConfig cfg;
        cfg.level = currentPicker(s) == MrJack ? AI_CANDIDATE_JACK_DEPTH
                                               : AI_CANDIDATE_INV_DEPTH;
        cfg.depth = 0;
        Move m;
        aiChooseMove(&s, cfg, &m, hooks);
        if (m == MJP_MOVE_INVALID || !applySearchMove(&s, m))
            break;
    }
    uint8_t n = countUpSuspects(s);
    if (aiTerminalState(s, n)) {
        if (winnerWithCount(s, n) == MrJack)
            return AI_WIN_SCORE;
        return -AI_WIN_SCORE;
    }
    return aiEvaluate(s, n);
}

static void aiChooseMoveCandidate(GameState *state, const AIConfig &config,
                                  Move *out, const AIHooks *hooks) {
    (void)config;
    Move moves[AI_MAX_MOVES];
    AiCollectCtx ctx;
    ctx.moves = moves;
    ctx.maxMoves = AI_MAX_MOVES;
    ctx.count = 0;
    forEachLegalAction(*state, aiCollectMove, &ctx);
    uint8_t count = ctx.count;
    if (count == 0) {
        *out = MJP_MOVE_INVALID;
        return;
    }
    uint8_t rootCount = count;
    if (rootCount > AI_CANDIDATE_ROOT_LIMIT) {
        // Best-first for the Investigator (ascending Jack-perspective
        // score). This is only a screening heuristic: the expensive
        // candidate rollout decides among the retained moves. Use a
        // public probe so terminal checks cannot observe the secret total.
        GameState publicState = *state;
        publicState.hourglasses = publicState.hourglassesSeen;
        publicState.jackIdentity = 0;
        aiOrderRootMoves(moves, count, &publicState, false, 2);
        rootCount = AI_CANDIDATE_ROOT_LIMIT;
    }
    uint8_t candidates[TILE_COUNT];
    uint8_t candidateCount = 0;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state->board[s].suspectUp != 0)
            candidates[candidateCount++] = s;
    }
    if (candidateCount == 0) {
        *out = moves[nextRandom(state) % rootCount];
        return;
    }

    int32_t best = (int32_t)AI_INF;
    uint8_t bestIdx[AI_MAX_MOVES];
    uint8_t bestCount = 0;
    for (uint8_t i = 0; i < rootCount; i++) {
        if (hooks && hooks->yieldFn && i != 0)
            hooks->yieldFn(hooks->ctx);
        int32_t total = 0;
        for (uint8_t c = 0; c < candidateCount; c++) {
            GameState probe = *state;
            probe.jackIdentity = probe.board[candidates[c]].suspect;
            // Never read the actual secret total. The search's Alibi
            // correction supplies expected future Jack draws.
            probe.hourglasses = probe.hourglassesSeen;
            if (!applySearchMove(&probe, moves[i]))
                continue;
            total += aiCandidateRolloutScore(&probe, hooks);
        }
        int32_t score = total / (int32_t)candidateCount;
        if (score < best) {
            best = score;
            bestCount = 0;
        }
        if (score == best && bestCount < AI_MAX_MOVES)
            bestIdx[bestCount++] = i;
    }
    if (bestCount == 0) {
        *out = moves[0];
        return;
    }
    *out = moves[bestIdx[nextRandom(state) % bestCount]];
}
#endif // MJP_CANDIDATE_ROLLOUT

#ifdef MJP_NN_DATA
// NN data-capture hook (ml-plan step 2). Mirrors aiChooseMove's root
// loop, but searches every root move with a full window, so every
// score is the exact minimax value — aiChooseMove's narrowing window
// only yields exact scores for improving moves and bounds for the
// rest, which is unsuitable as teacher labels. Same no-peek split as
// aiChooseMove: only Mr Jack's own search peeks at jackIdentity; the
// Investigator's tree uses the expected-case evaluation. The state's
// RNG is NOT advanced (no tie-break happens here), so the hook is
// idempotent and safe on snapshots. Scores are from Mr Jack's
// perspective, like aiSearch's return values.
void mjpAiRootScores(const GameState *state, const AIConfig &config, Move *out,
                     int16_t *scores, uint8_t *count) {
    AiCollectCtx ctx;
    ctx.moves = out;
    ctx.maxMoves = MJP_MOVE_COUNT;
    ctx.count = 0;
    forEachLegalAction(*state, aiCollectMove, &ctx);
    uint8_t n = ctx.count;
    *count = n;
    if (n == 0)
        return; // game over / manhunt complete
    uint8_t depth = config.depth ? config.depth : config.level;
    if (depth > AI_MAX_DEPTH)
        depth = AI_MAX_DEPTH;
    bool peek = (currentPicker(*state) == MrJack);
    for (uint8_t i = 0; i < n; i++) {
        GameState child = *state;
        int s;
        if (!applySearchMove(&child, out[i])) {
            // Unreachable through forEachLegalAction; sink the move
            // defensively (worst value for the searching seat).
            scores[i] = peek ? (int16_t)-AI_INF : (int16_t)AI_INF;
            continue;
        }
        if (depth <= 1 || child.tokensUsed == 0xF) {
            // Same split as the root loop: ply 1 already at the horizon,
            // OR the root move completed the turn (forced truthful
            // appeal, V2 — the line ends there).
            s = aiLeafScore(child, 1, peek);
        } else {
            s = aiSearch(&child, 1, depth, -AI_INF, AI_INF, peek);
        }
        if (s > AI_INF)
            s = AI_INF;
        if (s < -AI_INF)
            s = -AI_INF;
        scores[i] = (int16_t)s;
    }
}
#endif // MJP_NN_DATA
