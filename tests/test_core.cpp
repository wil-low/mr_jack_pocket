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

// --- Step 8: visibleSuspects / isJackVisible (rules §6) ---------------------

// Controlled fixture: initGame then overwrite the board — suspect i on
// slot i, face up, every wall facing `wallDir` (default N, so masks are
// open E/S/W).
static void fixture(GameState &s, uint8_t wallDir = 0) {
    initGame(&s, 42);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        s.board[i].suspect = i;
        s.board[i].wallDir = wallDir;
        s.board[i].suspectUp = 1;
    }
}

// Every tile a crossing (suspect #2, Empty side up -> mask 0xF): all
// streets open, so each detective sees the full straight run of up to
// three areas. Verifies ringLook: position -> slot + inward direction.
static void fixtureOpen(GameState &s) {
    initGame(&s, 42);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        s.board[i].suspect = CROSSING_SUSPECT;
        s.board[i].wallDir = 0;
        s.board[i].suspectUp = 0;
    }
}

#define BIT(x) ((uint16_t)(1u << (x)))

static void test_visibleSuspects() {
    GameState s;

    // ringLook mapping (rules §6, ring diagram in progmem.h): with all
    // streets open each detective sees its full inward run.
    //   pos 0/1/2: S at slots 0/1/2   -> columns {p, p+3, p+6}
    //   pos 3/4/5: W at slots 2/5/8   -> rows {t, t-1, t-2}
    //   pos 6/7/8: N at slots 8/7/6   -> columns {t, t-3, t-6}
    //   pos 9/10/11: E at slots 6/3/0 -> rows {t, t+1, t+2}
    fixtureOpen(s);
    const uint16_t want[12] = {
        BIT(0) | BIT(3) | BIT(6),  //  0: col 0
        BIT(1) | BIT(4) | BIT(7),  //  1: col 1
        BIT(2) | BIT(5) | BIT(8),  //  2: col 2
        BIT(0) | BIT(1) | BIT(2),  //  3: row 0 (from slot 2 westwards)
        BIT(3) | BIT(4) | BIT(5),  //  4: row 1
        BIT(6) | BIT(7) | BIT(8),  //  5: row 2
        BIT(2) | BIT(5) | BIT(8),  //  6: col 2 (from slot 8 northwards)
        BIT(1) | BIT(4) | BIT(7),  //  7: col 1
        BIT(0) | BIT(3) | BIT(6),  //  8: col 0
        BIT(6) | BIT(7) | BIT(8),  //  9: row 2 (from slot 6 eastwards)
        BIT(3) | BIT(4) | BIT(5),  // 10: row 1
        BIT(0) | BIT(1) | BIT(2),  // 11: row 0
    };
    for (uint8_t pos = 0; pos < RING_POSITIONS; pos++) {
        s.detectives[Holmes] = pos;
        s.detectives[Watson] = pos;
        s.detectives[Toby] = pos;
        uint16_t got = visibleSuspects(s);
        CHECK(got == want[pos]);
        if (got != want[pos]) {
            printf("  ringLook pos %u: got %03x want %03x\n",
                   pos, got, want[pos]);
        }
    }

    // Wall blocking: all tiles N-walled (masks open E/S/W). Holmes at 0
    // looks S at slot 0 (open) but 0->3 is blocked by slot 3's N wall;
    // Watson at 3 looks W: open run {2,1,0}; Toby at 6 looks N at slot 8:
    // blocked by its N wall.
    fixture(s, 0);
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    CHECK(visibleSuspects(s) == (BIT(0) | BIT(1) | BIT(2)));

    // Crossing exception (rules §1 note): south-walled board (masks open
    // N/E/W). Holmes at 7 looks N: slot 7's N is open -> {7}, but 7->4 is
    // blocked by slot 4's S wall. Watson at 6 looks N at slot 8: blocked
    // by its S wall. Flipping slot 4 to the crossing opens all sides, so
    // Holmes' run extends to {7,4} (4->1 still blocked by slot 1's S wall).
    fixture(s, 2);
    s.detectives[Holmes] = 7;
    s.detectives[Watson] = 6;
    s.detectives[Toby] = 6;
    CHECK(visibleSuspects(s) == (uint16_t)((1u << 7) | (1u << 8)));
    s.board[4].suspect = CROSSING_SUSPECT;  // slot 4 is the crossing tile
    s.board[4].suspectUp = 0;
    CHECK(visibleSuspects(s) == (uint16_t)((1u << 7) | (1u << 4) |
                                           (1u << 8)));
}

