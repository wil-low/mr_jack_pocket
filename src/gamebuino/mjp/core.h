#ifndef MJP_CORE_H
#define MJP_CORE_H

#include <stdint.h>

// Pure game logic: rules, move engine and AI. No Gamebuino/Arduino
// dependencies — compiled as-is into the sketch (mjp.ino) and into the
// host-side tests.
//
// Domain structures agreed for the game design; logic is implemented step
// by step per doc/plan.md. See doc/rules.md for the ground truth.

const uint8_t BOARD_SIZE = 3;          // the District is a 3x3 grid of area tiles
const uint8_t TILE_COUNT = 9;          // BOARD_SIZE * BOARD_SIZE area tiles
const uint8_t MAX_TURNS = 8;           // the game lasts at most 8 turns
const uint8_t JACK_GOAL_HOURLASSES = 6; // Mr Jack's hourglass victory total
const uint8_t RING_POSITIONS = 12;     // detective ring around the district border
const uint8_t DECK_SIZE = 9;           // alibi cards, one per suspect
const uint8_t TOKEN_COUNT = 4;         // double-sided action tokens
const uint8_t DETECTIVE_COUNT = 3;     // Holmes, Watson and Toby

// The two players; the Investigator (Holmes/Watson/Toby) moves first on
// odd turns, Mr Jack first on even turns.
enum Player : uint8_t {
    Investigator = 0,
    MrJack,
};

// The nine alibi characters / suspects; a suspect indexes the alibi cards
// and is carried by the tile depicting them (see Tile). Physically every
// tile is a T-junction (three streets, one wall) on both sides, except the
// tile of suspect #2 whose Empty side is a crossing — see doc/rules.md §1.
typedef uint8_t Suspect; // 0..8, indexes the alibi cards

enum Detective : uint8_t {
    Holmes = 0,
    Watson,
    Toby,
};

// The eight action-token faces: 4 tokens x 2 sides. The pairing is fixed
// in the physical game and confirmed from the components — progmem.h
// TOKEN_PAIRING is the single source of truth. The tokens are const (they
// never change during a game), but which side is up is NOT parity-derived:
// at the start of each odd turn the Investigator throws the tokens and each
// randomly lands on either side (rules §5.1, via nextRandom); at the start
// of each even turn Mr Jack flips them all over (rules §5.2), so the
// even-turn faces are the reverse of the last throw. GameState::tokenUp
// holds the side currently up per token; tokens are not flipped mid-turn
// (rules §5.2 note).
enum ActionKind : uint8_t {
    ActionNone = 0,
    ActionMoveHolmes,
    ActionMoveWatson,
    ActionMoveToby,
    ActionJoker,
    ActionRotation,
    ActionExchange,
    ActionAlibi,
};

// One area tile occupying one of the 9 fixed board slots. Flip is identity
// (design decision): the empty side uses the same street layout as the
// suspect side, so orientation is carried directly by `wallDir` — with one
// physical exception: suspect #2's empty side is a crossing (no wall), so
// its street mask becomes open on all four sides when flipped (rules §1).
// Street masks derive from the tile, no table: T-junction mask =
// 0xF ^ (1 << wallDir); crossing mask = 0xF.
struct Tile {
    uint8_t suspect : 4;   // Suspect, 0..8 — the alibi card on the suspect side
    uint8_t wallDir : 2;   // 0=N, 1=E, 2=S, 3=W — direction the wall faces
    uint8_t suspectUp : 1; // 1 = suspect side up, 0 = empty side up
};

