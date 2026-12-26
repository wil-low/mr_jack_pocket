#include "core.h"

#include "progmem.h" // TOKEN_PAIRING, RING_SETUP (PROGMEM; host-safe)

// Single-active-game alibi order. initGame() shuffles it; AI search branches
// share it read-only and advance only their own deckPos.
uint8_t alibiDeck[DECK_SIZE];

// Pure game logic implementation (rules, move engine) — see doc/rules.md
// and doc/plan.md. The AI lives in ai.cpp. No Arduino dependencies;
// compiled into the sketch and the host-side tests.

// xorshift32 (Marsaglia): advances and returns the PRNG state. All shuffles
// and AI tie-breaks go through nextRandom so games are reproducible from
// the seed (design decision). Callers must keep the state non-zero —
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
    for (uint8_t i = 0; i < TILE_COUNT; i++)
        order[i] = i;
    for (uint8_t i = TILE_COUNT; i > 1; i--) {
        uint8_t j = nextRandom(state) % i;
        uint8_t t = order[i - 1];
        order[i - 1] = order[j];
        order[j] = t;
    }
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        state->board[s].suspect = order[s];
        state->board[s].wallDir = nextRandom(state) & 3; // random rotation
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
    // draw Mr Jack's card.
    // Its hourglasses do not count (rules §3); the rest stays as the draw
    // pile, deckPos one past the drawn card (rules §2.3).
    for (uint8_t i = 0; i < DECK_SIZE; i++)
        alibiDeck[i] = i;
    for (uint8_t i = DECK_SIZE; i > 1; i--) {
        uint8_t j = nextRandom(state) % i;
        uint8_t t = alibiDeck[i - 1];
        alibiDeck[i - 1] = alibiDeck[j];
        alibiDeck[j] = t;
    }
    state->jackIdentity = alibiDeck[0];
    state->deckPos = 1;

    state->hourglasses = 0; // initial card's hourglasses excluded (rules §3)
    state->hourglassesSeen = 0; // public turn-token part starts at zero
    state->turn = 1;            // Investigator starts odd turns (rules §5.1)

    // Throw turn 1's tokens (rules §5.1): each lands randomly on either side.
    uint8_t up = 0;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if (nextRandom(state) & 1)
            up |= (uint8_t)(1u << t);
    }
    state->tokenUp = up;

    // Per-turn bookkeeping starts empty.
    state->tokensUsed = 0;
    state->rotatedSlot = NO_ROTATED_SLOT;
    state->jackSeen = 0;
    state->continuing = 0;
}

// --- Plan step 5: street geometry helpers (pure functions) ---------------

// Open-side mask of the tile's currently face-up side. Every tile is a
// T-junction — a wall on the side wallDir faces, streets on the other
// three (rules §1) — except suspect #2's Empty side, which is a crossing
// open on all four sides (rules §1 note). Bit0..bit3 = N,E,S,W; 1 = open.
uint8_t tileStreetMask(const Tile &tile) {
    if (tile.suspect == CROSSING_SUSPECT && tile.suspectUp == 0) {
        return 0xF; // crossing: suspect #2, Empty side up
    }
    return (uint8_t)(0xFu ^ (1u << tile.wallDir));
}

// Rotate a 4-bit mask clockwise by turns (1..3; 0 is a no-op). Direction
// 0=N,1=E,2=S,3=W with bit0..bit3 matching, so one clockwise step is a
// one-bit left rotation with wraparound.
uint8_t rotateMask(uint8_t mask, uint8_t turns) {
    uint8_t t = turns & 3;
    if (t == 0)
        return mask & 0xF;
    return (uint8_t)(((mask << t) | (mask >> (4 - t))) & 0xF);
}

// Neighbour slot of `slot` in direction `dir` (0=N,1=E,2=S,3=W), or 0xFF
// when that side leaves the board.
static uint8_t neighbourSlot(uint8_t slot, uint8_t dir) {
    uint8_t row = slot / BOARD_SIZE;
    uint8_t col = slot % BOARD_SIZE;
    if (dir == 0 && row == 0)
        return 0xFF;
    if (dir == 2 && row + 1 >= BOARD_SIZE)
        return 0xFF;
    if (dir == 1 && col + 1 >= BOARD_SIZE)
        return 0xFF;
    if (dir == 3 && col == 0)
        return 0xFF;
    switch (dir) {
    case 0:
        return (uint8_t)(slot - BOARD_SIZE);
    case 2:
        return (uint8_t)(slot + BOARD_SIZE);
    case 1:
        return (uint8_t)(slot + 1);
    default:
        return (uint8_t)(slot - 1);
    }
}

