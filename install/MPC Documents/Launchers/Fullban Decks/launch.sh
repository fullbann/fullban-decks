#!/bin/sh
# Fullban Decks. Opens over the MPC, which stays open. NEVER restarts the MPC. The add-in is loaded by the MPC itself at every start, by the
# device script "Fullban Decks" (this tile puts it in place if it is missing or older). Made by Fullban - built with Claude
D="${AZ0X_SCRIPT_SRCDIR:-$(pwd)}"; H=/data/fullban-decks; R=/run/fullban-decks; LOCK=/tmp/fullban-decks.lock; V="/nvme/MPC Documents/Devices/Fullban Decks"
[ "$(uname -m)" = aarch64 ] && [ "$(hostname)" = mpc-xl ] || exit 1
log() { echo "$(date '+%H:%M:%S') $*" >> "$D/launch.log"; }
born() { cut -d')' -f2- "/proc/$1/stat" 2>/dev/null | cut -d' ' -f21; }   # when a program started: a number that is used again later is not the same program
if ! mkdir "$LOCK" 2>/dev/null; then
  sleep 1; op=; ob=; [ -f "$LOCK/who" ] && read -r op ob < "$LOCK/who"
  if [ -n "$op" ] && [ -n "$ob" ] && [ "$(born "$op")" = "$ob" ]; then log "Decks is open already"; exit 0; fi
  if pidof fullban-decks > /dev/null; then log "Decks is still running, not opened twice"; exit 0; fi
  log "cleared up after a Decks that was cut off"
fi
echo "$$ $(born $$)" > "$LOCK/who"
trap 'rm -f /tmp/fullban-decks.lock/who; rmdir /tmp/fullban-decks.lock 2>/dev/null; rm -f /run/fullban-app-visible' EXIT INT TERM
[ -f "$D/launch.log" ] && [ "$(wc -c < "$D/launch.log")" -gt 30000 ] && rm -f "$D/launch.log"
same() { [ -f "$2" ] && [ "$(md5sum < "$1")" = "$(md5sum < "$2")" ]; }
put() { same "$1" "$2" || { cp "$1" "$2.new" && chmod 755 "$2.new" && mv "$2.new" "$2"; }; }   # a new file each time: the one the MPC has loaded is never written over
name() { printf '{ "name": "%s", "file": "launch.sh" }\n' "$1" > "$D/launcher.json.new" && { cmp -s "$D/launcher.json.new" "$D/launcher.json" && rm -f "$D/launcher.json.new" || mv "$D/launcher.json.new" "$D/launcher.json"; }; }
bad() { log "$2"; name "$1"; sync; exit 1; }
mkdir -p "$H" "$R" "$V" || bad "Decks: could not install" "could not make the folders $H and $V"
for f in "fullban-decks|$H" "device/fullban_decks.so|$V" "device/fullban_decks.lua|$V" "device/fullban_decks.ini|$V"; do
  a="$D/${f%%|*}"; t="${f##*|}"; [ -s "$a" ] || bad "Decks: copy the folders again" "$a is missing: copy both folders from the download again"
  put "$a" "$t/${a##*/}" && continue
  k=$(df -kP "$t" | awk 'NR > 1 { for (i = 2; i <= NF; i++) if ($i ~ /%$/) { print $(i-1); exit } }')
  if [ "${k:-0}" -lt 8000 ]; then bad "Decks: no room on the MPC" "no room in $t, $k KB free"; else bad "Decks: could not install" "could not write ${a##*/} in $t, $k KB free"; fi
done
p=$(pidof MPC | cut -d' ' -f1)
if [ -z "$p" ] || ! grep -q "/fullban_decks.so" "/proc/$p/maps" 2>/dev/null || ! grep -q "add-in 1[.]0[.]1 in the MPC (pid $p[,)]" "$R/addin.log" 2>/dev/null; then
  # it tried at this start of the MPC and took itself out again: the log says why
  if [ -n "$p" ] && grep -q "NOT in the MPC (pid $p)" "$R/addin.log" 2>/dev/null; then name "Decks: did not start, see log"; cp "$R/addin.log" "$D/" 2>/dev/null; log "$(grep "NOT in the MPC (pid $p)" "$R/addin.log" | tail -n 1)"; exit 0; fi
  # a tile cannot draw while the MPC runs, but the menu reads the tile's name each time it opens: so the name says what to do
  if grep -q 'Enhancements.UnverifiedControllerScripts" val="1"' /data/Settings/MPC/MPC.settings 2>/dev/null; then name "Decks: XL off + on, then tap"; else name "Decks: turn on Scripts, XL off + on"; fi
  rm -f "$H/loading"; sync; log "not in the MPC yet: it goes in by itself the next time the XL is switched on, with Unverified Controller Scripts on. Nothing was restarted"; exit 0
fi
[ -d /data/fullban ] && : > /run/fullban-app-visible
name "Fullban Decks"; log "Decks opens"; cd "$H"; DECKS_DIR="$H" "$H/fullban-decks" decks >> "$D/launch.log" 2>&1; log "Decks closed ($?)"
cp "$H/decks.log" "$R/addin.log" "$D/" 2>/dev/null
