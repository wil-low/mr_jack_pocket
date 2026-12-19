#include "core.h"

#include "progmem.h"  // TOKEN_PAIRING, RING_SETUP (PROGMEM; host-safe)

// Pure game logic implementation (rules, move engine, AI) — see doc/rules.md
// and doc/plan.md. No Arduino dependencies; compiled into the sketch and the
// host-side tests.

// xorshift32 (Marsaglia): advances and returns the PRNG state. All shuffles
// and future AI tie-breaks go through nextRandom so games are reproducible
// from the seed (design decision). Callers must keep the state non-zero —
// xorshift32 stalls at 0 (initGame normalises the seed, plan step 4).
#ifdef MJP_SP_PROBE
// TEMP stack-headroom probe (AVR only): lowest SP seen inside the AI
// recursion, minus the end of .data/.bss. 0 = the stack reached the globals.
#include <avr/io.h>
extern char __heap_start;
extern "C" {
#endif
uint16_t g_mjpMinHeadroom = 0xFFFF;
#ifdef MJP_SP_PROBE
void mjpProbeSp() {
    uint16_t hr = (uint16_t)SP - (uint16_t)&__heap_start;
    if (hr < g_mjpMinHeadroom) g_mjpMinHeadroom = hr;
}
}
#endif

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
    // draw Mr Jack's card.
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

    state->hourglasses = 0;      // initial card's hourglasses excluded (rules §3)
    state->hourglassesSeen = 0;  // public turn-token part starts at zero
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
        return 0xF;  // crossing: suspect #2, Empty side up
    }
    return (uint8_t)(0xFu ^ (1u << tile.wallDir));
}

// Rotate a 4-bit mask clockwise by turns (1..3; 0 is a no-op). Direction
// 0=N,1=E,2=S,3=W with bit0..bit3 matching, so one clockwise step is a
// one-bit left rotation with wraparound.
uint8_t rotateMask(uint8_t mask, uint8_t turns) {
    uint8_t t = turns & 3;
    if (t == 0) return mask & 0xF;
    return (uint8_t)(((mask << t) | (mask >> (4 - t))) & 0xF);
}