// Edge between two orthogonally adjacent slots is open iff BOTH tiles show
// an opening on the facing sides — a street continues only while both sides
// agree (rules §6). Out-of-range slots or non-adjacent slots -> closed.
// Edge between two orthogonally adjacent slots is open iff BOTH tiles show
// an opening on the facing sides — a street continues only while both sides
// agree (rules §6). dir is the direction from slotA to slotB; the caller
// guarantees adjacency and in-range slots.
static inline bool edgeOpenDir(const GameState &state, uint8_t slotA,
                               uint8_t slotB, uint8_t dir) {
    uint8_t maskA = tileStreetMask(state.board[slotA]);
    uint8_t maskB = tileStreetMask(state.board[slotB]);
    uint8_t bitAB = (uint8_t)(1u << dir);
    uint8_t bitBA = (uint8_t)(1u << (dir ^ 2)); // opposite side
    return (maskA & bitAB) != 0 && (maskB & bitBA) != 0;
}

// Edge between two orthogonally adjacent slots is open iff BOTH tiles show
// an opening on the facing sides — a street continues only while both sides
// agree (rules §6). Out-of-range slots or non-adjacent slots -> closed.
bool edgeOpen(const GameState &state, uint8_t slotA, uint8_t slotB) {
    if (slotA >= TILE_COUNT || slotB >= TILE_COUNT)
        return false;
    // Direction A->B by 3x3 grid arithmetic instead of probing the four
    // sides with neighbourSlot (the board geometry is fixed; see the
    // neighbourSlot mapping: dir 0=N up a row, 2=S down, 1=E +1 col,
    // 3=W -1 col). Non-adjacent (incl. diagonal) -> false, as before.
    uint8_t rowA = slotA / BOARD_SIZE, colA = slotA % BOARD_SIZE;
    uint8_t rowB = slotB / BOARD_SIZE, colB = slotB % BOARD_SIZE;
    uint8_t dir;
    if (colA != colB) {
        if (rowA != rowB)
            return false; // diagonal: not adjacent
        dir = (colA + 1 == colB) ? 1 : ((colB + 1 == colA) ? 3 : 0xFF);
        if (dir == 0xFF)
            return false; // same row, >1 column apart
    } else {
        if (rowA + 1 == rowB)
            dir = 2;
        else if (rowB + 1 == rowA)
            dir = 0;
        else
            return false; // same slot or >1 row apart
    }
    return edgeOpenDir(state, slotA, slotB, dir);
}

// Write the orthogonal neighbours of `slot` into out[] (order N,E,S,W,
// skipping sides that leave the board); return how many were written.
uint8_t neighbours(uint8_t slot, uint8_t *out) {
    uint8_t count = 0;
    for (uint8_t d = 0; d < 4; d++) {
        uint8_t n = neighbourSlot(slot, d);
        if (n != 0xFF)
            out[count++] = n;
    }
    return count;
}

// A wall (building) faces direction `dir` of this slot's tile iff the
// tile's open-side mask has no opening there.
bool isWall(const GameState &state, uint8_t slot, uint8_t dir) {
    if (slot >= TILE_COUNT || dir >= 4)
        return false;
    return (tileStreetMask(state.board[slot]) & (uint8_t)(1u << dir)) == 0;
}

// --- Plan step 6: move legality (rules §5.1–§5.3) --------------------------

// The face currently up on token slot `slot` (0..3): tokenUp's bit picks
// side A or B of the fixed TOKEN_PAIRING (progmem.h). Tokens are thrown
// (odd turns) / flipped (even turns), NOT parity-derived. Shared with
// ai.cpp (declared in core.h).
uint8_t tokenFace(uint8_t tokenUp, uint8_t slot) {
    return pgm_read_byte(&TOKEN_PAIRING[2 * slot + ((tokenUp >> slot) & 1)]);
}

// Number of consumed token bits in the tokensUsed mask.
static uint8_t tokensUsedCount(uint16_t used) {
    uint8_t n = 0;
    for (uint8_t i = 0; i < TOKEN_COUNT; i++) {
        if ((used >> i) & 1u)
            n++;
    }
    return n;
}

