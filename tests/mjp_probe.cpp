// Host probe: simulate turn 1 of Mr. Jack Pocket with the sketch's DEV_SEED
// and emit the key sequence the human (Investigator) picks need, so the
// simulator run can reach the Appeal for Witnesses screen. Mirrors
// mjp.ino's handlePick/buildAiKeys cursor logic exactly. Debug tool, not
// part of run.sh. Build/run from tests/:
//
//   g++ -std=c++17 -Wall -Wextra -I ../src/gamebuino/mjp mjp_probe.cpp
//       ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/ai.cpp \
//       ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/nnfeat.cpp \
//       -o /tmp/mjp_probe
//   /tmp/mjp_probe
#include "core.h"
#include "ai.h"
#include "progmem.h"
#include <stdio.h>
#include <string.h>

static const uint32_t DEV_SEED = 0x4D4A5031u;
static const AIConfig AI_JACK = {2, 2}; // matches mjp.ino

static uint8_t faceOf(uint8_t tokenUp, uint8_t slot) {
    return pgm_read_byte(
        &TOKEN_PAIRING[2 * slot + ((tokenUp >> slot) & 1)]);
}

// Buttons as printable names.
static const char *keyName(uint8_t k) {
    switch (k) {
    case 1: return "A";
    case 2: return "B";
    case 3: return "UP";
    case 4: return "DOWN";
    case 5: return "LEFT";
    case 6: return "RIGHT";
    default: return "?";
    }
}
// Probe-local key codes — used only by keyName() to print names; they
// are NOT the Gamebuino firmware IDs (those are orientation-dependent:
// BTN_LEFT=0 in the default orientation, see settings.c). The PK_ prefix
// keeps these names distinct from the library's BTN_* so this file can
// never shadow them if it ever includes the Gamebuino headers.
#define PK_A 1
#define PK_UP 3
#define PK_DOWN 4
#define PK_LEFT 5
#define PK_RIGHT 6

// Simulated cursor state for key emission (mirrors resetPickCursor +
// moveTokenCursor + handlePick transitions).
static uint8_t curSlot; // first unconsumed slot (reset state)

static void emitKeys(uint8_t *buf, int *n, uint8_t k) { buf[(*n)++] = k; }

// moveTokenCursor(+1): advance to next unconsumed slot, skipping consumed.
static uint8_t nextUnconsumed(const GameState &s, uint8_t from) {
    uint8_t t = from;
    for (int i = 0; i < 4; i++) {
        t = (uint8_t)((t + 1) % 4);
        if (!((s.tokensUsed >> t) & 1u)) return t;
    }
    return from;
}

// Keys to walk the token cursor from `from` to `slot`.
static void tokenNavKeys(const GameState &s, uint8_t from, uint8_t slot,
                         uint8_t *buf, int *n) {
    uint8_t t = from;
    while (t != slot) {
        emitKeys(buf, n, PK_DOWN);
        t = nextUnconsumed(s, t);
    }
}

// queueTileNav: from -> to on the 3x3 board (wrap-around).
static void tileNavKeys(uint8_t from, uint8_t to, uint8_t *buf, int *n) {
    int8_t dx = (int8_t)((to % 3 + 3 - from % 3) % 3);
    int8_t dy = (int8_t)((to / 3 + 3 - from / 3) % 3);
    if (dx == 1) emitKeys(buf, n, PK_RIGHT);
    else if (dx == 2) emitKeys(buf, n, PK_LEFT);
    if (dy == 1) emitKeys(buf, n, PK_DOWN);
    else if (dy == 2) emitKeys(buf, n, PK_UP);
}

