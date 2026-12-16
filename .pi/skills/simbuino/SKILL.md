---
name: simbuino
description: Drive the Simbuino4Web Gamebuino emulator (localhost:8000) with keyboard input and screenshot the 84x48 LCD canvas to debug Mr. Jack Pocket UI workflows. Use when testing, inspecting, or debugging the Gamebuino app/simulator screens (title, menus, board, appeal dialog) in a browser.
---

# Simbuino4Web control & screenshots

The Gamebuino app is served by Simbuino4Web at
`http://localhost:8000/Index.html?hex=hex/mjp.ino.hex` (the Makefile's `sim`
target builds and copies `mjp.ino.hex` there). This skill drives it with the
Playwright CLI wrapper from the `playwright-browser` skill and screenshots the
emulator canvas.

## Rules

- **Reload the page before starting any key sequence** so every scripted run
  begins from a fresh app state (stale game state skews results).
- Save screenshots to `/tmp/mjp-screenshots/` and **read the PNG back** — the
  emulator output is only readable visually.

## Helper scripts (run from this skill's directory)

```sh
scripts/reload.sh        # navigate to the sim URL (fresh load)
scripts/key.sh K         # focus canvas, press one key ~120ms, wait 600ms
scripts/shot.sh name     # element-screenshot canvas#canvas to /tmp/mjp-screenshots/name.png
```

Keys (`Simulation.js` ProcessKey): **BTN_A = K, BTN_B = L, BTN_C = R**; D-pad:
**E=up, S=left, D=down, F=right**.

Or inline via the playwright wrapper. `$PW` is **not** inside the skill
directory — resolve it with `scripts/pwjs.sh` (or set `PW_JS`); its usual
location is `~/.pi/agent/npm/node_modules/pi-playwright/skills/playwright-browser/scripts/pw.js`
(too deep for a `find ~ -maxdepth 4` — don't search for it, just use
pwjs.sh):

```sh
PW=$("$DIR/pwjs.sh")   # DIR = this skill's scripts/ directory
node "$PW" run-code 'async (page) => {
  await page.evaluate(() => document.getElementById("canvas").focus());
  await page.keyboard.down("k"); await page.waitForTimeout(120); await page.keyboard.up("k");
  await page.waitForTimeout(600);
}'
```

## The screen area

The simulated LCD is `<canvas id="canvas">` (tabindex=1, internal 84×48,
displayed 315×180 CSS px), centered in the page below the heading (~x=319,
y=102, ~317×182 incl. border). Below it: Reset/Loader/Unmute buttons, fps
readout, HEX/IMG file inputs. Keydown/keyup listeners are attached to the
canvas itself, so **the canvas must have focus**:
`page.evaluate(() => document.getElementById("canvas").focus())` (a click on
the canvas also focuses it).

## Workflow for UI debugging

1. `scripts/reload.sh`, wait ~1–2 s for the hex to boot.
2. Focus the canvas, then send key presses one at a time, screenshotting
   between presses (`key.sh` + `shot.sh`), and read each PNG before deciding
   the next key.
3. For multi-step sequences use one `run-code` with a press helper:

```js
async (page) => {
  const press = async (k) => { await page.keyboard.down(k); await page.waitForTimeout(120);
    await page.keyboard.up(k); await page.waitForTimeout(600); };
  await page.evaluate(() => document.getElementById("canvas").focus());
  await press("k");
  await page.locator("#canvas").screenshot({path: "/tmp/mjp-screenshots/step1.png"});
}
```

## Working out expected screens

The flows (title, menus, board rendering, appeal dialog) change as
implementation progresses — do not rely on remembered screen content. Derive
what a screen should show from the source (the phase state machine in
`mjp.ino`, the drawing helpers, and the sprite/menu tables in `progmem.h`)
before pressing keys, and verify every step against the screenshot rather
than assuming. For board states, cross-check against `GameState` in
`core.h` and the rules in `doc/rules.md`.

## Pitfalls learned

- **Locating `pw.js`: don't `find` for it.** It lives under the pi npm tree
  (`~/.pi/agent/npm/node_modules/pi-playwright/skills/playwright-browser/scripts/pw.js`),
  deeper than a shallow home-dir search reaches. `scripts/pwjs.sh` is the
  supported resolver (honors `PW_JS`); the helper scripts already use it.
- The **first press right after page load can be dropped**; wait 1–2 s after
  reload (and re-focus) before the scripted sequence.
- **`gb.menu()` is blocking and consumes the next BTN_A as a confirm of the
  default item.** Never pre-queue a BTN_A when a menu is about to appear;
  navigate with D (down) presses first, verify the highlight with a
  screenshot, then confirm with K.
- Console 404s (Deltas.js, PortRegister.js, favicon.ico) and the
  ScriptProcessorNode deprecation warning are benign; the emulator runs at
  ~62 fps regardless.
- Screenshots of the canvas are ~317×182 px with pixelated 84×48 content —
  read them as images; short labels drawn at 1:1 are legible, smaller text
  may not be.
