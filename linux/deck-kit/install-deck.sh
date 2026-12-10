#!/bin/bash
# Builds and installs the FM4 Static Recomp Flatpak (this kit's launcher, mods included) on a
# Steam Deck or any Linux with Flatpak. Run it from Desktop Mode, in Konsole:
#
#     ./install-deck.sh
#
# Needs no system packages and no root: everything goes into your user's Flatpak installation.
# Downloads from Flathub on first run: Flatpak Builder, the Freedesktop SDK (about 600 MB) and
# its LLVM 22 extension. Everything it prints also goes to install-deck.log beside it.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
APP=io.github.waterbiscuit5.FM4StaticRecomp
FLATHUB=https://dl.flathub.org/repo/flathub.flatpakrepo
LOG="$HERE/install-deck.log"

exec > >(tee -a "$LOG") 2>&1
echo "=== $(date '+%Y-%m-%d %H:%M:%S') install-deck.sh in $HERE"
echo "kit: $(cat "$HERE/KIT-VERSION.txt" 2>/dev/null || echo unknown)"
echo "os: $(. /etc/os-release 2>/dev/null; echo "${PRETTY_NAME:-unknown}"), flatpak $(flatpak --version 2>/dev/null || echo missing)"
echo "free space in $HERE: $(df -h --output=avail "$HERE" | tail -1 | tr -d ' ')"

if ! command -v flatpak >/dev/null; then
    echo "FAIL: flatpak is not installed"
    exit 1
fi

step() { echo; echo "--- $(date '+%H:%M:%S') $*"; }

step "Flathub remote (user)"
flatpak remote-add --user --if-not-exists flathub "$FLATHUB"

step "Flatpak Builder"
if flatpak info org.flatpak.Builder >/dev/null 2>&1; then
    echo "already installed"
else
    flatpak install --user -y --noninteractive flathub org.flatpak.Builder
fi

step "Build and install $APP (about 5 minutes the first time, mostly downloads)"
cd "$HERE/flatpak"
flatpak run org.flatpak.Builder --user --install --force-clean --disable-cache \
    --install-deps-from=flathub \
    --state-dir="$HERE/.flatpak-state" "$HERE/.flatpak-build" "$APP.yml"

# The build folders are only needed while building (about 1 GB).
rm -rf "$HERE/.flatpak-build" "$HERE/.flatpak-state"

step "Installed"
flatpak info --user "$APP" | sed -n '1,12p'

cat <<EOF

PASS: the launcher is installed ("FM4 Static Recomp" in the app menu).

Next:
  1. Start it from the app menu, choose your Disc 1 (folder or .iso) and let it build the game
     (15 to 25 minutes on a Deck). Install Disc 2 there too if you use it. Close the launcher
     when it says READY.
  2. Bring your mods' settings, music, camera file and saves over:
         $HERE/import-mods.sh
EOF
