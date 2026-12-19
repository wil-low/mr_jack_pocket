// AI strength matrix (plan step 16, mirroring the top_cap pattern):
// play AI level (one seat) against opponent level (the other seat) over
// fixed seeds and report win/loss/timeout, optionally asserting win-rate
// thresholds. No crashes/timeouts allowed: every move must apply, every
// game must finish within the step guard.
//
// Game loop per seed: initGame(seed), then per turn the current picker
// (derived from turn parity + tokensUsed, mirroring rules §5.1/§5.2 pick
// order: starter, other, other, starter) chooses via aiChooseMove with
// its side's level; after all 4 tokens are consumed the appeal for
// witnesses ends the turn. Appeal claim: TRUTHFUL (isJackVisible) for
// both seats — the step-15 skeleton exposes no claim decision to the
// caller, and bluffing is a UI/AI concern beyond it; lying can flip
// Mr. Jack's own tile, so the truthful baseline keeps the matrix about
// move strength only.
//
// Seat: swap=1 makes the AI play Mr. Jack (even-turn starter), the
// default seat is the Investigator. Win attribution: winner() once
// gameFinished().
//
// Levels are plain integers: 1-5 are search depths, 0 is random, and
// 7 = AI_LEVEL_NN (the int8 policy net, ml-plan steps 7/9). NN cells
// carry no win thresholds — weights are retrained each expert-iteration
// round (ml-plan step 11), so only termination + no-crash is guarded.
#include "core.h"
#include "ai.h"

#include <cstdio>
#include <cstdlib>

// Step guard: a game needs at most MAX_TURNS x (4 moves + 1 appeal) = 40
// steps; exceeding this means a crash/timeout (plan step 16 asserts).
#define MAX_STEPS 64

// Current picker from turn parity + consumed tokens (rules §5.1/§5.2:
// starter, other, other, starter). currentPicker in core.cpp is static;
// this mirrors it exactly.
static Player driverPicker(const GameState &s) {
    uint8_t used = (uint8_t)__builtin_popcount((unsigned)s.tokensUsed);
    Player starter = (s.turn & 1) ? Investigator : MrJack;
    if (used == 0 || used == 3) return starter;
    return starter == Investigator ? MrJack : Investigator;
}

// Play one full game. Returns 1 = AI side won, 0 = opponent won,
// -1 = timeout (step guard hit before gameFinished). On -1 the game is
// broken for matrix purposes.
static int playGame(GameState *s, int aiLevel, int oppLevel, uint32_t seed,
                    bool aiIsJack) {
    initGame(s, seed);
    for (int step = 0; step < MAX_STEPS && !gameFinished(*s); step++) {
        if (s->tokensUsed == 0xF) {  // Manhunt done -> appeal (§6)
            appealForWitnesses(s, isJackVisible(*s));  // truthful
            continue;
        }
        bool aiSide = (driverPicker(*s) == MrJack) == aiIsJack;
        AIConfig cfg;
        cfg.level = (uint8_t)(aiSide ? aiLevel : oppLevel);
        cfg.depth = 0;  // derive depth from level (capped internally)
        Move m;
        aiChooseMove(s, cfg, &m);
        if (m == MJP_MOVE_INVALID) return -1;  // tokens left: broken
        if (!applyMove(s, m)) return -1;        // enumerated legal: broken
    }
    if (!gameFinished(*s)) return -1;  // timeout
    return winner(*s) == (aiIsJack ? MrJack : Investigator) ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr,
                "usage: %s <aiLevel> <oppLevel> <games> "
                "[swap: ai plays MrJack] [seedBase] [minWins] [maxWins]\n",
                argv[0]);
        return 2;
    }
    int aiLevel = atoi(argv[1]);
    int oppLevel = atoi(argv[2]);
    int games = atoi(argv[3]);
    bool aiIsJack = argc > 4 && atoi(argv[4]) == 1;
    uint32_t seedBase = argc > 5 ? (uint32_t)atoi(argv[5]) : 1000u;
    int minWins = argc > 6 ? atoi(argv[6]) : -1;
    int maxWins = argc > 7 ? atoi(argv[7]) : -1;

    GameState s;
    int aiWins = 0, oppWins = 0, timeouts = 0;
    for (int g = 0; g < games; g++) {
        int r = playGame(&s, aiLevel, oppLevel, seedBase + (uint32_t)g,
                         aiIsJack);
        if (r == -1)
            timeouts++;
        else if (r == 1)
            aiWins++;
        else
            oppWins++;
    }
    printf("ai=%d%s opp=%d games=%d seeds=%u..: aiWins=%d oppWins=%d "
           "timeouts=%d\n",
           aiLevel, aiIsJack ? " (MrJack)" : " (Investigator)", oppLevel,
           games, seedBase, aiWins, oppWins, timeouts);

    // Thresholds (plan step 16: assert win rates + no crashes/timeouts).
    int bad = timeouts;  // any timeout is a failure
    if (minWins >= 0 && aiWins < minWins) bad++;
    if (maxWins >= 0 && aiWins > maxWins) bad++;
    if (bad) {
        printf("MATRIX FAIL: thresholds violated\n");
        return 1;
    }
    return 0;
}