// Host-side tests for core.cpp — one section per implemented plan step,
// cross-referenced to doc/rules.md. Built and run by tests/run.sh.
#include "ai.h"
#include "core.h"
#include "progmem.h"

#include <cstdio>

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        checks++;                                                              \
        if (!(cond)) {                                                         \
            failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

static Move mv(uint8_t action, uint8_t a = 0, uint8_t b = 0) {
    return mjpMoveEncode(action, a, b);
}

// --- Step 6: isLegalMove ---------------------------------------------------
// tokenUp=0 faces: slot0 MoveHolmes, slot1 MoveWatson, slot2 Rotation,
// slot3 Rotation (TOKEN_PAIRING, progmem.h). tokenUp=0xF faces: Alibi,
// MoveToby, Exchange, Joker.
static void test_isLegalMove() {
    GameState s;
    initGame(&s, 42); // turn 1, tokensUsed 0, odd turn -> starter Investigator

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
    CHECK(!isLegalMove(s, mv(ActionRotation, 9, 1))); // off board
    s.rotatedTiles = (uint16_t)(1u << 4);
    CHECK(!isLegalMove(s, mv(ActionRotation, 4, 1))); // same tile twice
    s.rotatedTiles = 0;

    // Joker pass belongs to Mr. Jack only (§5.3). Pick order: starter,
    // other, other, starter (§5.1 odd / §5.2 even).
    s.tokenUp = 0xF; // slot3 = Joker, slots 0-2 free
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 0))); // pick #0 = Investigator
    s.tokensUsed = 0b0100;                         // pick #1 = MrJack
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 0)));
    s.tokensUsed = 0b0101; // pick #2 = MrJack
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 0)));
    s.tokensUsed = 0b0111;                         // pick #3 = Investigator
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 0))); // pass: Investigator's pick
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 1)));  // 1 step: anyone
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 2))); // exactly 1 space (§5.3)
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 3))); // 3 steps
    CHECK(!isLegalMove(s, mv(ActionJoker, 3, 1))); // bad detective id
    s.turn = 2;                                    // even turn: starter MrJack
    s.tokensUsed = 0b0111;                         // pick #3 = MrJack
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 0)));
    s.turn = 1;

    // Exchange: two distinct on-board slots (§5.3).
    s.tokensUsed = 0;
    s.tokenUp = 0;
    CHECK(!isLegalMove(s, mv(ActionExchange, 1, 2))); // face not up
    s.tokenUp = 0b0100;                               // slot2 = Exchange
    CHECK(isLegalMove(s, mv(ActionExchange, 3, 4)));
    CHECK(!isLegalMove(s, mv(ActionExchange, 3, 3))); // same slot
    CHECK(!isLegalMove(s, mv(ActionExchange, 3, 9))); // off board

    // Alibi: no targets (§5.3).
    s.tokensUsed = 0;
    s.tokenUp = 0b0001; // slot0 = Alibi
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
        a.rotatedTiles != b.rotatedTiles || a.rng != b.rng ||
        a.jackSeen != b.jackSeen || a.continuing != b.continuing) {
        return false;
    }
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        if (a.detectives[d] != b.detectives[d])
            return false;
    }
    for (uint8_t i = 0; i < DECK_SIZE; i++) {
        if (a.deck[i] != b.deck[i])
            return false;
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
    initGame(&s, 42); // turn 1, odd -> pick #0 Investigator

    // Invalid move: state untouched, false returned.
    s.tokenUp = 0;
    GameState before = s;
    CHECK(!applyMove(&s, mv(ActionMoveToby, 2, 1)));   // face not up
    CHECK(!applyMove(&s, mv(ActionMoveHolmes, 0, 3))); // 3 steps
    CHECK(!applyMove(&s, mv(ActionJoker, 1, 0))); // face not up (tokenUp=0)
    CHECK(sameState(s, before));

    // Detective move: Watson 2 clockwise steps (ring wraps at 12).
    s.tokenUp = 0;                                     // slot 1 = MoveWatson
    s.tokensUsed = 0b0001;                             // pick #1 = MrJack
    CHECK(s.detectives[Watson] == RING_SETUP[Watson]); // 3
    CHECK(applyMove(&s, mv(ActionMoveWatson, Watson, 2)));
    CHECK(s.detectives[Watson] == 5);
    CHECK(s.tokensUsed == 0b0011);
    CHECK(s.turn == 1); // applyMove never advances the turn

    // Ring wraparound: Holmes at 11 + 2 -> 1.
    s.tokensUsed = 0;
    s.detectives[Holmes] = 11;
    CHECK(applyMove(&s, mv(ActionMoveHolmes, Holmes, 2)));
    CHECK(s.detectives[Holmes] == 1);

    // Joker move + pass (Mr. Jack's pick, tokenUp=0xF -> slot 3 = Joker).
    s.tokenUp = 0xF;
    s.tokensUsed = 0b0001;                         // pick #1 = MrJack
    CHECK(s.detectives[Toby] == RING_SETUP[Toby]); // 7
    CHECK(applyMove(&s, mv(ActionJoker, Toby, 1)));
    CHECK(s.detectives[Toby] == 8);
    CHECK(s.tokensUsed == 0b1001);

    s.tokenUp = 0xF;
    s.tokensUsed = 0b0001;
    CHECK(applyMove(&s, mv(ActionJoker, Toby, 0))); // pass: no move
    CHECK(s.detectives[Toby] == 8);                 // unchanged
    CHECK(s.tokensUsed == 0b1001);

    // Rotation: wallDir += turns mod 4, slot marked rotated (§5.3).
    s.tokenUp = 0; // slot 2 = Rotation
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
    s.tokenUp = 0b0100; // slot 2 = Exchange
    s.tokensUsed = 0;
    Tile t1 = s.board[1], t3 = s.board[3];
    CHECK(applyMove(&s, mv(ActionExchange, 1, 3)));
    CHECK(s.board[1].suspect == t3.suspect &&
          s.board[1].wallDir == t3.wallDir &&
          s.board[1].suspectUp == t3.suspectUp);
    CHECK(s.board[3].suspect == t1.suspect &&
          s.board[3].wallDir == t1.wallDir &&
          s.board[3].suspectUp == t1.suspectUp);
    CHECK(s.tokensUsed == 0b0100);

    // Alibi, Investigator pick: draw a card, flip that suspect's tile,
    // hourglasses untouched (rules §5.3).
    s.tokenUp = 0xF;  // slot 0 = Alibi
    s.tokensUsed = 0; // pick #0 = Investigator
    uint8_t card = s.deck[s.deckPos];
    CHECK(card < DECK_SIZE);
    CHECK(applyMove(&s, mv(ActionAlibi)));
    CHECK(s.deckPos == 2); // card drawn, pile shrank
    CHECK(s.hourglasses == 0);
    bool flipped = false;
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        if (s.board[i].suspect == card) {
            CHECK(s.board[i].suspectUp == 0); // flipped to Empty
            flipped = true;
        } else {
            CHECK(s.board[i].suspectUp == 1);
        }
    }
    CHECK(flipped); // all 9 suspects start face-up

    // Alibi, Mr. Jack pick: hourglasses += card value, no tile flips.
    // (Consume slot 1, NOT slot 0 — with tokenUp=0xF slot 0 is the Alibi.)
    GameState s2;
    initGame(&s2, 42);
    s2.tokenUp = 0xF;
    s2.tokensUsed = 0b0010; // pick #1 = MrJack, slot 0 still free
    card = s2.deck[s2.deckPos];
    CHECK(applyMove(&s2, mv(ActionAlibi)));
    CHECK(s2.deckPos == 2);
    CHECK(s2.hourglasses == pgm_read_byte(&ALIBI_HOURLASSES[card]));
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(s2.board[i].suspectUp == 1); // nobody flips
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

