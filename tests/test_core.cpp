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
    CHECK(isLegalMove(s, mv(ActionJoker, 1, 1)));   // 1 step: anyone
    CHECK(!isLegalMove(s, mv(ActionJoker, 1, 2)));  // exactly 1 space (§5.3)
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
        a.rotatedTiles != b.rotatedTiles || a.rng != b.rng ||
        a.jackSeen != b.jackSeen || a.continuing != b.continuing) {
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

// --- Step 10: gameFinished / winner (rules §7/§8) -------------------------

// Controlled LOS fixture: N-walled board, Holmes@0/Watson@3/Toby@6 ->
// LOS = {0,1,2} (see test_appealForWitnesses).
static void fixtureLos(GameState &s) {
    fixture(s, 0);
    s.detectives[Holmes] = 0;
    s.detectives[Watson] = 3;
    s.detectives[Toby] = 6;
    s.tokenUp = 0;
    s.tokensUsed = 0xF;
}

static void test_winDetection() {
    GameState s;
    initGame(&s, 42);
    CHECK(!gameFinished(s));                 // fresh game: nobody won
    CHECK(s.jackSeen == 0 && s.continuing == 0);
    CHECK(sizeof(GameState) == 32);          // bits fit the 16-bit unit

    // Six hourglasses while suspects remain -> Mr. Jack (§7).
    GameState j;
    initGame(&j, 42);
    j.hourglasses = JACK_GOAL_HOURLASSES;
    CHECK(gameFinished(j));
    CHECK(winner(j) == MrJack);

    // One suspect, no hourglasses -> Investigator (§7), before turn 8.
    GameState g;
    initGame(&g, 42);
    for (uint8_t i = 1; i < TILE_COUNT; i++) g.board[i].suspectUp = 0;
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
    appealForWitnesses(&m, false);   // flips 0,1,2 -> slot 8 remains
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
    appealForWitnesses(&c, false);   // +1 hourglass, flips 0,1,2
    CHECK(c.hourglasses == 6);
    CHECK(c.turn == 2);
    CHECK(c.continuing == 1);
    CHECK(!gameFinished(c));         // §8: the game continues
    appealForWitnesses(&c, false);   // still unseen -> continuation holds
    CHECK(c.continuing == 1);
    CHECK(c.hourglasses == 7);
    CHECK(!gameFinished(c));
    appealForWitnesses(&c, true);    // seen later -> Investigator wins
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
    a.tokenUp = 0xF;                 // slot0 Alibi, slot1 MoveToby, ...
    a.tokensUsed = 0;
    CHECK(applyMove(&a, mv(ActionMoveToby, Toby, 1)));  // pick #0 Invest.
    CHECK(applyMove(&a, mv(ActionAlibi)));              // pick #1 MrJack
    CHECK(a.hourglasses == JACK_GOAL_HOURLASSES);
    for (uint8_t i = 0; i < TILE_COUNT; i++) {
        a.board[i].suspectUp = (i == 0 || i == 5);
    }
    appealForWitnesses(&a, true);    // visible: flips 5, leaves slot 0
    CHECK(a.continuing == 1);        // same-turn visibility ignored
    CHECK(!gameFinished(a));
    appealForWitnesses(&a, true);    // later visible appeal resolves it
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
    appealForWitnesses(&e, false);   // +1 hourglass, flips 0,1,2, turn 9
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
    appealForWitnesses(&v, true);    // flips 5, leaves slot 0, turn 9
    CHECK(v.turn == MAX_TURNS + 1);
    CHECK(v.jackSeen == 1);
    CHECK(gameFinished(v));
    CHECK(winner(v) == Investigator);

    // End of turn 8, one suspect, hourglasses < 6 -> Investigator (§7:
    // one suspect remains by the end of turn 8).
    GameState o;
    initGame(&o, 42);
    o.turn = MAX_TURNS;
    for (uint8_t i = 1; i < TILE_COUNT; i++) o.board[i].suspectUp = 0;
    o.tokenUp = 0;
    o.tokensUsed = 0xF;
    appealForWitnesses(&o, false);   // +1 hourglass (< 6), turn 9
    CHECK(gameFinished(o));
    CHECK(winner(o) == Investigator);

    // End of turn 8, nobody's goal met, Mr. Jack unseen -> he wins (§8).
    GameState n;
    fixtureLos(n);
    n.turn = MAX_TURNS;
    appealForWitnesses(&n, false);   // hourglasses 1, 6 suspects remain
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
        uint8_t turn = (uint8_t)(1 + parity);  // 1 = odd, 2 = even
        for (uint8_t pick = 0; pick < 4; pick++) {
            GameState s;
            initGame(&s, 42);
            s.turn = turn;
            s.tokenUp = 0b0001;  // slot 0 face B = Alibi (§5.3)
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
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, Holmes, 1)));  // A-side down
    CHECK(!isLegalMove(s, mv(ActionMoveWatson, Watson, 1)));  // A-side down
    CHECK(!isLegalMove(s, mv(ActionRotation, 0, 1)));         // A-side down
}

