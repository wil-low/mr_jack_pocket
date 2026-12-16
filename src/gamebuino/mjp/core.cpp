#include "core.h"

// Pure game logic implementation (rules, move engine, AI) — see doc/rules.md
// and doc/plan.md. No Arduino dependencies; compiled into the sketch and the
// host-side tests.

// xorshift32 (Marsaglia): advances and returns the PRNG state. All shuffles
// and future AI tie-breaks go through nextRandom so games are reproducible
// from the seed (design decision). Callers must keep the state non-zero —
// xorshift32 stalls at 0 (initGame normalises the seed, plan step 4).
uint32_t nextRandom(GameState *state) {
    uint32_t x = state->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state->rng = x;
    return x;
}