// AI performance plan step 5: the RING_LOOK_SLOT/RING_LOOK_DIR progmem
// tables (the geometry source for the AI eval distance term) must match
// ringLook's geometry for all 12 positions, and MIN_RING_STEPS (the
// precomputed per-(ringPos, slot) minimum aiDistTerm looks up) must
// equal the scan it replaced: fewest clockwise steps from ringPos to any
// position looking at slot, 0xFF when no position looks at the slot.
static void test_ringLookTable() {
    for (uint8_t pos = 0; pos < RING_POSITIONS; pos++) {
        uint8_t slot, dir;
        mjpTestRingLook(pos, &slot, &dir);
        CHECK(pgm_read_byte(&RING_LOOK_SLOT[pos]) == slot);
        CHECK(pgm_read_byte(&RING_LOOK_DIR[pos]) == dir);
        if (pgm_read_byte(&RING_LOOK_SLOT[pos]) != slot ||
            pgm_read_byte(&RING_LOOK_DIR[pos]) != dir) {
            printf(
                "  ringLookTable pos %u: table (%u,%u) vs ringLook (%u,%u)\n",
                pos, pgm_read_byte(&RING_LOOK_SLOT[pos]),
                pgm_read_byte(&RING_LOOK_DIR[pos]), slot, dir);
        }
    }
    for (uint8_t ringPos = 0; ringPos < RING_POSITIONS; ringPos++) {
        for (uint8_t slot = 0; slot < TILE_COUNT; slot++) {
            uint8_t best = 0xFF;
            for (uint8_t p = 0; p < RING_POSITIONS; p++) {
                if (pgm_read_byte(&RING_LOOK_SLOT[p]) != slot)
                    continue;
                uint8_t steps =
                    (uint8_t)((p + RING_POSITIONS - ringPos) % RING_POSITIONS);
                if (steps < best)
                    best = steps;
            }
            CHECK(pgm_read_byte(&MIN_RING_STEPS[ringPos][slot]) == best);
            if (pgm_read_byte(&MIN_RING_STEPS[ringPos][slot]) != best) {
                printf("  minRingSteps [%u][%u]: table %u vs scan %u\n",
                       ringPos, slot,
                       pgm_read_byte(&MIN_RING_STEPS[ringPos][slot]), best);
            }
        }
    }
}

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
        BIT(0) | BIT(3) | BIT(6), //  0: col 0
        BIT(1) | BIT(4) | BIT(7), //  1: col 1
        BIT(2) | BIT(5) | BIT(8), //  2: col 2
        BIT(0) | BIT(1) | BIT(2), //  3: row 0 (from slot 2 westwards)
        BIT(3) | BIT(4) | BIT(5), //  4: row 1
        BIT(6) | BIT(7) | BIT(8), //  5: row 2
        BIT(2) | BIT(5) | BIT(8), //  6: col 2 (from slot 8 northwards)
        BIT(1) | BIT(4) | BIT(7), //  7: col 1
        BIT(0) | BIT(3) | BIT(6), //  8: col 0
        BIT(6) | BIT(7) | BIT(8), //  9: row 2 (from slot 6 eastwards)
        BIT(3) | BIT(4) | BIT(5), // 10: row 1
        BIT(0) | BIT(1) | BIT(2), // 11: row 0
    };
    for (uint8_t pos = 0; pos < RING_POSITIONS; pos++) {
        s.detectives[Holmes] = pos;
        s.detectives[Watson] = pos;
        s.detectives[Toby] = pos;
        uint16_t got = visibleSuspects(s);
        CHECK(got == want[pos]);
        if (got != want[pos]) {
            printf("  ringLook pos %u: got %03x want %03x\n", pos, got,
                   want[pos]);
        }
    }

    // Wall blocking + street runs: all tiles N-walled (masks open E/S/W).
    // Holmes at 0 looks S at slot 0: the side FACING him (N) is walled ->
    // blocked (rules §6). Watson at 3 looks W at slot 2: near side E open,
    // run {2,1,0}. Toby at 6 looks N at slot 8: near side S open -> sees 8,
    // but the northward run is closed by slot 8's own N wall -> {8}.
    fixture(s, 0);
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    CHECK(visibleSuspects(s) == (uint16_t)(BIT(0) | BIT(1) | BIT(2) | BIT(8)));

    // Crossing exception (rules §1 note): N-walled board except slot 0
    // (S wall: near side N open). Holmes at 0 sees slot 0, but 0->3 is
    // closed by slot 3's N wall -> {0}. Watson/Toby at 1/2 look S at
    // N-walled slots 1/2: blocked by the side facing them. Flipping slot 3
    // to suspect #2's Empty side makes it a crossing (all sides open), so
    // Holmes' run extends to {0,3} (3->6 still closed by slot 6's N wall).
    fixture(s, 0);
    s.board[0].wallDir = 1; // E wall: N/S/W open
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 1;
    s.detectives[Toby] = 2;
    CHECK(visibleSuspects(s) == BIT(0));
    s.board[3].suspect = CROSSING_SUSPECT; // slot 3 is the crossing tile
    s.board[3].suspectUp = 0;
    CHECK(visibleSuspects(s) == (uint16_t)(BIT(0) | BIT(3)));
}

static void test_isJackVisible() {
    GameState s;
    // N-walled board: Holmes@0 blocked (near side N walled), Watson@3
    // {0,1,2}, Toby@6 {8} -> LOS {0,1,2,8}.
    fixture(s, 0);
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    s.jackIdentity = 1; // slot 1 in LOS
    CHECK(isJackVisible(s));
    s.jackIdentity = 8; // slot 8 in LOS (Toby)
    CHECK(isJackVisible(s));
    s.jackIdentity = 4; // slot 4 out of LOS
    CHECK(!isJackVisible(s));
    // A flipped tile is still seen — LOS is geometry, not face state.
    s.jackIdentity = 0;
    s.board[0].suspectUp = 0;
    CHECK(isJackVisible(s));
}

// --- Step 9: appealForWitnesses (rules §6) ---------------------------------

static void test_appealForWitnesses() {
    GameState s;
    // All N walls: Holmes@0 blocked (near side N walled), Watson@3 {0,1,2},
    // Toby@6 {8} (north run closed by slot 8's N wall) -> LOS {0,1,2,8}.
    fixture(s, 0);
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    uint16_t los = (uint16_t)(BIT(0) | BIT(1) | BIT(2) | BIT(8));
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
        CHECK(s.board[i].wallDir == 0); // flip = identity
        CHECK(s.board[i].suspect == i);
    }
    CHECK(s.hourglasses == 3 + TURN_TOKEN_HOURLASSES);
    CHECK(s.hourglassesSeen == TURN_TOKEN_HOURLASSES); // public part tracks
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
    v.hourglassesSeen = 2;
    appealForWitnesses(&v, true);
    CHECK(v.turn == 2);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(v.board[i].suspectUp == (uint8_t)((los & BIT(i)) != 0));
    }
    CHECK(v.hourglasses == 5);     // Investigator deprived Jack of the token
    CHECK(v.hourglassesSeen == 2); // ... and the public part stays put

    // Turn 2 -> 3 (odd): tokens re-thrown, not flipped (§5.1).
    uint32_t rngBefore = s.rng;
    appealForWitnesses(&s, false);
    CHECK(s.turn == 3);
    CHECK(s.rng != rngBefore); // the throw consumed randomness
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
    f.board[1].suspectUp = 0;     // pre-flipped, and in LOS
    appealForWitnesses(&f, true); // visible: flips out-of-LOS, 1 untouched
    CHECK(f.board[1].suspectUp == 0);
    CHECK(f.board[1].wallDir == 0);
    appealForWitnesses(&f, false); // not visible: in LOS, but already down
    CHECK(f.board[1].suspectUp == 0);

    // Turn 8 appeal advances past MAX_TURNS; game-over detection itself
    // is plan step 10 (gameFinished), not encoded here.
    GameState e;
    initGame(&e, 7);
    e.turn = MAX_TURNS;
    appealForWitnesses(&e, false);
    CHECK(e.turn == MAX_TURNS + 1);
}

// --- Step 10: gameFinished / winner (rules §7/§8) -------------------------

// Controlled LOS fixture: LOS = {0,1,2} exactly. N-walled board except
// slot 0 (S wall: Holmes@0 enters through the open N side, but 0->3 is
// closed by slot 0's own S wall; Watson@3's row run 2->1->0 stays open via
// the E/W sides) and slot 8 (S wall: blocks Toby@6's inward look).
static void fixtureLos(GameState &s) {
    fixture(s, 0);
    s.board[0].wallDir = 2;
    s.board[8].wallDir = 2;
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    s.tokenUp = 0;
    s.tokensUsed = 0xF;
}

