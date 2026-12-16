#!/bin/sh
# Resolve the playwright-browser CLI wrapper (override with PW_JS env var).
if [ -n "$PW_JS" ]; then
  echo "$PW_JS"
else
  P="$HOME/.pi/agent/npm/node_modules/pi-playwright/skills/playwright-browser/scripts/pw.js"
  [ -f "$P" ] && echo "$P" || { echo "pw.js not found at $P; set PW_JS" >&2; exit 1; }
fi