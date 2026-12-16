#include "core.h"

#include "progmem.h"  // RING_SETUP (PROGMEM; host-safe on non-AVR builds)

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

// Set up a fresh game (plan step 4, rules §2). Everything is random except
// the detective start positions, which the rules fix.
void initGame(GameState *state, uint32_t seed) {
    // xorshift32 stalls at 0 — normalise a zero seed.
    state->rng = seed ? seed : 0x6C078965u;

    // Fisher–Yates: place the 9 suspects on the 9 slots at random, all
    // suspect side up, with a random wall orientation each (rules §2.1).
    uint8_t order[TILE_COUNT];
    for (uint8_t i = 0; i < TILE_COUNT; i++) order[i] = i;
    for (uint8_t i = TILE_COUNT; i > 1; i--) {
        uint8_t j = nextRandom(state) % i;
        uint8_t t = order[i - 1];
        order[i - 1] = order[j];
        order[j] = t;
    }
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        state->board[s].suspect = order[s];
        state->board[s].wallDir = nextRandom(state) & 3;  // random rotation
        state->board[s].suspectUp = 1;
    }

    // Rules §2.2 setup rotations: the wall of each detective's starting
    // area faces the detective. WallDir is the absolute orientation
    // (0=N,1=E,2=S,3=W), so the rotation is applied directly.
    //   Holmes left of the top-left area (slot 0) -> wall faces W
    //   Watson right of the top-right area (slot 2) -> wall faces E
    //   Toby below the central bottom area (slot 7) -> wall faces S
    state->board[0].wallDir = 3;
    state->board[2].wallDir = 1;
    state->board[7].wallDir = 2;

    // Detective tokens at their fixed ring positions.
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        state->detectives[d] = pgm_read_byte(&RING_SETUP[d]);
    }

    // Fisher–Yates shuffle the alibi-card deck (card index = suspect id),
    // draw Mr. Jack's card.
    // Its hourglasses do not count (rules §3); the rest stays as the draw
    // pile, deckPos one past the drawn card (rules §2.3).
    for (uint8_t i = 0; i < DECK_SIZE; i++) state->deck[i] = i;
    for (uint8_t i = DECK_SIZE; i > 1; i--) {
        uint8_t j = nextRandom(state) % i;
        uint8_t t = state->deck[i - 1];
        state->deck[i - 1] = state->deck[j];
        state->deck[j] = t;
    }
    state->jackIdentity = state->deck[0];
    state->deckPos = 1;

    state->hourglasses = 0;  // initial card's hourglasses excluded (rules §3)
    state->turn = 1;         // Investigator starts odd turns (rules §5.1)

    // Throw turn 1's tokens (rules §5.1): each lands randomly on either side.
    uint8_t up = 0;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if (nextRandom(state) & 1) up |= (uint8_t)(1u << t);
    }
    state->tokenUp = up;

    // Per-turn bookkeeping starts empty.
    state->tokensUsed = 0;
    state->rotatedTiles = 0;
}