static void test_winDetection() {
    GameState s;
    initGame(&s, 42);
    CHECK(!gameFinished(s)); // fresh game: nobody won
    CHECK(s.jackSeen == 0 && s.continuing == 0);
    CHECK(sizeof(GameState) == 32); // packed scalar POD for AI snapshots

    // Packed scalar boundaries: all values fit their declared 4-bit fields.
    GameState p;
    initGame(&p, 42);
    p.turn = MAX_TURNS + 1;
    p.hourglasses = 13;
    p.hourglassesSeen = 8;
    p.deckPos = DECK_SIZE;
    p.jackIdentity = DECK_SIZE - 1;
    p.tokenUp = 0xF;
    CHECK(p.turn == MAX_TURNS + 1);
    CHECK(p.hourglasses == 13);
    CHECK(p.hourglassesSeen == 8);
    CHECK(p.deckPos == DECK_SIZE);
    CHECK(p.jackIdentity == DECK_SIZE - 1);
    CHECK(p.tokenUp == 0xF);

    // Six hourglasses while suspects remain -> Mr. Jack (§7).
    GameState j;
    initGame(&j, 42);
    j.hourglasses = JACK_GOAL_HOURLASSES;
    CHECK(gameFinished(j));
    CHECK(winner(j) == MrJack);

    // One suspect, no hourglasses -> Investigator (§7), before turn 8.
    GameState g;
    initGame(&g, 42);
    for (uint8_t i = 1; i < TILE_COUNT; i++)
        g.board[i].suspectUp = 0;
    CHECK(gameFinished(g));
    CHECK(winner(g) == Investigator);

    // One suspect reached by an appeal before turn 8 (hourglasses < 6):
    // plain Investigator win, NOT the §8 continuation.
    GameState m;
    fixtureLos(m);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        m.board[i].suspectUp = (i == 0 || i == 1 || i == 2 || i == 8);
    }
    m.hourglasses = 0;
    appealForWitnesses(&m, false); // flips 0,1,2 -> slot 8 remains
    CHECK(m.turn == 2);
    CHECK(gameFinished(m));
    CHECK(winner(m) == Investigator);
    CHECK(m.continuing == 0);

    // §8 continuation: both goals completed before turn 8 by a NOT-visible
    // appeal (5+1 hourglasses, flip leaves one suspect) -> the game goes
    // on; a later not-visible appeal keeps it going; a later VISIBLE
    // appeal resolves it for the Investigator.
    GameState c;
    fixtureLos(c);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        c.board[i].suspectUp = (i <= 2 || i == 5);
    }
    c.hourglasses = 5;
    appealForWitnesses(&c, false); // +1 hourglass, flips 0,1,2
    CHECK(c.hourglasses == 6);
    CHECK(c.turn == 2);
    CHECK(c.continuing == 1);
    CHECK(!gameFinished(c));       // §8: the game continues
    appealForWitnesses(&c, false); // still unseen -> continuation holds
    CHECK(c.continuing == 1);
    CHECK(c.hourglasses == 7);
    CHECK(!gameFinished(c));
    appealForWitnesses(&c, true); // seen later -> Investigator wins
    CHECK(c.continuing == 0);
    CHECK(gameFinished(c));
    CHECK(winner(c) == Investigator);

    // §8 with a VISIBLE completing appeal: Mr. Jack's alibi draw brings
    // him to six hourglasses during the Manhunt, the visible appeal
    // reduces to one suspect — same turn, before turn 8 -> the game
    // CONTINUES; the completing appeal's own visibility does not count
    // ("a subsequent turn", §8). Resolved by the next visible appeal.
    GameState a;
    fixtureLos(a);
    uint8_t val = pgm_read_byte(&ALIBI_HOURLASSES[a.deck[a.deckPos]]);
    a.hourglasses = (uint8_t)(JACK_GOAL_HOURLASSES - val);
    a.tokenUp = 0xF; // slot0 Alibi, slot1 MoveToby, ...
    a.tokensUsed = 0;
    CHECK(applyMove(&a, mv(ActionMoveToby, Toby, 1))); // pick #0 Invest.
    CHECK(applyMove(&a, mv(ActionAlibi)));             // pick #1 MrJack
    CHECK(a.hourglasses == JACK_GOAL_HOURLASSES);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        a.board[i].suspectUp = (i == 0 || i == 5);
    }
    appealForWitnesses(&a, true); // visible: flips 5, leaves slot 0
    CHECK(a.continuing == 1);     // same-turn visibility ignored
    CHECK(!gameFinished(a));
    appealForWitnesses(&a, true); // later visible appeal resolves it
    CHECK(a.continuing == 0);
    CHECK(gameFinished(a));
    CHECK(winner(a) == Investigator);

    // End of turn 8, both goals, NOT seen on the final appeal -> Mr. Jack
    // wins (§8: unseen until the end).
    GameState e;
    fixtureLos(e);
    e.turn = MAX_TURNS;
    e.hourglasses = 5;
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        e.board[i].suspectUp = (i <= 2 || i == 5);
    }
    appealForWitnesses(&e, false); // +1 hourglass, flips 0,1,2, turn 9
    CHECK(e.turn == MAX_TURNS + 1);
    CHECK(gameFinished(e));
    CHECK(winner(e) == MrJack);

    // End of turn 8, both goals, seen on the final appeal -> Investigator
    // wins (§8: visibility decides). The six hourglasses stand in for
    // ones reached during turn 8's Manhunt (a visible appeal adds none).
    GameState v;
    fixtureLos(v);
    v.turn = MAX_TURNS;
    v.hourglasses = JACK_GOAL_HOURLASSES;
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        v.board[i].suspectUp = (i == 0 || i == 5);
    }
    appealForWitnesses(&v, true); // flips 5, leaves slot 0, turn 9
    CHECK(v.turn == MAX_TURNS + 1);
    CHECK(v.jackSeen == 1);
    CHECK(gameFinished(v));
    CHECK(winner(v) == Investigator);

    // End of turn 8, one suspect, hourglasses < 6 -> Investigator (§7:
    // one suspect remains by the end of turn 8).
    GameState o;
    initGame(&o, 42);
    o.turn = MAX_TURNS;
    for (uint8_t i = 1; i < TILE_COUNT; i++)
        o.board[i].suspectUp = 0;
    o.tokenUp = 0;
    o.tokensUsed = 0xF;
    appealForWitnesses(&o, false); // +1 hourglass (< 6), turn 9
    CHECK(gameFinished(o));
    CHECK(winner(o) == Investigator);

    // End of turn 8, nobody's goal met, Mr. Jack unseen -> he wins (§8).
    GameState n;
    fixtureLos(n);
    n.turn = MAX_TURNS;
    appealForWitnesses(&n, false); // hourglasses 1, 6 suspects remain
    CHECK(gameFinished(n));
    CHECK(winner(n) == MrJack);
}

// --- Step 12: legality/rules regression tests (doc/rules.md §5) ------------
// One test per action kind plus the pick structure; each block cites the
// rule it enforces. The step-6/7 sections above cover the basics — this
// closes the audit gaps: pick order for ALL FOUR picks on both turn
// parities (observed through the Alibi effect), even-turn flipped token
// faces (§5.2), Rotation token interchangeability (§5.3), Joker's exact
// one-space move and pass (§5.3), per-detective move ids (§5.3) and
// Exchange constraints (§5.3).

// §5.1/§5.2 pick order observed through the Alibi effect: the
// Investigator's draw flips a tile (no hourglasses), Mr. Jack's adds the
// card's hourglasses (no flips). Odd turn: picks #0/#3 Investigator,
// #1/#2 Mr. Jack (§5.1); even turn: mirrored (§5.2). tokensUsed masks
// below consume slots 1-3 only, keeping the Alibi slot free.
static void test_pickOrder() {
    // tokensUsed with n bits set among slots 1..3 = pick index n.
    const uint16_t masks[4] = {0b0000, 0b0010, 0b0110, 0b1110};

    for (int parity = 0; parity < 2; parity++) {
        uint8_t turn = (uint8_t)(1 + parity); // 1 = odd, 2 = even
        for (uint8_t pick = 0; pick < 4; pick++) {
            GameState s;
            initGame(&s, 42);
            s.turn = turn;
            s.tokenUp = 0b0001; // slot 0 face B = Alibi (§5.3)
            s.tokensUsed = masks[pick];
            uint8_t card = s.deck[s.deckPos];
            // Starter per turn parity; picks #1/#2 go to the other player.
            uint8_t starter = (uint8_t)(turn & 1 ? Investigator : MrJack);
            uint8_t picker =
                (pick == 1 || pick == 2) ? (uint8_t)(starter ^ 1) : starter;

            CHECK(applyMove(&s, mv(ActionAlibi)));
            CHECK(s.tokensUsed == (uint16_t)(masks[pick] | (1u << 0)));
            if (picker == Investigator) {
                // §5.3: draw + flip the drawn suspect's tile, no hourglasses.
                CHECK(s.hourglasses == 0);
                bool flipped = false;
                for (uint8_t i = 0; i < TILE_COUNT; i++) {
                    if (s.board[i].suspect == card) {
                        CHECK(s.board[i].suspectUp == 0);
                        flipped = true;
                    } else {
                        CHECK(s.board[i].suspectUp == 1);
                    }
                }
                CHECK(flipped);
            } else {
                // §5.3: secret draw adds the card's hourglasses, no flips.
                CHECK(s.hourglasses == pgm_read_byte(&ALIBI_HOURLASSES[card]));
                for (uint8_t i = 0; i < TILE_COUNT; i++) {
                    CHECK(s.board[i].suspectUp == 1);
                }
            }
        }
    }
}

// §5.2: on even turns the tokens show their reverse faces (flipped, not
// re-thrown). tokenUp=0xF -> Alibi, MoveToby, Exchange, Joker; the A-side
// faces (MoveHolmes, MoveWatson, Rotation) are NOT available.
static void test_evenTurnFaces() {
    GameState s;
    initGame(&s, 42);
    s.turn = 2;
    s.tokenUp = 0xF;
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionAlibi)));
    CHECK(isLegalMove(s, mv(ActionMoveToby, Toby, 1)));
    CHECK(isLegalMove(s, mv(ActionExchange, 0, 8)));
    CHECK(isLegalMove(s, mv(ActionJoker, Holmes, 1)));
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, Holmes, 1))); // A-side down
    CHECK(!isLegalMove(s, mv(ActionMoveWatson, Watson, 1))); // A-side down
    CHECK(!isLegalMove(s, mv(ActionRotation, 0, 1)));        // A-side down
}

// §5.3 Rotation: two Rotation tokens, interchangeable slots, may not hit
// the same tile in one turn.
static void test_rotationPair() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0; // slots 2 and 3 both show Rotation (A side)
    s.tokensUsed = 0;
    CHECK(applyMove(&s, mv(ActionRotation, 1, 1))); // first token, slot 1
    CHECK(s.tokensUsed == 0b0100);                  // slot 2 consumed
    CHECK(s.rotatedTiles == (uint16_t)(1u << 1));
    // Second Rotation token still available for a DIFFERENT tile.
    CHECK(isLegalMove(s, mv(ActionRotation, 3, 2)));
    CHECK(applyMove(&s, mv(ActionRotation, 3, 2)));
    CHECK(s.tokensUsed == 0b1100);
    CHECK(s.rotatedTiles == (uint16_t)((1u << 1) | (1u << 3)));
    // Both Rotation tokens spent: no Rotation legal any more.
    CHECK(!isLegalMove(s, mv(ActionRotation, 5, 1)));

    // Only one Rotation face up (slot 3; slot 2 shows Exchange): exactly
    // one Rotation action available.
    GameState o;
    initGame(&o, 42);
    o.tokenUp = 0b0100; // slot 2 face B = Exchange, slot 3 face A = Rotation
    o.tokensUsed = 0;
    CHECK(isLegalMove(o, mv(ActionRotation, 0, 1)));
    CHECK(applyMove(&o, mv(ActionRotation, 0, 1)));
    CHECK(o.tokensUsed == 0b1000); // slot 3 consumed
    CHECK(!isLegalMove(o, mv(ActionRotation, 1, 1)));
}

// §5.3 Joker: move ANY detective exactly one space clockwise, or (Mr. Jack
// only) pass. Steps of 2+ are illegal for the Joker (the 1-2 range belongs
// to the Holmes/Watson/Toby faces).
static void test_jokerExact() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0xF; // slot 3 = Joker
    // Odd turn, pick #0 = Investigator: no pass, one space only.
    s.turn = 1;
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionJoker, Toby, 1)));
    CHECK(!isLegalMove(s, mv(ActionJoker, Toby, 2)));
    CHECK(!isLegalMove(s, mv(ActionJoker, Toby, 0))); // pass: not his pick
    // Even turn, pick #0 = Mr. Jack: pass allowed, still one space only.
    s.turn = 2;
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionJoker, Toby, 0)));
    CHECK(isLegalMove(s, mv(ActionJoker, Toby, 1)));
    CHECK(!isLegalMove(s, mv(ActionJoker, Toby, 2)));
    // Apply: one space clockwise with ring wrap (Toby 7 + 1 = 8).
    s.tokensUsed = 0;
    CHECK(applyMove(&s, mv(ActionJoker, Toby, 1)));
    CHECK(s.detectives[Toby] == 8);
}