// Which player performs pick #n of the current turn, where n is the number
// of picks already made (rules §5.1/§5.2): the starter picks first, the
// other player picks the next two (order free), the starter takes the last.
// Odd turns start with the Investigator, even turns with Mr Jack.
// Exposed (plan step 19) so the UI input flow and the AI driver share the
// core's pick order instead of reimplementing it.
Player currentPicker(const GameState &state) {
    Player starter = (state.turn & 1) ? Investigator : MrJack;
    uint8_t pick = tokensUsedCount(state.tokensUsed);
    if (pick == 1 || pick == 2)
        return (Player)(starter ^ 1);
    return starter;
}

// --- Move encoding: canonical 1-byte IDs (layout in core.h) ----------------

uint8_t mjpMoveEncode(uint8_t action, uint8_t a, uint8_t b) {
    switch (action) {
    case ActionMoveHolmes:
    case ActionMoveWatson:
    case ActionMoveToby:
        // a must be this action's detective; b = steps 1..2.
        if (a != (uint8_t)(action - ActionMoveHolmes))
            return MJP_MOVE_INVALID;
        if (b < 1 || b > 2)
            return MJP_MOVE_INVALID;
        return (uint8_t)((action - ActionMoveHolmes) * 2 + (b - 1));
    case ActionJoker:
        if (a >= DETECTIVE_COUNT)
            return MJP_MOVE_INVALID;
        if (b == 0)
            return 9; // pass — one canonical ID
        if (b == 1)
            return (uint8_t)(6 + a); // one clockwise space
        return MJP_MOVE_INVALID;
    case ActionRotation:
        if (a >= TILE_COUNT || b < 1 || b > 3)
            return MJP_MOVE_INVALID;
        return (uint8_t)(10 + a * 3 + (b - 1));
    case ActionExchange: {
        if (a >= TILE_COUNT || b >= TILE_COUNT || a == b)
            return MJP_MOVE_INVALID;
        if (a > b) { // unordered pair — canonicalize a < b
            uint8_t t = a;
            a = b;
            b = t;
        }
        // Index of (a, b) among a < b pairs: first element x has
        // (8 - x) partners; earlier firsts' blocks come first.
        uint8_t p = (uint8_t)(8 * a - (a * (a - 1)) / 2 + (b - a - 1));
        return (uint8_t)(37 + p);
    }
    case ActionAlibi:
        if (a != 0 || b != 0)
            return MJP_MOVE_INVALID;
        return 73;
    default:
        return MJP_MOVE_INVALID;
    }
}