// One action within a turn, as a single byte: a canonical ID over the 74
// distinct (action, targetA, targetB) shapes the game can express. Invalid
// field combinations are unrepresentable — mjpMoveEncode() validates and
// returns MJP_MOVE_INVALID — so any Move value that exists is a valid
// shape by construction; isLegalMove still checks the state-dependent
// parts (up-face, pick seat, per-turn Rotation limit). The tokens are
// double-sided (TOKEN_PAIRING), so no pick state ever needs more than
// AI_MAX_MOVES = 67 of the 74. GameState stays a plain POD that snapshots
// with struct assignment.
//
// Canonical ID layout (mjpMoveDecode inverts it):
//   0..5    MoveX:  (action - ActionMoveHolmes) * 2 + (steps - 1), steps 1..2
//   6..8    Joker move: detective index (exactly one clockwise space)
//   9       Joker pass (Mr Jack only — isLegalMove checks the seat)
//   10..36  Rotation: tile * 3 + (turns - 1), turns 1..3
//   37..72  Exchange: unordered pair index of the two tile slots (a < b)
//   73      Alibi
typedef uint8_t Move;
#define MJP_MOVE_COUNT 74     // distinct canonical moves
#define MJP_MOVE_INVALID 0xFF // mjpMoveEncode's rejection marker

uint8_t mjpMoveEncode(uint8_t action, uint8_t a, uint8_t b);
void mjpMoveDecode(Move move, uint8_t *action, uint8_t *a, uint8_t *b);

// Full game state. Omniscient: it knows Mr Jack's secret identity and
// hourglass total; the UI layer must mask them from the Investigator.
struct GameState {
    Tile board[TILE_COUNT];               // 9 slots; Exchange swaps contents
    uint8_t detectives[DETECTIVE_COUNT];  // ring position 0..RING_POSITIONS-1
    uint8_t turn;                         // 1..MAX_TURNS; starter = odd/even
    uint8_t hourglasses;                  // Mr Jack's total (initial card excluded)
    uint8_t hourglassesSeen;              // public part: turn-token hourglasses only
                                          // (rules §6 places the tokens he takes in
                                          // front of him hourglass side up); the
                                          // secret Alibi draws are NOT in here
    uint8_t deck[DECK_SIZE];              // shuffled alibi card order
    uint8_t deckPos;                      // index of the next card to draw
    uint8_t jackIdentity;                 // Mr Jack's alibi card (secret)
    uint8_t tokenUp;                      // bit i: side of token i currently up
                                          // (0=A, 1=B): random throw on odd
                                          // turns, flipped on even (rules §5)
    // Per-turn bookkeeping — both masks reset at the start of every turn
    // (initGame step 4; appealForWitnesses step 9). Packed into one 16-bit
    // unit to keep GameState compact (4+9 bits fit in one uint16_t).
    uint16_t tokensUsed : 4;              // bit i: token slot i already acted
                                          // this turn (rules §5.1/§5.2 pick
                                          // order: 1, then 2, then the last)
    uint16_t rotatedTiles : 9;            // bit s: board slot s already rotated
                                          // this turn — the two Rotation
                                          // actions may not hit the same tile
                                          // (rules §5.3)
    // Win-detection bookkeeping (plan step 10, rules §8) — set by
    // appealForWitnesses, still one 16-bit storage unit (15 of 16 bits
    // used). Zeroed by initGame.
    uint16_t jackSeen : 1;                // Mr Jack was visible at the most
                                          // recent appeal
    uint16_t continuing : 1;              // §8 continuation mode: both goals
                                          // were achieved before turn 8; the
                                          // game only ends when a later
                                          // appeal has him visible (the bit
                                          // then clears, Investigator wins)
                                          // or turn 8 ends
    uint32_t rng;                         // seedable PRNG state (xorshift32)
};

// AI search configuration (plan step 15; the strength matrix of step 16
// tunes the levels against this).
struct AIConfig {
    uint8_t level; // 0 = random: uniformly among legal actions/targets
                   // (automated testing / random-play baseline; the human
                   // distinction is a UI concern, core doesn't know it);
                   // 1+ = AI search strength: alpha-beta to the depth
                   // below (level maps to depth when depth is 0)
    uint8_t depth; // maximum search depth in plies; 0 = derive from level
                   // (capped by the AI's internal maximum)
};