// §5.3 MoveX faces: each face moves only ITS detective, 1 or 2 clockwise
// spaces. Faces come from the throw/flip, not the detective id in the move.
static void test_moveFaces() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0; // slot 0 = MoveHolmes, slot 1 = MoveWatson
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionMoveHolmes, Holmes, 1)));
    CHECK(isLegalMove(s, mv(ActionMoveHolmes, Holmes, 2)));
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, Watson, 1))); // wrong id
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, Toby, 2)));   // wrong id
    // Flip slot 1: MoveToby replaces MoveWatson on that token.
    s.tokenUp = 0b0010;
    CHECK(isLegalMove(s, mv(ActionMoveToby, Toby, 1)));
    CHECK(!isLegalMove(s, mv(ActionMoveWatson, Watson, 1))); // face gone
}

// §5.3 Exchange: two DISTINCT on-board slots, in any order; orientation is
// carried by each tile (absolute wallDir), never swapped.
static void test_exchangeConstraints() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0b0100; // slot 2 face B = Exchange
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionExchange, 0, 8)));
    CHECK(isLegalMove(s, mv(ActionExchange, 8, 0)));   // order irrelevant
    CHECK(!isLegalMove(s, mv(ActionExchange, 4, 4)));  // same slot
    CHECK(!isLegalMove(s, mv(ActionExchange, 0, 9)));  // off board
    CHECK(!isLegalMove(s, mv(ActionExchange, 12, 0))); // off board
    Tile t0 = s.board[0], t8 = s.board[8];
    CHECK(applyMove(&s, mv(ActionExchange, 8, 0)));
    CHECK(s.board[0].suspect == t8.suspect && s.board[0].wallDir == t8.wallDir);
    CHECK(s.board[8].suspect == t0.suspect && s.board[8].wallDir == t0.wallDir);
    CHECK(s.tokensUsed == 0b0100); // the Exchange slot was consumed
}

// §5.3 Alibi: no targets, and legality does not depend on the picker (both
// players may choose it; only the EFFECT differs — see test_pickOrder).
static void test_alibiTargets() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0b0001; // slot 0 face B = Alibi
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionAlibi)));
    CHECK(!isLegalMove(s, mv(ActionAlibi, 1, 0)));
    CHECK(!isLegalMove(s, mv(ActionAlibi, 0, 1)));
    s.turn = 2; // even turn: still legal for either picker
    CHECK(isLegalMove(s, mv(ActionAlibi)));
}

// --- Step 13: LOS + appeal audit (gaps found auditing steps 8/9) -----------
// Plan step 13 asks for per-detective masks, the rules §6 worked example
// and both appeal branches. The step-8/9 sections already cover the
// ringLook sweep, wall blocking, the crossing exception and both appeal
// branches; this section closes the remaining gaps:
// - per-detective separation: visibleSuspects must be the UNION of the
//   individual looks (all three detectives on one position = that
//   position's contribution; mixing positions must give the union).
// - the rules §6 worked example, adapted to the 9-slot board.
// - edge cases: a flipped tile still occupies its slot for LOS; an appeal
//   on a fully flipped board still advances the turn and scores.

// visibleSuspects = union of per-detective looks, on a board with mixed
// wall orientations. Measuring one detective's contribution: put ALL
// three at the same position (the union of three identical looks is that
// look), then mix.
static void test_losUnion() {
    GameState s;
    initGame(&s, 42);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        s.board[i].suspect = i;
        s.board[i].wallDir = (uint8_t)(nextRandom(&s) & 3); // mixed walls
        s.board[i].suspectUp = 1;
    }
    GameState a = s, b = s, z = s;
    a.detectives[Holmes] = 1;
    a.detectives[Watson] = 1;
    a.detectives[Toby] = 1;
    b.detectives[Holmes] = 8;
    b.detectives[Watson] = 8;
    b.detectives[Toby] = 8;
    z.detectives[Holmes] = 1; // Holmes alone at 1, Watson+Toby at 8
    z.detectives[Watson] = 8;
    z.detectives[Toby] = 8;
    uint16_t maskA = visibleSuspects(a);
    uint16_t maskB = visibleSuspects(b);
    uint16_t maskZ = visibleSuspects(z);
    CHECK(maskZ == (uint16_t)(maskA | maskB));
    // Swapping which detective sits where must not change the union.
    GameState z2 = z;
    z2.detectives[Holmes] = 8;
    z2.detectives[Watson] = 1;
    CHECK(visibleSuspects(z2) == maskZ);

    // A flipped tile still occupies its slot: for a T-junction the mask
    // derives from wallDir only (flip = identity), so flipping one tile
    // must not change any LOS.
    GameState f = s;
    f.board[4].suspectUp = 0;
    CHECK(visibleSuspects(f) == visibleSuspects(s));

    // isJackVisible likewise ignores suspectUp: a flipped tile of Mr.
    // Jack's is still seen (it cannot be Mr. Jack — but that is the
    // appeal's concern, LOS is pure geometry).
    GameState v;
    fixture(v, 0);
    v.board[0].wallDir = 2; // S wall: N (the side facing Holmes@0) open
    v.detectives[Holmes] = 0;
    v.detectives[Watson] = 1; // look S at N-walled slots 1/2: blocked
    v.detectives[Toby] = 2;
    v.jackIdentity = 0;       // Holmes@0 sees slot 0
    v.board[0].suspectUp = 0; // flipped — still seen (geometry only)
    CHECK(isJackVisible(v));
}

// Rules §6 worked example, adapted to the 9-slot board. Colours mapped:
// White=slot 0 (Holmes sees it), Orange=slot 7 + Purple=slot 8 (Watson
// sees both), Green/Blue/Pink = the remaining slots nobody sees.
//   Holmes@0 looks S at slot 0: the side facing him (N) is open (S wall),
//     but 0->3 is closed by slot 0's own S wall -> sees {0} only.
//   Watson@5 looks W at slot 8: side facing him (E) open, 8->7 open,
//     7->6 closed by slot 7's W wall -> sees {8, 7}.
//   Toby@6 looks N at slot 8: side facing him (S) walled -> nobody.
// Visible -> candidates {White, Purple, Orange}; the appeal flips the
// other six. Not visible -> the opposite three flip.
static void test_workedExampleS6() {
    GameState s;
    fixture(s, 0);          // all N walls
    s.board[0].wallDir = 2; // S wall: N (side facing Holmes@0) open;
                            // S walled closes 0->3
    s.board[7].wallDir = 3; // W wall: closes the 7->6 edge; E open
    s.board[8].wallDir = 2; // S wall: blocks Toby@6's inward look; E/W open
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 5;
    s.detectives[Toby] = 6;
    const uint16_t los = BIT(0) | BIT(7) | BIT(8);
    CHECK(visibleSuspects(s) == los);
    s.tokenUp = 0;
    s.tokensUsed = 0xF;
    s.hourglasses = 2;
    const uint8_t walls[TILE_COUNT] = {2, 0, 0, 0, 0, 0, 0, 3, 2};

    // Visible: White/Purple/Orange survive, the other six flip; no turn
    // token to Jack (§6).
    appealForWitnesses(&s, true);
    CHECK(s.turn == 2);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(s.board[i].suspectUp == (uint8_t)((los & BIT(i)) != 0));
        CHECK(s.board[i].wallDir == walls[i]); // flip = identity, §6 note
        CHECK(s.board[i].suspect == i);
    }
    CHECK(s.hourglasses == 2);

    // Not visible: the opposite three flip; Jack takes the token (§6).
    GameState n;
    fixture(n, 0);
    n.board[0].wallDir = 2;
    n.board[7].wallDir = 3;
    n.board[8].wallDir = 2;
    n.detectives[Holmes] = 0;
    n.detectives[Watson] = 5;
    n.detectives[Toby] = 6;
    n.tokenUp = 0;
    n.tokensUsed = 0xF;
    n.hourglasses = 2;
    appealForWitnesses(&n, false);
    CHECK(n.turn == 2);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(n.board[i].suspectUp == (uint8_t)((los & BIT(i)) == 0));
    }
    CHECK(n.hourglasses == 2 + TURN_TOKEN_HOURLASSES);
}

// An appeal on a fully flipped board: nothing left to flip, but the turn
// still advances and the not-visible branch still scores the token.
static void test_appealFullyFlipped() {
    GameState s;
    fixture(s, 0);
    for (uint8_t i = 0; i < TILE_COUNT; i++)
        s.board[i].suspectUp = 0;
    s.hourglasses = 0;
    s.tokenUp = 0;
    s.tokensUsed = 0xF;
    appealForWitnesses(&s, false);
    CHECK(s.turn == 2);
    CHECK(s.hourglasses == TURN_TOKEN_HOURLASSES);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        CHECK(s.board[i].suspectUp == 0);
        CHECK(s.board[i].wallDir == 0);
    }
    CHECK(s.tokensUsed == 0 && s.rotatedTiles == 0);
}

// --- Step 14: end-to-end game tests (plan step 14) -------------------------
// Scripted and randomized (seeded) full playthroughs: games terminate
// within MAX_TURNS turns (rules §3/§7), the §8 special situation behaves
// as specified when driven through real turns, and a struct-copy snapshot
// of GameState taken mid-game reproduces the same game (the AI-snapshot
// guarantee — plain struct assignment, RNG state included).