// Neighbour slot of `slot` in direction `dir` (0=N,1=E,2=S,3=W), or 0xFF
// when that side leaves the board.
static uint8_t neighbourSlot(uint8_t slot, uint8_t dir) {
    uint8_t row = slot / BOARD_SIZE;
    uint8_t col = slot % BOARD_SIZE;
    if (dir == 0 && row == 0) return 0xFF;
    if (dir == 2 && row + 1 >= BOARD_SIZE) return 0xFF;
    if (dir == 1 && col + 1 >= BOARD_SIZE) return 0xFF;
    if (dir == 3 && col == 0) return 0xFF;
    switch (dir) {
        case 0: return (uint8_t)(slot - BOARD_SIZE);
        case 2: return (uint8_t)(slot + BOARD_SIZE);
        case 1: return (uint8_t)(slot + 1);
        default: return (uint8_t)(slot - 1);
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
    uint8_t bitBA = (uint8_t)(1u << (dir ^ 2));  // opposite side
    return (maskA & bitAB) != 0 && (maskB & bitBA) != 0;
}

// Edge between two orthogonally adjacent slots is open iff BOTH tiles show
// an opening on the facing sides — a street continues only while both sides
// agree (rules §6). Out-of-range slots or non-adjacent slots -> closed.
bool edgeOpen(const GameState &state, uint8_t slotA, uint8_t slotB) {
    if (slotA >= TILE_COUNT || slotB >= TILE_COUNT) return false;
    // Direction A->B by 3x3 grid arithmetic instead of probing the four
    // sides with neighbourSlot (the board geometry is fixed; see the
    // neighbourSlot mapping: dir 0=N up a row, 2=S down, 1=E +1 col,
    // 3=W -1 col). Non-adjacent (incl. diagonal) -> false, as before.
    uint8_t rowA = slotA / BOARD_SIZE, colA = slotA % BOARD_SIZE;
    uint8_t rowB = slotB / BOARD_SIZE, colB = slotB % BOARD_SIZE;
    uint8_t dir;
    if (colA != colB) {
        if (rowA != rowB) return false;  // diagonal: not adjacent
        dir = (colA + 1 == colB) ? 1 : ((colB + 1 == colA) ? 3 : 0xFF);
        if (dir == 0xFF) return false;   // same row, >1 column apart
    } else {
        if (rowA + 1 == rowB) dir = 2;
        else if (rowB + 1 == rowA) dir = 0;
        else return false;  // same slot or >1 row apart
    }
    return edgeOpenDir(state, slotA, slotB, dir);
}

// Write the orthogonal neighbours of `slot` into out[] (order N,E,S,W,
// skipping sides that leave the board); return how many were written.
uint8_t neighbours(uint8_t slot, uint8_t *out) {
    uint8_t count = 0;
    for (uint8_t d = 0; d < 4; d++) {
        uint8_t n = neighbourSlot(slot, d);
        if (n != 0xFF) out[count++] = n;
    }
    return count;
}

// A wall (building) faces direction `dir` of this slot's tile iff the
// tile's open-side mask has no opening there.
bool isWall(const GameState &state, uint8_t slot, uint8_t dir) {
    if (slot >= TILE_COUNT || dir >= 4) return false;
    return (tileStreetMask(state.board[slot]) & (uint8_t)(1u << dir)) == 0;
}

// --- Plan step 6: move legality (rules §5.1–§5.3) --------------------------

// The face currently up on token slot `slot` (0..3): tokenUp's bit picks
// side A or B of the fixed TOKEN_PAIRING (progmem.h). Tokens are thrown
// (odd turns) / flipped (even turns), NOT parity-derived.
static uint8_t tokenFace(uint8_t tokenUp, uint8_t slot) {
    return pgm_read_byte(&TOKEN_PAIRING[2 * slot + ((tokenUp >> slot) & 1)]);
}

// Number of consumed token bits in the tokensUsed mask.
static uint8_t tokensUsedCount(uint16_t used) {
    uint8_t n = 0;
    for (uint8_t i = 0; i < TOKEN_COUNT; i++) {
        if ((used >> i) & 1u) n++;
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
    if (pick == 1 || pick == 2) return (Player)(starter ^ 1);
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
            if (b < 1 || b > 2) return MJP_MOVE_INVALID;
            return (uint8_t)((action - ActionMoveHolmes) * 2 + (b - 1));
        case ActionJoker:
            if (a >= DETECTIVE_COUNT) return MJP_MOVE_INVALID;
            if (b == 0) return 9;                // pass — one canonical ID
            if (b == 1) return (uint8_t)(6 + a); // one clockwise space
            return MJP_MOVE_INVALID;
        case ActionRotation:
            if (a >= TILE_COUNT || b < 1 || b > 3) return MJP_MOVE_INVALID;
            return (uint8_t)(10 + a * 3 + (b - 1));
        case ActionExchange: {
            if (a >= TILE_COUNT || b >= TILE_COUNT || a == b)
                return MJP_MOVE_INVALID;
            if (a > b) {  // unordered pair — canonicalize a < b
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
            if (a != 0 || b != 0) return MJP_MOVE_INVALID;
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
    if (move >= MJP_MOVE_COUNT) {  // invalid marker or corruption
        *action = ActionNone;
        return;
    }
    if (move < 6) {  // MoveX
        *action = (uint8_t)(ActionMoveHolmes + move / 2);
        *a = (uint8_t)(move / 2);
        *b = (uint8_t)(move % 2 + 1);
        return;
    }
    if (move < 10) {  // Joker
        *action = ActionJoker;
        if (move == 9) return;  // pass
        *a = (uint8_t)(move - 6);
        *b = 1;
        return;
    }
    if (move < 37) {  // Rotation
        uint8_t r = (uint8_t)(move - 10);
        *action = ActionRotation;
        *a = (uint8_t)(r / 3);
        *b = (uint8_t)(r % 3 + 1);
        return;
    }
    if (move <= 72) {  // Exchange
        *action = ActionExchange;
        uint8_t p = (uint8_t)(move - 37);
        uint8_t x = 0;
        while (p >= (uint8_t)(8 - x)) {  // skip earlier firsts' blocks
            p = (uint8_t)(p - (8 - x));
            x++;
        }
        *a = x;
        *b = (uint8_t)(x + 1 + p);
        return;
    }
    *action = ActionAlibi;  // move == 73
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
    { ActionMoveHolmes, 0, 1 },  // 0
    { ActionMoveHolmes, 0, 2 },  // 1
    { ActionMoveWatson, 1, 1 },  // 2
    { ActionMoveWatson, 1, 2 },  // 3
    { ActionMoveToby, 2, 1 },    // 4
    { ActionMoveToby, 2, 2 },    // 5
    // 6..9 — Joker: three one-space moves, then the pass
    { ActionJoker, 0, 1 },       // 6
    { ActionJoker, 1, 1 },       // 7
    { ActionJoker, 2, 1 },       // 8
    { ActionJoker, 0, 0 },       // 9 — pass, canonical targetA = 0
    // 10..36 — Rotation: tile * 3 + (turns - 1)
    { ActionRotation, 0, 1 },    // 10
    { ActionRotation, 0, 2 },    // 11
    { ActionRotation, 0, 3 },    // 12
    { ActionRotation, 1, 1 },    // 13
    { ActionRotation, 1, 2 },    // 14
    { ActionRotation, 1, 3 },    // 15
    { ActionRotation, 2, 1 },    // 16
    { ActionRotation, 2, 2 },    // 17
    { ActionRotation, 2, 3 },    // 18
    { ActionRotation, 3, 1 },    // 19
    { ActionRotation, 3, 2 },    // 20
    { ActionRotation, 3, 3 },    // 21
    { ActionRotation, 4, 1 },    // 22
    { ActionRotation, 4, 2 },    // 23
    { ActionRotation, 4, 3 },    // 24
    { ActionRotation, 5, 1 },    // 25
    { ActionRotation, 5, 2 },    // 26
    { ActionRotation, 5, 3 },    // 27
    { ActionRotation, 6, 1 },    // 28
    { ActionRotation, 6, 2 },    // 29
    { ActionRotation, 6, 3 },    // 30
    { ActionRotation, 7, 1 },    // 31
    { ActionRotation, 7, 2 },    // 32
    { ActionRotation, 7, 3 },    // 33
    { ActionRotation, 8, 1 },    // 34
    { ActionRotation, 8, 2 },    // 35
    { ActionRotation, 8, 3 },    // 36
    // 37..72 — Exchange: unordered tile pair (a < b)
    { ActionExchange, 0, 1 },    // 37
    { ActionExchange, 0, 2 },    // 38
    { ActionExchange, 0, 3 },    // 39
    { ActionExchange, 0, 4 },    // 40
    { ActionExchange, 0, 5 },    // 41
    { ActionExchange, 0, 6 },    // 42
    { ActionExchange, 0, 7 },    // 43
    { ActionExchange, 0, 8 },    // 44
    { ActionExchange, 1, 2 },    // 45
    { ActionExchange, 1, 3 },    // 46
    { ActionExchange, 1, 4 },    // 47
    { ActionExchange, 1, 5 },    // 48
    { ActionExchange, 1, 6 },    // 49
    { ActionExchange, 1, 7 },    // 50
    { ActionExchange, 1, 8 },    // 51
    { ActionExchange, 2, 3 },    // 52
    { ActionExchange, 2, 4 },    // 53
    { ActionExchange, 2, 5 },    // 54
    { ActionExchange, 2, 6 },    // 55
    { ActionExchange, 2, 7 },    // 56
    { ActionExchange, 2, 8 },    // 57
    { ActionExchange, 3, 4 },    // 58
    { ActionExchange, 3, 5 },    // 59
    { ActionExchange, 3, 6 },    // 60
    { ActionExchange, 3, 7 },    // 61
    { ActionExchange, 3, 8 },    // 62
    { ActionExchange, 4, 5 },    // 63
    { ActionExchange, 4, 6 },    // 64
    { ActionExchange, 4, 7 },    // 65
    { ActionExchange, 4, 8 },    // 66
    { ActionExchange, 5, 6 },    // 67
    { ActionExchange, 5, 7 },    // 68
    { ActionExchange, 5, 8 },    // 69
    { ActionExchange, 6, 7 },    // 70
    { ActionExchange, 6, 8 },    // 71
    { ActionExchange, 7, 8 },    // 72
    // 73 — Alibi
    { ActionAlibi, 0, 0 },       // 73
};
#endif

void mjpMoveDecode(Move move, uint8_t *action, uint8_t *a, uint8_t *b) {
#ifdef MJP_MOVE_ARITH
    moveDecodeArith(move, action, a, b);
#else
    if (move >= MJP_MOVE_COUNT) {  // invalid marker or corruption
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
    // prohibition is enforced per-move via rotatedTiles below.
    uint8_t slot = 0xFF;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if ((state.tokensUsed >> t) & 1u) continue;
        if (tokenFace(state.tokenUp, t) == action) { slot = t; break; }
    }
    if (slot == 0xFF) return false;

    switch (action) {
        case ActionJoker:
            // Pass: only Mr Jack may leave the tokens in place. The
            // move/pass shape itself is canonical (exactly one space).
            if (targetB == 0 && currentPicker(state) != MrJack) return false;
            break;
        case ActionRotation:
            // Not already rotated this turn (the two Rotation tokens may
            // not share a tile — rules §5.3).
            if ((state.rotatedTiles & (uint16_t)(1u << targetA)) != 0)
                return false;
            break;
        default:
            // MoveX / Exchange / Alibi: shape canonical, nothing
            // state-dependent left to check.
            break;
    }
    if (slotOut) *slotOut = slot;
    return true;
}

bool isLegalMove(const GameState &state, const Move &move) {
    if (move >= MJP_MOVE_COUNT) return false;  // not a canonical shape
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
    if (move >= MJP_MOVE_COUNT) return false;  // not a canonical shape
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
                (uint8_t)((state->detectives[targetA] + targetB) %
                          RING_POSITIONS);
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
            state->rotatedTiles |= (uint16_t)(1u << targetA);
            break;
        case ActionExchange:
            // Swap the two tiles whole — wallDir is absolute, so each
            // tile keeps its own orientation (rules §5.3, step-1 revision).
            {
                Tile tmp = state->board[targetA];
                state->board[targetA] = state->board[targetB];
                state->board[targetB] = tmp;
            }
            break;
        case ActionAlibi: {
            // Draw the next card of the pile. The pile holds exactly the 8
            // cards the 8 turns can draw (Alibi appears on at most one token
            // per turn), so it can never run out mid-game; the guard is
            // defensive only.
            if (state->deckPos >= DECK_SIZE) break;
            uint8_t card = state->deck[state->deckPos];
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
                state->hourglasses +=
                    pgm_read_byte(&ALIBI_HOURLASSES[card]);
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
        *slot = pos;        *dir = 2;  // S — top row
    } else if (pos < 6) {
        *slot = (uint8_t)(2 + 3 * (pos - 3));  *dir = 3;  // W — right col
    } else if (pos < 9) {
        *slot = (uint8_t)(8 - (pos - 6));  *dir = 0;  // N — bottom row
    } else {
        *slot = (uint8_t)(6 - 3 * (pos - 9));  *dir = 1;  // E — left col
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
    // a wall facing him blocks everything (rules §6).
    uint8_t bit = (uint8_t)(1u << (dir ^ 2));
    if ((tileStreetMask(state.board[slot]) & bit) == 0) return 0;
    uint16_t mask = (uint16_t)(1u << slot);
    // Up to two more areas: the street continues only while the facing
    // edge between consecutive tiles is open on both sides.
    for (uint8_t step = 0; step < 2; step++) {
        uint8_t next = neighbourSlot(slot, dir);
        if (next == 0xFF) break;  // board edge
        if (!edgeOpenDir(state, slot, next, dir)) break;  // wall ahead
        slot = next;
        mask |= (uint16_t)(1u << slot);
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
    return false;  // unreachable: jackIdentity is always on the board
}

// --- Plan step 9: Appeal for Witnesses (rules §6) ---------------------------

// Number of suspects still face-up on the board (shared by steps 9/10).
// Flips only ever remove suspects — the appeal flips tiles per Mr Jack's
// claim, the Investigator's Alibi draw flips the drawn suspect — and a
// truthful appeal never flips Mr Jack's own tile, so the count only
// decreases and stays >= 1 in honest play; <= 1 is the Investigator's
// goal (rules §7), with 0 reachable only via a lying claim.
static uint8_t countUpSuspects(const GameState &state) {
    uint8_t n = 0;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspectUp != 0) n++;
    }
    return n;
}

// Mr Jack's visibility claim drives which face-up tiles cannot be him
// and get flipped to the Empty side; flip = identity keeps wallDir, and
// suspect #2's Empty side becomes a crossing as a consequence (rules §1).
// Then the turn token is awarded, the per-turn bookkeeping resets and the
// turn advances, with the new turn's tokens thrown (odd) or flipped
// (even) per rules §5.1/§5.2. Game-over detection is step 10.
void appealForWitnesses(GameState *state, bool jackVisible) {
    uint16_t los = visibleSuspects(*state);
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        bool inLos = (los & (uint16_t)(1u << s)) != 0;
        // Visible claim: tiles outside the LOS cannot be Mr Jack.
        // Not-visible claim: the tiles he WAS seen in cannot be him.
        bool flip = jackVisible ? !inLos : inLos;
        if (flip && state->board[s].suspectUp != 0) {
            state->board[s].suspectUp = 0;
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
    state->rotatedTiles = 0;
    state->turn++;

    // Start of the new turn (rules §5.1/§5.2): odd turns the Investigator
    // throws the tokens (random side per token), even turns Mr Jack flips
    // them all over. initGame already threw turn 1's tokens.
    if (state->turn & 1) {
        uint8_t up = 0;
        for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
            if (nextRandom(state) & 1) up |= (uint8_t)(1u << t);
        }
        state->tokenUp = up;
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
                     countUpSuspects(*state) <= 1;
    if (state->turn <= MAX_TURNS && bothGoals) {
        if (state->continuing) {
            if (jackVisible) state->continuing = 0;  // resolved: he won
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
bool gameFinished(const GameState &state) {
    if (state.turn > MAX_TURNS) return true;  // turn 8 is over
    bool h6 = state.hourglasses >= JACK_GOAL_HOURLASSES;
    bool s1 = countUpSuspects(state) <= 1;
    if (s1 && h6) return !state.continuing;  // §8: pending? then not over
    return s1 || h6;
}

// The winner, meaningful once gameFinished() is true (rules §7/§8):
// - one suspect remaining, Mr Jack short of hourglasses -> Investigator
//   (his goal, reached before or at the end of turn 8);
// - six hourglasses without the one-suspect goal -> Mr Jack;
// - both goals at the end of turn 8 -> the visibility of the final appeal
//   decides (jackSeen): seen -> Investigator, unseen -> Mr Jack (§8);
// - Mr Jack unseen until the end of turn 8 -> Mr Jack wins (§8).
Player winner(const GameState &state) {
    bool s1 = countUpSuspects(state) <= 1;
    if (state.turn > MAX_TURNS) {
        if (s1) {
            // One suspect left at the end: with six hourglasses too, both
            // goals were met at the end of turn 8 -> visibility decides;
            // without them the Investigator's goal alone won.
            bool h6 = state.hourglasses >= JACK_GOAL_HOURLASSES;
            return (h6 && !state.jackSeen) ? MrJack : Investigator;
        }
        return MrJack;  // six hourglasses, or unseen until the end (§8)
    }
    // Ended before turn 8: either the one-suspect goal (plain win, or the
    // §8 continuation resolved by a later visible appeal) or the six
    // hourglasses.
    if (s1) return Investigator;
    return MrJack;
}

// --- Plan step 15: AI skeleton (rules §5.1/§5.2 pick structure, §7/§8) ----

// Search budget. One ply = one pick. The appeal is NOT a ply: the shipped
// game makes no claim decision there (startAppeal takes isJackVisible —
// always truthful), so it is a forced transition that ENDS the line — the
// moment the 4th token is consumed it is applied to the child and the
// post-appeal position is scored, never searched further (V2). Depth is
// capped so the
// recursion stays small on the ATmega328 (plan step 23 re-checks the stack).
// The search frames stay small (handoff W1): moves are enumerated one at a
// time through forEachLegalAction — no Move[AI_MAX_MOVES] scratch array in
// the recursion — and children at the depth horizon are scored inline via
// aiLeafScore instead of recursing into a leaf frame.
#define AI_MAX_DEPTH 6
#define AI_MAX_MOVES 67  // Tokens are double-sided (TOKEN_PAIRING): at most
                         // 4 faces are up at once (one side per token,
                         // Rotation deduped). Worst up-set: MoveX 2 + MoveX
                         // 2 + Exchange C(9,2) 36 + Rotation 9x3 27 = 67
                         // (verified exhaustively on the host).

// Terminal scores dominate the heuristics; ply-adjusted so the AI prefers
// fast wins and slow losses.
#define AI_WIN_SCORE 10000
#define AI_INF 30000

// Heuristic weights (Mr Jack's perspective, positive = good for him).
// Integer only, no floats. Initial values — the strength matrix
// (tests/ai_matrix.cpp) is the tuning instrument; see doc/strategy.md.
#define EVAL_HOURLASS_W 60 // base value per hourglass (pacing adds more)
#define EVAL_DIST_W 8      // per ring step of detective proximity
#define EVAL_CLUSTER_W 15  // per unit of LOS exposure min(k, n-k)
#define EVAL_GROUP_W 5     // per ring step of detective spread
#define EVAL_PACE_W 3      // hourglass pacing-bonus scale

// Clockwise ring steps from `from` to `to` (moves are clockwise only).
static uint8_t ringSteps(uint8_t from, uint8_t to) {
    return (uint8_t)((to + RING_POSITIONS - from) % RING_POSITIONS);
}

// Circular ring distance between two ring positions (clockwise steps
// either way round the ring, 0..RING_POSITIONS/2).
static uint8_t ringGap(uint8_t a, uint8_t b) {
    uint8_t d = (uint8_t)((b + RING_POSITIONS - a) % RING_POSITIONS);
    uint8_t mirror = (uint8_t)((RING_POSITIONS - d) % RING_POSITIONS);
    return (d < mirror) ? d : mirror;
}

// Hourglass value + pacing. `hg` is the count this evaluation may
// legitimately use: Mr Jack's true total in his own tree, the public
// hourglassesSeen in the Investigator's (no-peek — see aiEvaluateExpected).
// Base weight per hourglass, plus a bonus when the six-hourglass goal is
// close (hg >= 4; hg == 6 is terminal and never reaches the eval): the
// sooner Mr Jack converts, the better — before the Investigator thins the
// suspects or turn 8 ends (rules §7/§8).
static int hourglassTerm(const GameState &state, uint8_t hg) {
    int score = (int)hg * EVAL_HOURLASS_W;
    if (hg >= JACK_GOAL_HOURLASSES - 2) {
        uint8_t turnsLeft = (uint8_t)(MAX_TURNS - state.turn + 1);  // 1..8
        score += EVAL_PACE_W * (int)hg * (int)turnsLeft;
    }
    return score;
}

// Convex suspect shield: the value of the face-up suspect count, from a
// table whose marginal grows as the count shrinks — one remaining suspect
// is the Investigator's goal (rules §7), so the last suspects are worth
// the most (the old linear x40 mispriced the endgame). Takes the count
// directly (plan step 3): shield and exposure share one countUpSuspects
// scan per leaf.
static int aiShieldTerm(uint8_t n) {
    return (int)pgm_read_byte(&EVAL_SUSPECT_SHIELD[n]);
}

// Detective proximity: each detective's clockwise ring steps to the
// nearest ring position that looks at Mr Jack's tile (close detectives
// pressure him). Reads jackIdentity — the caller decides who may peek.
// Reads the RING_LOOK_SLOT/RING_LOOK_DIR progmem tables (ai-performance
// plan step 5) instead of ringLook: same geometry, no per-position
// branch chain on the hottest eval path. The host test asserts the
// tables match ringLook for all 12 positions.
static int aiDistTerm(const GameState &state) {
    uint8_t jackSlot = 0xFF;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspect == state.jackIdentity) jackSlot = s;
    }
    if (jackSlot == 0xFF) return 0;
    int score = 0;
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        uint8_t best = 0xFF;
        for (uint8_t p = 0; p < RING_POSITIONS; p++) {
            if (pgm_read_byte(&RING_LOOK_SLOT[p]) != jackSlot) continue;
            uint8_t steps = ringSteps(state.detectives[d], p);
            if (steps < best) best = steps;
        }
        if (best != 0xFF) score += (int)best * EVAL_DIST_W;
    }
    return score;
}

// LOS exposure (player-strategy notes, doc/strategy.md): k = face-up
// suspects in the union line of sight. At the appeal the flipped set is
// k (Mr Jack claims not visible) or n-k (visible claim), so his shield
// loss peaks near k = n/2 — penalise min(k, n-k). Mr Jack's tree steers
// away from it (scatter the suspects, "one in each street, not in a
// line"); the Investigator's minimisation steers towards it ("half light,
// half dark"). Los and count are passed in (plan step 3) — the caller
// computes visibleSuspects/countUpSuspects once per leaf and shares them
// with aiShieldTerm.
static int aiExposureTerm(const GameState &state, uint16_t los, uint8_t n) {
    uint16_t faceUp = 0;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (state.board[s].suspectUp != 0) faceUp |= (uint16_t)(1u << s);
    }
    uint8_t k = 0;
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if ((los & (uint16_t)(1u << s)) && (faceUp & (uint16_t)(1u << s))) {
            k++;
        }
    }
    uint8_t spread = (k < (uint8_t)(n - k)) ? k : (uint8_t)(n - k);
    return -(int)EVAL_CLUSTER_W * (int)spread;
}

// Detective grouping (player-strategy notes): penalise the pairwise
// clockwise-ring spread — Mr Jack prefers the detectives grouped (they
// cover fewer streets and one rotation can dodge them all), the
// Investigator's minimisation prefers them spread.
static int aiGroupTerm(const GameState &state) {
    uint8_t gap = 0;
    for (uint8_t a = 0; a < DETECTIVE_COUNT; a++) {
        for (uint8_t b = (uint8_t)(a + 1); b < DETECTIVE_COUNT; b++) {
            gap += ringGap(state.detectives[a], state.detectives[b]);
        }
    }
    return -(int)EVAL_GROUP_W * (int)gap;
}

// Evaluation core (Mr Jack's perspective, positive = good for him): the
// four board terms above, over the PUBLIC state plus jackIdentity (the
// caller decides who may peek — see aiSearch). The hourglass/pacing terms
// are added by the caller with the hourglass count the seat may know
// (hourglassTerm) — keeping them out of the core lets the Investigator's
// expected-case evaluation use the public part only (no-peek, plan step 15).
//
// noinline (LTO insurance, top_cap pattern): -Os -flto must never inline
// the evaluation chain into aiSearch/aiSearchBranch — a fat leaf frame
// merged into the recursion would be paid per level. The chain is separate
// symbols today; the attribute pins that against future LTO decisions.
static __attribute__((noinline)) int aiEvaluateCore(const GameState &state) {
    uint16_t los = visibleSuspects(state);
    uint8_t n = countUpSuspects(state);
    return aiShieldTerm(n) + aiDistTerm(state) +
           aiExposureTerm(state, los, n) + aiGroupTerm(state);
}

// Mr Jack's own evaluation: his tree may use his true hourglass total.
// noinline: see aiEvaluateCore.
static __attribute__((noinline)) int aiEvaluate(const GameState &state) {
    return aiEvaluateCore(state) + hourglassTerm(state, state.hourglasses);
}

// Expected-case evaluation for the Investigator's search: the mean of
// aiEvaluateCore over every still face-up suspect as Mr Jack, plus the
// hourglass/pacing terms on the PUBLIC part (hourglassesSeen). jackIdentity
// is never read directly — the search stays within the public information
// (plan step 15); in particular Mr Jack's secret Alibi draws (which live
// in state.hourglasses) must not leak into this seat's leaves. Zero
// face-up suspects (Mr Jack unmasked via a lie) scores as a lost game
// for him. noinline: see aiEvaluateCore — the probe GameState copy must
// stay out of the recursion's frame.
static __attribute__((noinline)) int aiEvaluateExpected(const GameState &state) {
    int total = 0;
    GameState probe = state;
    // Shield, exposure and grouping never read jackIdentity — hoist them
    // out of the per-suspect loop (plan step 2). Integer sum is
    // order/associativity invariant, so the leaf scores stay identical;
    // only the per-probe work drops to aiDistTerm. Los and count are
    // computed once here too (plan step 3) and shared with aiShieldTerm;
    // n doubles as the probe count (countUpSuspects counts exactly the
    // suspectUp != 0 tiles the loop iterates).
    uint16_t los = visibleSuspects(state);
    uint8_t n = countUpSuspects(state);
    int shared =
        aiShieldTerm(n) + aiExposureTerm(state, los, n) + aiGroupTerm(state);
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        if (probe.board[s].suspectUp == 0) continue;
        probe.jackIdentity = probe.board[s].suspect;
        total += shared + aiDistTerm(probe);
    }
    if (n == 0) return -AI_WIN_SCORE;
    return total / (int)n + hourglassTerm(state, state.hourglassesSeen);
}

#ifdef MJP_EVAL_TESTS
// Test-only hooks (tests/run.sh defines MJP_EVAL_TESTS; the sketch never
// does). mjpTestEval is the full leaf score for a seat; mjpTestEvalTerms
// breaks it into terms — for the Investigator seat the distance term uses
// the state's jackIdentity as-is (the real evaluation averages over the
// face-up suspects, see aiEvaluateExpected).
struct MjpEvalTerms mjpTestEvalTerms(const GameState *state, bool jackSeat) {
    struct MjpEvalTerms t;
    uint16_t los = visibleSuspects(*state);
    uint8_t n = countUpSuspects(*state);
    t.shield = aiShieldTerm(n);
    t.hourglasses =
        hourglassTerm(*state,
                      jackSeat ? state->hourglasses : state->hourglassesSeen);
    t.distance = aiDistTerm(*state);
    t.exposure = aiExposureTerm(*state, los, n);
    t.grouping = aiGroupTerm(*state);
    return t;
}

int mjpTestEval(const GameState *state, bool jackSeat) {
    return jackSeat ? aiEvaluate(*state) : aiEvaluateExpected(*state);
}
void mjpTestRingLook(uint8_t pos, uint8_t *slot, uint8_t *dir) {
    ringLook(pos, slot, dir);
}
#endif // MJP_EVAL_TESTS

// Visitor-driven move enumeration. One entry per distinct
// (action, targetA, targetB): the two Rotation slots share their face, so
// each Rotation target is listed once, and Exchange uses unordered slot
// pairs (order is irrelevant to the effect). Legality is re-checked
// through isLegalMove, which enforces the §5.1/§5.2 pick structure (faces
// up, tokens unconsumed, Joker pass ownership, same-tile rotation ban).
//
// The enumeration order is FIXED (MoveX, Joker, Rotation, Exchange, Alibi)
// — tie-breaks and reproducibility depend on it. The visitor returns false
// to stop early (handoff W1: the AI recursion iterates moves one at a
// time instead of filling a Move[AI_MAX_MOVES] scratch array per frame).
typedef bool (*MoveVisitor)(const Move &move, void *ctx);

static void forEachLegalAction(const GameState &state, MoveVisitor visit,
                               void *ctx) {
    bool faceUp[TOKEN_COUNT];  // which faces the unconsumed tokens show
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) faceUp[t] = false;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if ((state.tokensUsed >> t) & 1u) continue;
        faceUp[t] = true;
    }
    // Map faces to action kinds present among the unconsumed tokens.
    bool has[ActionAlibi + 1];
    for (uint8_t k = 0; k <= ActionAlibi; k++) has[k] = false;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if (!faceUp[t]) continue;
        has[tokenFace(state.tokenUp, t)] = true;
    }
