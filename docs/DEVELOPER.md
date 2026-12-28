# Developer notes

Players: read the [README](../README.md).

## Files

| File | What it is |
|---|---|
| `tools/mission-replay/MissionReplay.cpp` | The plugin |
| `tools/mission-replay/player_lists.h` | Favorites, scene names, and the address of the form |
| `tools/mission-replay/saves_folder.h` | Finds the saves folder of the running game |
| `tools/mission-replay/net_read.h` | Reads the list of good names from GitHub |
| `tools/mission-replay/replay_car.inc` | Brings the current car of the player |
| `tools/mission-replay/replay_partner.inc` | Asks the game to bring the partner |
| `tools/mission-replay/menu_draw.inc` | Draws the menu in the look "Slipstream", which all mods of bwcon share: `buildPage` makes the content of a page, `drawMenu` draws it. Also the message cards: `say`, `sayWarn` and `sayGood` |
| `tools/mission-replay/ui`, `make_ui.py` | The pictures and fonts of the menu, and the script that makes the pictures. `make_ui.py render SHOT.txt OUT.png` draws a page that the test wrote in `build\fake` |
| `tools/mission-replay/vise_page.inc` | The page in VISE Menu |
| `tools/mission-replay/fakehost.cpp` | The test: the plugin with a fake ViceHook and a fake VISE Menu |
| `tools/stages/names.py` | Checks the names that players send, and puts them in the parts list |
| `tools/mission-replay/flow_read.h` | Reads the story state of the game |
| `tools/mission-replay/flow_rules.h` | Finds the flags and places that a story jump leaves behind |
| `tools/mission-replay/more_ids.h` | Mission ids that the list of ViceHook does not have |
| `tools/mission-replay/third_party` | The mission list of ViceHook (MIT) |
| `tools/stages/stages.txt` | The parts of each mission |
| `tools/lists` | The script that makes the start places, the start rules, the story steps and the recaps on the player's computer |
| `tools/package.ps1` | Makes the release zip |
| `tools/backup-saves.ps1`, `tools/restore-saves.ps1` | Copy the saves and put a copy back, for tests |
| `tools/test-saves.ps1` | The check of these two scripts, in a test folder |

## Build and release

1. Install the Visual Studio 2022 Build Tools.
2. Run `tools\mission-replay\build.cmd`. It builds the self-test, runs it and the test of the save scripts, and builds `tools\mission-replay\build\MissionReplay.asi`.
3. Set the new version in `kVersion` in `MissionReplay.cpp` and in `version` in `tools\mission-replay\MissionReplay.manifest.ini`. Do this for each release.
4. Run `tools\package.ps1 -Version 0.14.0`, with your version. It stops if one of the two versions is different. The zip is in `dist`.

The manifest tells the update check of ViceHook where the releases are. If the player turned the check on, ViceMenu > Mods shows when a newer version is on GitHub. Nothing downloads by itself. The manifest has no `min_vicehook` and no `exports`: if one of them is not met, ViceHook does not load the plugin.

## How a replay works

A replay is a session that you throw away. The plugin makes a backup of the saves, switches the mission on again, and moves the player near the start. After the mission, the player loads the manual save.

There are two methods:

- Quick replay: the plugin clears the "complete" flag of the mission and switches the mission on. The story does not change.
- Story jump: ViceHook takes the story back to the mission. Story missions use this method first, because their places can be closed later in the story.

After a story jump, the plugin gives the autosave an old date, so that the game does not open the replay at its next start. After the manual save is back, the plugin asks the game for a new autosave.

A story jump does not change everything back. The flags of later steps stay on, and places stay as they are later in the story: the motel of Breakfast Run was closed. `Get lists.cmd` reads from the player's own game which step of the story sets which flag and which place, and writes `game\flow.txt`. After a jump, the plugin takes back each flag and each place that no step explains any more (`flow_rules.h`). Flags and places that are unexplained in the real save too stay as they are.

What the steps of the story change, and what the plugin does after a jump:

