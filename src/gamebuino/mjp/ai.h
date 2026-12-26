#ifndef MJP_AI_H
#define MJP_AI_H

#include "core.h"

// AI move choice (plan step 15) — split out of core.h/core.cpp. Pure
// search/evaluation code on top of the core rules: no Gamebuino/Arduino
// dependencies, compiled as-is into the sketch (mjp.ino) and into the
// host-side tests. See doc/strategy.md.

// AI search configuration (plan step 15; the strength matrix of step 16
// tunes the levels against this).
struct AIConfig {
    uint8_t level; // 0 = random: uniformly among legal actions/targets
                   // (automated testing / random-play baseline; the human
                   // distinction is a UI concern, core doesn't know it);
                   // 1+ = AI search strength: alpha-beta to the depth
                   // below (level maps to depth when depth is 0)
    uint8_t depth; // maximum search depth in plies; 0 = derive from level
                   // (capped by the AI's internal maximum)
};

// ML plan step 7 (doc/ml-plan.md): the NN policy level — variant A's
// int8 net (nn.h) picks the move. Kept OUTSIDE the numeric search levels
// 0..6 (0 = random, 1..6 = alpha-beta depth) so every existing config
// and measurement keeps its meaning. When selected, `depth` is ignored:
// the state is encoded for the picking seat (nnfeat.h — no-peek is the
// encoder's job), nnInfer runs, the 74 logits are masked with
// isLegalMove, argmax picks the move and nextRandom breaks ties (the
// same reproducibility contract as the search levels). The recursion
// path (aiSearch/forEachLegalAction) is untouched, and the cooperative
// yield hook is not needed: inference is one non-recursive pass (~ms).
// UI/menu selection of the level is a separate concern (ml-plan step 7).
// The net itself is compiled only under MJP_NN (sketch: `make all
// NN=1`; the host tests always define it). Without MJP_NN this level is
// inert — aiChooseMove's NN dispatch is compiled out and the level
// falls through to the search path (depth-capped).
#define AI_LEVEL_NN 7

// Experimental Investigator opponent model. It is dispatched
// only when MJP_CANDIDATE_ROLLOUT is defined; otherwise level 8 falls
// through to the ordinary depth-capped search. It is not a shipped level.
// The CAND implementation uses ordinary depth-4 search with four or more
// suspects, avoiding the expensive opening rollout. Below four suspects it
// uses a depth-2 public ranking to retain 32 root moves, then rolls out each
// face-up suspect as a possible Jack. Nested Jack search is depth 3 in this
// late regime; the Investigator nested policy stays at depth 1. All probes
// use public candidate identities and hourglassesSeen, never the secrets.
#define AI_LEVEL_CANDIDATE 8

// Plan step 15 — AI move choice (rules §5.1/§5.2). Chooses ONE action for
// the current pick of the current turn (pick order: starter, other, other,
// starter — the same structure isLegalMove encodes): the caller applies the
// returned Move with applyMove and calls again for the next pick; whole-turn
// sequences (including the opponent's picks) emerge from repeated calls,
// because the search tree already contains them. When all 4 tokens are
// consumed the Manhunt is over and the appeal for witnesses (step 9) ends
// the turn — aiChooseMove is not called then.
//
// level 0: uniformly random among the legal moves (random-play baseline).
// level >= 1: alpha-beta minimax, one ply per pick. The appeal after the
// 4th pick is NOT a ply: the shipped game makes no claim decision there
// (the claim is always truthful), so it is a forced transition that ends
// the line — the post-appeal position is scored, never searched further.
// depth = config.depth, or config.level when depth is 0 (capped).
// Evaluation reads the PUBLIC
// state only on the Investigator side — expected case averaged over the
// still face-up suspects, jackIdentity never peeked; the Mr Jack AI may
// use it. Tie-breaks and level-0 picks go through nextRandom, so a game is
// reproducible from its seed; state->rng is advanced.
// Optional cooperative-search hooks (handoff W3). yieldFn is called by
// the AI search between root moves AND every AI_YIELD_NODES branch visits
// inside the recursion (ai.cpp), so the UI can keep drawing frames and
// servicing buttons while the search runs —
// without it, a long search freezes the screen and the Gamebuino library
// drops taps that start and end inside a frame-less window. The callback
// must not touch the game state or the RNG: the search stays deterministic
// (per-seed results identical). Null (the default) = no yield.
struct AIHooks {
    void *ctx;                  // opaque context for yieldFn
    void (*yieldFn)(void *ctx); // one UI frame + button service
};