#define TRY_MOVE(act, a, b)                                     \
    do {                                                           \
        Move m = mjpMoveEncode((act), (a), (b));                  \
        if (isLegalMove(state, m) && !visit(m, ctx)) return;    \
    } while (0)
    if (has[ActionMoveHolmes]) {
        TRY_MOVE(ActionMoveHolmes, Holmes, 1);
        TRY_MOVE(ActionMoveHolmes, Holmes, 2);
    }
    if (has[ActionMoveWatson]) {
        TRY_MOVE(ActionMoveWatson, Watson, 1);
        TRY_MOVE(ActionMoveWatson, Watson, 2);
    }
    if (has[ActionMoveToby]) {
        TRY_MOVE(ActionMoveToby, Toby, 1);
        TRY_MOVE(ActionMoveToby, Toby, 2);
    }
    if (has[ActionJoker]) {
        // One pass for the whole action (Mr Jack only — legality decides;
        // targetA is ignored for passes, so use the UI's canonical 0
        // instead of emitting one duplicate pass per detective), plus one
        // move per detective.
        TRY_MOVE(ActionJoker, 0, 0);  // pass
        for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
            TRY_MOVE(ActionJoker, d, 1);  // exactly one space (§5.3)
        }
    }
    if (has[ActionRotation]) {
        for (uint8_t slot = 0; slot < TILE_COUNT; slot++) {
            for (uint8_t turns = 1; turns <= 3; turns++) {
                TRY_MOVE(ActionRotation, slot, turns);
            }
        }
    }
    if (has[ActionExchange]) {
        for (uint8_t a = 0; a < TILE_COUNT; a++) {
            for (uint8_t b = (uint8_t)(a + 1); b < TILE_COUNT; b++) {
                TRY_MOVE(ActionExchange, a, b);
            }
        }
    }
    if (has[ActionAlibi]) TRY_MOVE(ActionAlibi, 0, 0);
