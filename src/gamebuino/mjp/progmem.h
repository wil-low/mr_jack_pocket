#ifndef MJP_PROGMEM_H
#define MJP_PROGMEM_H

#include <stdint.h>

#include "core.h"

// PROGMEM constants: sprites, menu strings, help pages, setup choices and
// the ground-truth tables the rules don't fully specify (plan step 1).
// Everything here is flash-resident read-only data; mutable state stays in
// mjp.ino / GameState.
//
// Host-safe: on non-AVR builds (host tests) PROGMEM expands to nothing and
// pgm_read_byte degrades to a plain read, so core.cpp/tests can include
// this header unchanged. Access PROGMEM arrays with pgm_read_byte() on AVR.

#if defined(__AVR__)
#include <avr/pgmspace.h>
#else
#ifndef PROGMEM
#define PROGMEM
#endif
#ifndef pgm_read_byte
#define pgm_read_byte(addr) (*(const uint8_t *)(addr))
#endif
#endif

// ---------------------------------------------------------------------------
// Street masks (rules.md §1 + §2 note; plan step 1)
//
// Each area tile has streets on three sides and one side closed off by a
// building (rules.md §1) -> every base mask has exactly three open bits.
// Bit layout in the UNROTATED orientation (runtime rotates the mask left —
// clockwise quarter turns — by the tile's `rotation`; see plan step 5):
//   bit0 = North (top side), bit1 = East, bit2 = South, bit3 = West
//   1 = street/open, 0 = closed (wall/building).
//
// TODO(confirm): the physical wall placement per tile is not confirmable
// from the rulebook text. Default: one wall per tile, cycled N,E,S,W over
// kinds 0..7. Kind 8 is the grey character's tile by default: the
// Barricade shown there also counts as a wall (rules.md §1 note), so its
// mask carries a second closed side opposite the building (N + S closed).
// Verify against the physical board and adjust here — single source.
// ---------------------------------------------------------------------------
const uint8_t STREET_MASKS[TILE_COUNT] PROGMEM = {
    0xE, // kind 0: wall N (open E,S,W)
    0xD, // kind 1: wall E
    0xB, // kind 2: wall S
    0x7, // kind 3: wall W
    0xE, // kind 4: wall N
    0xD, // kind 5: wall E
    0xB, // kind 6: wall S
    0x7, // kind 7: wall W
    0xA, // kind 8: grey character — wall N + Barricade S (open E,W)
};

// ---------------------------------------------------------------------------
// Tile kind <-> suspect mapping: which alibi card the suspect side of a
// tile kind depicts. Default: identity (kind i depicts alibi card i).
// TODO(confirm): match against the physical characters; rules.md only names
// six suspect colours by example (White, Purple, Blue, Green, Orange, Pink
// — §6) plus the grey character (§1 note).
// ---------------------------------------------------------------------------
const uint8_t TILE_TO_SUSPECT[TILE_COUNT] PROGMEM = {
    0, 1, 2, 3, 4, 5, 6, 7, 8,
};

// ---------------------------------------------------------------------------
// Hourglass value of each alibi card (rules.md §5.3 Alibi / §7: 0, 1 or 2).
// Resolved from the physical cards (plan step 1 TODO(confirm)).
// ---------------------------------------------------------------------------
const uint8_t ALIBI_HOURLASSES[DECK_SIZE] PROGMEM = {
    0, 0, 1, 1, 1, 1, 1, 1, 2,
};

// Worth of a taken turn token in hourglasses. rules.md §1: the token's
// reverse "show[s] an Hourglass" (singular) and the numerals 1–8 are a
// progression / start-player aid (§2.4); §6 places the taken token "hourglass
// side up". Default: one hourglass per taken token, not its numeral.
// TODO(confirm): verify against the physical rulebook/component.
#define TURN_TOKEN_HOURLASSES 1

// ---------------------------------------------------------------------------
// Fixed pairing of the 8 action faces onto the 4 double-sided tokens
// (rules.md §5.3 lists the faces — MoveHolmes, MoveWatson, MoveToby, Joker,
// Rotation, Rotation, Exchange, Alibi — but not the pairing). Flat table,
// token t occupies indices [2*t] = front, [2*t+1] = back; odd turns show
// front, even turns back (core.h parity decision). initGame (plan step 4)
// fills GameState::tokens from this table.
//
// TODO(confirm): verify against the physical tokens. Default: the movement
// faces on the fronts (odd turns are all detective moves), the manipulation
// faces on the backs (even turns are rotations/exchange/alibi).
// ---------------------------------------------------------------------------
const uint8_t TOKEN_PAIRING[TOKEN_COUNT * 2] PROGMEM = {
    ActionMoveHolmes, ActionRotation, // token 0
    ActionMoveWatson, ActionRotation, // token 1
    ActionMoveToby, ActionExchange,   // token 2
    ActionJoker, ActionAlibi,         // token 3
};

// ---------------------------------------------------------------------------
// Detective ring: the 12 positions hugging the outside of the 3x3 district,
// numbered CLOCKWISE (core.h RING_POSITIONS = 12; the four corner cells are
// not ring positions):
//
//            [ 0 ][ 1 ][ 2 ]      above the top row (cols 0..2)
//      [11]  (0,0)(0,1)(0,2)  [ 3]
//      [10]  (1,0)(1,1)(1,2)  [ 4]
//       [9]  (2,0)(2,1)(2,2)  [ 5]
//            [ 8 ][ 7 ][ 6 ]      below the bottom row
//
// A clockwise step is (pos + 1) % RING_POSITIONS. Setup per rules.md §2.2:
// Holmes left of the top-left area (11), Watson right of the top-right area
// (3), Toby below the central bottom area (7); used by initGame (step 4).
// ---------------------------------------------------------------------------
const uint8_t RING_SETUP[DETECTIVE_COUNT] PROGMEM = {11, 3, 7};

// TODO: title splash, area tile sprites (suspect side / empty side),
//       detective sprites (Holmes, Watson, Toby), action token sprites,
//       menu strings, help pages.

#endif  // MJP_PROGMEM_H