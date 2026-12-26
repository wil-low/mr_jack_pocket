#include "ai.h"
#include "bitmap.h" // generated from art/*.png by tools/png2progmem.py
#include "core.h"
#include "progmem.h"
#include <Gamebuino.h>

// Serial logging to the sim console (the patched USART.js feeds the
// #serial textbox), OFF by default — the UART/Print buffers cost ~260B
// RAM. Define MJP_SIM_SERIAL (here, or -DMJP_SIM_SERIAL on the
// arduino-cli line) to emit the AI-playback logs while debugging.
// #define MJP_SIM_SERIAL // or make all SERIAL=1
#ifdef MJP_SIM_SERIAL
#define SIM_LOG(x) Serial.print(x)
#define SIM_LOGLN(x) Serial.println(x)
#else
#define SIM_LOG(x)
#define SIM_LOGLN(x)
#endif

// Mr Jack Pocket — Gamebuino UI layer: phase state machine, input,
// rendering. All game logic lives in core.h/core.cpp + ai.h/ai.cpp.

extern const uint8_t font3x5[]; // 3x5 font (digits), part of the library

Gamebuino gb;
GameState gameState; // omniscient state; UI must mask Mr Jack's secrets
extern uint16_t g_mjpMinHeadroom; // TEMP stack probe, ai.cpp
#ifdef MJP_SP_PROBE
extern "C" void mjpProbeSp(); // ai.cpp: lowest SP seen (SP=1 builds)
#endif

enum Phase : uint8_t {
    Title,   // title screen / start menu
    Setup,   // pre-game: choose options
    Playing, // the manhunt + appeal for witnesses
    GameOver,
    Help,
};

// Packed UI state (RAM budget for the LEVEL=4 stack headroom, see
// doc/architecture.md): seven bools and four small enums used to cost
// eleven separate bytes; packed they cost two. The macros below keep
// every call site unchanged; the enums are unscoped so they convert
// into the bitfields. All-zero initializers match the old defaults.
struct UiPacked {
    uint8_t prevThinking : 1;
    uint8_t appealJackVisible : 1;   // the visibility claim just applied
    uint8_t appealJackTookToken : 1; // Mr Jack gained the turn token
    uint8_t aiSearchBusy : 1;
    uint8_t aiThinking : 1;
    uint8_t aiStepActive : 1;
    uint8_t aiVsAi : 1;
    uint8_t phase : 3;
    uint8_t humanSide : 1;
    uint8_t helpSource : 1;
    uint8_t appealStage : 2;
};
static UiPacked ui;
#define prevThinking ui.prevThinking
#define appealJackVisible ui.appealJackVisible
#define appealJackTookToken ui.appealJackTookToken
#define aiSearchBusy ui.aiSearchBusy
#define aiThinking ui.aiThinking
#define aiStepActive ui.aiStepActive
#define aiVsAi ui.aiVsAi
#define phase ui.phase
#define appealStage ui.appealStage

// The frame's ONE millis() read (refreshed at the top of each loop()
// iteration after gb.update()): every gameplay timing decision uses it,
// so all subsystems see the same "now" — no intra-frame skew between
// the blink, the cadence checks and the timeouts. Fresh millis() reads
// stay only where the frame stamp would be stale or wrong:
// pickRandomSeed (boot entropy), blinkOn() (the blink must keep
// animating during the blocking AI-search redraws), aiSearchYield
// (redraw throttle across a multi-second search), the SEARCH-ms
// measurement, and the AI replay cadence in aiEnsureSteps/aiStepDue
// (the serial analyzer compares planned-vs-fired ms there).
static uint16_t g_nowMs; // truncated millis(): every comparison is a diff

// Plan step 22 — which side the human plays; the setup menu picks it and
// the AI takes the other side.
enum class HumanSide : uint8_t {
    Investigator,
    MrJack,
};

// "AI battle" mode (setup-menu option after Play): NO human side — both
// sides are
// driven by the AI. startGame() keeps this flag, so the game-over screen
// auto-restarts after AI_AUTO_MS (user: demo mode loops itself). The
// same delay auto-dismisses the appeal result, so bot games never wait
// on a button press.
// Fast-test cadence (user: temporary, for sim runs): build with
// -DMJP_FAST_SIM to shrink every AI pause. The shipped values are the
// #else branch.
#ifdef MJP_FAST_SIM
#define AI_AUTO_MS 500u // TEMP (fast test): was 2000
#else
#define AI_AUTO_MS 2000u
#endif

// Where the help pages were opened from: A/C return to the start menu or
// straight back into the game (top_cap pattern).
enum class ScreenSource : uint8_t {
    StartMenu,
    Playing,
};
static uint8_t helpPage;
// Typed accessors for the two packed enums whose enumerators would leak
// into the global scope (see UiPacked above).
static inline HumanSide getHumanSide() {
    return static_cast<HumanSide>(ui.humanSide);
}
static inline void setHumanSide(HumanSide s) {
    ui.humanSide = static_cast<uint8_t>(s);
}
static inline ScreenSource getHelpSource() {
    return static_cast<ScreenSource>(ui.helpSource);
}
static inline void setHelpSource(ScreenSource s) {
    ui.helpSource = static_cast<uint8_t>(s);
}

// --- Hidden-information masking (plan step 21; rules §5.3/§6/§7) ----------
// The core is omniscient — GameState.jackIdentity and GameState.hourglasses
// are secrets. Everything drawn below must mask them. POLICY:
//   PUBLIC (renderable to either side): tile faces + rotations, detective
//     ring positions, action-token faces + spent slots, turn number, the
//     appeal CLAIM and the tiles it flips, the turn token Mr Jack takes
//     (§6 places it "hourglass side up" in front of him — visible to all).
//   HIDDEN from the Investigator: jackIdentity, and Mr Jack's hourglass
//     TOTAL — his Alibi draws are secret ("secretly ... mentally adds",
//     rules §5.3), so `hourglasses` (Alibi + turn tokens) must never be
//     rendered. PUBLIC: `hourglassesSeen`, the turn-token part only
//     (rules §6 places the tokens he takes in front of him hourglass side
//     up), drawn by drawHud() with a '+' marking that the secret Alibi
//     draws may add more than the visible count.
//   HIDDEN from a Mr Jack human: never render hints about what the AI
//     Investigator infers (its search evaluates the expected case over the
//     remaining suspects, ai.cpp — it never peeks jackIdentity). The LOS
//     set itself only becomes public through the appeal flips (rules §6).
//     Nothing may preview it.
// AUDIT (step 21): drawAppealResult shows the CLAIM only. The sole
// exception is drawHud() for a human Mr Jack: it renders HIS OWN
// hourglass total (hourglass glyph + right-aligned count, which can
// reach two digits — user request), while his identity now lives on
// the board as the jack tile (drawSuspectFace) — a player's own
// secrets are never a leak, but they must stay out of every
// Investigator-visible path. Keep any future HUD element within this
// policy.

// Game seed (plan step 22): shipping seeds from boot entropy (millis ^
// frameCount at game start) so games vary. make all SEED=1 pins the fixed
// dev seed 0x4D4A5031 for reproducible sim/test runs. initGame normalises
// a 0 seed anyway.
static uint32_t pickRandomSeed() {
#ifdef MJP_FIXED_SEED
    return 0x4D4A5031u;
#else
    uint32_t seed = (uint32_t)millis() ^ ((uint32_t)gb.frameCount << 13);
    return seed ? seed : 0x4D4A5031u;
#endif
}

// Board geometry in px: 3x3 tiles of 13x13 with a 1px gap (pitch 14),
// matching tile.png. The 12 ring positions hug the board (progmem.h
// diagram); detectives are 3x2 sprites, tokens are 7x7 frames in a
// column right of the ring. Placement is approximate on purpose —
// eyeball-corrected in the simulator (Step 18).
#define BOARD_X 21
#define BOARD_Y 3
#define PITCH 14
#define TOKEN_X 69
#define TOKEN_Y0 4
#define TOKEN_STEP 11

// The tile art's wall faces north; rotate it so the wall faces wallDir.
// Library mapping verified: ROTCW sends north->east, ROT180 south,
// ROTCCW west.
static uint8_t tileRotation(uint8_t wallDir) {
    return (uint8_t)((4 - wallDir) & 3);
}