#undef TRY_MOVE
}

// Score a node that would otherwise be reached by recursing one ply past
// the depth horizon: the terminal check first (a finished game scores the
// ply-adjusted win regardless of ply), then the evaluation. Calling this
// at ply + 1 == depth removes the deepest aiSearch frame (handoff W1).
//
// The appeal (V2): when the move scored here is the 4th token of the turn,
// the forced truthful appeal is applied to `state` FIRST — it is not a
// decision and not a ply, so the line ends here — and the post-appeal
// position is what gets terminal-checked and evaluated (rules §7 judges
// the goals after the appeal; §8's continuation bit is set by it). Callers
// that would otherwise recurse into aiSearch route completed-turn children
// here instead (aiSearchBranch / aiChooseMove root loop), so aiSearch
// never sees tokensUsed == 0xF. `state` is mutated in place —
// every caller passes a local child snapshot.
// noinline (LTO insurance, top_cap pattern): the recursion must call this,
// never absorb it — see aiEvaluateCore.
static __attribute__((noinline)) int aiLeafScore(GameState &state,
                                                 uint8_t ply, bool peek) {
#ifdef MJP_SP_PROBE
    mjpProbeSp();  // deepest function on every path (handoff W1)
#endif
    if (state.tokensUsed == 0xF) {  // all 4 tokens consumed
        appealForWitnesses(&state, isJackVisible(state));
    }
    if (gameFinished(state)) {
        if (winner(state) == MrJack) return AI_WIN_SCORE - (int)ply;
        return -(AI_WIN_SCORE - (int)ply);
    }
    return peek ? aiEvaluate(state) : aiEvaluateExpected(state);
}

