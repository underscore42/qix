# QIX

A QIX-style area-claiming game for the Neo Geo Pocket Color.
Studio So Not Kansai.

| | |
|---|---|
| ![title](screenshots/title.png) | ![drawing](screenshots/drawing.png) |
| Title | Drawing a line out from the border |
| ![claimed](screenshots/claimed.png) | ![qix](screenshots/qix-roaming.png) |
| 35% claimed | The Qix keeps to its side |

Screenshots are from the PC simulator, at the NGPC's real 160×152, doubled.

## How to play

Claim 75% of the field to clear the level. Draw lines out from the border;
when a line closes, every part of the field the Qix can't reach is yours.
Don't let the Qix touch a line you're drawing, keep away from the Sparx
running along the edges, and don't stop half way: the fuse burns along your
line toward you.

| Button | |
|---|---|
| D-pad | Move along the lines |
| A + direction | Draw FAST (blue) |
| B + direction | Draw SLOW (red, double points) |
| Option | Pause |

More Sparx join from level 3 and level 6. Your best score this session
shows on the title screen (it isn't saved when the power goes off).

## How it works

- **The field** is a grid of 80×68 nodes, each a 2×2 pixel block, so lines
  are one pixel wide and sit on any even pixel. Walking, drawing, filling,
  the percentage and the Qix's bouncing all work on that grid; the screen is
  rendered from it, a few tiles a frame, so a fill sweeps in.
- **Closing a line:** a scanline flood marks everything the Qix can reach;
  everything else is filled, so any number of pockets fill at once. Narrow
  one-node dead ends the Qix could never fit into are filled too.
- **Sound:** the framework's sound driver, channels 1 and 2, one effect a
  frame.

## Building

Needs the Toshiba TLCS-900H toolchain (cc900, tulink, tuconv, s242ngp) under
Wine, and `system.lib` from an NGPC SDK, in `../ngpcbins` (not included).
The framework in `common/` is the ameliandev ngpc-project-template.

```bash
cd qix
make clean && make        # bin/qix.ngp
```

Tested in Mednafen.

## Credits

- Game design and code: Steven (underscore42), Studio So Not Kansai
- Framework: ameliandev ngpc-project-template
- Toolchain: Toshiba TLCS-900H
- Emulation: Mednafen
