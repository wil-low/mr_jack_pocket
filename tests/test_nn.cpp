// Host-side tests for the device NN inference (ml-plan step 6):
//   - nn_tables.h stays in sync with nn_weights.h (the generated tables
//     are recomputed from the weights/scales with the documented
//     formulas — catches stale tables after a re-export),
//   - nnInfer (the sketch's nn.cpp compiled for the host: plain reads,
//     static .bss activations) reproduces an independent integer
//     reference forward pass EXACTLY on zero / all-one / random /
//     encoded-fixture inputs — integer arithmetic is platform-
//     independent, this catches encoding and indexing mistakes,
//   - determinism, input buffer untouched, LUT sanity.
//   - ml-plan step 7 wiring: aiChooseMove at AI_LEVEL_NN masks the
//     nnInfer logits with isLegalMove and picks the argmax (ties via
//     nextRandom) — checked against the reference forward pass, plus
//     determinism, depth-ignoring, no-peek (Investigator seat) and the
//     no-legal-move contract.
// Built and run by tests/run.sh.
#include "ai.h"
#include "core.h"
#include "nn.h"
#include "nn_tables.h"
#include "nn_weights.h"
#include "nnfeat.h"

#include <cmath>
#include <cstdio>
#include <cstring>

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                        \
    do {                                                   \
        checks++;                                          \
        if (!(cond)) {                                     \
            failures++;                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                 \
        }                                                  \
    } while (0)

#define CHECK_EQ(a, b)                                                      \
    do {                                                                   \
        checks++;                                                          \
        if (!((a) == (b))) {                                               \
            failures++;                                                    \
            printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__,      \
                   __LINE__, #a, #b, (long long)(a), (long long)(b));      \
        }                                                                  \
    } while (0)

// Round half away from zero (matches tools/nn_tanh_table.py; Python's
// round() is banker's rounding and must not be used there either).
static int roundHalfAway(double v) {
    return v >= 0.0 ? (int)std::floor(v + 0.5) : -(int)std::floor(-v + 0.5);
}

static int clamp127(int v) { return v < -127 ? -127 : (v > 127 ? 127 : v); }

// ---------------------------------------------------------------------------
// Table sync: recompute nnB1Fold/nnTanhLut from nn_weights.h with the
// formulas documented in nn_tables.h (scales read as the float32 the
// device sees, widened to double — the generator does the same).
// ---------------------------------------------------------------------------
static void checkTablesInSync() {
    double sW1 = (double)nnScaleW1;
    double sB1 = (double)nnScaleB1;

    for (int h = 0; h < 32; h++) {
        int expect = clamp127(roundHalfAway(nnB1[h] * sB1 / sW1));
        CHECK_EQ((int)nnB1Fold[h], expect);
    }

    // The stored table covers only the interior buckets [LO, HI]; the
    // saturated tails (all -127 / all 127) are rebuilt by clamping in
    // nn.cpp. Verify both halves against the formula.
    double half = (double)(1 << (MJP_NN_TANH_SHIFT - 1)) - 0.5;
    for (int k = 0; k <= 255; k++) {
        double accRep = (double)((k << MJP_NN_TANH_SHIFT) - MJP_NN_TANH_OFFSET) + half;
        int expect = clamp127(roundHalfAway(std::tanh(sW1 * accRep) * 127.0));
        if (k < MJP_NN_TANH_LO) {
            CHECK_EQ(expect, -127);  // trimmed tail must be saturated
        } else if (k > MJP_NN_TANH_HI) {
            CHECK_EQ(expect, 127);
        } else {
            CHECK_EQ((int)nnTanhLut[k - MJP_NN_TANH_LO], expect);
        }
    }

    // LUT sanity: monotonic, endpoints of the stored range not saturated
    // (else the trim would have been wrong to cut them).
    CHECK(MJP_NN_TANH_LO <= MJP_NN_TANH_HI);
    CHECK_EQ((int)nnTanhLut[0], clamp127(
        roundHalfAway(std::tanh(sW1 *
            ((double)(MJP_NN_TANH_LO << MJP_NN_TANH_SHIFT) -
             MJP_NN_TANH_OFFSET + half)) * 127.0)));
    CHECK((int)nnTanhLut[MJP_NN_TANH_HI - MJP_NN_TANH_LO] != 127);
    for (int k = 1; k <= MJP_NN_TANH_HI - MJP_NN_TANH_LO; k++) {
        CHECK((int)nnTanhLut[k - 1] <= (int)nnTanhLut[k]);
    }
}

