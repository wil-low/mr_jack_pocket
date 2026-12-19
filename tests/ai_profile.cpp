// Host profiling harness: play AI-vs-AI games and profile where the CPU
// time goes. Built with -pg for gprof (host-side profiling only; never
// part of the sketch build). Usage:
//
//   g++ -O2 -pg -g -std=c++17 -I ../src/gamebuino/mjp ai_profile.cpp \
//       ../src/gamebuino/mjp/core.cpp ../src/gamebuino/mjp/ai.cpp \
//       ../src/gamebuino/mjp/nn.cpp ../src/gamebuino/mjp/nnfeat.cpp \
//       -o /tmp/mjp_profile
//   cd /tmp && ./mjp_profile [level] [games] [seedBase]
//   gprof ./mjp_profile gmon.out | head -40
//
// Games mirror ai_matrix.cpp: same game loop, same driver-pick logic,
// same truthful appeals — only the level and seat assignment change.
// Level vs itself (mirror) so both sides run identical search code and
// the profile reflects the real search workload.
#include "core.h"
#include "ai.h"

#include <cstdio>
#include <cstdlib>

#define MAX_STEPS 64

static Player driverPicker(const GameState &s) {
    uint8_t used = (uint8_t)__builtin_popcount((unsigned)s.tokensUsed);
    Player starter = (s.turn & 1) ? Investigator : MrJack;
    if (used == 0 || used == 3) return starter;
    return starter == Investigator ? MrJack : Investigator;
}

static int playGame(GameState *s, int level, uint32_t seed) {
    initGame(s, seed);
    for (int step = 0; step < MAX_STEPS && !gameFinished(*s); step++) {
        if (s->tokensUsed == 0xF) {
            appealForWitnesses(s, isJackVisible(*s));
            continue;
        }
        (void)driverPicker(*s);
        AIConfig cfg;
        cfg.level = (uint8_t)level;
        cfg.depth = 0;
        Move m;
        aiChooseMove(s, cfg, &m);
        if (m == MJP_MOVE_INVALID) return -1;
        if (!applyMove(s, m)) return -1;
    }
    return gameFinished(*s) ? 1 : -1;
}

int main(int argc, char **argv) {
    int level = argc > 1 ? atoi(argv[1]) : 3;
    int games = argc > 2 ? atoi(argv[2]) : 4;
    uint32_t seedBase = argc > 3 ? (uint32_t)atoi(argv[3]) : 1000u;

    GameState s;
    int ok = 0;
    for (int g = 0; g < games; g++) {
        if (playGame(&s, level, seedBase + (uint32_t)g) < 0) {
            fprintf(stderr, "game %d broken\n", g);
            return 1;
        }
        ok++;
    }
    printf("level %d mirror: %d/%d games finished\n", level, ok, games);
    return 0;
}