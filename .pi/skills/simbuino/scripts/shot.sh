#!/bin/sh
# Screenshot the emulator canvas into /tmp/mjp-screenshots/<name>.png
set -e
NAME=$1
[ -n "$NAME" ] || { echo "usage: shot.sh NAME" >&2; exit 2; }
mkdir -p /tmp/mjp-screenshots
DIR=$(cd "$(dirname "$0")" && pwd)
PW=$("$DIR/pwjs.sh")
node "$PW" run-code "async (page) => {
  await page.locator('#canvas').screenshot({path: '/tmp/mjp-screenshots/$NAME.png'});
}"