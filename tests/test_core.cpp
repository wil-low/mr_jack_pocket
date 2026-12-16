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

// Field-by-field state comparison (GameState has padding bits — memcmp is
// unsafe until both structs are poisoned; compare named fields instead).
static bool sameState(const GameState &a, const GameState &b) {
    if (a.turn != b.turn || a.hourglasses != b.hourglasses ||
        a.deckPos != b.deckPos || a.jackIdentity != b.jackIdentity ||
        a.tokenUp != b.tokenUp || a.tokensUsed != b.tokensUsed ||
        a.rotatedTiles != b.rotatedTiles || a.rng != b.rng) {
        return false;
    }
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        if (a.detectives[d] != b.detectives[d]) return false;
    }
    for (uint8_t i = 0; i < DECK_SIZE; i++) {
        if (a.deck[i] != b.deck[i]) return false;
    }
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        if (a.board[i].suspect != b.board[i].suspect ||
            a.board[i].wallDir != b.board[i].wallDir ||
            a.board[i].suspectUp != b.board[i].suspectUp) {
            return false;
        }
    }
    return true;
}

// --- Step 7: applyMove ------------------------------------------------------
static void test_applyMove() {
    GameState s;
    initGame(&s, 42);  // turn 1, odd -> pick #0 Investigator

    // Invalid move: state untouched, false returned.
    s.tokenUp = 0;
    GameState before = s;
    CHECK(!applyMove(&s, mv(ActionMoveToby, 2, 1)));  // face not up
    CHECK(!applyMove(&s, mv(ActionMoveHolmes, 0, 3))); // 3 steps
    CHECK(!applyMove(&s, mv(ActionJoker, 1, 0)));      // face not up (tokenUp=0)
    CHECK(sameState(s, before));

    // Detective move: Watson 2 clockwise steps (ring wraps at 12).
    s.tokenUp = 0;  // slot 1 = MoveWatson
    s.tokensUsed = 0b0001;  // pick #1 = MrJack
    CHECK(s.detectives[Watson] == RING_SETUP[Watson]);  // 3
    CHECK(applyMove(&s, mv(ActionMoveWatson, Watson, 2)));
    CHECK(s.detectives[Watson] == 5);
    CHECK(s.tokensUsed == 0b0011);
    CHECK(s.turn == 1);  // applyMove never advances the turn

    // Ring wraparound: Holmes at 11 + 2 -> 1.
    s.tokensUsed = 0;
    s.detectives[Holmes] = 11;
    CHECK(applyMove(&s, mv(ActionMoveHolmes, Holmes, 2)));
    CHECK(s.detectives[Holmes] == 1);

    // Joker move + pass (Mr. Jack's pick, tokenUp=0xF -> slot 3 = Joker).
    s.tokenUp = 0xF;
    s.tokensUsed = 0b0001;  // pick #1 = MrJack
    CHECK(s.detectives[Toby] == RING_SETUP[Toby]);  // 7
    CHECK(applyMove(&s, mv(ActionJoker, Toby, 1)));
    CHECK(s.detectives[Toby] == 8);
    CHECK(s.tokensUsed == 0b1001);

    s.tokenUp = 0xF;
    s.tokensUsed = 0b0001;
    CHECK(applyMove(&s, mv(ActionJoker, Toby, 0)));  // pass: no move
    CHECK(s.detectives[Toby] == 8);  // unchanged
    CHECK(s.tokensUsed == 0b1001);

    // Rotation: wallDir += turns mod 4, slot marked rotated (§5.3).
    s.tokenUp = 0;  // slot 2 = Rotation
    s.tokensUsed = 0;
    uint8_t oldWall = s.board[5].wallDir;
    CHECK(applyMove(&s, mv(ActionRotation, 5, 2)));
    CHECK(s.board[5].wallDir == (uint8_t)((oldWall + 2) & 3));
    CHECK(s.rotatedTiles == (uint16_t)(1u << 5));
    CHECK(s.tokensUsed == 0b0100);
    // Same tile again is illegal, another slot is fine.
    CHECK(!applyMove(&s, mv(ActionRotation, 5, 1)));
    CHECK(s.board[5].wallDir == (uint8_t)((oldWall + 2) & 3));
    s.rotatedTiles = 0;

    // Exchange: tiles swap whole, each keeps its own orientation.
    s.tokenUp = 0b0100;  // slot 2 = Exchange
    s.tokensUsed = 0;
    Tile t1 = s.board[1], t3 = s.board[3];
    CHECK(applyMove(&s, mv(ActionExchange, 1, 3)));
    CHECK(s.board[1].suspect == t3.suspect && s.board[1].wallDir == t3.wallDir &&
          s.board[1].suspectUp == t3.suspectUp);
    CHECK(s.board[3].suspect == t1.suspect && s.board[3].wallDir == t1.wallDir &&
          s.board[3].suspectUp == t1.suspectUp);
    CHECK(s.tokensUsed == 0b0100);

    // Alibi, Investigator pick: draw a card, flip that suspect's tile,
    // hourglasses untouched (rules §5.3).
    s.tokenUp = 0xF;  // slot 0 = Alibi
    s.tokensUsed = 0;  // pick #0 = Investigator
    uint8_t card = s.deck[s.deckPos];
    CHECK(card < DECK_SIZE);
    CHECK(applyMove(&s, mv(ActionAlibi)));
    CHECK(s.deckPos == 2);  // card drawn, pile shrank
    CHECK(s.hourglasses == 0);
    bool flipped = false;
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        if (s.board[i].suspect == card) {
            CHECK(s.board[i].suspectUp == 0);  // flipped to Empty
            flipped = true;
        } else {
            CHECK(s.board[i].suspectUp == 1);
        }
    }
    CHECK(flipped);  // all 9 suspects start face-up

    // Alibi, Mr. Jack pick: hourglasses += card value, no tile flips.
    // (Consume slot 1, NOT slot 0 — with tokenUp=0xF slot 0 is the Alibi.)
    GameState s2;
    initGame(&s2, 42);
    s2.tokenUp = 0xF;
    s2.tokensUsed = 0b0010;  // pick #1 = MrJack, slot 0 still free
    card = s2.deck[s2.deckPos];
    CHECK(applyMove(&s2, mv(ActionAlibi)));
    CHECK(s2.deckPos == 2);
    CHECK(s2.hourglasses == pgm_read_byte(&ALIBI_HOURLASSES[card]));
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(s2.board[i].suspectUp == 1);  // nobody flips
    }

    // Fourth token consumed: Manhunt over, nothing legal, turn still 1
    // (the appeal — step 9 — ends the turn).
    GameState s3;
    initGame(&s3, 42);
    s3.tokenUp = 0;
    CHECK(applyMove(&s3, mv(ActionMoveHolmes, Holmes, 1)));
    CHECK(applyMove(&s3, mv(ActionMoveWatson, Watson, 2)));
    CHECK(applyMove(&s3, mv(ActionRotation, 4, 1)));
    CHECK(applyMove(&s3, mv(ActionRotation, 6, 3)));
    CHECK(s3.tokensUsed == 0xF);
    CHECK(s3.turn == 1);
    CHECK(!isLegalMove(s3, mv(ActionMoveHolmes, Holmes, 1)));
    CHECK(!isLegalMove(s3, mv(ActionRotation, 0, 1)));
    CHECK(!isLegalMove(s3, mv(ActionAlibi)));
}

int main() {
    test_isLegalMove();
    test_applyMove();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}