#!/bin/sh
# Fullban Decks. Opens over the MPC, which stays open. NEVER restarts the MPC. The add-in is loaded by the MPC itself at every start, by the
# device script "Fullban Decks" (this tile puts it in place if it is missing or older). Made by Fullban - built with Claude
D="${AZ0X_SCRIPT_SRCDIR:-$(pwd)}"; H=/data/fullban-decks; R=/run/fullban-decks; LOCK=/tmp/fullban-decks.lock; V="${D%/Launchers/*}/Devices/Fullban Decks"
[ "$(uname -m)" = aarch64 ] && [ "$(hostname)" = mpc-xl ] || exit 1
mkdir "$LOCK" 2>/dev/null || exit 0
trap 'rmdir "$LOCK" 2>/dev/null; rm -f /run/fullban-app-visible' EXIT INT TERM
log() { echo "$(date '+%H:%M:%S') $*" >> "$D/launch.log"; }
[ -f "$D/launch.log" ] && [ "$(wc -c < "$D/launch.log")" -gt 30000 ] && rm -f "$D/launch.log"
mkdir -p "$H" "$R" "$V"
same() { [ -f "$2" ] && [ "$(md5sum < "$1")" = "$(md5sum < "$2")" ]; }
put() { same "$1" "$2" || { cp "$1" "$2.new" && chmod 755 "$2.new" && mv "$2.new" "$2"; }; }   # a new file each time: the one the MPC has loaded is never written over
put "$D/fullban-decks" "$H/fullban-decks" && put "$D/device/fullban_decks.so" "$V/fullban_decks.so" && put "$D/device/fullban_decks.lua" "$V/fullban_decks.lua" && put "$D/device/fullban_decks.ini" "$V/fullban_decks.ini" || { log "no room on the internal storage"; exit 1; }
name() { printf '{ "name": "%s", "file": "launch.sh" }\n' "$1" > "$D/launcher.json.new" && { cmp -s "$D/launcher.json.new" "$D/launcher.json" && rm -f "$D/launcher.json.new" || mv "$D/launcher.json.new" "$D/launcher.json"; }; }
p=$(pidof MPC | cut -d' ' -f1)
if [ -z "$p" ] || ! grep -q "/fullban_decks.so" "/proc/$p/maps" 2>/dev/null || ! grep -q "add-in 1[.]0 in the MPC (pid $p[,)]" "$R/addin.log" 2>/dev/null; then
  # a tile cannot draw while the MPC runs, but the menu reads the tile's name each time it opens: so the name says what to do
  if grep -q 'Enhancements.UnverifiedControllerScripts" val="1"' /data/Settings/MPC/MPC.settings 2>/dev/null; then name "Decks: XL off + on, then tap"; else name "Decks: turn on Scripts, XL off + on"; fi
  rm -f "$H/loading"; sync; log "not in the MPC yet: it goes in by itself the next time the XL is switched on, with Unverified Controller Scripts on. Nothing was restarted"; exit 0
fi
[ -d /data/fullban ] && : > /run/fullban-app-visible
name "Fullban Decks"; log "Decks opens"; cd "$H"; DECKS_DIR="$H" "$H/fullban-decks" decks >> "$D/launch.log" 2>&1; log "Decks closed ($?)"
cp "$H/decks.log" "$R/addin.log" "$D/" 2>/dev/null
