// NN dataset generator (ml-plan step 3; expert-iteration mode added in
// step 11). Two generation modes (mirrors ai_matrix.cpp's playGame loop):
//   teacher mode (default): depth-4 teacher on BOTH sides;
//   expert mode (--expert): the NN policy level (AI_LEVEL_NN) plays the
//     game — the state distribution is the net's own — while the depth-4
//     teacher labels every pick (expert iteration, doc/ml-plan.md step
//     11). The recorded teacherMove is the LABEL only; the move applied
//     is the NN's pick (aiChooseMove at AI_LEVEL_NN).
// Both modes record one fixed-width dataset row per pick:
//   - the encoded input (nnfeat, no-peek by seat),
//   - the picking seat,
//   - the exact root scores + move list (mjpAiRootScores, full window;
//     always Mr Jack's perspective — he maximises, the Investigator
//     minimises, mirroring aiChooseMove's maximizing split),
//   - the teacher's move (first argmax of the scores from the PICKING
//     SEAT's perspective — i.e. argmin of the stored scores when the
//     Investigator picks; deterministic, first-max tie-break —
//     training targets the score vector anyway, and step 4 validates
//     against this same argmax).
//
// Usage:
//   nn_data <out.bin> <games> <seedBase> [--append] [--expert]
//
// Parallel shards: run one process per seed range into its own file, then
// concatenate — keep the FIRST file's header and drop the rest:
//   head -c 32 shard0.bin > all.bin
//   for f in shard1.bin shard2.bin; do tail -c +33 "$f" >> all.bin; done
// (--append skips the header, for appending to an existing dataset.)
//
// Binary format (host layout, little-endian x86-64):
//   header (32 bytes):
//     uint32 magic     'M','J','P','D' (0x44504A4D)
//     uint32 version   2 (see MJPNN_VERSION below)
//     uint32 inputSize MJP_NN_INPUT_SIZE
//     uint32 recordSize (bytes per row, fixed)
//     uint32 source    dataset provenance (MJPNN_SRC_* below)
//     uint32 reserved[3]  zero — keeps the header at the documented
//                         32 bytes (shard concat keeps `head -c 32`)
//   record (recordSize bytes), repeated:
//     uint8  input[MJP_NN_INPUT_SIZE]   encoded state (nnfeat.h layout)
//     uint8  seat                       picking seat (0=Inv, 1=MrJack)
//     uint8  count                      number of scored moves (> 0)
//     uint8  teacherMove                the move applied (argmax score)
//     uint8  moves[74]                  Move per slot, 0xFF when unused
//     int16  scores[74]                 Mr Jack's perspective, 0 when unused
//
// Sanity checks (plan step 3): every row has count > 0, all recorded moves
// are legal before apply, no invalid moves, row count == picks played, and
// every game terminates within the step guard. Violations exit non-zero.
#include "ai.h"
#include "core.h"
#include "nnfeat.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define MJPNN_MAGIC 0x44504A4Du // 'M','J','P','D'
// Version 2: teacher-move direction fix — v1 recorded the plain argmax of
// the Mr-Jack-perspective scores even on Investigator picks, which handed
// the Investigator Mr Jack's favourite move (wrong labels AND a skewed
// self-play distribution). v1 datasets are invalid; regenerate.
#define MJPNN_VERSION 2u

// Dataset provenance (header word 4, `source`). The record layout is
// identical in both modes — the difference is WHO plays the game: the
// teacher (expert-iteration targets are still the teacher's root scores,
// so nn_train.py consumes both the same way), but the state distribution
// differs, and expert rounds must not be confused with teacher data.
#define MJPNN_SRC_TEACHER 0u // depth-4 teacher on both sides (step 3)
#define MJPNN_SRC_EXPERT  1u // NN plays, teacher labels (step 11)

// Step guard: a game needs at most MAX_TURNS x (4 moves + 1 appeal) = 40
// steps (same as ai_matrix.cpp); exceeding it means a broken game.
#define MAX_STEPS 64