// One recorded step of a playthrough: an applied move, or the appeal for
// witnesses with its visibility claim.
struct Step {
    bool isAppeal;
    Move move;  // the move applied (isAppeal == false)
    bool claim; // Mr. Jack's visibility claim (isAppeal == true)
};

// Every legal move of the current state into out[] (up to max), in a
// fixed candidate order: detective moves (1-2 steps), Joker (1 space or
// pass), Rotation (9 slots x 3 turns), Exchange (ordered distinct pairs),
// Alibi. Filtering through isLegalMove makes the enumeration mirror
// legality exactly — the play drivers below pick among these.
static uint8_t collectLegalMoves(const GameState &s, Move *out, uint8_t max) {
    uint8_t n = 0;
#define TRY(action, a, b)                                                      \
    do {                                                                       \
        if (n < max) {                                                         \
            Move m = mv((action), (a), (b));                                   \
            if (isLegalMove(s, m))                                             \
                out[n++] = m;                                                  \
        }                                                                      \
    } while (0)
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        for (uint8_t b = 1; b <= 2; b++) {
            TRY((uint8_t)(ActionMoveHolmes + d), d, b);
        }
    }
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        TRY(ActionJoker, d, 0); // pass (legality decides who may)
        TRY(ActionJoker, d, 1); // one space clockwise
    }
    for (uint8_t slot = 0; slot < TILE_COUNT; slot++) {
        for (uint8_t turns = 1; turns <= 3; turns++) {
            TRY(ActionRotation, slot, turns);
        }
    }
    for (uint8_t a = 0; a < TILE_COUNT; a++) {
        for (uint8_t b = 0; b < TILE_COUNT; b++) {
            if (a != b)
                TRY(ActionExchange, a, b);
        }
    }
    TRY(ActionAlibi, 0, 0);
#undef TRY
    return n;
}

// Play out the current Manhunt (no appeal): apply the first enumerated
// legal move until nothing is legal. Deterministic.
static void playManhuntFirst(GameState *s) {
    for (;;) {
        Move legal[128];
        uint8_t count = collectLegalMoves(
            *s, legal, (uint8_t)(sizeof legal / sizeof legal[0]));
        if (count == 0)
            break;
        CHECK(applyMove(s, legal[0]));
    }
}

// Play a full game: each turn, pick among the legal moves (uniformly via
// nextRandom when randomPick, else the first enumerated one), apply until
// nothing is legal, then appeal with the core's truthful visibility
// (isJackVisible — the omniscient core; the UI decides truthfulness).
// Records every step into log[]; a game needs at most 8 turns x
// (4 moves + 1 appeal) = 40 steps, so maxLog doubles as the termination
// guard. When snapAt != 0, *snapOut receives the state right after step
// snapAt. Returns the number of steps played.
static uint8_t playRandomGame(GameState *s, Step *log, uint8_t maxLog,
                              bool randomPick, uint8_t snapAt,
                              GameState *snapOut) {
    uint8_t n = 0;
    while (!gameFinished(*s) && n < maxLog) {
        for (;;) {
            Move legal[128];
            uint8_t count = collectLegalMoves(
                *s, legal, (uint8_t)(sizeof legal / sizeof legal[0]));
            if (count == 0)
                break;
            Move m = randomPick ? legal[nextRandom(s) % count] : legal[0];
            CHECK(applyMove(s, m)); // enumerated legal -> always applies
            log[n].isAppeal = false;
            log[n].move = m;
            n++;
            if (snapAt == n && snapOut)
                *snapOut = *s;
        }
        bool claim = isJackVisible(*s);
        log[n].isAppeal = true;
        log[n].claim = claim;
        n++;
        appealForWitnesses(s, claim);
        CHECK(s->turn <= MAX_TURNS + 1); // games end within 8 turns (§7)
        if (snapAt == n && snapOut)
            *snapOut = *s;
    }
    return n;
}

// Replay recorded steps onto a state re-initialised with the same seed:
// moves must still apply (legality depends on state only) and appeals
// carry the same claims — the reproduction guarantee.
static void replaySteps(GameState *s, const Step *log, uint8_t n) {
    for (uint8_t i = 0; i < n; i++) {
        if (log[i].isAppeal) {
            appealForWitnesses(s, log[i].claim);
        } else {
            CHECK(applyMove(s, log[i].move));
        }
    }
}

// Randomized (seeded) full playthroughs: every game terminates within
// MAX_TURNS turns, gameFinished/winner stay consistent, and the same seed
// replays the identical game (the RNG lives in GameState — design
// decision, plan step 2).
static void test_randomPlaythroughs() {
    Step log[48];
    const uint8_t cap = (uint8_t)(sizeof log / sizeof log[0]);
    for (uint32_t seed = 1; seed <= 32; seed++) {
        GameState s;
        initGame(&s, seed);
        uint8_t n = playRandomGame(&s, log, cap, true, 0, nullptr);
        CHECK(n < cap); // terminated, not capped
        CHECK(s.turn <= MAX_TURNS + 1);
        CHECK(gameFinished(s));
        Player w = winner(s);
        CHECK(w == Investigator || w == MrJack);

        GameState s2; // same seed -> same game
        initGame(&s2, seed);
        uint8_t n2 = playRandomGame(&s2, log, cap, true, 0, nullptr);
        CHECK(n2 == n);
        CHECK(sameState(s, s2));
    }
}

// Scripted full playthrough: fixed seed + fixed policy (always the first
// enumerated legal move, truthful appeals) — a fully deterministic game
// from initGame, reproduced step-for-step from a fresh initGame.
static void test_scriptedPlaythrough() {
    Step log[48];
    const uint8_t cap = (uint8_t)(sizeof log / sizeof log[0]);
    GameState s;
    initGame(&s, 12345);
    uint8_t n = playRandomGame(&s, log, cap, false, 0, nullptr);
    CHECK(n < cap);
    CHECK(s.turn <= MAX_TURNS + 1);
    CHECK(gameFinished(s));
    GameState r;
    initGame(&r, 12345);
    replaySteps(&r, log, n);
    CHECK(sameState(s, r)); // the scripted log reproduces the game
}

// AI-snapshot guarantee: a plain struct-copy snapshot taken at a turn
// boundary, continued with the same driver, reproduces the identical
// final game — the RNG lives inside GameState, there is no hidden
// per-state scratch (each turn is exactly 4 moves + 1 appeal = 5 steps,
// so appeal boundaries sit at step indices 5k+4).
static void test_snapshotReplay() {
    Step log[48];
    const uint8_t cap = (uint8_t)(sizeof log / sizeof log[0]);
    for (uint32_t seed = 1; seed <= 16; seed++) {
        // First run: learn the length (no snapshot).
        GameState probe;
        initGame(&probe, seed);
        uint8_t n = playRandomGame(&probe, log, cap, true, 0, nullptr);
        CHECK(n < cap);
        if (n < 10)
            continue; // single-turn game: no mid-game boundary
        // Largest appeal boundary with a full turn left (appeals land on
        // step counts 5, 10, 15, ...; snapAt <= n-5 keeps one turn to go).
        uint8_t snapAt = (uint8_t)(5 * ((n - 5) / 5));
        // Second run: snapshot at that boundary, play out to the end.
        GameState snap;
        GameState live;
        initGame(&live, seed);
        uint8_t n2 = playRandomGame(&live, log, cap, true, snapAt, &snap);
        CHECK(n2 == n);
        // Continue from the struct copy with the same driver: identical
        // moves, appeals, RNG stream and all.
        GameState cont = snap;
        Step log2[48];
        uint8_t n3 = playRandomGame(&cont, log2, cap, true, 0, nullptr);
        CHECK(n3 == (uint8_t)(n - snapAt));
        CHECK(sameState(cont, live));
    }
}

// §8 special situation, end-to-end: both goals completed before turn 8 by
// a NOT-visible appeal keep the game going (the `continuing` bit); later
// not-visible appeals hold the continuation; a later VISIBLE appeal
// resolves it for the Investigator (rules §8). Driven through real
// Manhunt turns — tokenUp pinned to the A faces (MoveHolmes, MoveWatson,
// Rotation x2: no Alibi draws, no Exchange/Joker), so hourglasses only
// ever change through the appeal turn token. The manhunt moves detectives
// and rotates tiles, so the LOS is recomputed AFTER it and exactly one
// suspect is left face-up outside it — the appeal cannot flip that one,
// keeping the one-suspect goal exact whatever the geometry does.
static void test_section8Playthrough() {
    GameState s;
    fixtureLos(s); // pinned geometry; turn 1, tokensUsed 0xF, tokenUp 0
    s.tokensUsed = 0;
    s.hourglasses = 5;

    // Turn 1: real Manhunt, then leave one suspect face-up OUTSIDE the
    // LOS. Appeal NOT visible: +1 hourglass (six total), nothing else
    // flips -> one suspect remains: both goals before turn 8 -> §8
    // continuation, the game does NOT end.
    CHECK(s.turn == 1);
    playManhuntFirst(&s);
    CHECK(s.tokensUsed == 0xF);
    uint16_t los = visibleSuspects(s);
    uint8_t outside = 0xFF;
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        s.board[i].suspectUp = 0;
        if (outside == 0xFF && (los & (uint16_t)(1u << i)) == 0)
            outside = i;
    }
    CHECK(outside != 0xFF); // LOS never covers the whole board here
    s.board[outside].suspectUp = 1;
    s.jackIdentity = s.board[outside].suspect; // "not visible" is truthful
    CHECK(!isJackVisible(s));
    appealForWitnesses(&s, false);
    CHECK(s.turn == 2);
    CHECK(s.hourglasses == 6);
    CHECK(s.continuing == 1);
    CHECK(!gameFinished(s));

    // Turn 2: real Manhunt again (faces pinned; the appeal flipped them
    // for the even turn), still NOT visible -> continuation holds.
    // (The moved detectives may bring `outside` into LOS — then the
    // appeal flips it, count drops to 0; <= 1 either way.)
    s.tokenUp = 0;
    playManhuntFirst(&s);
    appealForWitnesses(&s, false);
    CHECK(s.turn == 3);
    CHECK(s.hourglasses == 7);
    CHECK(s.continuing == 1);
    CHECK(!gameFinished(s));

    // Turn 3: real Manhunt, appeal VISIBLE -> a subsequent turn has him
    // visible -> continuation resolves: Investigator wins (§8).
    s.tokenUp = 0;
    playManhuntFirst(&s);
    appealForWitnesses(&s, true);
    CHECK(s.turn == 4);
    CHECK(s.continuing == 0);
    CHECK(gameFinished(s));
    CHECK(winner(s) == Investigator);
}

