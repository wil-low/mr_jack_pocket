#!/bin/sh
# Focus the emulator canvas and press one key ~120ms, then wait 600ms.
# Keys: K=BTN_A L=BTN_B R=BTN_C E=up S=left D=down F=right
set -e
KEY=$1
[ -n "$KEY" ] || { echo "usage: key.sh K|L|R|E|S|D|F" >&2; exit 2; }
DIR=$(cd "$(dirname "$0")" && pwd)
PW=$("$DIR/pwjs.sh")
node "$PW" run-code "async (page) => {
  await page.evaluate(() => document.getElementById('canvas').focus());
  await page.keyboard.down('$KEY');
  await page.waitForTimeout(120);
  await page.keyboard.up('$KEY');
  await page.waitForTimeout(600);
}"