#ifdef MJP_MOVE_ARITH
// Arithmetic decoder — ARITH=1 fallback build (the progmem table below is
// the default; device A/B measured the table a bit faster, see
// doc/architecture.md / progress.txt).
static void moveDecodeArith(uint8_t move, uint8_t *action, uint8_t *a,
                            uint8_t *b) {
    *a = 0;
    *b = 0;
    if (move >= MJP_MOVE_COUNT) { // invalid marker or corruption
        *action = ActionNone;
        return;
    }
    if (move < 6) { // MoveX
        *action = (uint8_t)(ActionMoveHolmes + move / 2);
        *a = (uint8_t)(move / 2);
        *b = (uint8_t)(move % 2 + 1);
        return;
    }
    if (move < 10) { // Joker
        *action = ActionJoker;
        if (move == 9)
            return; // pass
        *a = (uint8_t)(move - 6);
        *b = 1;
        return;
    }
    if (move < 37) { // Rotation
        uint8_t r = (uint8_t)(move - 10);
        *action = ActionRotation;
        *a = (uint8_t)(r / 3);
        *b = (uint8_t)(r % 3 + 1);
        return;
    }
    if (move <= 72) { // Exchange
        *action = ActionExchange;
        uint8_t p = (uint8_t)(move - 37);
        uint8_t x = 0;
        while (p >= (uint8_t)(8 - x)) { // skip earlier firsts' blocks
            p = (uint8_t)(p - (8 - x));
            x++;
        }
        *a = x;
        *b = (uint8_t)(x + 1 + p);
        return;
    }
    *action = ActionAlibi; // move == 73
}
#else
// Table decoder (default build; ARITH=1 selects the arithmetic fallback):
// one (action, targetA, targetB) triple per canonical ID, unpacked —
// 74 × 3 B = 222 B of flash, zero RAM. Decode is three pgm_read_byte + a
// bounds check: no division, no modulo, no pair-index loop. The rows must
// stay in sync with the ID layout in core.h; the host suite verifies every
// shape round-trips (encode -> id -> decode) and that the mapping is
// bijective over 0..73.
static const uint8_t MOVE_TABLE[MJP_MOVE_COUNT][3] PROGMEM = {
    // 0..5 — MoveX: detective, steps 1..2
    {ActionMoveHolmes, 0, 1}, // 0
    {ActionMoveHolmes, 0, 2}, // 1
    {ActionMoveWatson, 1, 1}, // 2
    {ActionMoveWatson, 1, 2}, // 3
    {ActionMoveToby, 2, 1},   // 4
    {ActionMoveToby, 2, 2},   // 5
    // 6..9 — Joker: three one-space moves, then the pass
    {ActionJoker, 0, 1}, // 6
    {ActionJoker, 1, 1}, // 7
    {ActionJoker, 2, 1}, // 8
    {ActionJoker, 0, 0}, // 9 — pass, canonical targetA = 0
    // 10..36 — Rotation: tile * 3 + (turns - 1)
    {ActionRotation, 0, 1}, // 10
    {ActionRotation, 0, 2}, // 11
    {ActionRotation, 0, 3}, // 12
    {ActionRotation, 1, 1}, // 13
    {ActionRotation, 1, 2}, // 14
    {ActionRotation, 1, 3}, // 15
    {ActionRotation, 2, 1}, // 16
    {ActionRotation, 2, 2}, // 17
    {ActionRotation, 2, 3}, // 18
    {ActionRotation, 3, 1}, // 19
    {ActionRotation, 3, 2}, // 20
    {ActionRotation, 3, 3}, // 21
    {ActionRotation, 4, 1}, // 22
    {ActionRotation, 4, 2}, // 23
    {ActionRotation, 4, 3}, // 24
    {ActionRotation, 5, 1}, // 25
    {ActionRotation, 5, 2}, // 26
    {ActionRotation, 5, 3}, // 27
    {ActionRotation, 6, 1}, // 28
    {ActionRotation, 6, 2}, // 29
    {ActionRotation, 6, 3}, // 30
    {ActionRotation, 7, 1}, // 31
    {ActionRotation, 7, 2}, // 32
    {ActionRotation, 7, 3}, // 33
    {ActionRotation, 8, 1}, // 34
    {ActionRotation, 8, 2}, // 35
    {ActionRotation, 8, 3}, // 36
    // 37..72 — Exchange: unordered tile pair (a < b)
    {ActionExchange, 0, 1}, // 37
    {ActionExchange, 0, 2}, // 38
    {ActionExchange, 0, 3}, // 39
    {ActionExchange, 0, 4}, // 40
    {ActionExchange, 0, 5}, // 41
    {ActionExchange, 0, 6}, // 42
    {ActionExchange, 0, 7}, // 43
    {ActionExchange, 0, 8}, // 44
    {ActionExchange, 1, 2}, // 45
    {ActionExchange, 1, 3}, // 46
    {ActionExchange, 1, 4}, // 47
    {ActionExchange, 1, 5}, // 48
    {ActionExchange, 1, 6}, // 49
    {ActionExchange, 1, 7}, // 50
    {ActionExchange, 1, 8}, // 51
    {ActionExchange, 2, 3}, // 52
    {ActionExchange, 2, 4}, // 53
    {ActionExchange, 2, 5}, // 54
    {ActionExchange, 2, 6}, // 55
    {ActionExchange, 2, 7}, // 56
    {ActionExchange, 2, 8}, // 57
    {ActionExchange, 3, 4}, // 58
    {ActionExchange, 3, 5}, // 59
    {ActionExchange, 3, 6}, // 60
    {ActionExchange, 3, 7}, // 61
    {ActionExchange, 3, 8}, // 62
    {ActionExchange, 4, 5}, // 63
    {ActionExchange, 4, 6}, // 64
    {ActionExchange, 4, 7}, // 65
    {ActionExchange, 4, 8}, // 66
    {ActionExchange, 5, 6}, // 67
    {ActionExchange, 5, 7}, // 68
    {ActionExchange, 5, 8}, // 69
    {ActionExchange, 6, 7}, // 70
    {ActionExchange, 6, 8}, // 71
    {ActionExchange, 7, 8}, // 72
    // 73 — Alibi
    {ActionAlibi, 0, 0}, // 73
};
#endif