#ifdef MJP_EVAL_TUNABLE
// Host-side eval-weight tuning hook (tests/ai_tune.cpp defines
// MJP_EVAL_TUNABLE; the sketch build never does, so nothing ships). The
// five scalar eval weights and the suspect-shield table become a runtime
// weight set: g_evalTuning points at the active set and the harness swaps
// it per seat before each aiChooseMove, so one binary plays
// candidate-vs-baseline cross games (tests/tune_weights.py drives it).
// mjpEvalTuningInit loads the shipped defaults (single source: the
// EVAL_DEF_* constants in ai.cpp and the progmem.h shield table).
struct EvalTuning {
    int hourglassW;     // EVAL_HOURLASS_W
    int distW;          // EVAL_DIST_W
    int clusterW;       // EVAL_CLUSTER_W
    int groupW;         // EVAL_GROUP_W
    int paceW;          // EVAL_PACE_W
    uint8_t shield[10]; // EVAL_SUSPECT_SHIELD (index 0 unused)
};
extern EvalTuning *g_evalTuning;
void mjpEvalTuningInit(void);
#endif // MJP_EVAL_TUNABLE

#ifdef MJP_EVAL_TESTS
// Test-only evaluation hooks — the host tests define MJP_EVAL_TESTS
// (tests/run.sh); the sketch build never does, so nothing ships.
// mjpTestEval is the full leaf score for a seat: jackSeat=true is Mr
// Jack's own tree (true hourglass total), false is the Investigator's
// expected-case evaluation (public hourglassesSeen only).
// mjpTestEvalTerms breaks the evaluation into its heuristic terms for
// unit tests; for the Investigator seat the distance term uses the
// state's jackIdentity as-is (the real evaluation averages over the
// face-up suspects — see aiEvaluateExpected).
struct MjpEvalTerms {
    int shield;      // convex suspect-shield value
    int hourglasses; // hourglass base + pacing bonus (seat's knowledge)
    int distance;    // detective ring steps toward Jack's tile LOS
    int exposure;    // LOS clustering penalty (<= 0)
    int grouping;    // detective spread penalty (<= 0)
    int visibility;  // §8 continuation: sole suspect in LOS (<= 0)
};
struct MjpEvalTerms mjpTestEvalTerms(const GameState *state, bool jackSeat);
int mjpTestEval(const GameState *state, bool jackSeat);
#endif // MJP_EVAL_TESTS

#ifdef MJP_NN_DATA
// NN data-capture hook (ml-plan step 2) — the host data harness
// (tests/run.sh / tests/nn_data.cpp) defines MJP_NN_DATA; the sketch
// build never does, so nothing ships. mjpAiRootScores records the EXACT
// root score of every legal move: each move is searched with a full
// (-AI_INF, +AI_INF) window, so unlike aiChooseMove's windowed root
// loop every score is the true minimax value, not a bound. Scores are
// always from Mr Jack's perspective (he maximises); the picking seat is
// currentPicker(*state) — the harness records it alongside. The hook
// never advances state->rng (no tie-break happens here) and is
// idempotent. `out`/`scores` need at least MJP_MOVE_COUNT entries.
// `config` must be a search config (level/depth >= 1); depth derives
// exactly as in aiChooseMove.
void mjpAiRootScores(const GameState *state, const AIConfig &config, Move *out,
                     int16_t *scores, uint8_t *count);
#endif // MJP_NN_DATA

// AI move choice (plan step 15). See the contract above; `hooks` is the
// optional cooperative-search yield hook (handoff W3) — may be null.
void aiChooseMove(GameState *state, const AIConfig &config, Move *out,
                  const AIHooks *hooks = nullptr);

// TEMP stack-headroom probe (SP=1 builds; AVR only, defined in ai.cpp):
// lowest SP seen inside the AI recursion, minus the end of .data/.bss.
// 0 = the stack reached the globals.
extern uint16_t g_mjpMinHeadroom;
#ifdef MJP_SP_PROBE
extern "C" void mjpProbeSp();
#endif

#endif // MJP_AI_H