// Suspect side up: white 7x7 rect in the tile centre (asset-sheet spec;
// offsets pixel-verified against the sheet). When a human plays Mr Jack
// his own tile shows the jack bitmap and the other suspects the generic
// one, centred in the rect at (x+4, y+4) — the other identities are
// labels only (the appeal claim and his goals never reference them),
// and his identity no longer needs a digit anywhere (the HUD shows only
// his hourglass total). aiVsAi and the Investigator view keep the plain
// digits (masked-view policy).
static void drawSuspectFace(uint8_t x, uint8_t y, uint8_t suspect) {
    gb.display.setColor(WHITE);
    gb.display.fillRect(x + 3, y + 3, 7, 7);
    gb.display.setColor(BLACK); // set bits draw in the current color
    if (!aiVsAi && getHumanSide() == HumanSide::MrJack) {
        const uint8_t *bmp =
            (suspect == gameState.jackIdentity) ? bmp_jack : bmp_suspect;
        gb.display.drawBitmap(x + 4, y + 4, bmp);
    } else {
        gb.display.drawChar(x + 5, y + 4, (unsigned char)('1' + suspect), 1);
    }
}

// Token face icon inside the 7x7 frame, centred (3x3 icons at +2,+2;
// 3x2 sprites at +2,+2 as well).
static void drawTokenFace(uint8_t x, uint8_t y, uint8_t face) {
    const uint8_t *icon;
    switch (face) {
    case ActionMoveHolmes:
        icon = bmp_holmes;
        break;
    case ActionMoveWatson:
        icon = bmp_watson;
        break;
    case ActionMoveToby:
        icon = bmp_toby;
        break;
    case ActionJoker:
        icon = bmp_joker;
        break;
    case ActionRotation:
        icon = bmp_action_rotation;
        break;
    case ActionExchange:
        icon = bmp_action_exchange;
        break;
    case ActionAlibi:
        icon = bmp_action_alibi;
        break;
    default:
        return; // no face drawn for unknown kinds
    }
    gb.display.drawBitmap(x + 2, y + 2, icon, NOROT, NOFLIP);
}

static void drawBoard(bool appealShowing);

// Base pixel of the k-th of n detectives sharing ring position `pos`
// (shared positions fan out along the ring tangent: k*4-(n-1)*2 px).
static void ringPosXY(uint8_t pos, uint8_t k, uint8_t n, uint8_t *x,
                      int8_t *y) {
    int8_t off = (int8_t)(k * 4 - (int8_t)(n - 1) * 2);
    if (pos <= 2) {                           // top edge, above column pos
        *x = BOARD_X + pos * PITCH + 5 + off; // 3px sprite centred
        *y = BOARD_Y - 3;
    } else if (pos <= 5) {             // right edge, beside row pos-3
        *x = BOARD_X + 2 * PITCH + 14; // 1px gap right of the board
        *y = BOARD_Y + (pos - 3) * PITCH + 5 + off;
    } else if (pos <= 8) { // bottom edge, below column 8-pos
        *x = BOARD_X + (8 - pos) * PITCH + 5 + off;
        *y = BOARD_Y + 2 * PITCH + 14;
    } else {              // left edge, beside row 11-pos
        *x = BOARD_X - 4; // 1px gap left of the board
        *y = BOARD_Y + (11 - pos) * PITCH + 5 + off;
    }
}

enum class UiStage : uint8_t {
    PickToken, // cursor over the unconsumed action tokens
    PickSteps, // MoveX: 1 or 2 clockwise steps
    PickJoker, // Joker: which detective moves one space
    PickTile,  // Rotation/Exchange: first tile
    PickTurns, // Rotation: 1-3 clockwise turns
    Tile2,     // Exchange: second tile (must differ from the first)
};

static UiStage uiStage = UiStage::PickToken;
static uint8_t uiToken;     // token slot under the cursor (PickToken)
static uint8_t uiSteps;     // 1 or 2 (PickSteps)
static uint8_t uiJokerDet;  // detective index (PickJoker)
static uint8_t uiJokerStep; // PickJoker: 0 = pass, 1 = move one space
static uint8_t uiTile;      // tile slot (PickTile / Tile2 first pick)
static uint8_t uiTile2;     // tile slot (Tile2 cursor)
static uint8_t uiTurns;     // 1-3 (PickTurns)

// --- Plan step 20: Appeal for Witnesses (rules §6) -------------------------
// Once all 4 manhunt tokens are spent the turn pauses for the Appeal: Mr.
// Jack claims whether the Detectives see his Character, the claim flips
// tiles, and the turn token is awarded. The claim comes straight from the
// omniscient core (isJackVisible) — no Seen/Not-seen choice menu (user
// decision: the game knows the visibility); the result icon
// (bmp_visible/bmp_invisible) shows the claim as usual.
enum AppealStage : uint8_t {
    Off,     // manhunt in progress
    Pausing, // 4th token spent — short beat before the claim goes up
    Result,  // showing the appeal outcome (claim + token/hourglass)
};
static uint8_t appealTurn;       // turn the appeal was made on
static uint16_t appealAtMs;      // when the claim went up (aiVsAi auto)
static uint16_t appealPauseAtMs; // when the 4th token landed (pre-appeal)

// Pause between the last manhunt token landing and the Appeal: the board
// just sits there for a beat before the claim goes up — purely time-based,
// no input; the same wait runs in aiVsAi so the demo reads the same.
#ifdef MJP_FAST_SIM
#define APPEAL_PAUSE_MS 250u
#else
#define APPEAL_PAUSE_MS 750u
#endif

// Face currently up on token slot `slot` (rules §5.1: tokenUp picks the
// side of the fixed TOKEN_PAIRING). appealForWitnesses throws/flips
// tokenUp for the NEW turn the moment the claim goes up, but the faces
// shown during the appeal phase must stay the ones from the manhunt
// that just ended (user, 2026-12-18): startAppeal snapshots tokenUp
// before the appeal runs and tokenFaceUp returns those faces while the
// result icon is up. Every logic use of tokenFaceUp (buildAiSteps, pick
// handling) only runs on non-Result frames, so the override is
// render-only.
static uint8_t appealTokenUp;
static uint8_t tokenFaceUp(uint8_t slot) {
    uint8_t up = (appealStage == AppealStage::Result) ? appealTokenUp
                                                      : gameState.tokenUp;
    return pgm_read_byte(&TOKEN_PAIRING[2 * slot + ((up >> slot) & 1)]);
}

// The turn the HUD/board show: during the appeal result the turn that
// just ended — appealForWitnesses already advanced gameState.turn when
// the claim is applied — so the counter doesn't jump while the claim
// icon is up. Same value drives the even-turn token hide, keeping HUD
// and column consistent.
static uint8_t shownTurn() {
    return (appealStage == AppealStage::Result) ? appealTurn : gameState.turn;
}

// The ONE blink phase (user: the ON state lasts twice as long as OFF —
// millis-based so the rate is frame-rate independent): ~768 ms period,
// 256 ms off then 512 ms on. The picker underline, the selected tile,
// the selected token's glyph and the appeal claim icon all blink on
// this shared phase (unified so they can never drift apart).
static bool blinkOn() {
    return (millis() & 0x80u) != 0u;
}