// Fixed record layout (see header comment above).
#define NN_REC_INPUT MJP_NN_INPUT_SIZE
#define NN_REC_MOVES MJP_MOVE_COUNT
#define NN_RECORD_SIZE                                                              \
    (NN_REC_INPUT + 3 + NN_REC_MOVES * 3) // input + seat/count/teacher + 3 B/move

struct NnHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t inputSize;
    uint32_t recordSize;
    uint32_t source;      // MJPNN_SRC_TEACHER / MJPNN_SRC_EXPERT
    uint32_t reserved[3]; // keep the header at the documented 32 bytes
};

// Depth-4 teacher config (ml-plan step 3): level 4, depth derived as in
// aiChooseMove (capped internally).
static AIConfig cfg4() {
    AIConfig cfg;
    cfg.level = 4;
    cfg.depth = 0;
    return cfg;
}

// Current picker from turn parity + consumed tokens (rules §5.1/§5.2);
// currentPicker() in core.cpp is the same derivation, exposed for the UI
// and test drivers (mirrors ai_matrix.cpp's driverPicker).
static Player pickSeat(const GameState &s) { return currentPicker(s); }

// NN-policy config for expert mode (ml-plan step 11): level AI_LEVEL_NN,
// depth ignored by the NN path (aiChooseMove).
static AIConfig cfgNN() {
    AIConfig cfg;
    cfg.level = AI_LEVEL_NN;
    cfg.depth = 0;
    return cfg;
}

