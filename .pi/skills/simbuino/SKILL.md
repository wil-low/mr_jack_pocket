---
name: simbuino
description: Drive the Simbuino4Web Gamebuino emulator (localhost:8000) with keyboard input, screenshot the 84x48 LCD canvas, and read the sketch's serial console to debug Mr. Jack Pocket UI workflows. Use when testing, inspecting, or debugging the Gamebuino app/simulator screens (title, menus, board, appeal dialog) in a browser.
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
- **Cache-bust after a rebuild**: the wrapper's browser profile persists, so
  re-navigating to the same `?hex=` URL can run a *cached* hex and silently
  test the wrong binary. Append a unique parameter:
  `page.goto(".../Index.html?hex=hex/mjp.ino.hex&cb=" + Date.now())`.
- Save screenshots to `/tmp/mjp-screenshots/` and **read the PNG back** — the
  emulator output is only readable visually.
- **Don't squint at 84×48 for state truth.** Tiny 3×5 glyphs (token digits,
  debug text, consumed-token shifts) are easy to misread and cost whole
  cycles. For state/timing questions, prefer temporary instrumentation —
  serial logs (below) or a temporary LCD overlay — and reserve screenshots
  for layout checks.

## Helper scripts (run from this skill's directory)

```sh
scripts/reload.sh        # navigate to the sim URL (fresh load; no cache-bust)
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
readout, HEX/IMG file inputs, and the serial textbox. Keydown/keyup
listeners are attached to the canvas itself, so **the canvas must have
focus**: `page.evaluate(() => document.getElementById("canvas").focus())`
(a click on the canvas also focuses it).

## Serial console (sim textbox)

The page carries `<textarea id="serial">`, and the patched `USART.js` logs
every write to the AVR's UDR0 — i.e. `Serial.print`/`println` from the
sketch — into it. This is the reliable channel for state/timing truth
(which steps fired, when, token bitmasks, picker, …).

- Read it back with `return await page.evaluate(() =>
  document.getElementById("serial").value);` — `require("fs")` is **not**
  available inside `run-code`; return the string and read it from the tool
  output.
- On the sketch side the MJP logging is gated: define `MJP_SIM_SERIAL`
  (top of `mjp.ino` or `-DMJP_SIM_SERIAL` on the arduino-cli line) to emit
  AI-playback logs; the default build prints nothing. Note the UART/Print
  buffers cost ~260B RAM on the ATmega328.
- `Serial.begin(9600)` must run in `setup()`; the emulator always reports
  the transmit buffer as empty, so prints never block.

## Workflow for UI debugging

1. Cache-busted reload (see Rules), wait ~1–2 s for the hex to boot.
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

4. To hunt stalls or verify cadence, sample the canvas densely (e.g. every
   250–300 ms into `run-*.png`) and compare consecutive files (`cmp`/md5)
   for identical runs — a stall shows up as a long identical stretch, and
   the serial log shows which step fired when.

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
  screenshot, then confirm with K. Note the title splash may or may not
  consume the first press depending on timing — check a screenshot before
  assuming which screen a press landed on.
- **Stale hex cache** (see Rules) produced logs identical across builds
  once; only a visible change (e.g. a `Serial.println("build N")` marker)
  proves the new binary ran.
- Console 404s (Deltas.js, PortRegister.js, favicon.ico) and the
  ScriptProcessorNode deprecation warning are benign; the emulator runs at
  ~62 fps regardless.
- Screenshots of the canvas are ~317×182 px with pixelated 84×48 content —
  read them as images; short labels drawn at 1:1 are legible, smaller text
  may not be.