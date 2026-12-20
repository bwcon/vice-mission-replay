# Third-party material

## ViceHook `menu/storylist.h`

- File: `tools/mission-replay/third_party/storylist.h`, copied unchanged from https://github.com/0x000NULL/vicehook (`menu/storylist.h`, branch `v0.9.1`, commit 5bc1fdd). It has all 266 missions with their chapter, order and kind.
- The list comes from the story data of the save editor by the same author (https://projects.ethanaldrich.net/gta6-save-editor). The author added it to ViceHook for this mod: https://github.com/0x000NULL/vicehook/discussions/12.
- Copyright (c) 2026 Ethan Aldrich. MIT License, full text in `tools/mission-replay/third_party/LICENSE-vicehook.txt`.
- The license covers the list: which node is which mission, and its chapter, order and kind. The mission titles are text of the game and belong to the publisher of the game. The license does not cover them.

## ViceHook `src/flow.cpp`, `src/patterns.cpp` and `tools/landmarks.py`

- `tools/mission-replay/flow_read.h` has code from `src/flow.cpp`. `tools/mission-replay/MissionReplay.cpp` uses its places of the script heaps. `tools/lists/get-lists.ps1` reads the start places in the way of `tools/landmarks.py`.
- Copyright (c) 2026 Ethan Aldrich. MIT License, same text as above.

## The look of the menu

- The shape of the menu is our own. The original menu of this mod (version 1.7.1) had the layout of LeonidaFPV, and the kinds of rows and the page parts in `tools/mission-replay/menu_draw.inc` still come from there: LeonidaFPV by DeraFPV (Chidera Okonkwo), GPL-3.0, https://github.com/0x-denzel/LeonidaFPV, by way of the menu of Vice City FPV by bwcon, GPL-3.0.
- The text is Chakra Petch, Copyright 2018 The Chakra Petch Project Authors (https://github.com/m4rc1e/Chakra-Petch), SIL Open Font License 1.1. The full text is in `tools/mission-replay/ui/OFL-chakrapetch.txt`, and in the zip in `MissionReplay/ui`.
- The titles are Goldman Slanted, a changed copy of Goldman Bold, Copyright 2018 The Goldman Project Authors (https://github.com/magictype/goldman), SIL Open Font License 1.1. Our changes: the letters lean 10 degrees, and the space is wider. The full text is in `tools/mission-replay/ui/OFL-goldman.txt`, and in the zip in `MissionReplay/ui`.
- `tools/mission-replay/make_ui.py` makes the other pictures in the folder `ui`.

## Facts without code

- VISE (https://github.com/letilav0/VISE, MIT, Copyright (c) 2026 letilav0): mission stages and how the game starts at one, and the table of functions for a page in VISE Menu.
- OpenRage (https://github.com/ragetools/openrage) and vi-natives (https://github.com/ragetools/vi-natives): names and descriptions of game functions. The OpenRage tools (MIT, full text in `tools/stages/LICENSE-openrage.txt`) made the list in `tools/stages`. The repository vi-natives has no license, so we use only facts from it.
- gta6-mission-replay (https://github.com/PhialsBasement/gta6-mission-replay, GPL-3.0): which functions switch a mission on again.
- Save editor by Ethan Aldrich (https://projects.ethanaldrich.net/gta6-save-editor): its public description of the save format, for the date and the checksums of an autosave.

## Pictures and data of the game

- This repository and the zip have no story pictures, recap texts, start places or start rules. Players make these from their own copy with `tools/lists/get-lists.ps1`.
- `docs/media/banner.jpg`, `cover.jpg` and `icon.png` were made with AI tools for this mod.
- The other pictures and the clips in `docs/media` are screenshots and recordings of the mod in the game. The game in them belongs to its publisher. The story picture and text of the recap are blurred.

## vicerpf

- vicerpf by Ethan Aldrich (https://github.com/0x000NULL/vicerpf, MIT License) reads the files of the game.
- `tools/lists/get-lists.ps1` downloads vicerpf 0.3.3 after the player says yes, and compares its checksum. It is not part of this repository or the zip.
- `tools/lists/missions.txt` has the mission ids of ViceHook's `storylist.h` and those of `more_ids.h`.