// Forward declaration: the branch visitor below calls back into the
// recursion (defined after the visitor helpers).
static int aiSearch(GameState *state, uint8_t ply, uint8_t depth,
                    int alpha, int beta, bool peek);

// One aiSearch node's move-loop context (handoff W1): the node state and
// search parameters plus pointers to the live alpha/beta, which the
// branch visitor folds in place.
struct AiBranchCtx {
    const GameState *state;
    uint8_t ply;
    uint8_t depth;
    bool peek;
    bool maximizing;
    int *alpha;
    int *beta;
};

// Cooperative in-recursion yield (2026-12-18 user request: yield more
// often than per-root-move). aiChooseMove publishes the hook for the
// duration of its root loop; every AI_YIELD_NODES branch visits calls it,
// so the screen keeps drawing while one root move's subtree runs. Same
// contract as AIHooks.yieldFn: must not touch state or RNG (the search
// stays deterministic); the UI callback throttles its own draws.
// STACK: the callback's draw chain lands on top of this frame — the
// deepest point the SP probe sees (doc/architecture.md "AI stack budget").
#ifndef AI_YIELD_NODES
#define AI_YIELD_NODES 1024
#endif
static void (*s_yieldFn)(void *ctx);
static void *s_yieldCtx;
static uint16_t s_yieldTick;

