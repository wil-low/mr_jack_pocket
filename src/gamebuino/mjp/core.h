#ifndef MJP_CORE_H
#define MJP_CORE_H

#include <stdint.h>

// Pure game logic: rules, move engine and AI. No Gamebuino/Arduino
// dependencies — compiled as-is into the sketch (mjp.ino) and into the
// host-side tests.
//
// STUB FILE: domain types only, no logic yet. See doc/rules.md.

const uint8_t BOARD_SIZE = 3;   // the District is a 3x3 grid of area tiles
const uint8_t MAX_TURNS = 8;    // the game lasts at most 8 turns
const uint8_t JACK_GOAL_HOURLASSES = 6; // Mr. Jack's hourglass victory total

// The two players; the Investigator (Holmes/Watson/Toby) moves first on
// odd turns, Mr. Jack first on even turns.
enum Player : uint8_t {
    Investigator = 0,
    MrJack,
};

// TODO: AreaTile (character side / empty side, street openings, rotation),
//       Suspects (9 alibi characters), Detectives (positions on the border),
//       ActionTokens (4 double-sided), TurnTokens (1-8 / hourglass),
//       GameState, Move, AIConfig...

// TODO: initGame / applyMove / line-of-sight / appeal-for-witnesses /
//       win detection / AI entry points.

#endif // MJP_CORE_H