| Change | Plugin |
|---|---|
| Places (155 steps, 121 places) | Takes back those of later steps |
| Story flags | Switches off those of later steps |
| Missions and their triggers on offer | Switches off those of later steps |
| Blocked content | Unblocks the replayed mission |
| Access to a safehouse, furniture of an interior, state of a shop or a hideout | Nothing. We expect that the jump runs the earlier steps again. Not tested |
| Places that the script of a mission changes for good | Nothing. `content.log` can show them |

The plugin remembers the finished missions of all saves in `finished.txt`. So a player who starts from an early save can replay every mission that they finished in a later save.

To see what stays after a jump, put a file `content.txt` in `mods\MissionReplay`, with lines of `PACK ITEM` for parts of the game world, `condition NAME` for story flags and `place NUMBER` for places. The plugin then writes the changes to `content.log`: before the replay, when the story is calm, and after a load.

## How the plugin finds the saves

Runners store the saves in `DATA\7952987A\saves`, but each runner has its own data folder. Runners change their names, and old folders stay on the PC. So the plugin does not trust a name or a place (`saves_folder.h`):

1. It lists the folders that can be right: beside the program, in folders that the environment variables of the game name, and in each folder of `%APPDATA%` and `%LOCALAPPDATA%`. The setting `saves` replaces this list.
2. It takes the folder in which a save slot (`SARC...`) was written after the game started. Only the running game does that. The player profile does not count.
3. With none or more than one, no replay starts.

After the first find, the folder stays the same until the game closes. During an open replay, `MissionReplay.ini` keeps it (`folder`), so that the next start can give the autosave its old date. The plugin does not use that entry as proof.

## How the parts work

- A running mission keeps its current part in one number. The number is the hash of a name.
- "Retry Checkpoint" starts the mission again at the part in that number.
- The plugin writes the number of the part that the player wants. Then it sends the same event as "Retry Checkpoint".
- The game moves the player, changes the character if necessary, and starts the mission again at that part. The plugin changes no game code.

A wrong part, a wrong car or wrong clothes come from what the mission skipped. One part earlier is often right.

## Scene names from players

A player types names in the game. They are in `names.txt`, and the favorites are in `favorites.txt`, both in `mods\MissionReplay`. "Send scene names" opens the form `.github/ISSUE_TEMPLATE/scene-names.yml` with the subject, the names and the version filled in. The plugin has the address of this repository in `kRepo`.

To review a form:

1. The workflow `scene-names.yml` checks each new form. It writes a table and adds the label `ready for review` or `needs a fix`. To see your list, filter the issues by `ready for review`.
2. Edit the issue if a name is not good: change the name or delete its line. The table changes too.
3. Copy the line `/approve CODE` below the table into a new comment. The workflow puts the names into `stages.txt` and `player_names.txt`, commits, and closes the issue. Only the owner of the repository can do this. The code is only for the names in that table. If the form changed, the workflow changes nothing and asks you to read the new table.
4. The names are now online. Players get them with "Update scene names" or with `Get lists.cmd`, some minutes after the commit. The next release has them in its `stages.txt`.

The update reads `tools/stages/player_names.txt` from the branch `main` of this repository (`kNamesPath`), and writes it to `game\shared-names.txt`. So do not move or rename that file: older versions of the mod look for it there. The text comes from the internet, so `parseSharedNames` leaves out bad lines. A text without good lines does not replace the old list. Names win in this order: the name that the player typed, the shared name, the name in `stages.txt`. If a typed name and the name from the lists are different, the menu asks the player. A name in `stages.txt` counts only for typed names that were not sent, because the other ones wait for the review. (`takeNames` has the three choices). From VISE Menu and `Get lists.cmd`, the typed names stay. Run `build\mr_selftest.exe online` to check the real download.

Forms with "SPOILERS" in the subject have names from chapters 4 and 5, or from a mission that the list does not know.

For this, the repository needs Issues and Actions, and "Read and write permissions" for workflows (Settings, Actions, General). Run `python tools/stages/names.py` for the self-check.

## Vector buffers

Game functions write a vector with an aligned instruction. Give them a buffer with `alignas(16)`. Another address stops the game.