static void drawBoard(bool appealShowing) {
#ifdef MJP_SP_PROBE
    // Yield-path draws sit on top of the deepest recursion frame — the
    // min-headroom probe must see them, not just the search entries.
    mjpProbeSp();
#endif
    // Set the color explicitly: drawAppealResult's banner leaves the
    // display WHITE, and the library clears the buffer to white every
    // frame — inheriting the caller's color would draw this black-on-
    // white art invisible (the appeal screen's missing tiles).
    gb.display.setColor(BLACK);
    // Tiles: art rotated by wallDir; the suspect side gets the white
    // rect + digit, the empty side is plain art (rules §2.1: flip =
    // identity, only suspectUp changes).
    for (uint8_t s = 0; s < TILE_COUNT; s++) {
        // Blink the locked/selected tile — the WHOLE tile toggles (no
        // cursor frame), same phase as the token blink. Exchange
        // (Tile2): the locked first tile; Rotation (PickTurns): the tile
        // picked in PickTile, while the turn count is chosen.
        if ((uiStage == UiStage::Tile2 || uiStage == UiStage::PickTurns) &&
            s == uiTile && !blinkOn())
            continue;
        uint8_t x = BOARD_X + (s % 3) * PITCH;
        uint8_t y = BOARD_Y + (s / 3) * PITCH;
        uint8_t wd = gameState.board[s].wallDir;
        // PickTurns live preview: the picked (blinking) tile is drawn
        // rotated clockwise by the turns digit right of the selected
        // token — exactly the wallDir + turns the commit will apply.
        if (uiStage == UiStage::PickTurns && s == uiTile)
            wd = (uint8_t)((wd + uiTurns) & 3);
        gb.display.drawBitmap(x, y, bmp_tile, tileRotation(wd), NOFLIP);
        if (gameState.board[s].suspectUp) {
            drawSuspectFace(x, y, gameState.board[s].suspect);
        } else if (gameState.board[s].suspect == CROSSING_SUSPECT) {
            // Empty side up: suspect #2's wall side is a crossing arm
            // (rules §1 note). The art's wall block faces wallDir, so
            // white-fill that arm — 3px-wide street, 5px from the tile
            // edge to the centre band (rows/cols 5..7 of the art).
            gb.display.setColor(WHITE);
            if (wd == 0)
                gb.display.fillRect(x + 5, y, 3, 5);
            else if (wd == 1)
                gb.display.fillRect(x + 8, y + 5, 5, 3);
            else if (wd == 2)
                gb.display.fillRect(x + 5, y + 8, 3, 5);
            else
                gb.display.fillRect(x, y + 5, 5, 3);
            gb.display.setColor(BLACK);
        }
    }

    // Detective tokens on the 12 ring positions (ringPosXY above).
    for (uint8_t pos = 0; pos < RING_POSITIONS; pos++) {
        uint8_t n = 0;
        uint8_t order[DETECTIVE_COUNT];
        for (uint8_t d = 0; d < DETECTIVE_COUNT; d++) {
            if (gameState.detectives[d] == pos)
                order[n++] = d;
        }
        for (uint8_t k = 0; k < n; k++) {
            uint8_t x;
            int8_t y;
            ringPosXY(pos, k, n, &x, &y);
            const uint8_t *sprite = (order[k] == 0)   ? bmp_holmes
                                    : (order[k] == 1) ? bmp_watson
                                                      : bmp_toby;
            gb.display.drawBitmap(x, y, sprite, NOROT, NOFLIP);
        }
    }

    // The 4 action tokens, parity-correct side up (rules §5.1), in a
    // column right of the ring. Executed tokens slide 7 px right as a
    // "spent" cue and are always drawn (user, 2026-12-18 — even turns
    // used to hide them entirely). The cursor only ever targets
    // unconsumed tokens, so its positions stay anchored at TOKEN_X.
    // While the appeal's claim icon is up every token stays spent —
    // appealForWitnesses already reset tokensUsed — so they slide
    // back left only once the icon is dismissed.
    // The SELECTED token (its face confirmed, target still being picked)
    // blinks its GLYPH only (border stays) until the move is applied —
    // millis-based so the rate is frame-rate independent.
    bool blinkOff = !blinkOn(); // shared ~2 Hz phase (blinkOn)
    for (uint8_t i = 0; i < TOKEN_COUNT; i++) {
        bool spent = appealShowing || ((gameState.tokensUsed >> i) & 1u);
        uint8_t x = TOKEN_X;
        uint8_t y = TOKEN_Y0 + i * TOKEN_STEP;
        if (spent)
            x += 7;
        bool selected = (uiStage != UiStage::PickToken) && (i == uiToken);
        uint8_t face = tokenFaceUp(i);
        const auto frame = (face == ActionRotation || face == ActionExchange ||
                            face == ActionAlibi)
                               ? bmp_token_action
                               : bmp_token_character;
        gb.display.drawBitmap(x, y, frame, NOROT, NOFLIP);
        if (!(selected && blinkOff))
            drawTokenFace(x, y, face);
    }
}

// W3 (handoff): true while the AI search runs; aiThinking covers the
// pre-search pause. Together they mark "the AI is thinking about its
// next move": the picker underline grows as the "thinking" marker
// (top_cap style; normally steady for the AI player). The pick cursor
// is hidden for the AI's WHOLE turn (drawCursor gates on aiTurns()).
static uint16_t aiThinkNextMs;

// Persistent HUD (rules §6): Mr Jack's hourglass row and the turn
// number, top-left/bottom-left. For the Investigator the Mr Jack row
// shows the public turn-token part, marked '+' — until his total
// reaches the six-hourglass goal, when the secret stops being worth
// hiding and the row splits into "<hidden Alibi count>+<visible
// count>" (user request, 2026-12-19; applies in aiVsAi mode too,
// same masked view). When the human is Mr Jack (user request) the
// rows swap AND he gets his own secrets back: "<hourglass glyph>:<total
// count>" bottom-left — right-aligned, two digits when the total
// reaches 10 (deck hourglasses sum 8 + turn tokens). His identity is
// not in the HUD: the board shows his tile with the jack bitmap
// (drawSuspectFace).
static void drawHud() {
    gb.display.setColor(BLACK);
    // In aiVsAi mode there is no human to grant secrets to — mask as for
    // the Investigator (public hourglass view only).
    bool mrJackHuman = !aiVsAi && (getHumanSide() == HumanSide::MrJack);
    uint8_t yGlass = mrJackHuman ? 39 : 3;
    uint8_t yTurn = mrJackHuman ? 3 : 39;
    uint8_t yDagger = mrJackHuman ? 31 : 9;
    uint8_t yLoupe = mrJackHuman ? 9 : 30;
    if (mrJackHuman) {
        // Human Mr Jack sees his own hourglass total (masking policy
        // exception: one's own secrets are fine to render to oneself):
        // hourglass glyph + right-aligned count, two digits when >= 10
        // (same edge as the Investigator's count below).
        gb.display.drawChar(3, yGlass, '\35', 1); // hourglass glyph
        uint8_t total = gameState.hourglasses;
        if (total >= 10) {
            gb.display.drawChar(7, yGlass, (unsigned char)('0' + total / 10),
                                1);
        }
        gb.display.drawChar(11, yGlass, (unsigned char)('0' + total % 10), 1);
    } else {
        if (gameState.hourglasses >= JACK_GOAL_HOURLASSES) {
            // Reveal "<hidden Alibi count>+<visible count>": the hidden
            // part is total minus public — at most 8 (deck-hourglass
            // sum), so a single digit.
            uint8_t hidden =
                (uint8_t)(gameState.hourglasses - gameState.hourglassesSeen);
            gb.display.drawChar(3, yGlass, (unsigned char)('0' + hidden), 1);
        } else {
            gb.display.drawChar(3, yGlass, '\35', 1); // hourglass glyph
        }
        gb.display.drawChar(7, yGlass, '+', 1);
        gb.display.drawChar(
            11, yGlass, (unsigned char)('0' + gameState.hourglassesSeen), 1);
    }
    gb.display.drawBitmap(5, yDagger, bmp_dagger);
    gb.display.drawBitmap(6, yLoupe, bmp_loupe);

    gb.display.drawChar(3, yTurn, 'T', 1);
    gb.display.drawChar(7, yTurn, ':', 1);
    gb.display.drawChar(11, yTurn, (unsigned char)('0' + shownTurn()), 1);

    // Whose move is now: underline the picking side's label —
    // hourglass+total (or hourglass+n for the Investigator) = Mr Jack,
    // T:n = the Investigator. Hidden while the
    // appeal claim icon is up (user: no marker during the result).
    // Blinks while the HUMAN picks (user: no blinking for the AI
    // player — a steady line there). While the AI THINKS (pause +
    // search) the line instead GROWS 1->11 px, one stage per drawn
    // frame, then restarts (top_cap thinking marker); it is steady
    // full width again once the move is chosen and played back.
    if (appealStage != AppealStage::Result) {
        Player picker = currentPicker(gameState);
        uint8_t yLine = (picker == MrJack) ? yGlass : yTurn;
        HumanSide hs =
            (picker == MrJack) ? HumanSide::MrJack : HumanSide::Investigator;
        if (yLine < LCDHEIGHT / 2)
            yLine -= 8;
        bool humanPicks = !aiVsAi && (getHumanSide() == hs);
        // The growth is anchored to the frame thinking began (user,
        // 2026-12-18: gb.frameCount % 11 would start the line
        // mid-cycle instead of short), so every thinking phase opens
        // with a 1 px line.
        static uint32_t thinkStartFrame;
        if (aiThinking || aiSearchBusy) {
            uint32_t df = 0;
            if (!prevThinking) {
                thinkStartFrame = gb.frameCount;
                prevThinking = true;
            } else {
                df = gb.frameCount - thinkStartFrame;
            }
            uint8_t w = (uint8_t)(df % 11);
            gb.display.drawLine(3, yLine + 6, 3 + w, yLine + 6);
        } else {
            prevThinking = false;
            if (!humanPicks || blinkOn())
                gb.display.drawLine(3, yLine + 6, 13, yLine + 6);
        }
    }
}