void mjpMoveDecode(Move move, uint8_t *action, uint8_t *a, uint8_t *b) {
#ifdef MJP_MOVE_ARITH
    moveDecodeArith(move, action, a, b);
#else
    if (move >= MJP_MOVE_COUNT) { // invalid marker or corruption
        *action = ActionNone;
        *a = 0;
        *b = 0;
        return;
    }
    *action = pgm_read_byte(&MOVE_TABLE[move][0]);
    *a = pgm_read_byte(&MOVE_TABLE[move][1]);
    *b = pgm_read_byte(&MOVE_TABLE[move][2]);
#endif
}

// Legality of a single action within the current turn. The action must be
// the up-face of an UNCONSUMED token slot (with all 4 consumed the turn is
// over and nothing is legal), and the state-dependent parts must hold: the
// Joker pass is Mr Jack's alone, and a tile may not be rotated twice in one
// turn. Field validity (steps 1–2, turns 1–3, distinct tiles, matching
// detective) is structural in the canonical ID space — mjpMoveEncode
// rejects anything else — so it is not re-checked here.
// See core.h for the ID layout. Who may act when is encoded via
// currentPicker: the Joker pass is Mr Jack's alone (rules §5.3).
//
// Shared body for isLegalMove and applyMove: the caller decodes the move
// once, so a legality check followed by an apply doesn't decode twice. On
// success, *slotOut (if non-null) receives the first free token slot whose
// up-face matches the action — the slot applyMove must consume.
static bool isLegalMoveDecoded(const GameState &state, uint8_t action,
                               uint8_t targetA, uint8_t targetB,
                               uint8_t *slotOut) {
    // The action must match some unconsumed token's up-face. Two Rotation
    // slots are interchangeable — either suffices here; the same-tile
    // prohibition is enforced per-move via rotatedSlot below.
    uint8_t slot = 0xFF;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if ((state.tokensUsed >> t) & 1u)
            continue;
        if (tokenFace(state.tokenUp, t) == action) {
            slot = t;
            break;
        }
    }
    if (slot == 0xFF)
        return false;

    switch (action) {
    case ActionJoker:
        // Pass: only Mr Jack may leave the tokens in place. The
        // move/pass shape itself is canonical (exactly one space).
        if (targetB == 0 && currentPicker(state) != MrJack)
            return false;
        break;
    case ActionRotation:
        // Not already rotated this turn (the two Rotation tokens may
        // not share a tile — rules §5.3).
        if (state.rotatedSlot == targetA)
            return false;
        break;
    default:
        // MoveX / Exchange / Alibi: shape canonical, nothing
        // state-dependent left to check.
        break;
    }
    if (slotOut)
        *slotOut = slot;
    return true;
}

bool isLegalMove(const GameState &state, const Move &move) {
    if (move >= MJP_MOVE_COUNT)
        return false; // not a canonical shape
    uint8_t action, targetA, targetB;
    mjpMoveDecode(move, &action, &targetA, &targetB);
    return isLegalMoveDecoded(state, action, targetA, targetB, nullptr);
}

// --- Plan step 7: apply a legal action (rules §5) ---------------------------

