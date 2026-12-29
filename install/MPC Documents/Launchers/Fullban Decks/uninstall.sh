#!/bin/sh
# Fullban Decks: takes away what the tile put outside its own folder. The tile's folder itself is removed by whoever runs this.
# Your music, cues, stems and recorded mixes are left alone. MPC keeps running, the add-in is gone from the next off and on.
# Made by Fullban - built with Claude
if pidof fullban-decks > /dev/null 2>&1; then echo "Decks is open: hold MENU to leave it, then try again"; exit 1; fi
cd "/nvme/MPC Documents/Devices/Fullban Decks" 2>/dev/null && {
  rm -f fullban_decks.so fullban_decks.lua fullban_decks.ini fullban_decks.so.new fullban_decks.lua.new fullban_decks.ini.new; cd /
  rmdir "/nvme/MPC Documents/Devices/Fullban Decks" 2>/dev/null || echo "Devices/Fullban Decks has other files in it, left there"
}
cd /data/fullban-decks 2>/dev/null && {
  rm -f fullban-decks fullban-decks.new decks.log loading loading.new decks-folders.cfg decks-fx.cfg decks-map.cfg decks-padlight.cfg sound.cfg meter.cfg fullban_decks.so live3-knobs-reversed; cd /
  rmdir /data/fullban-decks 2>/dev/null || echo "/data/fullban-decks has other files in it, left there"
}
sync; echo "Fullban Decks is taken out. Switch the MPC off and on to finish"; exit 0
