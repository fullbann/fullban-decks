# Fullban Decks

Two decks and a mixer for the **Akai MPC XL**, with stems. It opens over the MPC, which stays open behind it.

![Fullban Decks](pictures/decks.jpg)

**[Download Fullban Decks 1.0.3](https://github.com/fullbann/fullban-decks/raw/main/download/Fullban-Decks-1.0.3-MPC-XL.zip)** (MPC XL only)

## What it does

- Two decks with sync, key lock, pitch, loops and four saved cues each
- Stems, split on your own unit by the MPC's own Stems
- Pads, Q-Links, knob screens, buttons and level meters all work it
- Records your mix
- Hold **SHIFT** for a picture of what every button does

![What every button does](pictures/buttons.png)

## New in 1.0.3

- Works wherever the tile is installed, and comes with an uninstaller. Nothing else has changed since 1.0.2.

## New in 1.0.2

- FILTER no longer clicks when you turn it past the centre.
- If memory or drive space runs out while stems are being split, Decks says so and leaves no half-made stems behind. Before, a stem could go missing without a word, and running out of memory could take the MPC down.
- If Decks can't load fully when the MPC starts, it takes itself out and leaves the MPC as it was.
- The tile's name says more about what is wrong if an install doesn't work.

**Updating from 1.0:** save your project, copy only the `Launchers` folder over the old one, tap the tile once, then switch off and on. The tile puts the rest in place.

## What you need

- An MPC XL on MPC OS 3.11. Other MPCs and the Force are not supported.
- **Preferences > Enhancements**: turn on **Enable Enhancements**, **Launchers** and **Unverified Controller Scripts**

**Tested on:** one MPC XL, on the 3.11.0.14 beta. The public 3.11.0.12 has the same code in the places Decks uses, checked by comparing the two, but Decks has not been run on it yet. If you try it, please [say how it went](https://github.com/fullbann/fullban-decks/issues).

## Install

1. Save your project.
2. Unzip the download. Inside is a folder called `MPC Documents`.
3. Copy its `Launchers` and `Devices` folders into `MPC Documents` on the MPC XL's internal drive. Say yes to merging folders.
4. Switch the MPC XL off and on.
5. Open the menu, go to the launcher tiles and tap **Fullban Decks**.

If Decks is not ready, the tile's name changes to say what to do. Close the menu and open it again to see it.

To remove it, delete `Launchers/Fullban Decks` and `Devices/Fullban Decks`, then switch off and on. A small folder, `/data/fullban-decks`, stays behind and does nothing on its own.

## Your music

Put WAV or MP3 songs in a folder called `Fullban Decks` at the top of your SD card, USB drive or SSD. Decks makes the folder the first time you open it. Press **SOUNDS** to pick a different folder. Recorded mixes go in `Mixes`, inside the Decks folder.

## Handy buttons

- **Cue pads:** tap to set, tap again to jump there. With the other deck playing, it lands on the beat.
- **CLEAR:** back to the start of the song, on the beat
- **STOP twice:** stop, and back to the start
- **ERASE + a cue:** delete that cue
- **Hold MENU:** leave Decks

## Good to know

- It loads a native library into the MPC program each time the MPC starts. That library runs with root's rights and does nothing until you open Decks.
- If the MPC goes down three times in a row just after loading it, it stays out. The tile then says "Decks: XL off + on, then tap". Tap it once, switch off and on, and it tries again.
- Stems need MPC functions that Decks looks for by their shape. If an MPC update changes them, stems switch off and the rest carries on.
- It is fan-made. It is not made, checked or supported by Akai or inMusic. Use it at your own risk.

## Build

```
cd src
python3 -m pip install ziglang==0.15.1
Z="python3 -m ziglang cc -target aarch64-linux-gnu.2.28 -mcpu=cortex_a76 -O2 -s -w"
$Z -fPIC -shared -fvisibility=hidden -Wl,-z,nodelete -o fullban_decks.so addin.c -lm -lpthread -ldl
$Z -o fullban-decks decks.c -lm -lpthread -ldl
```

`tests` has a pretend MPC for trying it on a Linux PC.

## Tips

Decks is free. If you like it, a tip keeps it going: **[ko-fi.com/fullban31313](https://ko-fi.com/fullban31313)**

## Licence and thanks

MIT, see [LICENSE](LICENSE). It uses work by Sean Barrett, David Reid, The Inter Project Authors, poloq and contributors, and inMusic's MPC SDK documents. Their licences are in [LICENSES.txt](install/MPC%20Documents/Launchers/Fullban%20Decks/LICENSES.txt).

Made by Fullban · built with Claude