// §5.3 Rotation: two Rotation tokens, interchangeable slots, may not hit
// the same tile in one turn.
static void test_rotationPair() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0;  // slots 2 and 3 both show Rotation (A side)
    s.tokensUsed = 0;
    CHECK(applyMove(&s, mv(ActionRotation, 1, 1)));  // first token, slot 1
    CHECK(s.tokensUsed == 0b0100);  // slot 2 consumed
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
    o.tokenUp = 0b0100;  // slot 2 face B = Exchange, slot 3 face A = Rotation
    o.tokensUsed = 0;
    CHECK(isLegalMove(o, mv(ActionRotation, 0, 1)));
    CHECK(applyMove(&o, mv(ActionRotation, 0, 1)));
    CHECK(o.tokensUsed == 0b1000);  // slot 3 consumed
    CHECK(!isLegalMove(o, mv(ActionRotation, 1, 1)));
}

// §5.3 Joker: move ANY detective exactly one space clockwise, or (Mr. Jack
// only) pass. Steps of 2+ are illegal for the Joker (the 1-2 range belongs
// to the Holmes/Watson/Toby faces).
static void test_jokerExact() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0xF;  // slot 3 = Joker
    // Odd turn, pick #0 = Investigator: no pass, one space only.
    s.turn = 1;
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionJoker, Toby, 1)));
    CHECK(!isLegalMove(s, mv(ActionJoker, Toby, 2)));
    CHECK(!isLegalMove(s, mv(ActionJoker, Toby, 0)));  // pass: not his pick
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
    s.tokenUp = 0;  // slot 0 = MoveHolmes, slot 1 = MoveWatson
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionMoveHolmes, Holmes, 1)));
    CHECK(isLegalMove(s, mv(ActionMoveHolmes, Holmes, 2)));
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, Watson, 1)));  // wrong id
    CHECK(!isLegalMove(s, mv(ActionMoveHolmes, Toby, 2)));    // wrong id
    // Flip slot 1: MoveToby replaces MoveWatson on that token.
    s.tokenUp = 0b0010;
    CHECK(isLegalMove(s, mv(ActionMoveToby, Toby, 1)));
    CHECK(!isLegalMove(s, mv(ActionMoveWatson, Watson, 1)));  // face gone
}

// §5.3 Exchange: two DISTINCT on-board slots, in any order; orientation is
// carried by each tile (absolute wallDir), never swapped.
static void test_exchangeConstraints() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0b0100;  // slot 2 face B = Exchange
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionExchange, 0, 8)));
    CHECK(isLegalMove(s, mv(ActionExchange, 8, 0)));  // order irrelevant
    CHECK(!isLegalMove(s, mv(ActionExchange, 4, 4)));    // same slot
    CHECK(!isLegalMove(s, mv(ActionExchange, 0, 9)));    // off board
    CHECK(!isLegalMove(s, mv(ActionExchange, 12, 0)));   // off board
    Tile t0 = s.board[0], t8 = s.board[8];
    CHECK(applyMove(&s, mv(ActionExchange, 8, 0)));
    CHECK(s.board[0].suspect == t8.suspect &&
          s.board[0].wallDir == t8.wallDir);
    CHECK(s.board[8].suspect == t0.suspect &&
          s.board[8].wallDir == t0.wallDir);
    CHECK(s.tokensUsed == 0b0100);  // the Exchange slot was consumed
}

// §5.3 Alibi: no targets, and legality does not depend on the picker (both
// players may choose it; only the EFFECT differs — see test_pickOrder).
static void test_alibiTargets() {
    GameState s;
    initGame(&s, 42);
    s.tokenUp = 0b0001;  // slot 0 face B = Alibi
    s.tokensUsed = 0;
    CHECK(isLegalMove(s, mv(ActionAlibi)));
    CHECK(!isLegalMove(s, mv(ActionAlibi, 1, 0)));
    CHECK(!isLegalMove(s, mv(ActionAlibi, 0, 1)));
    s.turn = 2;  // even turn: still legal for either picker
    CHECK(isLegalMove(s, mv(ActionAlibi)));
}

int main() {
    test_isLegalMove();
    test_applyMove();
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
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}