// --- Step 15: AI skeleton ---------------------------------------------------

// Move identity for comparisons — the canonical ID is bijective with the
// valid (action, targetA, targetB) shapes (invalid fields encode to
// MJP_MOVE_INVALID and never reach here).
static uint16_t moveKey(const Move &m) {
    return m;
}

static void test_aiChooseMove() {
    AIConfig cfg;

    // Level 0: uniform random among legal moves — legal, applicable, and
    // reproducible from the seed (the rng lives in GameState).
    cfg.level = 0;
    cfg.depth = 0;
    GameState a, b;
    initGame(&a, 7);
    initGame(&b, 7);
    Move ma, mb;
    aiChooseMove(&a, cfg, &ma);
    aiChooseMove(&b, cfg, &mb);
    CHECK(isLegalMove(a, ma));
    CHECK(isLegalMove(b, mb));
    CHECK(moveKey(ma) == moveKey(mb)); // same seed -> same pick
    CHECK(applyMove(&a, ma));          // the pick is applicable
    // Diversity across seeds: the random baseline is not degenerate.
    uint16_t keys[16];
    for (uint32_t seed = 1; seed <= 16; seed++) {
        GameState s;
        initGame(&s, seed);
        Move m;
        aiChooseMove(&s, cfg, &m);
        keys[seed - 1] = moveKey(m);
    }
    bool distinct = false;
    for (uint8_t i = 1; i < 16 && !distinct; i++) {
        for (uint8_t j = 0; j < i; j++) {
            if (keys[i] != keys[j]) {
                distinct = true;
                break;
            }
        }
    }
    CHECK(distinct);

    // Level >= 1: alpha-beta search returns a legal move; deterministic
    // for identical states (tie-breaks go through nextRandom).
    cfg.level = 1;
    cfg.depth = 2;
    GameState c, d;
    initGame(&c, 99);
    initGame(&d, 99);
    Move mc, md;
    aiChooseMove(&c, cfg, &mc);
    aiChooseMove(&d, cfg, &md);
    CHECK(isLegalMove(c, mc));
    CHECK(moveKey(mc) == moveKey(md));
    CHECK(applyMove(&c, mc));

    // depth = 0 falls back to the level mapping (level 1 -> depth 1).
    cfg.depth = 0;
    Move m1;
    aiChooseMove(&c, cfg, &m1);
    CHECK(isLegalMove(c, m1));

    // Mid-turn: after pick #1 (Investigator on odd turn) the AI answers
    // for the current picker — Mr. Jack here (§5.1/§5.2 pick structure).
    GameState e;
    initGame(&e, 5);
    Move legal[128];
    uint8_t n = collectLegalMoves(e, legal, 128);
    CHECK(n > 0);
    CHECK(applyMove(&e, legal[0]));
    CHECK(e.tokensUsed != 0);
    cfg.level = 1;
    cfg.depth = 1;
    Move me;
    aiChooseMove(&e, cfg, &me);
    CHECK(isLegalMove(e, me));

    // Even turn: Mr. Jack starts (rules §5.2) — his search may use
    // jackIdentity; the pick stays legal.
    GameState f;
    initGame(&f, 11);
    f.turn = 2;
    Move mf;
    aiChooseMove(&f, cfg, &mf);
    CHECK(isLegalMove(f, mf));

    // No-peek guarantee: the Investigator's choice must not depend on
    // jackIdentity — identical states differing only in the secret pick
    // the same move (the expected-case evaluation averages over the
    // face-up suspects instead).
    GameState g, h;
    initGame(&g, 21);
    initGame(&h, 21);
    h.jackIdentity = (uint8_t)((g.jackIdentity + 1) % DECK_SIZE);
    CHECK(g.jackIdentity != h.jackIdentity);
    cfg.level = 1;
    cfg.depth = 2;
    Move mg, mh;
    aiChooseMove(&g, cfg, &mg);
    aiChooseMove(&h, cfg, &mh);
    CHECK(moveKey(mg) == moveKey(mh));
}

// No-peek guarantee on the APPEAL path (V2.1 regression): at the last pick
// of a turn the forced truthful appeal lands inside the search horizon, and
// its flip outcome depends on jackIdentity — the Investigator's leaf must
// resolve the claim expected-case (aiLeafAppealExpected: LOS-weighted
// branches), never read the secret. Public-identical states differing only
// in the hidden identity must choose the same move. The test above only
// covers a turn-1 depth-2 state where the appeal is out of reach — it
// passed even while aiLeafScore applied isJackVisible unconditionally.
static void test_noPeekAppeal() {
    AIConfig cfg;
    cfg.level = 2;
    cfg.depth = 2;
    AIConfig rnd;
    rnd.level = 0;
    rnd.depth = 0;
    for (uint32_t seed = 1; seed <= 6; seed++) {
        GameState s;
        initGame(&s, seed); // odd turn: Investigator starts (§5.1)
        // Three level-0 picks (Inv, Jack, Jack) — the fourth pick is the
        // Investigator's, and every line completes the turn (appeal
        // included) within depth 2.
        for (uint8_t i = 0; i < 3; i++) {
            Move m;
            aiChooseMove(&s, rnd, &m);
            CHECK(m != MJP_MOVE_INVALID);
            CHECK(applyMove(&s, m));
        }
        CHECK(currentPicker(s) == Investigator);
        Move first = MJP_MOVE_INVALID;
        bool differ = false;
        for (uint8_t t = 0; t < TILE_COUNT; t++) {
            if (s.board[t].suspectUp == 0)
                continue;
            GameState v = s;
            v.jackIdentity = s.board[t].suspect; // hidden info varies
            v.rng = 4242;                        // fixed tie-break source
            Move m;
            aiChooseMove(&v, cfg, &m);
            CHECK(isLegalMove(v, m));
            if (first == MJP_MOVE_INVALID) {
                first = m;
            } else if (moveKey(m) != moveKey(first)) {
                differ = true; // choice tracked the secret identity
            }
        }
        CHECK(!differ);
    }
}

#ifdef MJP_CANDIDATE_ROLLOUT
// The adaptive Investigator rollout must be independent of the actual
// hidden identity and secret hourglass total. Every candidate world is
// simulated separately, but the root choice may use only public data.
// Cover both regimes: the nine-suspect fixture exercises the ordinary
// opening-search fallback, while two and three suspects exercise the late
// candidate rollout.
static void test_candidateRolloutNoPeek() {
    AIConfig cfg;
    cfg.level = AI_LEVEL_CANDIDATE;
    cfg.depth = 0;
    const uint8_t activeCounts[3] = {9, 3, 2};
    for (uint8_t pass = 0; pass < 3; pass++) {
        for (uint32_t seed = 1; seed <= 4; seed++) {
            GameState s;
            initGame(&s, seed);
            uint8_t up = 0;
            for (uint8_t t = 0; t < TILE_COUNT; t++) {
                if (up < activeCounts[pass]) {
                    s.board[t].suspectUp = 1;
                    up++;
                } else {
                    s.board[t].suspectUp = 0;
                }
            }
            // Keep the fixture mid-game and give the Investigator a legal
            // opening pick; only the public board determines the regime.
            s.turn = 1;
            s.tokenUp = 0;
            s.tokensUsed = 0;
            s.rotatedTiles = 0;
            s.continuing = 0;
            s.hourglasses = s.hourglassesSeen;
            Move first = MJP_MOVE_INVALID;
            bool differ = false;
            for (uint8_t t = 0; t < TILE_COUNT; t++) {
                if (s.board[t].suspectUp == 0)
                    continue;
                GameState v = s;
                v.jackIdentity = v.board[t].suspect;
                v.hourglasses = (uint8_t)(v.hourglassesSeen + (t % 3));
                v.rng = 4242;
                Move m;
                aiChooseMove(&v, cfg, &m);
                CHECK(m != MJP_MOVE_INVALID);
                CHECK(isLegalMove(v, m));
                if (first == MJP_MOVE_INVALID)
                    first = m;
                else if (m != first)
                    differ = true;
            }
            CHECK(!differ);
        }
    }
}
#endif // MJP_CANDIDATE_ROLLOUT