// --- Plan step 19: manhunt input flow -------------------------------------
// The AI (whichever side the human did not pick, step 22) has its picks
// compiled by aiChooseMove and played back as deterministic steps that
// set the pick state machine's fields directly (one per AI_KEY_DELAY_MS),
// entering the same intermediate sub-stages a human confirm would — so
// the AI visibly "plays" the pick. The pick order (rules
// §5.1/§5.2: starter, other, other, starter) is the core's currentPicker —
// the UI never re-derives it. When all 4 tokens are consumed the Manhunt
// is over and the Appeal for Witnesses (step 20) ends the turn; until
// then the flow simply stops.

// AI config for the side the AI plays (plan step 22: whichever side the
// human did not pick). Same budget both sides for now — the Investigator
// search never peeks jackIdentity (expected-case evaluation, ai.cpp).
// Depth kept low on purpose: the search chain is stack-bound on the
// ATmega328 (see doc/architecture.md "AI stack budget (handoff W1)"; only
// aiChooseMove keeps the move scratch array (67 × 1 B — moves are
// canonical 1-byte IDs) — the recursion does not).
// Step 23 tuning DONE: shipping stays LEVEL=2 (min headroom 385 B over 10
// bot games, pre-Move-ID). Post-Move-ID (1-byte move IDs): LEVEL=2 min
// 474 B, LEVEL=3 min 355 B — both above the 300 B target, so LEVEL=3 is
// now a free tuning decision (doc/architecture.md "AI stack budget").
// Shipping moved to depth 4 (user decision, 2026-12-18, device-tested):
// LEVEL=4 measured (AIBATTLE SP=1 sim + mjp_serial_analyze.py) at min
// headroom 234 B — below the 300 B target — and mean/max search
// 2312/6781 ms per pick (LEVEL=2: 145/909 ms); the user ran it on the
// device and accepted both. The deferred eval work (ai-performance plan
// step 8) stays the lever if deeper search or cheaper turns are wanted.
// Measure with -DAI_LEVEL=n (make all LEVEL=n) after SP=1 builds.
#ifndef AI_LEVEL
#define AI_LEVEL 4
#endif
static const AIConfig AI_JACK = {AI_LEVEL, AI_LEVEL};
#ifdef MJP_CANDIDATE_ROLLOUT
// Default build: only the AI Investigator uses the per-candidate
// rollout. Jack retains the normal search level. CAND=0 restores the
// ordinary depth-4 Investigator policy.
static const AIConfig AI_INVESTIGATOR = {AI_LEVEL_CANDIDATE, 0};
#else
static const AIConfig AI_INVESTIGATOR = {AI_LEVEL, AI_LEVEL};
#endif

// The AI plays whichever side the human does not control (or BOTH sides
// in aiVsAi mode — aiTurns() below covers that case).
static Player aiSide() {
    return (getHumanSide() == HumanSide::Investigator) ? MrJack : Investigator;
}

// True when the AI must act now: normal mode only on its own side's turn,
// aiVsAi mode on every turn.
static bool aiTurns() {
    return aiVsAi || currentPicker(gameState) == aiSide();
}

// Move the token cursor to the next/previous unconsumed token slot.
static void moveTokenCursor(int8_t dir) {
    for (uint8_t tries = 0; tries < TOKEN_COUNT; tries++) {
        uiToken = (uint8_t)((uiToken + dir + TOKEN_COUNT) % TOKEN_COUNT);
        if (!((gameState.tokensUsed >> uiToken) & 1u))
            return;
    }
}

// Park the cursor on the first unconsumed token and reset sub-picks.
static void resetPickCursor() {
    uiStage = UiStage::PickToken;
    uiToken = 0;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if (!((gameState.tokensUsed >> uiToken) & 1u))
            break;
        uiToken = (uint8_t)((uiToken + 1) % TOKEN_COUNT);
    }
    uiSteps = 1;
    uiJokerDet = 0;
    uiJokerStep = 0;
    uiTile = 0;
    uiTile2 = 0;
    uiTurns = 1;
}

// Ring position of detective `d` and its index/count among the detectives
// sharing that position (for cursor placement).
static void detectiveRingXY(uint8_t d, uint8_t *x, int8_t *y) {
    uint8_t pos = gameState.detectives[d];
    uint8_t n = 0, k = 0;
    for (uint8_t t = 0; t < DETECTIVE_COUNT; t++) {
        if (gameState.detectives[t] != pos)
            continue;
        if (t == d)
            k = n;
        n++;
    }
    ringPosXY(pos, k, n, x, y);
}

static void drawCursor() {
    // No pick cursor at all on the AI's turns (user): the whole turn —
    // thinking pause + search, step playback, and the gap between the
    // AI's picks — aiTurns() gates it (aiVsAi: never). The thinking
    // marker is the animated picker underline (drawHud).
    if (aiTurns())
        return;
    // Manhunt complete (all 4 tokens consumed): nothing left to point
    // at. The frame the 4th token lands still draws board + cursor
    // (the loop checked tokensUsed before handlePick), and
    // resetPickCursor parks uiToken on slot 0 — a stray cursor that
    // would flash until the claim icon appears. Draw nothing.
    if (gameState.tokensUsed == 0xFu)
        return;
    gb.display.setColor(GRAY);
    switch (uiStage) {
    case UiStage::PickToken: {
        uint8_t x = TOKEN_X - 1;
        uint8_t y = TOKEN_Y0 + uiToken * TOKEN_STEP - 1;
        gb.display.drawRect(x, y, 9, 9);
        break;
    }
    case UiStage::PickSteps: {
        // digit right of the selected token: 1 or 2 clockwise steps
        uint8_t y = TOKEN_Y0 + uiToken * TOKEN_STEP + 1;
        gb.display.setColor(BLACK);
        gb.display.drawChar(TOKEN_X + 9, y, (unsigned char)('0' + uiSteps), 1);
        // highlight the detective this token acts on (informational only
        // — the steps digit is the sole choice; the detective is not
        // navigated by design)
        uint8_t d = (uint8_t)(tokenFaceUp(uiToken) - ActionMoveHolmes);
        uint8_t x;
        int8_t ry;
        detectiveRingXY(d, &x, &ry);
        gb.display.setColor(GRAY);
        gb.display.drawRect(x - 1, ry - 1, 5, 4);
        break;
    }
    // PickTurns draws no digit right of the token anymore: the selected
    // tile's live rotation preview (drawBoard) carries the 1-3 turns.
    case UiStage::PickJoker: {
        // digit right of the selected token: '0' = leave the tokens in
        // place (pass), '1' = move one space — like the character
        // action's 1/2 steps.
        gb.display.setColor(BLACK);
        gb.display.drawChar(TOKEN_X + 9, TOKEN_Y0 + uiToken * TOKEN_STEP + 1,
                            (unsigned char)('0' + uiJokerStep), 1);
        if (uiJokerStep == 0)
            break;                 // pass: no detective cursor
        gb.display.setColor(GRAY); // digit above is black; cursor gray
        uint8_t x;
        int8_t ry;
        detectiveRingXY(uiJokerDet, &x, &ry);
        gb.display.drawRect(x - 1, ry - 1, 5, 4);
        break;
    }
    case UiStage::PickTile:
    case UiStage::Tile2: {
        uint8_t t = (uiStage == UiStage::Tile2) ? uiTile2 : uiTile;
        uint8_t x = BOARD_X + (t % 3) * PITCH - 1;
        uint8_t y = BOARD_Y + (t / 3) * PITCH - 1;
        gb.display.drawRect(x, y, 15, 15);
        break;
    }
    }
    gb.display.setColor(BLACK);
}

// Move the 3x3 tile cursor (wrap-around).
static void moveTileCursor(uint8_t *tile, int8_t dx, int8_t dy) {
    int8_t col = (int8_t)(*tile % 3) + dx;
    int8_t row = (int8_t)(*tile / 3) + dy;
    col = (col + 3) % 3;
    row = (row + 3) % 3;
    *tile = (uint8_t)(row * 3 + col);
}

