# QIX

NGPC homebrew, qix it's the '80s.

## Controls (Mednafen)

| Key   | NGPC   | Action        |
|-------|--------|---------------|
| W     | Up     | Move up       |
| S     | Down   | Move down     |
| A     | Left   | Move left     |
| D     | Right  | Move right    |
| Z     | A      | Hold + direction: draw FAST (blue) / Start |
| X     | B      | Hold + direction: draw SLOW (red, double points) |
| Enter | Option | Pause         |

## How it works (v2 core)

- **Backing store:** `g[68][80]`, one byte per node. A node is a 2x2 pixel block, so lines are 1 px wide and can sit on any even pixel.
- **Gameplay runs on the grid:** walking, drawing, closing, filling, the % and the Qix bounce.
- **The screen is rendered from the grid:** the 340 framebuffer tiles are drawn a batch per frame (8 tiles), so fills sweep in.
- **Fill:** a scanline flood from the Qix marks everything it can reach. Every other open node is enclosed and gets filled, so any number of pockets fill at once, with no "which side" guess.
- **Qix:** a bundle of 10 lines. Its ends bounce off anything that isn't open. If it touches your stix, or comes within 2 px of you while you're drawing, you're dead.
- **Sparx:** follow the open lines, one left-handed and one right-handed. There are 2 on levels 1-2, 3 up to level 5, then 4.
- **Fuse:** stop while drawing and after 0.4 s a spark burns along your line toward you.
- **Dead lines:** a line with no open ground beside it can no longer be walked, the same as the arcade.

The old tile-grid version is in `notes/main_v1_tilegrid.c.txt`.

## Building

### Prerequisites
- Linux (tested on Linux Mint)
- Wine 5.0+
- TLCS-900H toolchain (cc900, tulink, tuconv, s242ngp)
- ameliandev ngpc-project-template (library.c/h, ngpc.h, system.lib)
- Mednafen 1.22+

### Setup
```bash
cd ~/projects/ngpc/devkit/
# Copy framework from template or existing project:
cp baseline/common/* qix/common/
cp baseline/lib/system.lib qix/lib/
```

### Build & Run
```bash
cd qix
make clean && make && make run
```

## Project Structure
```
qix/
├── Makefile
├── toolchain.mk        # Relative toolchain paths
├── src/
│   ├── main.c          # Complete game (single-file C89)
│   ├── tiles.h         # Auto-generated tile data
├── common/             # ameliandev framework (copy in)
│   ├── ngpc.h
│   ├── library.c/h
│   └── library.inc
│   └── carthdr.h       # ROM header
├── lib/
│   └── system.lib      # NGPC system library (copy in)
├── lcf/
│   └── qix.lcf       # Linker command file
├── tools/
│   └── build_assets.py  # Sprite/tile data generator
├── assets/             # Source artwork
├── build/              # Intermediate files
└── bin/                # Output ROM
```

## Credits
- Game design & code: Steven aka gandalf and/or underscore42
- Sprite art: Hand-drawn pixel art inspired by R-Type (Irem, 1987)
- Framework: ameliandev ngpc-project-template
- Toolchain: Toshiba TLCS-900H
- Sound driver: Dark Fader / Thor
- Emulation: Mednafen
