#ifndef MJP_NNFEAT_H
#define MJP_NNFEAT_H

#include "core.h"

// ML plan step 1 (doc/ml-plan.md): the NN policy-head input encoder,
// shared by the sketch and the host tests. Compact bit encoding per
// doc/strategy.md § Policy-network design estimate: every bit is an
// EXPLICIT SLOT (one input element, value 0 or 1) — no bit packing —
// so the vector is MJP_NN_INPUT_SIZE bytes, one per slot.
//
// No-peek is enforced HERE, the single place on the input side: for the
// Investigator seat the encoder zeroes the secret block (Jack hourglasses
// + jackIdentity) itself; the caller only passes the picking seat.
//
// Slot layout (little-endian bit fields within each multi-bit field):
//   0..62    tiles: slot s -> s*7 + k; k=0..3 suspect, k=4..5 wallDir,
//            k=6 suspectUp
//   63..74   detectives: d*4 + bit, ring position 0..11
//   75..78   turn (4 bits, value 1..8)
//   79       picker: 1 = Mr Jack picks next, 0 = Investigator
//   80..83   tokenUp bits 0..3
//   84..87   tokensUsed bits 0..3
//   88..96   one-hot rotated slot (derived from rotatedSlot)
//   97..100  hourglassesSeen (4 bits, public turn-token count)
//   101..103 Jack hourglasses (3 bits, SATURATED at 7) — SECRET
//   104..107 suspects-up count (4 bits)
//   108..116 LOS mask, bit i = board slot i (visibleSuspects)
//   117      jackSeen flag
//   118      continuing flag (§8)
//   119..122 jackIdentity (4 bits) — SECRET
//   123..127 zero padding (5 slots)
#define MJP_NN_INPUT_SIZE 128

enum : uint8_t {
    MJP_NNF_TILES = 0,         // 63 slots (9 tiles x 7)
    MJP_NNF_DETECTIVES = 63,   // 12 slots (3 x ring pos 4 bits)
    MJP_NNF_TURN = 75,         // 4 slots
    MJP_NNF_PICKER = 79,       // 1 slot
    MJP_NNF_TOKEN_UP = 80,     // 4 slots
    MJP_NNF_TOKENS_USED = 84,  // 4 slots
    MJP_NNF_ROTATED = 88,      // 9 slots
    MJP_NNF_HG_SEEN = 97,      // 4 slots
    MJP_NNF_JACK_HG = 101,     // 3 slots, SECRET (zeroed for Investigator)
    MJP_NNF_SUSPECTS_UP = 104, // 4 slots
    MJP_NNF_LOS = 108,         // 9 slots
    MJP_NNF_JACK_SEEN = 117,
    MJP_NNF_CONTINUING = 118,
    MJP_NNF_JACK_ID = 119, // 4 slots, SECRET (zeroed for Investigator)
    MJP_NNF_PAD = 123,     // 5 zero slots up to 128
};

// Encode the state for `seat`'s policy input: writes MJP_NN_INPUT_SIZE
// bytes of 0/1 into out[]. Secret fields (Jack hourglasses, jackIdentity)
// are zeroed when seat == Investigator; Mr Jack's seat sees them.
void mjpNnEncode(const GameState &state, Player seat, uint8_t *out);

#endif // MJP_NNFEAT_H