#ifdef MJP_NN_DATA
// No-peek guarantee for the Alibi pile (2026-12-23): the remaining deck
// ORDER is face-down (rules §2.3) — hidden from BOTH seats. The only deck
// read left in the search is applyMove at the moment a token is CONSUMED;
// there, Mr Jack's draw is overwritten with its expected value (flat +1
// hourglass, applySearchMove), so his card identity never reaches a
// score. The Investigator's OWN draw is public (the card is drawn openly;
// the tile flip is its effect) — his scores MAY depend on the pile there,
// by design; everywhere else they must not.
static void test_noPeekDeck() {
    AIConfig cfg1;
    cfg1.level = 2;
    cfg1.depth = 1;
    AIConfig cfg2;
    cfg2.level = 2;
    cfg2.depth = 2;

    // Find a seed whose Jack card is NOT the 2-hourglass one (card id 8),
    // so the pile provably contains it.
    uint32_t seed = 0;
    for (uint32_t s = 31; s < 41; s++) {
        GameState probe;
        initGame(&probe, s);
        if (probe.jackIdentity != 8) {
            seed = s;
            break;
        }
    }
    CHECK(seed != 0);

    // The pile-swap pair: same contents, different order — card 8 (2
    // hourglasses) on top in one variant, a 0/1 card on top in the other.
    // The swap keeps the multiset intact; the 2-hourglass card is
    // guaranteed to sit in deckPos..DECK_SIZE-1 (it was never drawn).
    GameState base;
    initGame(&base, seed);
    uint8_t a = base.deckPos;
    uint8_t b;
    if (base.deck[a] == 8) {
        b = (uint8_t)(a + 1); // 8 already on top: bring another up
    } else {
        b = 0;
        for (uint8_t i = a; i < DECK_SIZE; i++) {
            if (base.deck[i] == 8)
                b = i;
        }
    }

    // --- Mr Jack's seat, depth 1: the root Alibi is the only draw in the
    // line, and it is corrected — every root score must be pile-order
    // independent. Sensitive to the old peeking code: with the 2-hourglass
    // card on top, hg 4 + 2 would reach the six-hourglass goal, while the
    // expected +1 does not. ----------------------------------------------
    GameState j = base, j2 = base;
    j.turn = 2; // even -> Mr Jack starts (rules §5.2)
    j2.turn = 2;
    j.tokensUsed = 0;
    j2.tokensUsed = 0;
    j.tokenUp = 0b0001; // token 0 face = Alibi (see the w fixture)
    j2.tokenUp = 0b0001;
    j.hourglasses = 4;
    j2.hourglasses = 4;
    uint8_t tmp = j2.deck[a];
    j2.deck[a] = j2.deck[b];
    j2.deck[b] = tmp;
    // The variants must differ in the card on top AND its hourglass value
    // (otherwise the probe would be vacuous).
    CHECK(j.deck[a] != j2.deck[a]);
    CHECK(pgm_read_byte(&ALIBI_HOURLASSES[j.deck[a]]) !=
          pgm_read_byte(&ALIBI_HOURLASSES[j2.deck[a]]));
    Move jo[MJP_MOVE_COUNT], jo2[MJP_MOVE_COUNT];
    int16_t js[MJP_MOVE_COUNT], js2[MJP_MOVE_COUNT];
    uint8_t jc = 0, jc2 = 0;
    mjpAiRootScores(&j, cfg1, jo, js, &jc);
    mjpAiRootScores(&j2, cfg1, jo2, js2, &jc2);
    CHECK(jc == jc2);
    for (uint8_t i = 0; i < jc; i++) {
        CHECK(jo[i] == jo2[i]);
        CHECK(js[i] == js2[i]); // Jack's draw corrected; no peek
    }
    GameState jc1 = j, jc2b = j2;
    Move jp1, jp2;
    aiChooseMove(&jc1, cfg1, &jp1);
    aiChooseMove(&jc2b, cfg1, &jp2);
    CHECK(jp1 == jp2);

    // --- Investigator's seat, depth 2: Jack's ply-1 Alibi draw sits in
    // every non-Alibi subtree and is corrected — those scores must be
    // pile-order independent. The Investigator's OWN root Alibi (his
    // public draw — the flip may differ per variant) is the only
    // deck-sensitive score, by design. ------------------------------------
    GameState iv = base, iv2 = base; // turn 1: odd -> Investigator starts
    iv.tokensUsed = 0;
    iv2.tokensUsed = 0;
    iv.tokenUp = 0b0001;
    iv2.tokenUp = 0b0001;
    iv.hourglasses = 4;
    iv2.hourglasses = 4;
    tmp = iv2.deck[a];
    iv2.deck[a] = iv2.deck[b];
    iv2.deck[b] = tmp;
    Move io[MJP_MOVE_COUNT], io2[MJP_MOVE_COUNT];
    int16_t is1[MJP_MOVE_COUNT], is2[MJP_MOVE_COUNT];
    uint8_t ic = 0, ic2 = 0;
    mjpAiRootScores(&iv, cfg2, io, is1, &ic);
    mjpAiRootScores(&iv2, cfg2, io2, is2, &ic2);
    CHECK(ic == ic2);
    uint8_t alibiIdx = 0;
    bool haveAlibi = false;
    for (uint8_t i = 0; i < ic; i++) {
        uint8_t act, ma, mb;
        mjpMoveDecode(io[i], &act, &ma, &mb);
        if (act == ActionAlibi) {
            alibiIdx = i;
            haveAlibi = true;
        }
    }
    CHECK(haveAlibi); // the Alibi face is up in this fixture
    for (uint8_t i = 0; i < ic; i++) {
        CHECK(io[i] == io2[i]); // the move list is pile-order free
        // Jack's corrected draw: only the Investigator's own (public)
        // draw may depend on the pile.
        if (i != alibiIdx)
            CHECK(is1[i] == is2[i]);
    }
}
#endif // MJP_NN_DATA

// --- AI evaluation terms (MJP_EVAL_TESTS build; tests/run.sh) ------------

static void test_evalTerms() {
#ifdef MJP_EVAL_TESTS
    // Shield table: monotone in n, and the marginal grows as n shrinks
    // (convex — the last suspects are worth most, rules §7).
    for (uint8_t n = 1; n < 9; n++) {
        CHECK(pgm_read_byte(&EVAL_SUSPECT_SHIELD[n + 1]) >
              pgm_read_byte(&EVAL_SUSPECT_SHIELD[n]));
    }
    for (uint8_t n = 1; n + 1 < 9; n++) {
        int m1 = (int)pgm_read_byte(&EVAL_SUSPECT_SHIELD[n + 1]) -
                 (int)pgm_read_byte(&EVAL_SUSPECT_SHIELD[n]);
        int m2 = (int)pgm_read_byte(&EVAL_SUSPECT_SHIELD[n + 2]) -
                 (int)pgm_read_byte(&EVAL_SUSPECT_SHIELD[n + 1]);
        CHECK(m1 >= m2);
    }

    // Shield: nine face-up suspects at setup -> full table value; one
    // flipped tile drops it by exactly the table delta.
    GameState s;
    initGame(&s, 77);
    struct MjpEvalTerms t = mjpTestEvalTerms(&s, true);
    CHECK(t.shield == 250);
    uint8_t slot = 0;
    while (s.board[slot].suspectUp == 0)
        slot++;
    s.board[slot].suspectUp = 0;
    CHECK(mjpTestEvalTerms(&s, true).shield == 243);

    // Exposure: initGame's setup rotations wall every detective off, so
    // k = 0 and the penalty is zero; opening Holmes's street (ring pos
    // 11, looking E at slot 0 — wallDir 3 faces him at setup) can put
    // suspects in his LOS. Formula: -EVAL_CLUSTER_W * min(k, n-k)
    // (EVAL_CLUSTER_W = 19 in ai.cpp — keep in sync).
    GameState e;
    initGame(&e, 77);
    CHECK(mjpTestEvalTerms(&e, true).exposure == 0);
    e.board[0].wallDir = 1; // W side open -> Holmes sees into slot 0
    uint16_t los = visibleSuspects(e);
    uint8_t k = 0;
    for (uint8_t x = 0; x < TILE_COUNT; x++) {
        if ((los & (uint16_t)(1u << x)) && e.board[x].suspectUp != 0)
            k++;
    }
    CHECK(k >= 1);
    uint8_t spread =
        (k < (uint8_t)(TILE_COUNT - k)) ? k : (uint8_t)(TILE_COUNT - k);
    CHECK(mjpTestEvalTerms(&e, true).exposure == -(int)19 * (int)spread);

    // Grouping: RING_SETUP {11, 3, 7} sits at circular ring distance 4
    // per pair (sum 12); grouped detectives (2, 3, 4) sum to 4. Penalty
    // is -EVAL_GROUP_W per ring step of spread (EVAL_GROUP_W = 3 — sync).
    GameState g;
    initGame(&g, 77);
    CHECK(mjpTestEvalTerms(&g, true).grouping == -36); // -3 * 12
    g.detectives[Holmes] = 2;
    g.detectives[Watson] = 3;
    g.detectives[Toby] = 4;
    CHECK(mjpTestEvalTerms(&g, true).grouping == -12); // -3 * 4

    // No-peek hourglass fix: the Investigator's expected-case evaluation
    // must not see Mr Jack's secret total — only hourglassesSeen.
    GameState h;
    initGame(&h, 123);
    h.hourglassesSeen = 2;
    h.hourglasses = 2;
    int inv2 = mjpTestEval(&h, false);
    int jack2 = mjpTestEval(&h, true);
    h.hourglasses = 5; // secret Alibi progress — invisible to the seat
    CHECK(mjpTestEval(&h, false) == inv2);
    // His own seat does see it: base 3*89 + pacing 1*5*8 (turn 1).
    CHECK(mjpTestEval(&h, true) == jack2 + 307);
    // The expected eval does track the public count: +2 seen = +2*89
    // (no pacing below 4).
    h.hourglasses = 0;
    h.hourglassesSeen = 0;
    int invSeen0 = mjpTestEval(&h, false);
    h.hourglassesSeen = 2;
    CHECK(mjpTestEval(&h, false) == invSeen0 + 178);

    // Pacing: at hg >= 4 the bonus scales with turns left (turn 1 -> 8
    // left vs turn 5 -> 4 left: 1*4*8 vs 1*4*4).
    GameState p;
    initGame(&p, 55);
    p.hourglasses = 4;
    p.hourglassesSeen = 4;
    int early = mjpTestEval(&p, true);
    p.turn = 5;
    int late = mjpTestEval(&p, true);
    CHECK(early == late + 16); // 32 - 16

    // §8 continuation endgame: n == 1, hourglasses >= 6, continuing.
    // The sole suspect IS Jack publicly; a visible sole suspect must
    // score worse for Jack than a wall-blocked one (the next appeal is
    // the only remaining win), although exposure is dead at n == 1
    // and distance is wall-blind. Holmes at 11 looks E at slot 0;
    // Watson/Toby are placed so they cannot see slot 0.
    GameState c;
    fixture(c, 0);
    for (uint8_t i = 1; i < TILE_COUNT; i++)
        c.board[i].suspectUp = 0;
    c.jackIdentity = 0;
    c.hourglasses = 6;
    c.hourglassesSeen = 6;
    c.turn = 5;
    c.continuing = 1;
    c.detectives[Holmes] = 11;
    c.detectives[Watson] = 5;
    c.detectives[Toby] = 6;
    c.board[0].wallDir = 3; // wall faces Holmes: blocked
    CHECK(!isJackVisible(c));
    CHECK(mjpTestEvalTerms(&c, true).visibility == 0);
    int blocked = mjpTestEval(&c, true);
    int blockedInv = mjpTestEval(&c, false);
    c.board[0].wallDir = 1; // W side open: Holmes sees slot 0
    CHECK(isJackVisible(c));
    CHECK(mjpTestEvalTerms(&c, true).visibility == -128);
    CHECK(mjpTestEval(&c, true) == blocked - 128);
    CHECK(mjpTestEval(&c, false) == blockedInv - 128);
    // Without continuing, the same geometry carries no penalty.
    c.continuing = 0;
    CHECK(mjpTestEvalTerms(&c, true).visibility == 0);
    CHECK(mjpTestEval(&c, true) == blocked);
#endif // MJP_EVAL_TESTS
}