// Seedable PRNG (xorshift32): advances and returns state->rng. All shuffles
// and AI tie-breaks go through it so games are reproducible (design
// decision). initGame must seed a non-zero value — xorshift32 stalls at 0.
uint32_t nextRandom(GameState *state);

// Set up a fresh game (plan step 4, rules §2): shuffle the 9 suspects onto
// the 9 slots with random wall orientations (suspect side up), apply the
// setup rotations so a wall faces each detective's start position, place
// the detectives (RING_SETUP), shuffle deck[], draw Mr Jack's card into
// jackIdentity (its hourglasses do not count, rules §3), throw turn 1's
// tokens via tokenUp (rules §5.1) and reset per-turn bookkeeping.
// A seed of 0 is normalised to a non-zero default (xorshift32 stalls at 0).
void initGame(GameState *state, uint32_t seed);

// Plan step 5 — street geometry helpers: pure functions over the board
// plus mask derivation, underpinning line-of-sight (step 8) and cheap to
// unit-test on the host. Direction encoding: 0=N, 1=E, 2=S, 3=W (opposite
// = dir ^ 2); street masks are 4 bits with bit0..bit3 = N..W, 1=open.
//
// The Empty side of suspect #2's tile is a CROSSING — streets open on all
// four sides (rules §1 note), so the mask derives with that exception.
const uint8_t CROSSING_SUSPECT = 2;

// 4-bit open-side mask of the tile's currently face-up side (T-junction:
// 0xF ^ (1 << wallDir); crossing: 0xF).
uint8_t tileStreetMask(const Tile &tile);

// Rotate a 4-bit street mask clockwise by turns (0..3, reduced mod 4).
uint8_t rotateMask(uint8_t mask, uint8_t turns);

// True if the edge between two adjacent board slots is open — both tiles
// must show an opening facing each other. False when either slot is out
// of range or the slots are not orthogonally adjacent.
bool edgeOpen(const GameState &state, uint8_t slotA, uint8_t slotB);

// Enumerate the orthogonal neighbours of a board slot into out[] (order
// N,E,S,W); returns the count (2 at corners, 3 at edges, 4 inside).
uint8_t neighbours(uint8_t slot, uint8_t *out);

// True if a wall (building, closed side) faces `dir` on this slot's tile.
bool isWall(const GameState &state, uint8_t slot, uint8_t dir);

// Plan step 6 — move legality (rules §5.1–§5.3). A move is legal iff its
// action is the up-face of an unconsumed token slot (face =
// TOKEN_PAIRING[2*slot + bit of tokenUp]; the two Rotation slots are
// interchangeable) and its targets satisfy the action's rules: detective
// moves take 1–2 clockwise ring steps, the Joker move takes exactly one
// space (rules §5.3) and may pass (targetB = 0) only when the current
// pick belongs to Mr Jack (pick order: starter,
// other, other, starter per rules §5.1/§5.2), Rotation takes an unrotated
// slot with 1–3 turns, Exchange takes two distinct slots, Alibi takes no
// targets. With all 4 tokens consumed the turn is over — no legal move.
bool isLegalMove(const GameState &state, const Move &move);

// Plan step 7 — apply a single legal action (rules §5). Validates via
// isLegalMove; on success mutates the board/detectives, marks the matching
// token slot consumed and returns true. On failure nothing changes and false
// is returned. Consuming all 4 tokens completes the Manhunt, but applyMove
// never advances `turn` — the appeal for witnesses (step 9) ends the turn.
//
// Alibi (rules §5.3) draws the next card of the deck pile; drawn cards are
// NOT returned (the pile holds exactly the 8 cards the 8 turns can draw —
// TODO(confirm) against the physical game). Mr Jack's draw adds the card's
// hourglasses (ALIBI_HOURLASSES) to `hourglasses`; the Investigator's draw
// flips the drawn suspect's tile to its Empty side if it is still face-up.
bool applyMove(GameState *state, const Move &move);