// Apply `move`; on success park the cursor for the next pick (or stop —
// the appeal for witnesses ends the turn, step 20).
static void commitMove(const Move &move) {
#ifdef MJP_SIM_SERIAL
    // Rotation no-change alert (user request 2026-12-22): capture the
    // target tile's wall direction before the commit. If the move is
    // rejected (applyMove false) or the applied rotation leaves the
    // direction unchanged, alert on serial. Gated: shipping builds pay
    // nothing. Covers both commit paths — the human PickTurns confirm
    // and the AI replay's AiStepCommit — through this one choke point.
    uint8_t rAct, rA, rB;
    mjpMoveDecode(move, &rAct, &rA, &rB);
    bool rRot = (rAct == ActionRotation);
    uint8_t wdBefore = rRot ? gameState.board[rA].wallDir : 0;
#endif
    if (!applyMove(&gameState, move)) {
#ifdef MJP_SIM_SERIAL
        if (rRot) {
            SIM_LOG("ROT-NOCHANGE applyMove-failed tile=");
            SIM_LOG((unsigned)rA);
            SIM_LOG(" turns=");
            SIM_LOG((unsigned)rB);
            SIM_LOG(" wd=");
            SIM_LOGLN((unsigned)wdBefore);
        }
#endif
        return; // isLegalMove said no
    }
#ifdef MJP_SIM_SERIAL
    if (rRot && gameState.board[rA].wallDir == wdBefore) {
        SIM_LOG("ROT-NOCHANGE tile=");
        SIM_LOG((unsigned)rA);
        SIM_LOG(" turns=");
        SIM_LOG((unsigned)rB);
        SIM_LOG(" wd=");
        SIM_LOGLN((unsigned)wdBefore);
    }
#endif
    // The token's move is applied: give the standard menu-navigation
    // tick (same sound gb.menu() uses while navigating).
    gb.sound.playTick();
    resetPickCursor();
}

// Enter the sub-stage of `face` with its default values — shared by the
// human confirm in handlePick() and the AI replay's token step, so the
// two can never drift apart.
static void enterSubStage(uint8_t face) {
    switch (face) {
    case ActionMoveHolmes:
    case ActionMoveWatson:
    case ActionMoveToby:
        uiSteps = 1;
        uiStage = UiStage::PickSteps;
        break;
    case ActionJoker:
        uiJokerDet = 0;
        // '0' (pass) only when Mr Jack picks (rules §5.3); the
        // Investigator's sub-pick starts in move mode.
        uiJokerStep = (currentPicker(gameState) == MrJack) ? 0 : 1;
        uiStage = UiStage::PickJoker;
        break;
    case ActionRotation:
        uiTile = 0;
        uiTurns = 1;
        uiStage = UiStage::PickTile;
        break;
    case ActionExchange:
        uiTile = 0;
        uiTile2 = 1;
        uiStage = UiStage::PickTile;
        break;
    default:
        break;
    }
}

static void handlePick(uint8_t btn) {
    if (btn == BTN_B) {
        // Cancel sub-pick back to token selection — the cursor stays
        // around the token the player picked (uiToken), not the first
        // available one (user): resetPickCursor would park it on slot 0.
        // Sub-stage values are re-initialised by enterSubStage on the
        // next A press, so only the stage needs resetting here.
        if (uiStage != UiStage::PickToken)
            uiStage = UiStage::PickToken;
        return;
    }
    switch (uiStage) {
    case UiStage::PickToken: {
        uint8_t face = tokenFaceUp(uiToken);
        if (btn == BTN_A) {
            if (face == ActionAlibi) {
                commitMove(mjpMoveEncode(ActionAlibi, 0, 0)); // no targets
                return;
            }
            enterSubStage(face);
            return;
        }
        if (btn == BTN_UP)
            moveTokenCursor(-1);
        else if (btn == BTN_DOWN)
            moveTokenCursor(1);
        return;
    }
    case UiStage::PickSteps: {
        if (btn == BTN_A) {
            uint8_t face = tokenFaceUp(uiToken);
            commitMove(mjpMoveEncode(face, (uint8_t)(face - ActionMoveHolmes),
                                     uiSteps));
            return;
        }
        if (btn == BTN_LEFT || btn == BTN_RIGHT || btn == BTN_UP ||
            btn == BTN_DOWN) {
            uiSteps = (uiSteps == 1) ? 2 : 1;
        }
        return;
    }
    case UiStage::PickJoker: {
        if (btn == BTN_A) {
            if (uiJokerStep == 0) {
                // pass: leave the three tokens where they are (Mr Jack
                // only — isLegalMove enforces it, rules §5.3)
                commitMove(mjpMoveEncode(ActionJoker, 0, 0));
            } else {
                // exactly one space clockwise (rules §5.3)
                commitMove(mjpMoveEncode(ActionJoker, uiJokerDet, 1));
            }
            return;
        }
        if (uiJokerStep == 0) {
            // any direction key switches to '1' (move mode)
            if (btn == BTN_UP || btn == BTN_DOWN || btn == BTN_LEFT ||
                btn == BTN_RIGHT)
                uiJokerStep = 1;
            return;
        }
        // move mode: UP/DOWN cycle the detective, LEFT/RIGHT back to '0'
        // (pass — only offered when Mr Jack picks).
        if (btn == BTN_UP)
            uiJokerDet =
                (uint8_t)((uiJokerDet + DETECTIVE_COUNT - 1) % DETECTIVE_COUNT);
        else if (btn == BTN_DOWN)
            uiJokerDet = (uint8_t)((uiJokerDet + 1) % DETECTIVE_COUNT);
        else if ((btn == BTN_LEFT || btn == BTN_RIGHT) &&
                 currentPicker(gameState) == MrJack)
            uiJokerStep = 0;
        return;
    }
    case UiStage::PickTile: {
        if (btn == BTN_A) {
            if (tokenFaceUp(uiToken) == ActionExchange) {
                // first tile chosen; cursor moves to the second pick
                uiTile2 = (uint8_t)((uiTile + 1) % TILE_COUNT);
                uiStage = UiStage::Tile2;
            } else if (gameState.rotatedSlot == uiTile) {
                // Rotation: this tile was already rotated this turn
                // (rules §5.3) — ignore the press; no silent redirect.
            } else {
                uiTurns = 1;
                uiStage = UiStage::PickTurns;
            }
            return;
        }
        if (btn == BTN_LEFT)
            moveTileCursor(&uiTile, -1, 0);
        else if (btn == BTN_RIGHT)
            moveTileCursor(&uiTile, 1, 0);
        else if (btn == BTN_UP)
            moveTileCursor(&uiTile, 0, -1);
        else if (btn == BTN_DOWN)
            moveTileCursor(&uiTile, 0, 1);
        return;
    }
    case UiStage::PickTurns: {
        if (btn == BTN_A) {
            commitMove(mjpMoveEncode(ActionRotation, uiTile, uiTurns));
            return;
        }
        if (btn == BTN_UP || btn == BTN_DOWN || btn == BTN_LEFT ||
            btn == BTN_RIGHT) {
            uiTurns = (uint8_t)((uiTurns % 3) + 1); // 1->2->3->1
        }
        return;
    }
    case UiStage::Tile2: {
        if (btn == BTN_A) {
            commitMove(mjpMoveEncode(ActionExchange, uiTile, uiTile2));
            return;
        }
        if (btn == BTN_LEFT)
            moveTileCursor(&uiTile2, -1, 0);
        else if (btn == BTN_RIGHT)
            moveTileCursor(&uiTile2, 1, 0);
        else if (btn == BTN_UP)
            moveTileCursor(&uiTile2, 0, -1);
        else if (btn == BTN_DOWN)
            moveTileCursor(&uiTile2, 0, 1);
        return;
    }
    }
}

// --- AI step playback -------------------------------------------------------
// The AI's move is compiled into a short deterministic step list that sets
// the pick state machine's fields directly (token cursor, sub-stage,
// sub-value) and finishes with a commit — one step per AI_KEY_DELAY_MS
// pause, every step including the first (the old extra "thinking" pause
// before the first step was removed on user request). The steps enter the
// same intermediate sub-stages (PickSteps, PickTile, ...) a human confirm
// would, via enterSubStage(), so the AI visibly "plays" the pick while the
// injection never depends on cursor simulation: earlier revisions replayed
// raw key events and mirrored handlePick()'s navigation with while-loops,
// which proved unreliable on the device. Real buttons are swallowed while
// a sequence is pending, so the human cannot interleave with the AI's pick.
#ifdef MJP_FAST_SIM
#define AI_KEY_DELAY_MS 120  // TEMP (fast test): was 500
#define AI_THINK_PAUSE_MS 30 // TEMP (fast test): was 100
#else
#define AI_KEY_DELAY_MS 500
#define AI_THINK_PAUSE_MS 100 // pause before the blocking search (user)
#endif
#define AI_STEP_QUEUE 4 // token + up to two sets + commit

enum AiStepKind : uint8_t {
    AiStepToken,  // park the cursor on `v`, enter the face's sub-stage
    AiStepSteps,  // uiSteps = v   (PickSteps)
    AiStepTile,   // uiTile = v    (PickTile)
    AiStepTurns,  // uiTurns = v   (PickTurns)
    AiStepTile2,  // uiTile2 = v   (Tile2)
    AiStepJoker,  // uiJokerStep = 1, uiJokerDet = v (PickJoker)
    AiStepCommit, // commit aiPending
};