// Apply one legal child move, score it (inline leaf at the depth horizon
// or on a completed turn — no deepest aiSearch frame, handoff W1) and fold
// it into alpha/beta. Returns false on cutoff, true to continue the
// enumeration.
static bool aiSearchBranch(const Move &move, void *ctxp) {
    if (s_yieldFn && ++s_yieldTick >= AI_YIELD_NODES) {
        s_yieldTick = 0;
        s_yieldFn(s_yieldCtx);
    }
    AiBranchCtx *ctx = (AiBranchCtx *)ctxp;
    GameState child = *ctx->state;  // POD snapshot (design decision)
    if (!applyMove(&child, move)) return true;  // enumerated legal
    int score;
    // Completed turn (4th token) OR the depth horizon: score inline —
    // aiLeafScore applies the forced truthful appeal for a completed turn
    // and the line ends there (V2: the appeal is not a ply, nothing is
    // searched past it). Only incomplete-turn children recurse.
    if ((uint8_t)(ctx->ply + 1) >= ctx->depth ||
        child.tokensUsed == 0xF) {
        score = aiLeafScore(child, (uint8_t)(ctx->ply + 1), ctx->peek);
    } else {
        score = aiSearch(&child, (uint8_t)(ctx->ply + 1), ctx->depth,
                         *ctx->alpha, *ctx->beta, ctx->peek);
    }
    if (ctx->maximizing) {
        if (score > *ctx->alpha) {
            *ctx->alpha = score;
            if (*ctx->alpha >= *ctx->beta) return false;
        }
    } else {
        if (score < *ctx->beta) {
            *ctx->beta = score;
            if (*ctx->alpha >= *ctx->beta) return false;
        }
    }
    return true;
}