// Plan step 8 — line-of-sight, computed on demand (no caching; design
// decision). Direction encoding 0=N,1=E,2=S,3=W; bit i = board slot i.
//
// Each detective looks inward from its ring position (derived from the
// position — no facing data is stored): the first area is seen when the
// side of the tile FACING the detective is open (a wall there blocks
// everything), and the street continues to the next areas while the
// streets keep going in the same direction (both tiles' masks agree on the
// facing edges) — up to three areas per detective (rules §6). Suspect #2's
// crossing tile is never blocking when its Empty side is up (edgeOpen
// handles it).
//
// The mask covers all nine slots regardless of which side is face-up (a
// flipped tile still "occupies" its slot; the appeal — step 9 — only acts
// on the face-up ones).
uint16_t visibleSuspects(const GameState &state);

// True iff Mr Jack's tile (board slot of jackIdentity) is in the current
// line of sight, i.e. bit jackIdentity's slot set in visibleSuspects().
bool isJackVisible(const GameState &state);

// Plan step 9 — the Appeal for Witnesses (rules §6). Mr Jack tells the
// Investigator whether his Character is in the Detectives' line of sight
// (`jackVisible`, computed by the UI from isJackVisible — the core takes
// the claim as given). If visible, every face-up tile NOT in the LOS is
// flipped to its Empty side (it cannot be Mr Jack); if not visible, the
// in-LOS face-up tiles are flipped instead. Flipping is identity, so
// wallDir is kept automatically (suspect #2's crossing opens up as a
// consequence — rules §1 note).
// Scoring: when NOT visible Mr Jack takes the turn token (+
// TURN_TOKEN_HOURLASSES hourglasses); when visible the Investigator
// deprives him of it — no state change, there is no Investigator token
// count in the state (only Mr Jack's score can win by hourglasses).
// Afterwards the per-turn bookkeeping resets and `turn` advances; the
// start of the new turn follows rules §5.1/§5.2 — odd turns the tokens
// are thrown (random via nextRandom), even turns they are all flipped.
// Win-detection bookkeeping (step 10) is updated here: jackSeen records
// the visibility claim, and the §8 continuation bit tracks "both goals
// achieved before turn 8" (resolved when a later appeal has Jack visible).
void appealForWitnesses(GameState *state, bool jackVisible);

// Plan step 10 — win detection (rules §7/§8), evaluated after the appeal
// for witnesses (the only point where hourglasses change and tiles flip).
// A suspect "remains" while its tile shows the Suspect side up; the count
// only ever drops (flips remove suspects, and an appeal never flips Mr.
// Jack's own tile), so <=1 is the Investigator's goal — 0 is reachable
// when the Investigator's own Alibi draw flips Mr Jack's tile, which
// unmasks him just the same.
//
//   suspects <= 1                            -> Investigator's goal (§7)
//   hourglasses >= JACK_GOAL_HOURLASSES      -> Mr Jack's goal (§7)
//
// The game ends as soon as either goal is reached (§3) or turn 8 ends —
// except the §8 special case: both goals in the same turn before turn 8
// keeps the game going (the `continuing` bit, set by appealForWitnesses)
// until a later appeal has Mr Jack visible or turn 8 ends.
bool gameFinished(const GameState &state);

// The winner, meaningful once gameFinished() is true (rules §7/§8):
// - one suspect remaining, Mr Jack short of six hourglasses →
//   Investigator;
// - six hourglasses without the one-suspect goal → Mr Jack;
// - both goals at the end of turn 8 → visibility of that appeal decides
//   (jackSeen): seen → Investigator, unseen → Mr Jack (§8);
// - Mr Jack unseen until the end of turn 8 → Mr Jack wins (§8).
Player winner(const GameState &state);