// ---------------------------------------------------------------------------
// Independent reference forward pass: the nn.h fixed-point spec in
// double/int64 (device uses int16/int32 — both exact for these ranges).
// ---------------------------------------------------------------------------
static void nnInferRef(const uint8_t *input, int8_t *out) {
    int8_t refHidden[32];
    for (int h = 0; h < 32; h++) {
        long long acc = nnB1Fold[h];
        for (int i = 0; i < 128; i++) {
            acc += (long long)nnW1[h * 128 + i] * (long long)input[i];
        }
        int idx = (int)((acc + MJP_NN_TANH_OFFSET) >> MJP_NN_TANH_SHIFT);
        if (idx < MJP_NN_TANH_LO) {
            refHidden[h] = -127;
        } else if (idx > MJP_NN_TANH_HI) {
            refHidden[h] = 127;
        } else {
            refHidden[h] = nnTanhLut[idx - MJP_NN_TANH_LO];
        }
    }
    for (int m = 0; m < 74; m++) {
        long long acc = nnB2[m];
        for (int h = 0; h < 32; h++) {
            acc += (long long)nnW2[m * 32 + h] * (long long)refHidden[h];
        }
        int v =
            (int)((acc + (1 << (MJP_NN_OUT_SHIFT - 1))) >> MJP_NN_OUT_SHIFT);
        out[m] = (int8_t)clamp127(v);
    }
}

static void checkInput(const char *what, const uint8_t *input) {
    uint8_t copy[MJP_NN_INPUT_SIZE];
    memcpy(copy, input, MJP_NN_INPUT_SIZE);

    int8_t out[74];
    int8_t refOut[74];
    nnInfer(input, out);
    nnInferRef(input, refOut);

    // Device inference == independent reference, exactly.
    for (int m = 0; m < 74; m++) {
        CHECK_EQ((int)out[m], (int)refOut[m]);
    }

    // Determinism: a second run is identical.
    int8_t out2[74];
    nnInfer(input, out2);
    CHECK(memcmp(out, out2, sizeof(out)) == 0);

    // The input buffer is not mutated.
    CHECK(memcmp(input, copy, MJP_NN_INPUT_SIZE) == 0);
    (void)what;
}

// ---------------------------------------------------------------------------
// ml-plan step 7 wiring: aiChooseMove at AI_LEVEL_NN.
// ---------------------------------------------------------------------------

// Reference argmax set of the NN pick: encode for `seat`, run the
// reference forward pass, keep the moves whose logit is the maximum
// among the isLegalMove-reachable ones (move-id order).
static uint8_t refArgmaxSet(const GameState &s, Player seat, Move *out) {
    uint8_t enc[MJP_NN_INPUT_SIZE];
    mjpNnEncode(s, seat, enc);
    int8_t ref[74];
    nnInferRef(enc, ref);
    int8_t best = -128;
    uint8_t count = 0;
    for (int m = 0; m < MJP_MOVE_COUNT; m++) {
        if (!isLegalMove(s, (Move)m)) continue;
        if (ref[m] > best) {
            best = ref[m];
            count = 0;
        }
        if (ref[m] == best) out[count++] = (Move)m;
    }
    return count;
}

static bool moveInSet(const Move *set, uint8_t count, Move mv) {
    for (uint8_t i = 0; i < count; i++) {
        if (set[i] == mv) return true;
    }
    return false;
}

