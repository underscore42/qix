# SIDEWINDER

NGPC homebrew side-scrolling shooter inspired by the arcades in
the '80s.

## Controls (Mednafen)

| Key   | NGPC   | Action        |
|-------|--------|---------------|
| W     | Up     | Move up       |
| S     | Down   | Move down     |
| A     | Left   | Move left     |
| D     | Right  | Move right    |
| Z     | A      | Fire / Start  |
| Enter | Option | Pause         |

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
cp baseline/common/* sidewinder/common/
cp baseline/lib/system.lib sidewinder/lib/
```

### Build & Run
```bash
cd sidewinder
make clean && make && make run
```

## Project Structure
```
sidewinder/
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
│   └── sidewinder.lcf       # Linker command file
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