// Play one game, recording one row per pick into out[]. In teacher mode
// the recorded teacherMove is also the move APPLIED; in expert mode the
// NN's pick is applied and teacherMove is the label only. Returns the
// number of rows written, or -1 on a broken/timeout game.
static long playGame(GameState *s, uint32_t seed, FILE *out, long rowCount,
                     bool expert) {
    initGame(s, seed);
    for (int step = 0; step < MAX_STEPS && !gameFinished(*s); step++) {
        if (s->tokensUsed == 0xF) { // Manhunt done -> appeal (§6), truthful
            appealForWitnesses(s, isJackVisible(*s));
            continue;
        }
        Player seat = pickSeat(*s);
        // Exact root scores for every legal move (full window, no-peek
        // split inside the hook). The hook never advances the RNG.
        Move moves[NN_REC_MOVES];
        int16_t scores[NN_REC_MOVES];
        uint8_t count = 0;
        mjpAiRootScores(s, cfg4(), moves, scores, &count);
        if (count == 0) return -1; // tokens left: nothing legal => broken
        // Dedup: interchangeable tokens (two Rotation slots) can emit the
        // same canonical move twice; scores must agree (same child state).
        uint8_t uniq[MJP_MOVE_COUNT];
        int16_t uscore[MJP_MOVE_COUNT];
        uint8_t nu = 0;
        for (uint8_t i = 0; i < count; i++) {
            bool dup = false;
            for (uint8_t j = 0; j < nu; j++) {
                if (uniq[j] == moves[i]) {
                    dup = true;
                    if (uscore[j] != scores[i]) return -1; // dup disagrees
                }
            }
            if (!dup) {
                uniq[nu] = moves[i];
                uscore[nu] = scores[i];
                nu++;
            }
        }
        memcpy(moves, uniq, nu);
        memcpy(scores, uscore, nu * sizeof(int16_t));
        count = nu;
        // Teacher move: first argmax of the exact scores from the PICKING
        // SEAT's perspective. The stored scores are Mr Jack's (he
        // maximises), so the Investigator minimises them — a plain argmax
        // would pick Mr Jack's favourite move on Investigator turns.
        uint8_t best = 0;
        for (uint8_t i = 1; i < count; i++) {
            bool better = (seat == MrJack) ? (scores[i] > scores[best])
                                           : (scores[i] < scores[best]);
            if (better) best = i;
        }
        Move teacherMove = moves[best];
        if (teacherMove == MJP_MOVE_INVALID || !isLegalMove(*s, teacherMove))
            return -1; // invalid move recorded: broken

        // Encode for the picking seat (no-peek: the encoder zeroes the
        // secret block for the Investigator seat).
        uint8_t input[MJP_NN_INPUT_SIZE];
        mjpNnEncode(*s, seat, input);

        // Fixed-width record: unused move slots get 0xFF / score 0.
        uint8_t rec[NN_RECORD_SIZE];
        memcpy(rec, input, NN_REC_INPUT);
        rec[NN_REC_INPUT] = (uint8_t)seat;
        rec[NN_REC_INPUT + 1] = count;
        rec[NN_REC_INPUT + 2] = teacherMove;
        for (int i = 0; i < NN_REC_MOVES; i++) {
            if (i < (int)count) {
                rec[NN_REC_INPUT + 3 + i * 3 + 0] = moves[i];
                uint16_t sc = (uint16_t)scores[i]; // two's complement
                rec[NN_REC_INPUT + 3 + i * 3 + 1] = (uint8_t)(sc & 0xFF);
                rec[NN_REC_INPUT + 3 + i * 3 + 2] = (uint8_t)(sc >> 8);
            } else {
                rec[NN_REC_INPUT + 3 + i * 3 + 0] = MJP_MOVE_INVALID;
                rec[NN_REC_INPUT + 3 + i * 3 + 1] = 0;
                rec[NN_REC_INPUT + 3 + i * 3 + 2] = 0;
            }
        }
        if (fwrite(rec, 1, NN_RECORD_SIZE, out) != NN_RECORD_SIZE) return -1;
        rowCount++;

        if (expert) {
            // Expert iteration: the NET plays the game (its own state
            // distribution), the teacher scores above are the label.
            Move nnMove = MJP_MOVE_INVALID;
            aiChooseMove(s, cfgNN(), &nnMove, nullptr);
            if (nnMove == MJP_MOVE_INVALID || !isLegalMove(*s, nnMove))
                return -1; // NN produced no legal move: broken
            if (!applyMove(s, nnMove)) return -1; // was legal: broken
        } else {
            if (!applyMove(s, teacherMove)) return -1; // was legal: broken
        }
    }
    if (!gameFinished(*s)) return -1; // timeout
    return rowCount;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr,
                "usage: %s <out.bin> <games> <seedBase> [--append] "
                "[--expert]\n",
                argv[0]);
        return 2;
    }
    const char *path = argv[1];
    int games = atoi(argv[2]);
    uint32_t seedBase = (uint32_t)strtoul(argv[3], nullptr, 10);
    bool append = false;
    bool expert = false;
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--append") == 0) {
            append = true;
        } else if (strcmp(argv[i], "--expert") == 0) {
            expert = true;
        } else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (games <= 0) {
        fprintf(stderr, "games must be > 0\n");
        return 2;
    }

    FILE *out = fopen(path, append ? "ab" : "wb");
    if (!out) {
        perror("fopen");
        return 1;
    }
    if (!append) {
        NnHeader h;
        memset(&h, 0, sizeof(h));
        h.magic = MJPNN_MAGIC;
        h.version = MJPNN_VERSION;
        h.inputSize = MJP_NN_INPUT_SIZE;
        h.recordSize = NN_RECORD_SIZE;
        h.source = expert ? MJPNN_SRC_EXPERT : MJPNN_SRC_TEACHER;
        if (fwrite(&h, sizeof(h), 1, out) != 1) {
            perror("fwrite header");
            return 1;
        }
    }

    GameState s;
    long rows = 0;
    long picks = 0;
    for (int g = 0; g < games; g++) {
        long before = rows;
        long r = playGame(&s, seedBase + (uint32_t)g, out, rows, expert);
        if (r < 0) {
            fprintf(stderr, "nn_data FAIL: game %d (seed %u) broken\n", g,
                    seedBase + (uint32_t)g);
            fclose(out);
            return 1;
        }
        rows = r;
        picks += rows - before;
    }
    fclose(out);

    // Sanity: rows recorded == picks, none lost.
    if (rows != picks) {
        fprintf(stderr, "nn_data FAIL: row count mismatch %ld vs %ld\n", rows,
                picks);
        return 1;
    }
    printf("nn_data ok: mode=%s games=%d seeds=%u.. picks=%ld rows=%ld "
           "recordSize=%uB\n",
           expert ? "expert" : "teacher", games, seedBase, picks, rows,
           (unsigned)NN_RECORD_SIZE);
    return 0;
}