// One AI_LEVEL_NN pick against the reference argmax + the reproducibility
// and no-side-effect contracts.
static void checkPickNN(GameState &s, const char *what) {
    Player seat = currentPicker(s);
    GameState before = s;  // POD snapshot (design decision)

    Move set[MJP_MOVE_COUNT];
    uint8_t count = refArgmaxSet(before, seat, set);
    CHECK(count > 0);

    AIConfig cfg = {AI_LEVEL_NN, 0};
    Move mv;
    aiChooseMove(&s, cfg, &mv, nullptr);
    (void)what;

    // The pick is legal in the pre-state and an argmax of the logits.
    CHECK(isLegalMove(before, mv));
    CHECK(moveInSet(set, count, mv));

    // nextRandom ran (the tie-break contract advances the seed).
    CHECK(s.rng != before.rng);

    // Determinism: same state (rng restored), same pick.
    GameState again = before;
    Move mv2;
    aiChooseMove(&again, cfg, &mv2, nullptr);
    CHECK(mv2 == mv);

    // depth is ignored at the NN level (and nothing but rng moves).
    GameState deep = before;
    AIConfig deepCfg = {AI_LEVEL_NN, 6};
    Move mv3;
    aiChooseMove(&deep, deepCfg, &mv3, nullptr);
    CHECK(mv3 == mv);

    // The pick left the encoded (public+secret-per-seat) state intact:
    // everything but the rng round-trips.
    uint8_t encBefore[MJP_NN_INPUT_SIZE], encAfter[MJP_NN_INPUT_SIZE];
    mjpNnEncode(before, seat, encBefore);
    mjpNnEncode(s, seat, encAfter);
    CHECK(memcmp(encBefore, encAfter, MJP_NN_INPUT_SIZE) == 0);
}

// No-peek: the Investigator seat must not see jackIdentity / hourglasses
// — two states differing only in the secret block pick identically.
static void checkPickNNNoPeek() {
    GameState s;
    initGame(&s, 7);  // turn 1, tokensUsed 0 -> Investigator picks
    CHECK(currentPicker(s) == Investigator);
    GameState other = s;
    other.jackIdentity = (uint8_t)((s.jackIdentity + 1) % 9);
    other.hourglasses = (uint8_t)((s.hourglasses == 5) ? 6 : 5);
    CHECK(other.jackIdentity != s.jackIdentity);
    CHECK(other.hourglasses != s.hourglasses);

    uint8_t encA[MJP_NN_INPUT_SIZE], encB[MJP_NN_INPUT_SIZE];
    mjpNnEncode(s, Investigator, encA);
    mjpNnEncode(other, Investigator, encB);
    CHECK(memcmp(encA, encB, MJP_NN_INPUT_SIZE) == 0);

    AIConfig cfg = {AI_LEVEL_NN, 0};
    Move mvA, mvB;
    aiChooseMove(&s, cfg, &mvA, nullptr);
    aiChooseMove(&other, cfg, &mvB, nullptr);
    CHECK(mvA == mvB);
}

// No legal move (every token consumed): the NN path hands back the
// invalid marker, like the search path's count == 0 contract.
static void checkPickNNNoLegalMove() {
    GameState s;
    initGame(&s, 3);
    s.tokensUsed = 0xF;  // manhunt complete, appeal not applied yet
    AIConfig cfg = {AI_LEVEL_NN, 0};
    Move mv;
    aiChooseMove(&s, cfg, &mv, nullptr);
    CHECK_EQ((int)mv, (int)MJP_MOVE_INVALID);
}

int main() {
    checkTablesInSync();

    // Zero and all-one inputs (the extremes of the 0/1 encoding).
    uint8_t input[MJP_NN_INPUT_SIZE];
    memset(input, 0, sizeof(input));
    checkInput("zero", input);
    memset(input, 1, sizeof(input));
    checkInput("ones", input);

    // Pseudo-random 0/1 inputs (fixed seed — reproducible).
    uint32_t lcg = 12345u;
    for (int t = 0; t < 64; t++) {
        for (int i = 0; i < MJP_NN_INPUT_SIZE; i++) {
            lcg = lcg * 1664525u + 1013904223u;
            input[i] = (uint8_t)((lcg >> 31) & 1u);
        }
        checkInput("random", input);
    }

    // Encoded fixture states (realistic sparse inputs, both seats — the
    // no-peek split means the two encodings differ in the secret block).
    for (uint32_t seed = 1; seed <= 8; seed++) {
        GameState s;
        initGame(&s, seed);
        Player seats[2] = {Investigator, MrJack};
        for (int p = 0; p < 2; p++) {
            mjpNnEncode(s, seats[p], input);
            checkInput("fixture", input);
        }
    }

    // Step 7 wiring: both seats as picker (tokensUsed 0 = starter,
    // 1 = the other side) across fixture games.
    for (uint32_t seed = 1; seed <= 8; seed++) {
        GameState s;
        initGame(&s, seed);
        for (uint8_t used = 0; used <= 1; used++) {
            GameState t = s;
            t.tokensUsed = used;
            checkPickNN(t, "wiring");
        }
    }
    checkPickNNNoPeek();
    checkPickNNNoLegalMove();

    printf("nn inference: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}