// Plan step 19 — which player performs the next pick of the current turn
// (rules §5.1/§5.2 pick order: starter, other, other, starter; odd turns
// start with the Investigator, even turns with Mr Jack). Exposed so the
// UI input flow (and the AI test driver) share the core's pick order.
Player currentPicker(const GameState &state);

// Plan step 15 — AI move choice (rules §5.1/§5.2). Chooses ONE action for
// the current pick of the current turn (pick order: starter, other, other,
// starter — the same structure isLegalMove encodes): the caller applies the
// returned Move with applyMove and calls again for the next pick; whole-turn
// sequences (including the opponent's picks) emerge from repeated calls,
// because the search tree already contains them. When all 4 tokens are
// consumed the Manhunt is over and the appeal for witnesses (step 9) ends
// the turn — aiChooseMove is not called then.
//
// level 0: uniformly random among the legal moves (random-play baseline).
// level >= 1: alpha-beta minimax, one ply per pick. The appeal after the
// 4th pick is NOT a ply: the shipped game makes no claim decision there
// (the claim is always truthful), so it is a forced transition that ends
// the line — the post-appeal position is scored, never searched further.
// depth = config.depth, or config.level when depth is 0 (capped).
// Evaluation reads the PUBLIC
// state only on the Investigator side — expected case averaged over the
// still face-up suspects, jackIdentity never peeked; the Mr Jack AI may
// use it. Tie-breaks and level-0 picks go through nextRandom, so a game is
// reproducible from its seed; state->rng is advanced.
// Optional cooperative-search hooks (handoff W3). yieldFn is called by
// the AI search between root moves AND every AI_YIELD_NODES branch visits
// inside the recursion (core.cpp), so the UI can keep drawing frames and
// servicing buttons while the search runs —
// without it, a long search freezes the screen and the Gamebuino library
// drops taps that start and end inside a frame-less window. The callback
// must not touch the game state or the RNG: the search stays deterministic
// (per-seed results identical). Null (the default) = no yield.
struct AIHooks {
    void *ctx;                    // opaque context for yieldFn
    void (*yieldFn)(void *ctx);   // one UI frame + button service
};

#ifdef MJP_EVAL_TESTS
// Test-only evaluation hooks — the host tests define MJP_EVAL_TESTS
// (tests/run.sh); the sketch build never does, so nothing ships.
// mjpTestEval is the full leaf score for a seat: jackSeat=true is Mr
// Jack's own tree (true hourglass total), false is the Investigator's
// expected-case evaluation (public hourglassesSeen only).
// mjpTestEvalTerms breaks the evaluation into its heuristic terms for
// unit tests; for the Investigator seat the distance term uses the
// state's jackIdentity as-is (the real evaluation averages over the
// face-up suspects — see aiEvaluateExpected).
struct MjpEvalTerms {
    int shield;      // convex suspect-shield value
    int hourglasses; // hourglass base + pacing bonus (seat's knowledge)
    int distance;    // detective ring steps toward Jack's tile LOS
    int exposure;    // LOS clustering penalty (<= 0)
    int grouping;    // detective spread penalty (<= 0)
};
struct MjpEvalTerms mjpTestEvalTerms(const GameState *state, bool jackSeat);
int mjpTestEval(const GameState *state, bool jackSeat);
// ringLook geometry (core.cpp): lets the host test assert the
// RING_LOOK_SLOT/RING_LOOK_DIR progmem tables stay in sync.
void mjpTestRingLook(uint8_t pos, uint8_t *slot, uint8_t *dir);
#endif // MJP_EVAL_TESTS

// AI move choice (plan step 15). See the contract above; `hooks` is the
// optional cooperative-search yield hook (handoff W3) — may be null.
void aiChooseMove(GameState *state, const AIConfig &config, Move *out,
                  const AIHooks *hooks = nullptr);

#endif // MJP_CORE_H