// Apply `move` to the live state. Validates via isLegalMove first; on
// failure the state is untouched. On success the matching token slot is
// marked consumed and the board/detectives/hourglasses mutated per action.
// `turn` is never advanced here — the appeal for witnesses (step 9) ends the
// turn, even once all 4 tokens are consumed.
bool applyMove(GameState *state, const Move &move) {
    if (move >= MJP_MOVE_COUNT)
        return false; // not a canonical shape
    uint8_t action, targetA, targetB;
    mjpMoveDecode(move, &action, &targetA, &targetB);

    // Legality check and the token-slot scan in one pass: isLegalMove
    // guarantees a free matching slot exists (the two Rotation slots are
    // interchangeable, so the first free match is used).
    uint8_t slot;
    if (!isLegalMoveDecoded(*state, action, targetA, targetB, &slot))
        return false;

    switch (action) {
    case ActionMoveHolmes:
    case ActionMoveWatson:
    case ActionMoveToby:
        // Move detective targetA by targetB clockwise ring steps.
        state->detectives[targetA] =
            (uint8_t)((state->detectives[targetA] + targetB) % RING_POSITIONS);
        break;
    case ActionJoker: {
        // Mr Jack may pass (targetB = 0) — leaving the tokens in place
        // consumes the token without moving anyone (rules §5.3).
        if (targetB != 0) {
            state->detectives[targetA] =
                (uint8_t)((state->detectives[targetA] + targetB) %
                          RING_POSITIONS);
        }
        break;
    }
    case ActionRotation:
        // Rotate the tile clockwise; wallDir is the absolute wall
        // orientation, so rotation is plain addition mod 4. Mark the
        // slot rotated so the second Rotation token can't reuse it
        // (rules §5.3).
        state->board[targetA].wallDir =
            (uint8_t)((state->board[targetA].wallDir + targetB) & 3);
        if (state->rotatedSlot == NO_ROTATED_SLOT)
            state->rotatedSlot = targetA;
        break;
    case ActionExchange:
        // Swap the two tiles whole — wallDir is absolute, so each
        // tile keeps its own orientation (rules §5.3, step-1 revision).
        {
            Tile tmp = state->board[targetA];
            state->board[targetA] = state->board[targetB];
            state->board[targetB] = tmp;
            if (state->rotatedSlot == targetA)
                state->rotatedSlot = targetB;
            else if (state->rotatedSlot == targetB)
                state->rotatedSlot = targetA;
        }
        break;
    case ActionAlibi: {
        // Draw the next card of the pile. The pile holds exactly the 8
        // cards the 8 turns can draw (Alibi appears on at most one token
        // per turn), so it can never run out mid-game; the guard is
        // defensive only.
        if (state->deckPos >= DECK_SIZE)
            break;
        uint8_t card = alibiDeck[state->deckPos];
        state->deckPos++;
        if (currentPicker(*state) == Investigator) {
            // Flip the drawn suspect's tile to its Empty side if it is
            // still face-up (rules §5.3). Flip = identity: wallDir stays.
            for (uint8_t s = 0; s < TILE_COUNT; s++) {
                if (state->board[s].suspect == card &&
                    state->board[s].suspectUp != 0) {
                    state->board[s].suspectUp = 0;
                    break;
                }
            }
        } else {
            // Mr Jack: mentally add the card's hourglasses (§5.3).
            state->hourglasses += pgm_read_byte(&ALIBI_HOURLASSES[card]);
        }
        break;
    }
    default:
        // Unreachable — isLegalMove already rejected it.
        return false;
    }

    state->tokensUsed |= (uint16_t)(1u << slot);
    return true;
}

// --- Plan step 8: line-of-sight (rules §6, computed on demand) ------------

// Ring position of a detective -> the board slot it looks at and the
// inward direction (0=N,1=E,2=S,3=W). Derived from the fixed ring layout
// (progmem.h RING_SETUP diagram) — no facing data is stored:
//   pos 0..2: above the top row, look S at slot pos
//   pos 3..5: right of the rows, look W at slot 2, 5, 8
//   pos 6..8: below the bottom row, look N at slot 8, 7, 6
//   pos 9..11: left of the rows, look E at slot 6, 3, 0
static void ringLook(uint8_t pos, uint8_t *slot, uint8_t *dir) {
    if (pos < 3) {
        *slot = pos;
        *dir = 2; // S — top row
    } else if (pos < 6) {
        *slot = (uint8_t)(2 + 3 * (pos - 3));
        *dir = 3; // W — right col
    } else if (pos < 9) {
        *slot = (uint8_t)(8 - (pos - 6));
        *dir = 0; // N — bottom row
    } else {
        *slot = (uint8_t)(6 - 3 * (pos - 9));
        *dir = 1; // E — left col
    }
}

