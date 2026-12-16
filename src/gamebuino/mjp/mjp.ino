#include "core.h"
#include "progmem.h"
#include "bitmap.h" // generated from art/*.png by tools/png2progmem.py
#include <Gamebuino.h>

// Mr. Jack Pocket — Gamebuino UI layer: phase state machine, input,
// rendering. All game logic lives in core.h/core.cpp.
//
// STUB FILE: only the skeleton so the project builds.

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

void setup() {
    gb.begin();
    // TODO: load settings, show title, start menu
}

void loop() {
    if (gb.update()) {
        switch (phase) {
        case Phase::Title:
        case Phase::Setup:
        case Phase::Playing:
        case Phase::GameOver:
        case Phase::Help:
            // TODO: per-phase input handling and drawing
            break;
        }
    }
}