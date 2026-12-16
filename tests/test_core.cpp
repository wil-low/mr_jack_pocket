// Host-side tests for core.cpp — one section per implemented plan step,
// cross-referenced to doc/rules.md. Built and run by tests/run.sh.
#include "core.h"
#include "progmem.h"

#include <cstdio>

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

static Move mv(uint8_t action, uint8_t a = 0, uint8_t b = 0) {
    Move m;
    m.action = action;
    m.targetA = a;
    m.targetB = b;
    return m;
}

// --- Step 6: isLegalMove ---------------------------------------------------
// tokenUp=0 faces: slot0 MoveHolmes, slot1 MoveWatson, slot2 Rotation,
// slot3 Rotation (TOKEN_PAIRING, progmem.h). tokenUp=0xF faces: Alibi,
// MoveToby, Exchange, Joker.
static void test_isLegalMove() {
    GameState s;
    initGame(&s, 42);  // turn 1, tokensUsed 0, odd turn -> starter Investigator

    // Token faces up and consumption.
    s.tokenUp = 0;
    CHECK(isLegalMove(s, mv(ActionMoveHolmes, 0, 1)));
    CHECK(isLegalMove(s, mv(ActionMoveWatson, 1, 2)));
    CHECK(!isLegalMove(s, mv(ActionMoveToby, 2, 1)));   // face not up
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, 0, 0))); // 0 steps
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, 0, 3))); // 3 steps
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, 1, 1))); // wrong detective id
    CHECK(!isLegalMove(s, mv(ActionNone)));

    // Rotation: slot, 1..3 turns, not already rotated this turn (§5.3).
    CHECK(isLegalMove(s, mv(ActionRotation, 4, 1)));
    CHECK(isLegalMove(s, mv(ActionRotation, 4, 3)));
    CHECK(!isLegalMove(s, mv(ActionRotation, 4, 0)));
    CHECK(!isLegalMove(s, mv(ActionRotation, 4, 4)));
    CHECK(!isLegalMove(s, mv(ActionRotation, 9, 1)));  // off board
    s.rotatedTiles = (uint16_t)(1u << 4);
    CHECK(!isLegalMove(s, mv(ActionRotation, 4, 1)));  // same tile twice
    s.rotatedTiles = 0;

    // Joker pass belongs to Mr. Jack only (§5.3). Pick order: starter,
    // other, other, starter (§5.1 odd / §5.2 even).
    s.tokenUp = 0xF;  // slot3 = Joker, slots 0-2 free
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 0)));  // pick #0 = Investigator
    s.tokensUsed = 0b0100;  // pick #1 = MrJack
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 0)));
    s.tokensUsed = 0b0101;  // pick #2 = MrJack
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 0)));
    s.tokensUsed = 0b0111;  // pick #3 = Investigator
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 0)));  // pass: Investigator's pick
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 1)));   // 1-2 steps: anyone
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 3)));  // 3 steps
    CHECK(!isLegalMove(s, mv(ActionJoker, 3, 1)));  // bad detective id
    s.turn = 2;  // even turn: starter MrJack
    s.tokensUsed = 0b0111;  // pick #3 = MrJack
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 0)));
    s.turn = 1;

    // Exchange: two distinct on-board slots (§5.3).
    s.tokensUsed = 0;
    s.tokenUp = 0;
    CHECK(!isLegalMove(s, mv(ActionExchange, 1, 2)));  // face not up
    s.tokenUp = 0b0100;  // slot2 = Exchange
    CHECK(isLegalMove(s, mv(ActionExchange, 3, 4)));
    CHECK(!isLegalMove(s, mv(ActionExchange, 3, 3)));  // same slot
    CHECK(!isLegalMove(s, mv(ActionExchange, 3, 9)));  // off board

    // Alibi: no targets (§5.3).
    s.tokensUsed = 0;
    s.tokenUp = 0b0001;  // slot0 = Alibi
    CHECK(isLegalMove(s, mv(ActionAlibi)));
    CHECK(!isLegalMove(s, mv(ActionAlibi, 1, 0)));

    // All four tokens consumed -> turn over, nothing legal.
    s.tokenUp = 0;
    s.tokensUsed = 0xF;
    CHECK(!isLegalMove(s, mv(ActionRotation, 0, 1)));
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, 0, 1)));
}

int main() {
    test_isLegalMove();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}