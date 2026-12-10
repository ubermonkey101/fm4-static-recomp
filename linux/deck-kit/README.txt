FM4 Static Recomp with mods: Steam Deck kit
============================================

This kit installs the Linux launcher as a Flatpak, built from the mod/linux-deck branch (all the
mods plus the native Linux port, upstream PR 110), and brings a Windows install's mod settings,
FH2 radio music, head motion camera file and saves over.

You need: Desktop Mode, an internet connection, about 6 GB free (runtime, build tools, the
game build), your own FM4 Disc 1 (folder or .iso), and Disc 2 if you use it.

1. Unpack the kit in your home folder (not /tmp), in Konsole:
       tar -xzf FM4-Deck-Kit.tar.gz
       cd FM4-Deck-Kit

2. Install the launcher (no root, no system packages; log: install-deck.log):
       ./install-deck.sh

3. Start "FM4 Static Recomp" from the app menu. Choose Disc 1, let it build (15 to 25 minutes on
   a Deck), install Disc 2 if you have it. Close the launcher at READY.

4. Import the mods' data (log: import-mods.log; every replaced file is backed up first):
       ./import-mods.sh
   Add --dry-run to see what it would change first.

5. Gaming Mode: in Desktop Mode open Steam, Games > Add a Non-Steam Game to My Library, tick
   "FM4 Static Recomp". In the shortcut's Properties set Launch Options to:
       --skip-launcher
   Change mod settings by starting it from the app menu in Desktop Mode (the launcher's gamepad
   control is Windows-only; touch and the trackpads work).

Files for bug reports: install-deck.log and import-mods.log here, and
~/.var/app/io.github.waterbiscuit5.FM4StaticRecomp/data/data/logs/ (runtime.log, launcher.log).
