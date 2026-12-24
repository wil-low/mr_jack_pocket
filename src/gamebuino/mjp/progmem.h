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
#ifndef pgm_read_word
#define pgm_read_word(addr) (*(const uint16_t *)(addr))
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

// ---------------------------------------------------------------------------
// Convex suspect-shield values for the AI evaluation (core.cpp
// aiShieldTerm): the value of n face-up suspects from Mr Jack's point of
// view. The marginal grows as n shrinks — one remaining suspect is the
// Investigator's goal (rules §7), so the last suspects are worth the
// most (the old linear x40 mispriced the endgame). Scaled to fit one
// byte; low-n values match or beat the old linear term, mid-game
// compresses. Index 0 is unused (zero face-up suspects is terminal).
// 10 bytes.
// ---------------------------------------------------------------------------
const uint8_t EVAL_SUSPECT_SHIELD[10] PROGMEM = {
    0, 30, 85, 130, 165, 195, 218, 234, 243, 250,
};

// Worth of a taken turn token in hourglasses. rules.md §1: the token's
// reverse "show[s] an Hourglass" (singular) and the numerals 1–8 are a
// progression / start-player aid (§2.4); §6 places the taken token "hourglass
// side up". Default: one hourglass per taken token, not its numeral.
// CONFIRMED from the physical rulebook (Dec 2026): 1 hourglass per token.
#define TURN_TOKEN_HOURLASSES 1

