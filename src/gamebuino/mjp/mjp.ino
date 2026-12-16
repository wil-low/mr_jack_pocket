#include "core.h"
#include "progmem.h"
#include "bitmap.h" // generated from art/*.png by tools/png2progmem.py
#include <Gamebuino.h>

// Mr. Jack Pocket — Gamebuino UI layer: phase state machine, input,
// rendering. All game logic lives in core.h/core.cpp.

extern const uint8_t font3x5[]; // 3x5 font (digits), part of the library

Gamebuino gb;
GameState gameState; // omniscient state; UI must mask Mr. Jack's secrets

enum class Phase : uint8_t {
    Title,    // title screen / start menu
    Setup,    // pre-game: choose options
    Playing,  // the manhunt + appeal for witnesses
    GameOver,
    Help,
};

Phase phase = Phase::Title;

// Fixed dev seed so the Step 18 sim eyeball check is reproducible.
// TODO(step 22): seed from pickRandomSeed() once the menu starts games.
static const uint32_t DEV_SEED = 0x4D4A5031u;

// Board geometry in px: 3x3 tiles of 13x13 with a 1px gap (pitch 14),
// matching tile.png. The 12 ring positions hug the board (progmem.h
// diagram); detectives are 3x2 sprites, tokens are 7x7 frames in a
// column right of the ring. Placement is approximate on purpose —
// eyeball-corrected in the simulator (Step 18).
#define BOARD_X 19
#define BOARD_Y 3
#define PITCH 14
#define TOKEN_X 68
#define TOKEN_Y0 2
#define TOKEN_STEP 11

// The tile art's wall faces north; rotate it so the wall faces wallDir.
// Library mapping verified: ROTCW sends north->east, ROT180 south,
// ROTCCW west.
static uint8_t tileRotation(uint8_t wallDir) {
    return (uint8_t)((4 - wallDir) & 3);
}

// Suspect side up: white 7x7 rect in the tile centre + the suspect
// number (1-9) as a black 3x5 digit centred in the rect (asset-sheet
// spec; offsets pixel-verified against the sheet).
static void drawSuspectFace(uint8_t x, uint8_t y, uint8_t suspect) {
    gb.display.setColor(WHITE);
    gb.display.fillRect(x + 3, y + 3, 7, 7);
    gb.display.setColor(BLACK); // bgcolor==color: drawChar skips bg fill
    gb.display.drawChar(x + 5, y + 4, (unsigned char)('1' + suspect), 1);
}

// Token face icon inside the 7x7 frame, centred (3x3 icons at +2,+2;
// 3x2 sprites at +2,+2 as well).
static void drawTokenFace(uint8_t x, uint8_t y, uint8_t face) {
    const uint8_t *icon;
    switch (face) {
    case ActionMoveHolmes: icon = bmp_holmes; break;
    case ActionMoveWatson: icon = bmp_watson; break;
    case ActionMoveToby:   icon = bmp_toby;   break;
    case ActionJoker:      icon = bmp_joker;  break;
    case ActionRotation:   icon = bmp_action_rotation; break;
    case ActionExchange:   icon = bmp_action_exchange; break;
    case ActionAlibi:      icon = bmp_action_alibi;    break;
    default:               return; // no face drawn for unknown kinds
    }
    gb.display.drawBitmap(x + 2, y + 2, icon, NOROT, NOFLIP);
}

static void drawBoard() {
    // Tiles: art rotated by wallDir; the suspect side gets the white
    // rect + digit, the empty side is plain art (rules §2.1: flip =
    // identity, only suspectUp changes).
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        uint8_t x = BOARD_X + (s % 3) * PITCH;
        uint8_t y = BOARD_Y + (s / 3) * PITCH;
        gb.display.drawBitmap(x, y, bmp_tile,
                              tileRotation(gameState.board[s].wallDir),
                              NOFLIP);
        if (gameState.board[s].suspectUp) {
            drawSuspectFace(x, y, gameState.board[s].suspect);
        }
    }

    // Detective tokens on the 12 ring positions. Detectives sharing a
    // position fan out along the ring tangent: k-th of n sits at
    // k*4-(n-1)*2 px (x on top/bottom, y on left/right); n=3 gives the
    // -4/0/+4 stack shown on the asset sheet.
    for (uint8_t pos = 0; pos < RING_POSITIONS; pos++) {
        uint8_t n = 0;
        uint8_t order[DETECTIVE_COUNT];
        for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
            if (gameState.detectives[d] == pos) order[n++] = d;
        }
        for (uint8_t k = 0; k < n; k++) {
            int8_t off = (int8_t)(k * 4 - (int8_t)(n - 1) * 2);
            uint8_t x;
            int8_t y;
            if (pos <= 2) { // top edge, above column pos
                x = BOARD_X + pos * PITCH + 5 + off; // 3px sprite centred
                y = BOARD_Y - 3;
            } else if (pos <= 5) { // right edge, beside row pos-3
                x = BOARD_X + 2 * PITCH + 14; // 1px gap right of the board
                y = BOARD_Y + (pos - 3) * PITCH + 5 + off;
            } else if (pos <= 8) { // bottom edge, below column 8-pos
                x = BOARD_X + (8 - pos) * PITCH + 5 + off;
                y = BOARD_Y + 2 * PITCH + 14;
            } else { // left edge, beside row 11-pos
                x = BOARD_X - 4; // 1px gap left of the board
                y = BOARD_Y + (11 - pos) * PITCH + 5 + off;
            }
            const uint8_t *sprite =
                (order[k] == 0) ? bmp_holmes
                : (order[k] == 1) ? bmp_watson
                                  : bmp_toby;
            gb.display.drawBitmap(x, y, sprite, NOROT, NOFLIP);
        }
    }

    // The 4 action tokens, parity-correct side up (rules §5.1), in a
    // column right of the ring.
    for (uint8_t i = 0; i < TOKEN_COUNT; i++) {
        uint8_t x = TOKEN_X;
        uint8_t y = TOKEN_Y0 + i * TOKEN_STEP;
        gb.display.drawBitmap(x, y, bmp_token_action, NOROT, NOFLIP);
        uint8_t face = pgm_read_byte(
            &TOKEN_PAIRING[2 * i + ((gameState.tokenUp >> i) & 1)]);
        drawTokenFace(x, y, face);
    }
}

void setup() {
    gb.begin();
    gb.display.setFont(font3x5); // 3x5 digits for suspect faces
    initGame(&gameState, DEV_SEED);
    // TODO(step 22): title screen + menu; jump straight into the game
    // for now so the board is on screen for the Step 18 sim eyeball.
    phase = Phase::Playing;
}

void loop() {
    if (gb.update()) {
        switch (phase) {
        case Phase::Title:
        case Phase::Setup:
        case Phase::GameOver:
        case Phase::Help:
            // TODO: per-phase input handling and drawing
            break;
        case Phase::Playing:
            drawBoard();
            break;
        }
    }
}