// --- NN root-score capture (ml-plan step 2; MJP_NN_DATA build) ------------

#ifdef MJP_NN_DATA
static void test_rootScores() {
    AIConfig cfg;
    cfg.level = 2;
    cfg.depth = 0; // -> depth 2

    // Coverage: the hook's move list is exactly the legal-move set of
    // the state. fixture() puts every tile face-up with a distinct
    // suspect, so no enumeration pruning applies (no no-op exchanges,
    // no crossing rotations) and the sets must agree after dedup —
    // collectLegalMoves lists ordered Exchange pairs and one Joker pass
    // per detective, which mjpMoveEncode canonicalises.
    GameState s;
    fixture(s, 0);
    Move out[MJP_MOVE_COUNT];
    int16_t scores[MJP_MOVE_COUNT];
    uint8_t count = 0;
    mjpAiRootScores(&s, cfg, out, scores, &count);
    CHECK(count > 0);
    Move legal[128];
    uint8_t n = collectLegalMoves(s, legal, 128);
    Move uniq[128];
    uint8_t nu = 0;
    for (uint8_t i = 0; i < n; i++) {
        bool dup = false;
        for (uint8_t j = 0; j < nu; j++) {
            if (uniq[j] == legal[i])
                dup = true;
        }
        if (!dup)
            uniq[nu++] = legal[i];
    }
    CHECK(count == nu);
    for (uint8_t i = 0; i < count; i++) {
        CHECK(isLegalMove(s, out[i]));
        bool found = false;
        for (uint8_t j = 0; j < nu; j++) {
            if (uniq[j] == out[i])
                found = true;
        }
        CHECK(found); // every recorded move is legal
    }
    for (uint8_t j = 0; j < nu; j++) {
        bool found = false;
        for (uint8_t i = 0; i < count; i++) {
            if (out[i] == uniq[j])
                found = true;
        }
        CHECK(found); // every legal move is recorded
    }

    // Determinism + no side effects: the hook never mutates the state
    // and never advances the rng (const signature; asserted anyway).
    GameState before = s;
    uint8_t count2 = 0;
    mjpAiRootScores(&s, cfg, out, scores, &count2);
    CHECK(count2 == count);
    CHECK(sameState(before, s));

    // Unique best move: Mr Jack to pick with five hourglasses — the
    // Alibi draw enters the tree at its expected value (applySearchMove:
    // flat +1; the pile order is face-down — no-peek) and reaches the
    // six-hourglass goal, winning outright (AI_WIN_SCORE - 1), strictly
    // better than every other move, so the hook's argmax equals what
    // aiChooseMove picks.
    GameState w;
    initGame(&w, 42);
    w.turn = 2; // even -> Mr Jack starts
    w.tokensUsed = 0;
    w.tokenUp = 0b0001; // token 0 face = Alibi
    w.hourglasses = 5;
    uint8_t wc = 0;
    Move wout[MJP_MOVE_COUNT];
    int16_t wscores[MJP_MOVE_COUNT];
    mjpAiRootScores(&w, cfg, wout, wscores, &wc);
    CHECK(wc > 0);
    uint8_t bi = 0;
    for (uint8_t i = 1; i < wc; i++) {
        if (wscores[i] > wscores[bi])
            bi = i;
    }
    for (uint8_t i = 0; i < wc; i++) {
        if (i != bi)
            CHECK(wscores[bi] > wscores[i]); // unique best
    }
    GameState w2 = w;
    Move pick;
    aiChooseMove(&w2, cfg, &pick);
    CHECK(pick == wout[bi]);

    // Deck irrelevance: a 0-hourglass card on top of the pile — the
    // search never reads the pile order, so the scores and the pick are
    // identical to the variant above.
    GameState w3 = w;
    uint8_t zero = 255;
    for (uint8_t c = 0; c < DECK_SIZE; c++) {
        if (c != w3.jackIdentity && c != w3.deck[w3.deckPos] &&
            pgm_read_byte(&ALIBI_HOURLASSES[c]) == 0) {
            zero = c;
            break;
        }
    }
    CHECK(zero != 255); // cards 0,1 are worth 0; at most two are taken
    w3.deck[w3.deckPos] = zero;
    Move w3out[MJP_MOVE_COUNT];
    int16_t w3scores[MJP_MOVE_COUNT];
    uint8_t w3c = 0;
    mjpAiRootScores(&w3, cfg, w3out, w3scores, &w3c);
    CHECK(w3c == wc);
    for (uint8_t i = 0; i < wc; i++) {
        CHECK(w3out[i] == wout[i]);
        CHECK(w3scores[i] == wscores[i]);
    }
    GameState w4 = w3;
    Move pick3;
    aiChooseMove(&w4, cfg, &pick3);
    CHECK(pick3 == pick);

    // No-peek split: for the Investigator seat (turn 1 — he picks
    // first) the scores must not depend on the secret block, exactly
    // like aiChooseMove. jackIdentity is never read on that path (the
    // expected-case evaluation averages over the face-up suspects),
    // and at depth 2 no line completes the turn, so no appeal runs.
    GameState a, b;
    initGame(&a, 21);
    initGame(&b, 21);
    b.jackIdentity = (uint8_t)((a.jackIdentity + 1) % DECK_SIZE);
    CHECK(a.jackIdentity != b.jackIdentity);
    Move ao[MJP_MOVE_COUNT], bo[MJP_MOVE_COUNT];
    int16_t as[MJP_MOVE_COUNT], bs[MJP_MOVE_COUNT];
    uint8_t ac = 0, bc = 0;
    mjpAiRootScores(&a, cfg, ao, as, &ac);
    mjpAiRootScores(&b, cfg, bo, bs, &bc);
    CHECK(ac == bc);
    for (uint8_t i = 0; i < ac; i++) {
        CHECK(ao[i] == bo[i]);
        CHECK(as[i] == bs[i]);
    }

    // §8 mid-turn dual goal: n == 1 AND hourglasses >= 6 before the
    // appeal must NOT be terminal — the appeal's visibility (and the
    // remaining picks) decide. Before the aiTerminalState fix every
    // root score was -(AI_WIN_SCORE - 1); now at least one line is
    // non-terminal (heuristic or a later appeal).
    GameState m;
    fixture(m, 0);
    for (uint8_t i = 1; i < TILE_COUNT; i++)
        m.board[i].suspectUp = 0;
    m.jackIdentity = 0;
    m.hourglasses = 6;
    m.hourglassesSeen = 6;
    m.turn = 5;
    m.continuing = 0;
    m.tokensUsed = 1; // mid-turn: three picks remain before the appeal
    AIConfig mcfg;
    mcfg.level = 4;
    mcfg.depth = 0;
    Move mout[MJP_MOVE_COUNT];
    int16_t mscores[MJP_MOVE_COUNT];
    uint8_t mc = 0;
    mjpAiRootScores(&m, mcfg, mout, mscores, &mc);
    CHECK(mc > 0);
    bool anyNonTerminal = false;
    for (uint8_t i = 0; i < mc; i++)
        if (mscores[i] > -9000)
            anyNonTerminal = true;
    CHECK(anyNonTerminal);
}
#endif // MJP_NN_DATA

int main() {
    test_isLegalMove();
    test_applyMove();
    test_ringLookTable();
    test_visibleSuspects();
    test_isJackVisible();
    test_appealForWitnesses();
    test_winDetection();
    test_pickOrder();
    test_evenTurnFaces();
    test_rotationPair();
    test_jokerExact();
    test_moveFaces();
    test_exchangeConstraints();
    test_alibiTargets();
    test_losUnion();
    test_workedExampleS6();
    test_appealFullyFlipped();
    test_randomPlaythroughs();
    test_scriptedPlaythrough();
    test_snapshotReplay();
    test_section8Playthrough();
    test_aiChooseMove();
    test_noPeekAppeal();
#ifdef MJP_CANDIDATE_ROLLOUT
    test_candidateRolloutNoPeek();
#endif
    test_evalTerms();
#ifdef MJP_NN_DATA
    test_rootScores();
    test_noPeekDeck();
#endif
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}