// ---------------------------------------------------------------------------
// Fixed pairing of the 8 action faces onto the 4 double-sided tokens —
// CONFIRMED from the physical game (plan step 1 TODO resolved). The
// pairing is const, but which side is up is NOT parity-derived: at the
// start of each odd turn the tokens are thrown and land randomly on either
// side (rules §5.1); at the start of each even turn Mr Jack flips them
// all over (rules §5.2). The side currently up per token is stored in
// GameState::tokenUp; initGame throws turn 1's tokens. Token t occupies
// [2*t] = side A, [2*t+1] = side B; tokens are not flipped mid-turn
// (rules §5.2 note).
// ---------------------------------------------------------------------------
const uint8_t TOKEN_PAIRING[TOKEN_COUNT * 2] PROGMEM = {
    ActionMoveHolmes, ActionAlibi,    // token 0
    ActionMoveWatson, ActionMoveToby, // token 1
    ActionRotation,   ActionExchange, // token 2
    ActionRotation,   ActionJoker,    // token 3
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

// ---------------------------------------------------------------------------
// Ring look-up tables for the AI eval (ai-performance plan step 5):
// (slot, dir) pair each ring position looks at — same geometry as
// ringLook() in core.cpp (pos 0..2: S at slot pos; 3..5: W at 2,5,8;
// 6..8: N at 8,7,6; 9..11: E at 6,3,0). RING_LOOK_SLOT is the source for
// MIN_RING_STEPS below (what aiDistTerm reads); the host test
// test_ringLookTable (tests/test_core.cpp) asserts they stay in sync.
// 12 + 12 bytes.
// ---------------------------------------------------------------------------
const uint8_t RING_LOOK_SLOT[RING_POSITIONS] PROGMEM = {
    0, 1, 2, 2, 5, 8, 8, 7, 6, 6, 3, 0,
};
const uint8_t RING_LOOK_DIR[RING_POSITIONS] PROGMEM = {
    2, 2, 2, 3, 3, 3, 0, 0, 0, 1, 1, 1,
};

// ---------------------------------------------------------------------------
// Precomputed minimum ring steps for the AI eval distance term
// (aiDistTerm): MIN_RING_STEPS[ringPos][slot] = the fewest clockwise ring
// steps from ring position `ringPos` to a ring position that looks at
// `slot`, derived from RING_LOOK_SLOT above (same geometry as ringLook in
// core.cpp); 0xFF = no ring position looks at that slot (slot 4) and the
// term contributes 0 for it. Replaces aiDistTerm's per-eval 12-position
// scan with one lookup per detective — bit-identical scores, verified by
// test_ringLookTable (tests/test_core.cpp), which re-derives every entry.
// Generated offline from RING_LOOK_SLOT. 12*9 = 108 bytes.
// ---------------------------------------------------------------------------
const uint8_t MIN_RING_STEPS[RING_POSITIONS][TILE_COUNT] PROGMEM = {
    0,  1,  2,  10, 255, 4,  8,  7,  5,  // ring pos 0
    10, 0,  1,  9,  255, 3,  7,  6,  4,  // ring pos 1
    9,  11, 0,  8,  255, 2,  6,  5,  3,  // ring pos 2
    8,  10, 0,  7,  255, 1,  5,  4,  2,  // ring pos 3
    7,  9,  10, 6,  255, 0,  4,  3,  1,  // ring pos 4
    6,  8,  9,  5,  255, 11, 3,  2,  0,  // ring pos 5
    5,  7,  8,  4,  255, 10, 2,  1,  0,  // ring pos 6
    4,  6,  7,  3,  255, 9,  1,  0,  10, // ring pos 7
    3,  5,  6,  2,  255, 8,  0,  11, 9,  // ring pos 8
    2,  4,  5,  1,  255, 7,  0,  10, 8,  // ring pos 9
    1,  3,  4,  0,  255, 6,  10, 9,  7,  // ring pos 10
    0,  2,  3,  11, 255, 5,  9,  8,  6,  // ring pos 11
};

// ---------------------------------------------------------------------------
// Slot bit table: SLOT_BIT[s] = 1u << s for the nine board slots. Replaces
// the variable `1u << x` shifts in detectiveLos (core.cpp): AVR has no
// barrel shifter, a variable shift compiles to a loop of adds — and the
// LOS walk runs per detective per leaf, the hottest path in the eval.
// 9 * 2 = 18 bytes of flash. Read with pgm_read_word() (host fallback in
// this header).
// ---------------------------------------------------------------------------
const uint16_t SLOT_BIT[TILE_COUNT] PROGMEM = {
    1, 2, 4, 8, 16, 32, 64, 128, 256,
};

// ---------------------------------------------------------------------------
// Plan step 22 — UI strings (all PROGMEM; read via pgm_read_word/strlen_P
// or cast to __FlashStringHelper* for display.print).
// ---------------------------------------------------------------------------

// Start menu (gb.menu items).
const char optPlay[] PROGMEM = "Play";
const char optHelp[] PROGMEM = "Help";
const char *const startMenu[] PROGMEM = {optPlay, optHelp};

// Setup menu: choose the human's side — or "AI battle" (no human,
// both sides bot-driven, game over auto-restarts after AI_AUTO_MS).
const char optInvestigator[] PROGMEM = "Investigator";
const char optMrJack[] PROGMEM = "Mr Jack";
const char optAiBattle[] PROGMEM = "AI battle";
const char *const sideMenu[] PROGMEM = {optInvestigator, optMrJack,
                                        optAiBattle};

// Pause menu (BTN_C on the board).
const char optResume[] PROGMEM = "Resume";
const char optExit[] PROGMEM = "Exit";
const char *const pauseMenu[] PROGMEM = {optResume, optHelp, optExit};

// Help pages: a title (< 12 chars) and newline-delimited body text
// (<= 5 lines at font3x5). Each body line is centered when printed.
// \n = newline; individual PROGMEM arrays since PSTR/F are not allowed in
// global initializers; the page table's pointer members are read with
// pgm_read_word (top_cap pattern).
struct HelpPage {
    const char *title; // PROGMEM string
    const char *text;  // PROGMEM string
};

const char helpTitles[][12] PROGMEM = {
    "ABOUT",  "GOAL",       "TURNS",     "JOKER",    "ROTATE",  "ALIBI",
    "APPEAL", "DETECT WIN", "JACK WINS", "BOTH WIN", "CONTROLS"};

const char helpAbout[] PROGMEM = "Mr Jack Pocket:\n"
                                 "a 2 player game\n"
                                 "of deduction.\n"
                                 "9 suspects hide\n"
                                 "Mr Jack!";

const char helpGoal[] PROGMEM = "Detectives: only\n"
                                "1 suspect left =\n"
                                "win. Mr Jack: get\n"
                                "6 \35 in 8 turns.";

const char helpTurns[] PROGMEM = "4 tokens per turn:\n"
                                 "move detectives\n"
                                 "(1-2 steps), the\n"
                                 "joker, rotate or\n"
                                 "swap tiles, alibi.";

const char helpJoker[] PROGMEM = "The joker lets\n"
                                 "you move any\n"
                                 "detective one\n"
                                 "space clockwise.\n"
                                 "Mr Jack may pass.";

const char helpRotate[] PROGMEM = "Rotate any tile\n"
                                  "90, 180 or 270\n"
                                  "degrees. Cannot\n"
                                  "rotate the same\n"
                                  "tile twice.\n";

const char helpAlibi[] PROGMEM = "Alibi: draw a card\n"
                                 "The detective\n"
                                 "flips that suspect\n"
                                 "if still there.\n"
                                 "Mr Jack gains \35.";

const char helpAppeal[] PROGMEM = "After the 4th\n"
                                  "token, Mr Jack\n"
                                  "says if he is seen.\n"
                                  "Tiles flip;\n"
                                  "unseen: +1 \35.";

// Win-condition pages: detective win, Mr Jack win, and both goals in the
// same turn (rules.md §8: before turn 8 the game continues; at the end of
// turn 8 Mr Jack wins unless the detectives see him).
const char helpDetectWin[] PROGMEM = "Only one suspect\n"
                                     "left after the\n"
                                     "appeal? That one\n"
                                     "is Mr Jack - the\n"
                                     "detectives win!";

const char helpJackWin[] PROGMEM = "Mr Jack wins if\n"
                                   "he holds 6 \35 or more\n"
                                   "when appeal is done.";

const char helpBothWin[] PROGMEM = "Both goals at once?\n"
                                   "Before turn 8:\n"
                                   "play on.\n"
                                   "At turn 8: Jack\n"
                                   "wins unless seen!";

const char helpControls[] PROGMEM = "Arrows: cursor\n"
                                    "\25  confirm\n"
                                    " \26 cancel \n"
                                    "\27  menu   ";

const HelpPage helpPages[] PROGMEM = {
    {helpTitles[0], helpAbout},     {helpTitles[1], helpGoal},
    {helpTitles[2], helpTurns},     {helpTitles[3], helpJoker},
    {helpTitles[4], helpRotate},    {helpTitles[5], helpAlibi},
    {helpTitles[6], helpAppeal},    {helpTitles[7], helpDetectWin},
    {helpTitles[8], helpJackWin},   {helpTitles[9], helpBothWin},
    {helpTitles[10], helpControls},
};
#define NUM_HELP_PAGES (sizeof(helpPages) / sizeof(helpPages[0]))

// Help footer on every page: A/C goes back.
const char helpFooter[] PROGMEM = "\25 back";

// Victory jingles (ported from top_cap): word = (duration << 8) |
// (pitch << 2), durations in 20 FPS frames, pitch 63 = rest.
// Fast victory fanfare: C5 E5 G5 C6 - pause - G5 C6 (held).
const uint16_t patternVictory[] PROGMEM = {0x0268, 0x0278, 0x0288, 0x0298,
                                           0x02FC, 0x0288, 0x0698, 0x0000};
// Sad-trombone "wah wah waaah": descending semitones G5 F#5 F5, E5 held.
const uint16_t patternDefeat[] PROGMEM = {0x0388, 0x0384, 0x0380, 0x067C,
                                          0x0000};
// Appeal stingers (rules §6): the short "A-ha!" when the detectives see
// Mr Jack (staccato G5 -> held C6), and one low note of frustration when
// he stays hidden (G3). Each plays for 8 frames (400 ms).
const uint16_t patternAppealSeen[] PROGMEM = {0x0288, 0x0698, 0x0000};
const uint16_t patternAppealHidden[] PROGMEM = {0x0828, 0x0000};

#endif // MJP_PROGMEM_H
