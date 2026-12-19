// Eval-weight tuning harness (track 1 of doc/strategy.md § "ML
// feasibility" — offline weight tuning, no NN on device). Plays mirror
// games at one AI level with the CANDIDATE seat using a weight set from a
// file and the BASELINE seat the shipped defaults, so the candidate's win
// rate isolates the eval change (same level, same seeds, both seats via
// swap). Driven by tests/tune_weights.py (CEM over the weights); one line
// of output per invocation so the driver can parse it.
//
// usage: ai_tune <weights.txt> <level> <games> [swap] [seedBase]
//   weights.txt: 15 whitespace-separated integers —
//     hourglassW distW clusterW groupW paceW shield[0..9]
//   swap: 1 -> the candidate seat is Mr Jack (default: Investigator).
//   seedBase: first game seed (default 1000); seeds are seedBase..+games-1.
// Output: CAND wins=<w> losses=<l> timeouts=<t> games=<g>
//
// Game loop mirrors ai_matrix.cpp (same picker derivation, truthful
// appeal, step guard). The only addition: g_evalTuning is swapped to the
// candidate set before the candidate seat's aiChooseMove and to the
// defaults before the baseline's — the search code reads the weights
// through the pointer (MJP_EVAL_TUNABLE build of ai.cpp).
#include "core.h"
#include "ai.h"

#include <cstdio>
#include <cstdlib>

#define MAX_STEPS 64  // same step guard as ai_matrix.cpp

static Player driverPicker(const GameState &s) {
    uint8_t used = (uint8_t)__builtin_popcount((unsigned)s.tokensUsed);
    Player starter = (s.turn & 1) ? Investigator : MrJack;
    if (used == 0 || used == 3) return starter;
    return starter == Investigator ? MrJack : Investigator;
}

// Load the 15-integer weight file into `t`. Returns false on bad input.
static bool loadWeights(const char *path, EvalTuning *t) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    int vals[15];
    for (int i = 0; i < 15; i++) {
        if (fscanf(f, "%d", &vals[i]) != 1) {
            fclose(f);
            return false;
        }
    }
    fclose(f);
    t->hourglassW = vals[0];
    t->distW = vals[1];
    t->clusterW = vals[2];
    t->groupW = vals[3];
    t->paceW = vals[4];
    for (int i = 0; i < 10; i++) t->shield[i] = (uint8_t)vals[5 + i];
    return true;
}

// Play one full game. Candidate seat = MrJack when aiIsJack, else the
// Investigator. Returns 1 = candidate seat won, 0 = baseline won,
// -1 = broken/timeout (counts as a loss for the candidate).
static int playGame(GameState *s, EvalTuning *cand, EvalTuning *base,
                    int level, uint32_t seed, bool aiIsJack) {
    initGame(s, seed);
    for (int step = 0; step < MAX_STEPS && !gameFinished(*s); step++) {
        if (s->tokensUsed == 0xF) {  // Manhunt done -> appeal (§6)
            appealForWitnesses(s, isJackVisible(*s));  // truthful
            continue;
        }
        bool candSide = (driverPicker(*s) == MrJack) == aiIsJack;
        g_evalTuning = candSide ? cand : base;
        AIConfig cfg;
        cfg.level = (uint8_t)level;
        cfg.depth = 0;  // derive depth from level (capped internally)
        Move m;
        aiChooseMove(s, cfg, &m);
        if (m == MJP_MOVE_INVALID) return -1;
        if (!applyMove(s, m)) return -1;
    }
    if (!gameFinished(*s)) return -1;
    Player candPlayer = aiIsJack ? MrJack : Investigator;
    return winner(*s) == candPlayer ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr,
                "usage: %s <weights.txt> <level> <games> "
                "[swap: candidate plays MrJack] [seedBase]\n",
                argv[0]);
        return 2;
    }
    EvalTuning cand, base;
    if (!loadWeights(argv[1], &cand)) {
        fprintf(stderr, "bad weights file: %s\n", argv[1]);
        return 2;
    }
    mjpEvalTuningInit();
    base = *g_evalTuning;  // shipped defaults as the baseline seat
    int level = atoi(argv[2]);
    int games = atoi(argv[3]);
    bool aiIsJack = argc > 4 && atoi(argv[4]) == 1;
    uint32_t seedBase = argc > 5 ? (uint32_t)atoi(argv[5]) : 1000u;

    int wins = 0, losses = 0, timeouts = 0;
    GameState s;
    for (int g = 0; g < games; g++) {
        int r = playGame(&s, &cand, &base, level, seedBase + (uint32_t)g,
                         aiIsJack);
        if (r == 1)
            wins++;
        else if (r == 0)
            losses++;
        else
            timeouts++;
    }
    printf("CAND wins=%d losses=%d timeouts=%d games=%d\n", wins, losses,
           timeouts, games);
    return 0;
}