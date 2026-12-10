#!/bin/bash
# Copies the mods' settings, the FH2 music, the tuned camera file and the saves from this kit
# into the Flatpak's game data. Run it after the launcher has built the game once, with the
# launcher and the game closed:
#
#     ./import-mods.sh
#
# Runs import-mods.py with the Flatpak's own Python, inside the app's sandbox, so it writes
# exactly where the launcher reads (~/.var/app/<app>/data/data). Keeps a copy of every file it
# replaces; the log is data/logs/import-mods.log there and import-mods.log beside this script.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
APP=io.github.waterbiscuit5.FM4StaticRecomp
if ! flatpak info "$APP" >/dev/null 2>&1; then
    echo "FAIL: $APP is not installed: run ./install-deck.sh first"
    exit 1
fi
flatpak run --command=python3 "$APP" "$HERE/import-mods.py" "$HERE/mods-data" "$@" 2>&1 |
    tee -a "$HERE/import-mods.log"
exit "${PIPESTATUS[0]}"