static void test_isJackVisible() {
    GameState s;
    fixture(s, 0);  // N walls
    // Holmes at 0: {0}; Watson at 3: {0,1,2}; Toby at 6: blocked.
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    s.jackIdentity = 1;  // slot 1 in LOS
    CHECK(isJackVisible(s));
    s.jackIdentity = 5;  // slot 5 out of LOS
    CHECK(!isJackVisible(s));
    // Move Watson away -> only slot 0 visible.
    s.detectives[Watson] = 6;
    s.jackIdentity = 0;
    CHECK(isJackVisible(s));
    s.jackIdentity = 2;
    CHECK(!isJackVisible(s));
}

// --- Step 9: appealForWitnesses (rules §6) ---------------------------------

static void test_appealForWitnesses() {
    GameState s;
    fixture(s, 0);  // all N walls: Holmes@0 {0}, Watson@3 {0,1,2}, Toby@6 blocked
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    uint16_t los = BIT(0) | BIT(1) | BIT(2);
    s.tokenUp = 0;
    s.tokensUsed = 0xF;
    s.rotatedTiles = (uint16_t)((1u << 8) | (1u << 5) | (1u << 2));
    s.hourglasses = 3;
    CHECK(s.turn == 1);

    // Mr. Jack NOT visible (rules §6): flip the in-LOS face-up tiles
    // (0,1,2); 3..8 stay face-up. Jack takes the turn token.
    appealForWitnesses(&s, false);
    CHECK(s.turn == 2);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        bool wantUp = (los & BIT(i)) == 0;
        CHECK(s.board[i].suspectUp == (uint8_t)wantUp);
        CHECK(s.board[i].wallDir == 0);  // flip = identity
        CHECK(s.board[i].suspect == i);
    }
    CHECK(s.hourglasses == 3 + TURN_TOKEN_HOURLASSES);
    CHECK(s.tokensUsed == 0);
    CHECK(s.rotatedTiles == 0);
    // Even turn: tokens flipped, not re-thrown (§5.2).
    CHECK(s.tokenUp == 0xF);

    // Same board, fresh state: Mr. Jack VISIBLE — flip the NOT-in-LOS
    // tiles (3..8); 0..2 stay. No turn token to Jack.
    GameState v;
    fixture(v, 0);
    v.detectives[Holmes] = 0;
    v.detectives[Watson] = 3;
    v.detectives[Toby] = 6;
    v.tokenUp = 0;
    v.hourglasses = 5;
    appealForWitnesses(&v, true);
    CHECK(v.turn == 2);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(v.board[i].suspectUp == (uint8_t)((los & BIT(i)) != 0));
    }
    CHECK(v.hourglasses == 5);  // Investigator deprived Jack of the token

    // Turn 2 -> 3 (odd): tokens re-thrown, not flipped (§5.1).
    uint32_t rngBefore = s.rng;
    appealForWitnesses(&s, false);
    CHECK(s.turn == 3);
    CHECK(s.rng != rngBefore);  // the throw consumed randomness
    // (tokenUp itself may coincidentally equal the old value — the
    // re-throw is random, so only the RNG advance is checkable here)
    // After the re-throw nothing is legal-locked: bookkeeping reset.
    CHECK(s.tokensUsed == 0 && s.rotatedTiles == 0);

    // Already-flipped tiles are left alone (flip is only applied to
    // suspectUp != 0); wall orientation untouched.
    GameState f;
    fixture(f, 0);
    f.detectives[Holmes] = 0;
    f.detectives[Watson] = 3;
    f.detectives[Toby] = 6;
    f.board[5].suspectUp = 0;  // pre-flipped, not in LOS either way
    appealForWitnesses(&f, true);
    CHECK(f.board[5].suspectUp == 0);
    CHECK(f.board[5].wallDir == 0);
    appealForWitnesses(&f, false);  // slot 5 still outside LOS -> unchanged
    CHECK(f.board[5].suspectUp == 0);

    // Turn 8 appeal advances past MAX_TURNS; game-over detection itself
    // is plan step 10 (gameFinished), not encoded here.
    GameState e;
    initGame(&e, 7);
    e.turn = MAX_TURNS;
    appealForWitnesses(&e, false);
    CHECK(e.turn == MAX_TURNS + 1);
}

int main() {
    test_isLegalMove();
    test_applyMove();
    test_visibleSuspects();
    test_isJackVisible();
    test_appealForWitnesses();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}