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
// Built and run by tests/run.sh.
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

    double half = (double)(1 << (MJP_NN_TANH_SHIFT - 1)) - 0.5;
    for (int k = 0; k <= 255; k++) {
        double accRep = (double)((k << MJP_NN_TANH_SHIFT) - MJP_NN_TANH_OFFSET) + half;
        int expect = clamp127(roundHalfAway(std::tanh(sW1 * accRep) * 127.0));
        CHECK_EQ((int)nnTanhLut[k], expect);
    }

    // LUT sanity: monotonic, saturating at both ends.
    CHECK_EQ((int)nnTanhLut[0], -127);
    CHECK_EQ((int)nnTanhLut[255], 127);
    for (int k = 1; k <= 255; k++) {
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
        if (idx < 0) {
            idx = 0;
        } else if (idx > 255) {
            idx = 255;
        }
        refHidden[h] = nnTanhLut[idx];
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

    printf("nn inference: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}