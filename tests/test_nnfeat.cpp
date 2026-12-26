// Host-side tests for the NN input encoder (ml-plan step 1):
// deterministic, round-trips the documented fields, and enforces
// no-peek (secret block zeroed for the Investigator seat).
// Built and run by tests/run.sh.
#include "core.h"
#include "nnfeat.h"

#include <cstdio>
#include <cstring>

static int failures = 0;
static int checks = 0;

#define CHECK(cond)                                        \
    do {                                                   \
        checks++;                                          \
        if (!(cond)) {                                     \
            failures++;                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                 \
        }                                                  \
    } while (0)

// Decode `width` little-endian 0/1 slots at out[base] back to a value.
static uint16_t getBits(const uint8_t *out, uint8_t base, uint8_t width) {
    uint16_t v = 0;
    for (uint8_t i = 0; i < width; i++) {
        v |= (uint16_t)(out[base + i] << i);
    }
    return v;
}

static GameState fixture(uint32_t seed) {
    GameState s;
    initGame(&s, seed);
    // Spread a few non-trivial values through the state so every field
    // is exercised (initGame alone leaves e.g. jackSeen/continuing 0).
    s.jackSeen = 1;
    s.continuing = 1;
    s.hourglassesSeen = 3;
    s.hourglasses = 5;
    s.board[4].suspectUp = 0;
    s.board[4].wallDir = 2;
    s.rotatedSlot = 8;
    s.tokensUsed = 0b0101;
    return s;
}

static void test_determinism() {
    GameState s = fixture(1234);
    uint8_t a[MJP_NN_INPUT_SIZE], b[MJP_NN_INPUT_SIZE];
    mjpNnEncode(s, MrJack, a);
    mjpNnEncode(s, MrJack, b);
    CHECK(memcmp(a, b, MJP_NN_INPUT_SIZE) == 0);
}

static void test_roundTrip() {
    GameState s = fixture(77);
    uint8_t v[MJP_NN_INPUT_SIZE];
    mjpNnEncode(s, MrJack, v);

    // Every slot is 0 or 1.
    for (uint8_t i = 0; i < MJP_NN_INPUT_SIZE; i++) {
        CHECK(v[i] <= 1);
    }

    for (uint8_t t = 0; t < TILE_COUNT; t++) {
        const uint8_t *p = v + MJP_NNF_TILES + t * 7;
        CHECK(getBits(p, 0, 4) == s.board[t].suspect);
        CHECK(getBits(p, 4, 2) == s.board[t].wallDir);
        CHECK(getBits(p, 6, 1) == s.board[t].suspectUp);
    }
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        CHECK(getBits(v, MJP_NNF_DETECTIVES + d * 4, 4) == s.detectives[d]);
    }
    CHECK(getBits(v, MJP_NNF_TURN, 4) == s.turn);
    CHECK(v[MJP_NNF_PICKER] == (currentPicker(s) == MrJack ? 1 : 0));
    CHECK(getBits(v, MJP_NNF_TOKEN_UP, 4) == s.tokenUp);
    CHECK(getBits(v, MJP_NNF_TOKENS_USED, 4) == s.tokensUsed);
    CHECK(getBits(v, MJP_NNF_ROTATED, 9) ==
          (s.rotatedSlot == NO_ROTATED_SLOT
               ? 0
               : (uint16_t)(1u << s.rotatedSlot)));
    CHECK(getBits(v, MJP_NNF_HG_SEEN, 4) == s.hourglassesSeen);
    CHECK(getBits(v, MJP_NNF_JACK_HG, 3) == s.hourglasses);
    CHECK(getBits(v, MJP_NNF_SUSPECTS_UP, 4) == countUpSuspects(s));
    CHECK(getBits(v, MJP_NNF_LOS, 9) == visibleSuspects(s));
    CHECK(v[MJP_NNF_JACK_SEEN] == s.jackSeen);
    CHECK(v[MJP_NNF_CONTINUING] == s.continuing);
    CHECK(getBits(v, MJP_NNF_JACK_ID, 4) == s.jackIdentity);
}

static void test_noPeek() {
    GameState s = fixture(9);
    // The fixture gives both secret fields a non-zero value.
    CHECK(s.jackIdentity != 0 || s.hourglasses != 0);

    uint8_t jack[MJP_NN_INPUT_SIZE], inv[MJP_NN_INPUT_SIZE];
    mjpNnEncode(s, MrJack, jack);
    mjpNnEncode(s, Investigator, inv);

    // Investigator seat: secret block all-zero, padding untouched.
    for (uint8_t i = MJP_NNF_JACK_HG; i < MJP_NNF_JACK_HG + 3; i++) {
        CHECK(inv[i] == 0);
    }
    for (uint8_t i = MJP_NNF_JACK_ID; i < MJP_NNF_JACK_ID + 4; i++) {
        CHECK(inv[i] == 0);
    }
    // Mr Jack seat: the same slots carry the secret values.
    CHECK(getBits(jack, MJP_NNF_JACK_ID, 4) == s.jackIdentity);
    CHECK(getBits(jack, MJP_NNF_JACK_HG, 3) == s.hourglasses);
    // Everything else is identical between the seats.
    for (uint8_t i = 0; i < MJP_NN_INPUT_SIZE; i++) {
        bool secret = (i >= MJP_NNF_JACK_HG && i < MJP_NNF_JACK_HG + 3) ||
                      (i >= MJP_NNF_JACK_ID && i < MJP_NNF_JACK_ID + 4);
        if (!secret) {
            CHECK(jack[i] == inv[i]);
        }
    }
}

static void test_padding() {
    GameState s = fixture(5);
    uint8_t v[MJP_NN_INPUT_SIZE];
    mjpNnEncode(s, MrJack, v);
    for (uint8_t i = MJP_NNF_PAD; i < MJP_NN_INPUT_SIZE; i++) {
        CHECK(v[i] == 0);
    }
}

int main() {
    test_determinism();
    test_roundTrip();
    test_noPeek();
    test_padding();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}