// aiChooseMove's collector: fills the root Move[] list (the only place a
// move array may live — one instance, not per recursion frame).
struct AiCollectCtx {
    Move *moves;
    uint8_t maxMoves;
    uint8_t count;
};

static bool aiCollectMove(const Move &move, void *ctxp) {
    AiCollectCtx *ctx = (AiCollectCtx *)ctxp;
    if (ctx->count >= ctx->maxMoves) return false;
    ctx->moves[ctx->count++] = move;
    return true;
}

// Alpha-beta minimax over single picks. `peek` allows reading jackIdentity
// — only Mr Jack's own search may set it; the Investigator's tree
// evaluates leaves through aiEvaluateExpected instead. The appeal is not
// a node here: aiSearchBranch routes completed-turn children (4th token)
// to aiLeafScore, which applies the forced truthful appeal and ends the
// line — this function never sees tokensUsed == 0xF (V2). Returns
// the score from Mr Jack's perspective.
static int aiSearch(GameState *state, uint8_t ply, uint8_t depth,
                    int alpha, int beta, bool peek) {
#ifdef MJP_SP_PROBE
    mjpProbeSp();
#endif
    if (gameFinished(*state)) {
        if (winner(*state) == MrJack) return AI_WIN_SCORE - (int)ply;
        return -(AI_WIN_SCORE - (int)ply);
    }
    if (ply >= depth) {
        return peek ? aiEvaluate(*state) : aiEvaluateExpected(*state);
    }
    // Move loop via the visitor — one move at a time, no scratch array in
    // this frame (handoff W1). alpha/beta are folded in place by the
    // branch visitor; the returned value is the final alpha (maximising)
    // or beta (minimising), exactly the tracked best of the old loop.
    AiBranchCtx ctx;
    ctx.state = state;
    ctx.ply = ply;
    ctx.depth = depth;
    ctx.peek = peek;
    ctx.maximizing = (currentPicker(*state) == MrJack);
    ctx.alpha = &alpha;
    ctx.beta = &beta;
    forEachLegalAction(*state, aiSearchBranch, &ctx);
    return ctx.maximizing ? alpha : beta;
}

// Root move ordering (ai-performance plan step 6): one static child
// score per root move, best-first for the seat to move, stable sort so
// equal scores keep enumeration order. Search-efficiency only — the
// alpha-beta result and the nextRandom tie-break are untouched (equal
// scores still tie in the root loop and break through nextRandom).
//
// noinline is a STACK requirement, not LTO insurance: the score array
// (2 x AI_MAX_MOVES bytes) plus the child snapshot must not live in
// aiChooseMove's frame while the recursion runs — handoff W1's headroom
// is measured at the deepest frame, and this pass finishes and releases
// its frame before alpha-beta starts. Scores fit int16_t: eval terms are
// small integers, win scores are bounded by AI_WIN_SCORE, AI_INF clamps.
static __attribute__((noinline)) void aiOrderRootMoves(Move *moves,
                                                        uint8_t count,
                                                        const GameState *state,
                                                        bool peek) {
#ifdef MJP_SP_PROBE
    mjpProbeSp();  // same pattern as aiLeafScore/aiSearch (handoff W1)
#endif
    int16_t scores[AI_MAX_MOVES];
    for (uint8_t i = 0; i < count; i++) {
        GameState child = *state;
        if (!applyMove(&child, moves[i])) {
            // Unreachable through forEachLegalAction (enumerated legal);
            // sink the move defensively so it orders last.
            scores[i] = peek ? (int16_t)-AI_INF : (int16_t)AI_INF;
            continue;
        }
        int s = aiLeafScore(child, 1, peek);
        if (s > AI_INF) s = AI_INF;
        if (s < -AI_INF) s = -AI_INF;
        scores[i] = (int16_t)s;
    }
    // Stable insertion sort, best-first: descending for Mr Jack (he
    // maximises), ascending for the Investigator (he minimises).
    for (uint8_t i = 1; i < count; i++) {
        Move m = moves[i];
        int16_t s = scores[i];
        uint8_t j = i;
        while (j > 0) {
            bool shift = peek ? (scores[j - 1] < s) : (scores[j - 1] > s);
            if (!shift) break;
            moves[j] = moves[j - 1];
            scores[j] = scores[j - 1];
            j--;
        }
        moves[j] = m;
        scores[j] = s;
    }
}