// 9-bit mask of the board slots detective d currently looks at (rules
// §6). He sees the adjacent area when the side FACING him is open (a wall
// there blocks everything), then the street continues to the next areas
// while both tiles' masks agree on the facing edges (a street only
// continues while it keeps going in the same direction) — up to three
// areas per detective.
static uint16_t detectiveLos(const GameState &state, uint8_t d) {
    uint8_t slot, dir;
    ringLook(state.detectives[d], &slot, &dir);
    // First area: seen only if the tile's inward side — the side FACING
    // the detective (dir ^ 2), not the side he looks towards — is open;
    // a wall facing him blocks everything (rules §6). SLOT_BIT lookups
    // instead of `1u << x`: AVR has no barrel shifter — a variable shift
    // compiles to a loop of adds (see progmem.h).
    uint8_t bit = (uint8_t)pgm_read_word(&SLOT_BIT[dir ^ 2]);
    if ((tileStreetMask(state.board[slot]) & bit) == 0)
        return 0;
    uint16_t mask = pgm_read_word(&SLOT_BIT[slot]);
    // Up to two more areas: the street continues only while the facing
    // edge between consecutive tiles is open on both sides.
    for (uint8_t step = 0; step < 2; step++) {
        uint8_t next = neighbourSlot(slot, dir);
        if (next == 0xFF)
            break; // board edge
        if (!edgeOpenDir(state, slot, next, dir))
            break; // wall ahead
        slot = next;
        mask |= pgm_read_word(&SLOT_BIT[slot]);
    }
    return mask;
}

// 9-bit mask of the board slots currently in some detective's line of
// sight — the union of the per-detective walks (rules §6).
uint16_t visibleSuspects(const GameState &state) {
    uint16_t mask = 0;
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        mask |= detectiveLos(state, d);
    }
    return mask;
}

// True iff Mr Jack's tile is in the current line of sight: map his alibi
// card to its board slot and test that bit in visibleSuspects(). The tile
// is always on the board — flipping a tile never removes its suspect id.
bool isJackVisible(const GameState &state) {
    uint16_t mask = visibleSuspects(state);
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspect == state.jackIdentity) {
            return (mask & (uint16_t)(1u << s)) != 0;
        }
    }
    return false; // unreachable: jackIdentity is always on the board
}

// --- Plan step 9: Appeal for Witnesses (rules §6) ---------------------------

// Number of suspects still face-up on the board (shared by steps 9/10).
// Flips only ever remove suspects — the appeal flips tiles per Mr Jack's
// claim, the Investigator's Alibi draw flips the drawn suspect — and a
// truthful appeal never flips Mr Jack's own tile, so the count only
// decreases and stays >= 1 in honest play; <= 1 is the Investigator's
// goal (rules §7), with 0 reachable only via a lying claim. Shared with
// ai.cpp (declared in core.h).
uint8_t countUpSuspects(const GameState &state) {
    uint8_t n = 0;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspectUp != 0)
            n++;
    }
    return n;
}

// Mr Jack's visibility claim drives which face-up tiles cannot be him
// and get flipped to the Empty side; flip = identity keeps wallDir, and
// suspect #2's Empty side becomes a crossing as a consequence (rules §1).
// Then the turn token is awarded, the per-turn bookkeeping resets and the
// turn advances, with the new turn's tokens thrown (odd) or flipped
// (even) per rules §5.1/§5.2. Game-over detection is step 10.
void appealForWitnesses(GameState *state, bool jackVisible, bool searchOnly) {
    uint16_t los = visibleSuspects(*state);
    uint8_t n = 0; // face-up suspects remaining after this appeal
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        bool inLos = (los & (uint16_t)(1u << s)) != 0;
        // Visible claim: tiles outside the LOS cannot be Mr Jack.
        // Not-visible claim: the tiles he WAS seen in cannot be him.
        bool flip = jackVisible ? !inLos : inLos;
        if (state->board[s].suspectUp != 0) {
            if (flip)
                state->board[s].suspectUp = 0;
            else
                n++; // count once while flipping, not with a second scan
        }
    }

    // Turn token (rules §6): not visible -> Mr Jack takes it, worth
    // TURN_TOKEN_HOURLASSES hourglasses. Visible -> the Investigator
    // deprives him of it; no state change (no Investigator token count).
    if (!jackVisible) {
        state->hourglasses += TURN_TOKEN_HOURLASSES;
        // Mirror the turn-token part into the public count (rules §6:
        // the token is placed in front of him hourglass side up).
        state->hourglassesSeen += TURN_TOKEN_HOURLASSES;
    }

    // Per-turn bookkeeping resets, turn advances (rules §4).
    state->tokensUsed = 0;
    state->rotatedSlot = NO_ROTATED_SLOT;
    state->turn++;

    // Start of the new turn (rules §5.1/§5.2): odd turns the Investigator
    // throws the tokens (random side per token), even turns Mr Jack flips
    // them all over. initGame already threw turn 1's tokens.
    if (state->turn & 1) {
        if (!searchOnly) {
            uint8_t up = 0;
            for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
                if (nextRandom(state) & 1)
                    up |= (uint8_t)(1u << t);
            }
            state->tokenUp = up;
        }
    } else {
        state->tokenUp = (uint8_t)(state->tokenUp ^ 0xFu);
    }

    // Win-detection bookkeeping (plan step 10, rules §8): remember the
    // visibility claim of THIS appeal. Both goals completed before turn 8
    // -> enter §8 continuation mode (`continuing`): the game goes on
    // until a LATER appeal has Mr Jack visible (then the bit clears and
    // the Investigator has won) or turn 8 ends. The completing appeal's
    // own visibility does not count ("a subsequent turn", rules §8).
    state->jackSeen = jackVisible ? 1 : 0;
    bool bothGoals = state->hourglasses >= JACK_GOAL_HOURLASSES &&
                     n <= 1;
    if (state->turn <= MAX_TURNS && bothGoals) {
        if (state->continuing) {
            if (jackVisible)
                state->continuing = 0; // resolved: he won
            // else: the continuation holds until a later visible appeal
        } else {
            state->continuing = 1;
        }
    }
}

