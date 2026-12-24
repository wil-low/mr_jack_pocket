#include "nn.h"

// NN policy head — compiled only under MJP_NN (sketch default OFF,
// `make all NN=1`; host tests always define it). The weight/table
// includes below are the bulk of the flash cost and drop out when off.
#ifdef MJP_NN
#include "nn_tables.h"
#include "nn_weights.h"
#include "nnfeat.h"

// ML plan step 6 (doc/ml-plan.md): integer-only forward pass for the
// variant-A policy head. Fixed-point spec, buffer layout and the
// rationale for the window/shift choices: nn.h.
//
// Host-safe: the same file compiles for the host tests (plain reads,
// static .bss activations) — the host-mirror test in tests/test_nn.cpp
// asserts nnInfer reproduces an independent reference forward pass
// exactly, and that nn_tables.h stays in sync with nn_weights.h.

// Weight/table access: pgm_read_byte on AVR, plain read on the host
// (nn_weights.h/nn_tables.h expand PROGMEM to nothing off AVR).
#if defined(__AVR__)
#include <avr/pgmspace.h>
#define NN_PB(p) ((int8_t)pgm_read_byte(p))
#else
#define NN_PB(p) (*(const int8_t *)(p))
#endif

// Keep the stack frames slim on AVR (ml-plan step 6): the heavy loops
// live in their own noinline frames, never growing the aiSearch chain.
#if defined(__AVR__)
#define NN_NOINLINE __attribute__((noinline))
#else
#define NN_NOINLINE
#endif

// Consistency guards: the exported weights/tables must match this code.
static_assert(MJP_NN_WEIGHTS_VERSION == 1,
              "nn_weights.h version changed — re-run tools/nn_export.py "
              "and tools/nn_tanh_table.py");
static_assert(MJP_NN_ENCODING_VERSION == 1,
              "nnfeat slot layout changed — re-export the weights");
static_assert(MJP_NN_INPUT_SIZE == 128, "input size != variant A budget");

// Hidden layer activations — static .bss, never on the stack.
static int8_t sHidden[32];

// acc1 = B1FOLD[h] + dot(W1[h], input); h8 = quantized tanh(acc1).
// int16 is exact: |sum| <= 128 * 127 + 10 < 32767.
NN_NOINLINE static void nnComputeHidden(const uint8_t *input) {
    for (int h = 0; h < 32; h++) {
        int16_t acc = NN_PB(&nnB1Fold[h]);
        for (int i = 0; i < 128; i++) {
            acc = (int16_t)(acc + NN_PB(&nnW1[h * 128 + i]) * (int)input[i]);
        }
        // Bucket (acc1 + 512) >> 2 into the LUT window. The stored table
        // covers only the interior buckets [MJP_NN_TANH_LO, HI]; outside
        // it tanh is saturated (the trimmed tails were all -127/127), so
        // clamping to the endpoints is the exact saturation.
        int idx = (acc + MJP_NN_TANH_OFFSET) >> MJP_NN_TANH_SHIFT;
        if (idx < MJP_NN_TANH_LO) {
            sHidden[h] = -127;
        } else if (idx > MJP_NN_TANH_HI) {
            sHidden[h] = 127;
        } else {
            sHidden[h] = NN_PB(&nnTanhLut[idx - MJP_NN_TANH_LO]);
        }
    }
}

// acc2 = nnB2[m] + dot(W2[m], sHidden) in int32 (|acc2| <= 32 * 127 * 127
// + 127 < 2^31), scaled to an int8 logit with rounding, clamped.
NN_NOINLINE static int8_t nnComputeLogit(int m) {
    int32_t acc = NN_PB(&nnB2[m]);
    for (int h = 0; h < 32; h++) {
        acc += (int32_t)NN_PB(&nnW2[m * 32 + h]) * sHidden[h];
    }
    int v = (int)((acc + (1 << (MJP_NN_OUT_SHIFT - 1))) >> MJP_NN_OUT_SHIFT);
    if (v < -127) {
        v = -127;
    } else if (v > 127) {
        v = 127;
    }
    return (int8_t)v;
}

void nnInfer(const uint8_t *input, int8_t *out) {
    nnComputeHidden(input);
    for (int m = 0; m < 74; m++) {
        out[m] = nnComputeLogit(m);
    }
}
#endif // MJP_NN