// AI move choice (plan step 15). See core.h for the contract: one action
// for the current pick; level 0 = uniform random (via nextRandom);
// level >= 1 = alpha-beta to depth = config.depth (or config.level when
// depth is 0, capped at AI_MAX_DEPTH). Only Mr Jack's own search peeks at
// jackIdentity; the Investigator's tree uses the expected-case evaluation.
// Ties are broken through nextRandom, so games stay reproducible from the
// seed; state->rng is advanced.
void aiChooseMove(GameState *state, const AIConfig &config, Move *out,
                  const AIHooks *hooks) {
    Move moves[AI_MAX_MOVES];
    AiCollectCtx ctx;
    ctx.moves = moves;
    ctx.maxMoves = AI_MAX_MOVES;
    ctx.count = 0;
    forEachLegalAction(*state, aiCollectMove, &ctx);
    uint8_t count = ctx.count;
    if (count == 0) {
        // Nothing legal: the Manhunt is complete — the appeal ends the
        // turn (rules §5). Hand back the invalid marker: isLegalMove
        // rejects it, so callers that replay it are harmless no-ops.
        *out = MJP_MOVE_INVALID;
        return;
    }
    if (config.level == 0) {
        // Random-play baseline: uniformly among the legal actions.
        *out = moves[nextRandom(state) % count];
        return;
    }
    uint8_t depth = config.depth ? config.depth : config.level;
    if (depth > AI_MAX_DEPTH) depth = AI_MAX_DEPTH;
    bool peek = (currentPicker(*state) == MrJack);
    bool maximizing = peek;  // Mr Jack maximises, Investigator minimises
    if (depth > 1) {
        // Order the root moves best-first so alpha-beta prunes earlier
        // (ai-performance plan step 6). Skipped at depth 1: no tree to
        // prune — the loop below scores every child regardless, and the
        // ordering would only add a duplicate scoring pass.
        aiOrderRootMoves(moves, count, state, peek);
    }
    int best = maximizing ? -AI_INF : AI_INF;
    uint8_t bestCount = 0;
    // Tie candidates as indices into moves[] (handoff W1: 67 B instead of
    // the 152 B Move[] copy — same order, same tie-break).
    uint8_t bestIdx[AI_MAX_MOVES];
    // Publish the yield hook for the root loop: between root moves (here)
    // AND every AI_YIELD_NODES branch visits inside the recursion
    // (aiSearchBranch). Cleared before the tie-break return.
    s_yieldFn = hooks ? hooks->yieldFn : nullptr;
    s_yieldCtx = hooks ? hooks->ctx : nullptr;
    s_yieldTick = 0;
    for (uint8_t i = 0; i < count; i++) {
        // Cooperative yield (handoff W3): between root moves; the
        // in-recursion yields (aiSearchBranch) cover the subtree time.
        // No RNG on this path: determinism holds.
        if (hooks && hooks->yieldFn && i != 0) hooks->yieldFn(hooks->ctx);
        GameState child = *state;
        if (!applyMove(&child, moves[i])) continue;
        int score;
        // ply 1 already at the horizon, OR the root move completed the
        // turn: score inline — aiLeafScore applies the forced truthful
        // appeal for a completed turn and the line ends there (V2). Only
        // incomplete-turn children recurse into aiSearch.
        if (depth <= 1 || child.tokensUsed == 0xF) {
            score = aiLeafScore(child, 1, peek);
        } else if (best == (maximizing ? -AI_INF : AI_INF)) {
            // First child: full window (no bound to narrow against yet).
            score = aiSearch(&child, 1, depth, -AI_INF, AI_INF, peek);
        } else {
            // Root narrowing (plan step 6): search the child in the
            // width-2 window (best-1, best+1) around the current best.
            // With a full window no cutoff can fire inside the subtree at
            // all; the tight two-sided window is where the pruning comes
            // from (the static ordering of moves[] makes early children
            // near-best, so best rises fast and fail-high re-searches
            // stay rare). Fail-soft soundness gives a clean three-way
            // split: r == best is EXACT (a true tie — kept for the
            // nextRandom tie-break); r > best (maximiser) / r < best
            // (minimiser) is a strict improvement — re-searched
            // full-window for the exact score; the opposite fail means
            // strictly worse and falls through the tie/best checks
            // harmlessly. aiSearch never mutates *state, so child is
            // reusable for the re-search.
            score = aiSearch(&child, 1, depth, best - 1, best + 1, peek);
            bool improved = maximizing ? (score > best) : (score < best);
            if (improved) {
                score = aiSearch(&child, 1, depth, -AI_INF, AI_INF, peek);
            }
        }
        bool better = maximizing ? (score > best) : (score < best);
        if (better || score == best) {
            if (better) {
                best = score;
                bestCount = 0;
            }
            if (bestCount < AI_MAX_MOVES) bestIdx[bestCount++] = i;
        }
    }
    s_yieldFn = nullptr;
    // Tie-break through nextRandom — reproducible (design decision).
    *out = moves[bestIdx[nextRandom(state) % bestCount]];
}