struct AiStep {
    uint8_t kind; // AiStepKind
    uint8_t v;
};

static AiStep aiStepBuf[AI_STEP_QUEUE];
static uint8_t aiStepCount;
static uint8_t aiStepPos;
static uint16_t aiStepNextMs;
static uint16_t aiTokensAtBuild;
static Move aiPending;

static void queueStep(uint8_t kind, uint8_t v) {
    if (aiStepCount < AI_STEP_QUEUE) {
        aiStepBuf[aiStepCount].kind = kind;
        aiStepBuf[aiStepCount].v = v;
        aiStepCount++;
    }
}

// Compile `move` into steps, deterministically from the game state — no
// cursor simulation, no navigation loops.
static void buildAiSteps(const Move &move) {
    aiStepCount = 0;
    aiStepPos = 0;
    uint8_t action, targetA, targetB;
    mjpMoveDecode(move, &action, &targetA, &targetB);
    if (action == ActionAlibi) {
        queueStep(AiStepCommit, 0); // no sub-stage, no token visual
        return;
    }
    // Token slot: first unconsumed slot showing the move's face.
    uint8_t slot = 0;
    for (uint8_t t = 0; t < TOKEN_COUNT; t++) {
        if ((gameState.tokensUsed >> t) & 1u)
            continue;
        if (tokenFaceUp(t) == action) {
            slot = t;
            break;
        }
    }
    queueStep(AiStepToken, slot);
    switch (action) {
    case ActionMoveHolmes:
    case ActionMoveWatson:
    case ActionMoveToby:
        if (targetB == 2)
            queueStep(AiStepSteps, targetB);
        break;
    case ActionJoker:
        // Mr Jack may pass ('0'): moving needs step '1' + the detective;
        // the Investigator starts in move mode, so only the detective can
        // differ from the default.
        if (currentPicker(gameState) == MrJack) {
            if (targetB != 0)
                queueStep(AiStepJoker, targetA);
        } else if (targetA != 0) {
            queueStep(AiStepJoker, targetA);
        }
        break;
    case ActionRotation:
        queueStep(AiStepTile, targetA); // tile
        if (targetB != 1)
            queueStep(AiStepTurns, targetB);
        break;
    case ActionExchange:
        queueStep(AiStepTile, targetA);  // first tile
        queueStep(AiStepTile2, targetB); // second tile
        break;
    default:
        break;
    }
    queueStep(AiStepCommit, 0);
}

// Apply one replay step: sets the pick state machine's fields directly,
// switching on the step's own kind — never on the live uiStage — so the
// injection is deterministic no matter what the UI was showing.
static void applyAiStep(uint8_t idx) {
    const AiStep &s = aiStepBuf[idx];
    SIM_LOG("T=");
    SIM_LOG(millis());
    SIM_LOG(" step");
    SIM_LOG((unsigned)idx);
    SIM_LOG(" k=");
    SIM_LOG((unsigned)s.kind);
    SIM_LOG(" v=");
    SIM_LOG((unsigned)s.v);
    SIM_LOG(" stage=");
    SIM_LOG((unsigned)uiStage);
    SIM_LOG(" tok0=");
    SIM_LOG((unsigned)gameState.tokensUsed);
    SIM_LOG(" picker=");
    SIM_LOG((unsigned)(currentPicker(gameState) == MrJack));
    SIM_LOG(" frame=");
    SIM_LOGLN(gb.frameCount);
    switch (s.kind) {
    case AiStepToken:
        uiToken = s.v;
        enterSubStage(tokenFaceUp(s.v));
        break;
    case AiStepSteps:
        uiSteps = s.v;
        break;
    case AiStepTile:
        uiTile = s.v;
        break;
    case AiStepTurns:
        uiStage = UiStage::PickTurns; // human flow enters it via PickTile-A
        uiTurns = s.v;
        break;
    case AiStepTile2:
        uiStage = UiStage::Tile2; // second-tile pick: blink locked tile
        uiTile2 = s.v;
        break;
    case AiStepJoker:
        uiJokerStep = 1;
        uiJokerDet = s.v;
        break;
    case AiStepCommit:
        commitMove(aiPending);
        break;
    }
    SIM_LOG("  -> tok=");
    SIM_LOGLN((unsigned)gameState.tokensUsed);
}

// Compile the AI's chosen move once per pick; clears an exhausted
// sequence (called every frame while tokens remain, regardless of picker
// — otherwise a finished queue would wedge aiStepDue()). If playback
// somehow ends without consuming a token (the steps set the same fields
// handlePick() would, so this should be impossible), apply the move
// directly so the game never stalls.
// Cooperative-search yield (handoff W3, v2): called by aiChooseMove
// between root moves AND every AI_YIELD_NODES branch visits inside the
// recursion (ai.cpp, 2026-12-18: more often than per-root-move, so the
// screen keeps up during one long root subtree). Keeps frames drawing
// during the search (F2: the screen used to freeze) and services input
// (F3: taps used to be dropped in frame-less windows). No RNG on this
// path — the search stays deterministic.
// aiThinking/aiSearchBusy mark the AI's turn as "thinking": the pick
// cursor is hidden and the picker underline grows (drawHud).
//
// FLICKER-FREE INVARIANT: the display frame-end path transfers the
// buffer AND clears it (Gamebuino::update() -> Display::update() +
// clear()), so a transfer without a fresh draw in between puts a blank
// frame on screen — that blank flash is the flicker that killed the
// first W3, which called gb.update() on every yield while redrawing
// only every 40 ms. Here gb.update() runs ONLY right after a redraw
// (throttled to 40 ms, inside the 50 ms frame period), so every
// transferred buffer was drawn by this very call.
static void aiSearchYield(void *ctx) {
    (void)ctx;
#ifdef MJP_SP_PROBE
    // The yield chain (recursion + this callback) is deeper than any
    // probed search frame — probe it (SP=1 builds). The old per-yield
    // "Y hr" debug log is gone: in-recursion yields would emit thousands
    // of lines per search.
    mjpProbeSp();
#endif
    static uint16_t lastDrawMs = 0;
    uint16_t now = (uint16_t)millis();
    if ((uint16_t)(now - lastDrawMs) < 40)
        return; // no draw, no update: nothing on screen changes
    lastDrawMs = now;
    drawBoard(false);
    drawCursor();
    drawHud();
    gb.update();
}

static void aiEnsureSteps() {
    if (aiStepActive) {
        if (aiStepPos < aiStepCount)
            return; // still playing back
        aiStepActive = false;
        if (gameState.tokensUsed == aiTokensAtBuild) {
            SIM_LOGLN("FALLBACK direct apply");
            applyMove(&gameState, aiPending);
            resetPickCursor();
        }
        return;
    }
    if (currentPicker(gameState) != aiSide() && !aiVsAi)
        return;
    // 100 ms "thinking" pause before the blocking search — part of the
    // thinking marker (cursor hidden, underline grows), so the beat
    // reads as the AI deliberating rather than a stall.
    if (!aiThinking) {
        aiThinking = true;
        aiThinkNextMs = g_nowMs + AI_THINK_PAUSE_MS;
        return;
    }
    if ((int16_t)(g_nowMs - aiThinkNextMs) < 0)
        return;
    aiThinking = false;
    Move move;
    // Config by WHOSE turn it is (aiVsAi mode needs both sides' configs).
    const AIConfig &cfg =
        (currentPicker(gameState) == MrJack) ? AI_JACK : AI_INVESTIGATOR;
    uint32_t prevFrame = gb.frameCount;
    uint32_t t0 = millis();
    SIM_LOG("SEARCH begin T=");
    SIM_LOG(t0);
    SIM_LOG(" frame=");
    SIM_LOGLN(gb.frameCount);
    AIHooks hooks;
    hooks.ctx = nullptr;
    hooks.yieldFn = aiSearchYield;
    aiSearchBusy = true;
    aiChooseMove(&gameState, cfg, &move, &hooks);
    aiSearchBusy = false;
    SIM_LOG("SEARCH ms=");
    SIM_LOG((uint32_t)(millis() - t0));
    SIM_LOG(" frames=");
    SIM_LOG((uint32_t)(gb.frameCount - prevFrame));
    SIM_LOG(" headroom=");
    SIM_LOG(g_mjpMinHeadroom);
    SIM_LOG(" fA=");
    SIM_LOG(gb.frameCount);
    SIM_LOG(" fB=");
    SIM_LOGLN(prevFrame);
    g_mjpMinHeadroom = 0xFFFF;
    aiPending = move;
    aiTokensAtBuild = gameState.tokensUsed;
    buildAiSteps(move);
    SIM_LOG("AI pick act=");
    uint8_t logAct, logA, logB;
    mjpMoveDecode(move, &logAct, &logA, &logB); // keep the log format
    SIM_LOG((unsigned)logAct);
    SIM_LOG(" a=");
    SIM_LOG((unsigned)logA);
    SIM_LOG(" b=");
    SIM_LOG((unsigned)logB);
    SIM_LOG(" steps=");
    for (uint8_t i = 0; i < aiStepCount; i++)
        SIM_LOG((unsigned)aiStepBuf[i].kind);
    SIM_LOG(" picker=");
    SIM_LOG((unsigned)(currentPicker(gameState) == MrJack));
    SIM_LOG(" tok=");
    SIM_LOGLN((unsigned)gameState.tokensUsed);
    aiStepActive = true;
    aiStepNextMs = millis() + AI_KEY_DELAY_MS;
    // Planned schedule of the queue just built, with the frame count at
    // arm time: step i is due at arm + (i+1) * AI_KEY_DELAY_MS. The
    // fired-step lines carry their own frame counts, so the analyzer can
    // compare planned vs. actual time AND frames per step.
    SIM_LOG("PLAN T=");
    SIM_LOG(millis());
    SIM_LOG(" frame=");
    SIM_LOG(gb.frameCount);
    SIM_LOG(" at=");
    for (uint8_t i = 0; i < aiStepCount; i++) {
        if (i)
            SIM_LOG(",");
        SIM_LOG((uint32_t)(millis() + (uint32_t)(i + 1) * AI_KEY_DELAY_MS));
    }
    SIM_LOGLN("");
}

