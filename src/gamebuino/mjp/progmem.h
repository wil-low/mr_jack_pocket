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
// Street masks: no table needed (plan step 1, resolved from the physical
// game). Every tile is a T-junction — streets on three sides, one wall — on
// both sides, except suspect #2 whose empty side is a crossing (rules.md
// §1 note). The tile carries its own `wallDir` (core.h Tile), so the mask
// derives at runtime: T-junction = 0xF ^ (1 << wallDir), crossing = 0xF.
// Direction encoding: 0=N, 1=E, 2=S, 3=W; bit0..bit3 = N..W, 1=open.
// ---------------------------------------------------------------------------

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