// Simplest legal human move for the current state, scanning unconsumed
// slots in order; fills *move and returns the slot index, or -1.
static int humanPick(const GameState &s, Move *move) {
    for (uint8_t t = 0; t < 4; t++) {
        if ((s.tokensUsed >> t) & 1u) continue;
        uint8_t face = faceOf(s.tokenUp, t);
        Move m;
        m.action = face;
        m.targetA = 0;
        m.targetB = 0;
        switch (face) {
        case ActionMoveHolmes:
        case ActionMoveWatson:
        case ActionMoveToby:
            m.targetA = (uint8_t)(face - ActionMoveHolmes);
            m.targetB = 1;
            if (isLegalMove(s, m)) { *move = m; return (int)t; }
            m.targetB = 2;
            if (isLegalMove(s, m)) { *move = m; return (int)t; }
            break;
        case ActionJoker:
            m.targetA = 0;
            m.targetB = 1;
            if (isLegalMove(s, m)) { *move = m; return (int)t; }
            break;
        case ActionRotation:
            for (uint8_t tile = 0; tile < 9; tile++) {
                m.targetA = tile;
                m.targetB = 1;
                if (isLegalMove(s, m)) { *move = m; return (int)t; }
            }
            break;
        case ActionExchange:
            m.targetA = 0;
            m.targetB = 1;
            if (isLegalMove(s, m)) { *move = m; return (int)t; }
            break;
        case ActionAlibi:
            if (isLegalMove(s, m)) { *move = m; return (int)t; }
            break;
        default:
            break;
        }
    }
    return -1;
}

int main() {
    GameState s;
    initGame(&s, DEV_SEED);
    printf("tokensUp faces:");
    for (uint8_t t = 0; t < 4; t++)
        printf(" %d:%u", t, faceOf(s.tokenUp, t));
    printf("\n");

    uint8_t keys[20];
    int n;
    while ((s.tokensUsed & 0xFu) != 0xFu) {
        Move move;
        int slot = -1;
        if (currentPicker(s) == MrJack) {
            aiChooseMove(&s, AI_JACK, &move);
            printf("pick: MrJack  action=%u a=%u b=%u (AI auto-plays)\n",
                   move.action, move.targetA, move.targetB);
            if (!applyMove(&s, move)) {
                printf("!! AI move rejected\n");
                return 1;
            }
        } else {
            n = 0;
            memset(keys, 0, sizeof(keys));
            slot = humanPick(s, &move);
            if (slot < 0) {
                printf("!! no legal human move\n");
                return 1;
            }
            curSlot = 0;
            for (uint8_t t = 0; t < 4; t++)
                if (!((s.tokensUsed >> t) & 1u)) { curSlot = t; break; }
            tokenNavKeys(s, curSlot, (uint8_t)slot, keys, &n);
            emitKeys(keys, &n, PK_A); // confirm token
            switch (move.action) {
            case ActionMoveHolmes:
            case ActionMoveWatson:
            case ActionMoveToby:
                if (move.targetB == 2) emitKeys(keys, &n, PK_UP);
                emitKeys(keys, &n, PK_A);
                break;
            case ActionJoker:
                for (uint8_t i = 0; i < move.targetA; i++)
                    emitKeys(keys, &n, PK_DOWN);
                emitKeys(keys, &n, PK_A);
                break;
            case ActionRotation:
                tileNavKeys(0, move.targetA, keys, &n);
                emitKeys(keys, &n, PK_A); // -> PickTurns
                for (uint8_t i = 1; i < move.targetB; i++)
                    emitKeys(keys, &n, PK_UP);
                emitKeys(keys, &n, PK_A);
                break;
            case ActionExchange:
                tileNavKeys(0, move.targetA, keys, &n);
                emitKeys(keys, &n, PK_A); // -> Tile2
                tileNavKeys((uint8_t)((move.targetA + 1) % 9), move.targetB,
                            keys, &n);
                emitKeys(keys, &n, PK_A);
                break;
            case ActionAlibi:
                break; // handlePick consumes it on the token-confirm A
            default:
                break;
            }
            printf("pick: human   action=%u a=%u b=%u keys=", move.action,
                   move.targetA, move.targetB);
            for (int i = 0; i < n; i++) printf("%s ", keyName(keys[i]));
            printf("\n");
            if (!applyMove(&s, move)) {
                printf("!! human move rejected\n");
                return 1;
            }
        }
        printf("  tokensUsed=%04x\n", s.tokensUsed);
    }
    printf("manhunt complete; jackVisible=%d\n", isJackVisible(s) ? 1 : 0);
    return 0;
}