// --- Plan step 10: win detection (rules §7/§8) -----------------------------

// Game over? Evaluated after the appeal for witnesses (rules §7: the game
// ends when, AFTER an appeal, a goal is reached) — though the functions
// are total and answer sensibly mid-turn too. Either goal ends the game
// immediately (§3), EXCEPT the §8 special case: both goals in the same
// turn before turn 8 keeps the game going (the `continuing` bit, set by
// appealForWitnesses) until a later appeal sees Mr Jack or turn 8 ends.
bool gameFinishedWithCount(const GameState &state, uint8_t n) {
    if (state.turn > MAX_TURNS)
        return true; // turn 8 is over
    bool h6 = state.hourglasses >= JACK_GOAL_HOURLASSES;
    bool s1 = n <= 1;
    if (s1 && h6)
        return !state.continuing; // §8: pending? then not over
    return s1 || h6;
}

bool gameFinished(const GameState &state) {
    return gameFinishedWithCount(state, countUpSuspects(state));
}

// The winner, meaningful once gameFinished() is true (rules §7/§8):
// - one suspect remaining, Mr Jack short of hourglasses -> Investigator
//   (his goal, reached before or at the end of turn 8);
// - six hourglasses without the one-suspect goal -> Mr Jack;
// - both goals at the end of turn 8 -> the visibility of the final appeal
//   decides (jackSeen): seen -> Investigator, unseen -> Mr Jack (§8);
// - Mr Jack unseen until the end of turn 8 -> Mr Jack wins (§8).
Player winnerWithCount(const GameState &state, uint8_t n) {
    bool s1 = n <= 1;
    if (state.turn > MAX_TURNS) {
        if (s1) {
            // One suspect left at the end: with six hourglasses too, both
            // goals were met at the end of turn 8 -> visibility decides;
            // without them the Investigator's goal alone won.
            bool h6 = state.hourglasses >= JACK_GOAL_HOURLASSES;
            return (h6 && !state.jackSeen) ? MrJack : Investigator;
        }
        return MrJack; // six hourglasses, or unseen until the end (§8)
    }
    // Ended before turn 8: either the one-suspect goal (plain win, or the
    // §8 continuation resolved by a later visible appeal) or the six
    // hourglasses.
    if (s1)
        return Investigator;
    return MrJack;
}

Player winner(const GameState &state) {
    return winnerWithCount(state, countUpSuspects(state));
}

#ifdef MJP_EVAL_TESTS
// Test-only geometry hook (tests/run.sh defines MJP_EVAL_TESTS; the
// sketch never does): exposes ringLook so the host test can assert the
// RING_LOOK_SLOT/RING_LOOK_DIR progmem tables stay in sync. The
// evaluation test hooks live in ai.cpp/ai.h.
void mjpTestRingLook(uint8_t pos, uint8_t *slot, uint8_t *dir) {
    ringLook(pos, slot, dir);
}
#endif // MJP_EVAL_TESTS
