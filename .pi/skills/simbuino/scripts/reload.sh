#!/bin/sh
# Reload the Simbuino4Web page with the built hex (fresh app state).
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
PW=$("$DIR/pwjs.sh")
node "$PW" open "http://localhost:8000/Index.html?hex=hex/mjp.ino.hex"