// Next replay step due this frame: its index once its delay has elapsed,
// else -1. Exhaustion is handled by aiEnsureSteps().
static int8_t aiStepDue() {
    if (!aiStepActive || aiStepPos >= aiStepCount)
        return -1;
    if ((int16_t)((uint16_t)millis() - aiStepNextMs) < 0)
        return -1;
    uint8_t idx = aiStepPos++;
    aiStepNextMs = millis() + AI_KEY_DELAY_MS;
    return (int8_t)idx;
}

// A real button press — only reached while no AI sequence is pending (the
// loop calls aiStepDue() first and swallows buttons while it plays).
static int8_t nextKey() {
    if (gb.buttons.pressed(BTN_A))
        return BTN_A;
    if (gb.buttons.pressed(BTN_B))
        return BTN_B;
    if (gb.buttons.pressed(BTN_UP))
        return BTN_UP;
    if (gb.buttons.pressed(BTN_DOWN))
        return BTN_DOWN;
    if (gb.buttons.pressed(BTN_LEFT))
        return BTN_LEFT;
    if (gb.buttons.pressed(BTN_RIGHT))
        return BTN_RIGHT;
    return -1;
} // Draw `text` centred on row `y` (font3x5 advances 4 px per glyph).
static void drawCenteredText(int8_t y, const char *text) {
    uint8_t len = 0;
    while (text[len] != '\0')
        len++;
    int8_t x = (int8_t)((LCDWIDTH - ((int8_t)len * 4 - 1)) / 2);
    for (uint8_t i = 0; i < len; i++)
        gb.display.drawChar((int8_t)(x + (int8_t)i * 4), y,
                            (unsigned char)text[i], 1);
}

// Rules §6: the Manhunt's 4th token landing triggers the Appeal. The
// CLAIM is the core's knowledge (isJackVisible) — appealForWitnesses
// takes it as given. appealForWitnesses flips the tiles, awards the turn
// token, resets the bookkeeping and advances the turn.
static void startAppeal() {
    bool claim = isJackVisible(gameState);
    appealJackVisible = claim;
    appealTurn = gameState.turn;       // shown while the claim icon is up
    appealTokenUp = gameState.tokenUp; // keep these faces until the appeal ends
    appealForWitnesses(&gameState, claim);
    appealJackTookToken = !claim; // unseen -> he takes the token
    appealAtMs = g_nowMs;
    // Appeal stinger: "A-ha!" when Jack is seen, low groan when not
    // (same channel-0 one-shot as the victory jingles).
    gb.sound.playPattern(claim ? patternAppealSeen : patternAppealHidden, 0);
    appealStage = AppealStage::Result;
}

// Appeal outcome: the board (tiles already flipped by appealForWitnesses)
// plus the claim icon at (4, 20) — visible.png when the Detectives see
// Mr Jack, invisible.png when they don't (rules §6: the claim is public).
// The icon blinks while up (~2 Hz, same phase as the token blink).
static void drawAppealResult() {
    drawBoard(true);
    gb.display.setColor(BLACK);
    if (blinkOn())
        gb.display.drawBitmap(5, 20,
                              appealJackVisible ? bmp_visible : bmp_invisible,
                              NOROT, NOFLIP);
}

// --- Plan step 22: UI phases (title / setup / help / game over) -----------
// Mirrors the top_cap pattern: gb.menu-driven screens, blocking while they
// run, the Phase machine deciding what the loop draws.
static void runStartMenu();
static void startGame();

// Help pages: LEFT/RIGHT flip; A/C return to the start menu or straight
// back into the game.
static void handleHelp() {
    if (gb.buttons.pressed(BTN_LEFT)) {
        if (helpPage > 0)
            --helpPage;
    } else if (gb.buttons.pressed(BTN_RIGHT)) {
        if (helpPage + 1 < NUM_HELP_PAGES)
            ++helpPage;
    } else if (gb.buttons.pressed(BTN_A) || gb.buttons.pressed(BTN_C)) {
        if (getHelpSource() == ScreenSource::StartMenu)
            runStartMenu();
        else
            phase = Phase::Playing; // resume the game directly
    }
}

// Print a PROGMEM string one '\n'-delimited line at a time, centering
// each line horizontally. The display's automatic wrapping must be off.
static void printCenteredLines(const char *text) {
    const char *line = text;
    gb.display.textWrap = false;
    while (true) {
        uint8_t len = 0;
        uint8_t c;
        while ((c = pgm_read_byte(line + len)) != '\0' && c != '\n')
            ++len;
        gb.display.cursorX = (LCDWIDTH - len * gb.display.fontWidth) / 2;
        for (uint8_t i = 0; i < len; ++i)
            gb.display.write(pgm_read_byte(line + i));
        if (c == '\0')
            break;
        gb.display.write('\n');
        line += len + 1;
    }
}

// Draw one help page: centered title and body text, page arrows and the
// back footer.
static void drawHelp() {
    // the page table lives in flash: fetch the string pointers first
    const char *title = (const char *)pgm_read_word(&helpPages[helpPage].title);
    const char *text = (const char *)pgm_read_word(&helpPages[helpPage].text);
    gb.display.setColor(BLACK);
    uint8_t titleLen = strlen_P(title);
    gb.display.cursorX = (LCDWIDTH - titleLen * gb.display.fontWidth) / 2;
    gb.display.cursorY = 1;
    gb.display.print((const __FlashStringHelper *)title);
    if (helpPage > 0)
        gb.display.drawChar(2, 1, '\x11', 1); // left arrow
    if (helpPage + 1 < NUM_HELP_PAGES)
        gb.display.drawChar(LCDWIDTH - 6, 1, '\x10', 1); // right arrow
    gb.display.cursorY = 10;
    printCenteredLines(text);
    uint8_t footerLen = strlen_P(helpFooter);
    gb.display.cursorX = LCDWIDTH - footerLen * gb.display.fontWidth;
    gb.display.cursorY = LCDHEIGHT - gb.display.fontHeight - 1;
    gb.display.print((const __FlashStringHelper *)helpFooter);
}

static void openHelp(ScreenSource source) {
    setHelpSource(source);
    helpPage = 0;
    phase = Phase::Help;
}

// Start menu: Play opens the setup menu (side choice or AI battle),
// Help opens the help pages; a cancel (B/C, gb.menu returns -1) drops
// back to the game title — loop() re-runs showTitle() from Phase::Title.
static void runStartMenu() {
    int8_t opt = gb.menu(startMenu, sizeof(startMenu) / sizeof(startMenu[0]));
    if (opt == 0) {
        phase = Phase::Setup;
        return;
    }
    if (opt == 1) {
        openHelp(ScreenSource::StartMenu);
        return;
    }
    phase = Phase::Title; // B/C cancel: back to the title screen
}

// Title splash + start menu. The library's title screen only shows once
// per boot (startMenuTimer); Exit from the pause menu re-displays the menu
// without the splash.
static void showTitle() {
    gb.titleScreen(F(""), bmp_logo);
    gb.battery.show = false;
    runStartMenu();
}

