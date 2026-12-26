#include "nnfeat.h"

// NN input encoder — compiled only under MJP_NN (sketch default OFF,
// `make all NN=1`; host tests always define it). Pairs with nn.cpp.
#ifdef MJP_NN

// ML plan step 1 (doc/ml-plan.md): compact NN input encoder. Pure logic,
// no Arduino dependencies — compiled into the sketch and the host tests.
// Slot layout and no-peek rule: nnfeat.h.

// Write `value` as `width` explicit 0/1 slots at out[base], little-endian.
static void putBits(uint8_t *out, uint8_t base, uint16_t value,
                    uint8_t width) {
    for (uint8_t i = 0; i < width; i++) {
        out[base + i] = (uint8_t)((value >> i) & 1u);
    }
}

void mjpNnEncode(const GameState &state, Player seat, uint8_t *out) {
    for (uint8_t i = 0; i < MJP_NN_INPUT_SIZE; i++) {
        out[i] = 0;
    }

    // Tiles: suspect (4) + wallDir (2) + suspectUp (1) per slot.
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        const Tile &t = state.board[s];
        uint8_t *p = out + MJP_NNF_TILES + s * 7;
        putBits(p, 0, t.suspect, 4);
        putBits(p, 4, t.wallDir, 2);
        putBits(p, 6, t.suspectUp, 1);
    }

    // Detectives: ring position, 4 bits each.
    for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
        putBits(out, MJP_NNF_DETECTIVES + d * 4, state.detectives[d], 4);
    }

    // Turn, picker (currentPicker: which player picks next).
    putBits(out, MJP_NNF_TURN, state.turn, 4);
    out[MJP_NNF_PICKER] = (uint8_t)(currentPicker(state) == MrJack ? 1 : 0);

    // Tokens and per-turn bookkeeping.
    putBits(out, MJP_NNF_TOKEN_UP, state.tokenUp, 4);
    putBits(out, MJP_NNF_TOKENS_USED, state.tokensUsed, 4);
    uint16_t rotated = 0;
    if (state.rotatedSlot != NO_ROTATED_SLOT)
        rotated = (uint16_t)(1u << state.rotatedSlot);
    putBits(out, MJP_NNF_ROTATED, rotated, 9);

    // Hourglass fields. hourglassesSeen is public; Jack's total is secret
    // (zeroed for the Investigator seat) and saturated at 7 so the >= 6
    // goal boundary stays representable in 3 bits.
    putBits(out, MJP_NNF_HG_SEEN, state.hourglassesSeen, 4);
    if (seat == MrJack) {
        uint8_t jackHg = state.hourglasses;
        putBits(out, MJP_NNF_JACK_HG, jackHg > 7 ? 7 : jackHg, 3);
    }

    // Suspects-up count + line-of-sight mask.
    putBits(out, MJP_NNF_SUSPECTS_UP, countUpSuspects(state), 4);
    putBits(out, MJP_NNF_LOS, visibleSuspects(state), 9);

    // Win-detection flags and the secret identity (Mr Jack's seat only).
    out[MJP_NNF_JACK_SEEN] = (uint8_t)state.jackSeen;
    out[MJP_NNF_CONTINUING] = (uint8_t)state.continuing;
    if (seat == MrJack) {
        putBits(out, MJP_NNF_JACK_ID, state.jackIdentity, 4);
    }
    // Padding (MJP_NNF_PAD..127) stays zero.
}
#endif // MJP_NN