// Setup phase: choose the human's side or "AI battle"; B/C cancels back
// to the menu.
static void handleSetup() {
    int8_t opt = gb.menu(sideMenu, sizeof(sideMenu) / sizeof(sideMenu[0]));
    SIM_LOG("SETUP opt=");
    SIM_LOGLN((int16_t)opt);
    if (opt < 0) {
        runStartMenu();
        return;
    }
    if (opt == 2) {
        aiVsAi = true; // no human side; bots play both
        startGame();
        return;
    }
    aiVsAi = false; // normal one-human game
    setHumanSide((opt == 0) ? HumanSide::Investigator : HumanSide::MrJack);
    startGame();
}

// Pause menu (BTN_C on the board): Resume keeps playing, Help opens the
// help pages (returning here), Exit re-displays the start menu.
static void handlePause() {
    int8_t opt = gb.menu(pauseMenu, sizeof(pauseMenu) / sizeof(pauseMenu[0]));
    if (opt == 1) {
        openHelp(ScreenSource::Playing);
    } else if (opt == 2) {
        runStartMenu();
    }
    // Resume (0) or a cancel: stay in the game
}

// Start a fresh game with a random seed on the chosen side; clears any
// leftover AI key playback and the appeal stage.
static void startGame() {
    SIM_LOG("STARTGAME T=");
    SIM_LOGLN(millis());
    initGame(&gameState, pickRandomSeed());
    appealStage = AppealStage::Off;
    aiStepActive = false;
    aiStepCount = 0;
    aiStepPos = 0;
    aiThinking = false;
    resetPickCursor();
    phase = Phase::Playing;
}

// Game over: A replays with a fresh random seed, B re-displays the menu.
// In aiVsAi mode the screen also auto-dismisses after AI_AUTO_MS
// and starts the next game (user: the bot demo loops itself); A/B stay
// available until then.
static uint16_t gameOverAtMs;
static void handleGameOver() {
    if (aiVsAi && (uint16_t)(g_nowMs - gameOverAtMs) >= AI_AUTO_MS) {
        startGame();
        return;
    }
#ifndef MJP_AUTO_AI
    if (gb.buttons.pressed(BTN_A)) {
        startGame();
    } else if (gb.buttons.pressed(BTN_B)) {
        aiVsAi = false;
        runStartMenu();
    }
#endif
}

// Game-over screen: the winner plus the goal that decided it (rules
// §7/§8). An Investigator win always comes with the one-suspect goal;
// Mr Jack wins by the six-hourglass goal or by staying unseen until
// turn 8 ends.
static void drawGameOver() {
    // Inverted vs. the old black screen: same palette as the board now.
    // No fill needed: Gamebuino::update() clears the buffer to white
    // after every transfer. (And fillScreen(color) in this fork ignores
    // the color argument — always fills black — which is what made the
    // first inversion attempt render black-on-black.)
    gb.display.setColor(BLACK);
    bool investigatorWon = winner(gameState) == Investigator;
    drawCenteredText(8, investigatorWon ? "INVESTIGATOR WINS" : "MR JACK WINS");
    const char *reason;
    char reasonBuf[5]; // "<count> <hourglass glyph>"
    if (investigatorWon) {
        reason = "ONE SUSPECT LEFT";
    } else if (gameState.hourglasses >= JACK_GOAL_HOURLASSES) {
        char *c = reasonBuf;
        if (gameState.hourglasses > 9) {
            *c = (char)('0' + gameState.hourglasses / 10);
            c++;
        }
        *c = (char)('0' + gameState.hourglasses % 10);
        c++;
        *c = ' ';
        c++;
        *c = '\35'; // hourglass glyph, as in drawHud
        c++;
        *c = '\0';
        reason = reasonBuf;
    } else {
        reason = "UNSEEN UNTIL TURN 8";
    }
    drawCenteredText(20, reason);
    drawCenteredText(36, "\25 replay  \26 menu");
}

void setup() {
    gb.begin();
#ifdef MJP_SIM_SERIAL
    Serial.begin(9600); // sim console (USART.js -> #serial textbox)
#endif
    gb.display.setFont(font3x5); // 3x5 font: suspect digits + all UI text
    SIM_LOGLN("BOOT mjp");
#ifdef MJP_AUTO_AI
    // AIBATTLE=1: boot straight into an AI-vs-AI game — for headless
    // measurement runs (GBUC hostview, sim bot demos) where a scripted
    // button source must not leave the menus or desync the playback.
    aiVsAi = true;
    startGame(); // sets phase = Playing
#else
    phase = Phase::Title;
    showTitle(); // title splash + start menu (blocking); sets the phase
#endif
}

void loop() {
    if (gb.update()) {
        g_nowMs = millis(); // the frame's one clock read (see decl)
        switch (phase) {
        case Phase::Title:
            // Only reachable if the menu exits without a pick; re-show.
            showTitle();
            break;
        case Phase::Setup:
            handleSetup(); // menu-driven; no board to draw
            break;
        case Phase::Help:
            handleHelp();
            drawHelp();
            break;
        case Phase::GameOver:
            handleGameOver();
            if (phase == Phase::GameOver) // A/B may have left already
                drawGameOver();
            break;
        case Phase::Playing:
            // BTN_C opens the pause menu from the board (step 22).
#ifndef MJP_AUTO_AI
            if (gb.buttons.pressed(BTN_C)) {
                handlePause();
                break;
            }
#endif
            if (appealStage == AppealStage::Result) {
                drawAppealResult();
                bool ack = false;
#ifndef MJP_AUTO_AI
                ack = gb.buttons.pressed(BTN_A) || gb.buttons.pressed(BTN_B) ||
                      gb.buttons.pressed(BTN_UP) ||
                      gb.buttons.pressed(BTN_DOWN) ||
                      gb.buttons.pressed(BTN_LEFT) ||
                      gb.buttons.pressed(BTN_RIGHT);
#endif
                ack = ack || (aiVsAi && (uint16_t)(g_nowMs - appealAtMs) >=
                                            AI_AUTO_MS); // bot demo: no waiting
                if (ack) {
                    appealStage = AppealStage::Off;
                    resetPickCursor();
                    if (gameFinished(gameState)) {
                        phase = Phase::GameOver;
                        gameOverAtMs = g_nowMs; // aiVsAi auto-restart
                        // Victory jingles (top_cap patterns): the fast
                        // fanfare when P0 wins, the sad trombone when
                        // P1 does. In a human game P0 is whoever the
                        // human picks (humanSide, step 22); in aiVsAi P0
                        // is always the Investigator and there is no
                        // human side — getHumanSide() holds a stale value
                        // there (aiVsAi never sets it), so it must not
                        // feed the pattern choice.
                        bool p0Inv = (winner(gameState) == Investigator);
                        bool p0Won = aiVsAi ? p0Inv
                                            : (p0Inv ? (getHumanSide() ==
                                                        HumanSide::Investigator)
                                                     : (getHumanSide() ==
                                                        HumanSide::MrJack));
                        gb.sound.playPattern(
                            p0Won ? patternVictory : patternDefeat, 0);
                    }
                }
            } else if ((gameState.tokensUsed & 0xFu) != 0xFu) {
                aiEnsureSteps();
                // Input is gated on WHOSE TURN it is, not just on a
                // pending queue: between two AI sequences (the frame a
                // queue exhausts and the next build) aiStepActive is
                // briefly false, and unguarded real presses used to slip
                // into handlePick() during the AI's turn and desync the
                // playback.
                if (aiStepActive || aiTurns()) {
                    int8_t step = aiStepDue();
                    if (step >= 0)
                        applyAiStep((uint8_t)step);
                } else {
                    int8_t key = nextKey();
                    if (key >= 0) {
                        SIM_LOG("human ");
                        SIM_LOGLN((unsigned)key);
                        handlePick((uint8_t)key);
                    }
                }
                drawBoard(false);
                drawCursor();
            } else if (appealStage == AppealStage::Off) {
                // 4th token spent — start the pre-appeal beat; the claim
                // and its stinger fire when APPEAL_PAUSE_MS elapses (or a
                // button skips the wait).
                appealStage = AppealStage::Pausing;
                appealPauseAtMs = g_nowMs;
                drawBoard(false);
            } else { // AppealStage::Pausing
                // Wait out the beat; no input is read while it elapses.
                if ((uint16_t)(g_nowMs - appealPauseAtMs) >= APPEAL_PAUSE_MS) {
                    startAppeal();      // manhunt over -> Appeal for Witnesses
                    drawAppealResult(); // show the outcome this frame
                } else {
                    drawBoard(false); // wait: board holds, claim not yet up
                }
            }
            drawHud();
            break;
        }
    }
}
