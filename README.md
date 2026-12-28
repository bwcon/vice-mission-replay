![Mission & Moments Replay](docs/media/banner.jpg)

# Mission & Moments Replay

[![Latest release](https://img.shields.io/github/v/release/bwcon/vice-mission-replay?include_prereleases&color=ff3c96)](https://github.com/bwcon/vice-mission-replay/releases)
[![Downloads](https://img.shields.io/github/downloads/bwcon/vice-mission-replay/total?color=aa5dd4)](https://github.com/bwcon/vice-mission-replay/releases)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-30363d)](LICENSE)

**Play your finished story missions again, from the beginning or from your favorite part.** The story mode has no replay menu. This mod adds one.

**[⬇ Download](https://github.com/bwcon/vice-mission-replay/releases)** · **[▶ Watch the videos](https://bwcon.github.io/vice-mission-replay/)** · press **F5** (or **LB + left stick click**) in the game

🌴 **[Check out my other mods here](https://bwcon.github.io/vcmods/)**

> [!CAUTION]
> **Protect your saves. Read this before your first replay.**
>
> 1. **Save by hand first**, in a new slot. A replay uses your autosave slot, so progress after your last manual save can be lost.
> 2. **Never save by hand during a replay.** That save gets the old story of the replay, and the mod cannot repair it.
> 3. **Load your manual save when you are done.** Only this brings your real story back.
>
> Also keep your own copy of your saves folder. [Your saves](#your-saves) tells where it is.

## How it works

A replay is a session that you throw away:

1. **Before:** the mod copies all your saves to a backup folder.
2. **Start:** it takes the story of this session back to the mission, and puts you near the start. Your manual saves do not change.
3. **Play:** you start the mission as usual. If you chose a later part, the mission jumps to it.
4. **After:** you load your manual save. Your story, money and cars are as they were in that save.

| Choose a chapter | Choose a mission |
|---|---|
| ![The list of chapters](docs/media/chapter-list.jpg) | ![The list of missions](docs/media/mission-list.jpg) |
| **Choose a part** | **Read the page and start** |
| ![The parts of a mission](docs/media/scene-list.jpg) | ![The start page](docs/media/start-page.jpg) |
| **Choose the place of the replay frame** | **Read how to protect your saves** |
| ![The settings](docs/media/settings.jpg) | ![The rules for your saves](docs/media/save-rules.jpg) |

**The menu**

![A clip of the menu](docs/media/clip-menu.webp)

The original menu had the design of DeraFPV, the creator of [LeonidaFPV](https://github.com/0x-denzel/LeonidaFPV).

**Jump from part to part in a mission**

![A clip of two jumps in Day Release](docs/media/clip-jump.webp)

The recap picture and text are blurred here. In the game you see them. They come from your own game.

**No spoilers in the menu:** it shows only story missions that you finished.

## What you need

- Game build **1.0.2.1** and your game runner, the program that runs Vice City on your PC. Keep the folder name that its installer makes.

  > [!IMPORTANT]
  > Save by hand each time that you start the game, before your first replay. That save shows the mod which saves folder your game uses. Without it, the mod cannot be certain, so it starts no replay. The name of your runner does not matter. Saves of other runners on your PC stay out of the backup.
- [ViceHook](https://github.com/0x000NULL/vicehook/releases/latest) 0.9.0 or later.
  With 0.15.0 or later, the menu has its own letters. With an older one, it uses a font of Windows.
- The story mode, and a manual save.

## Install

1. **Close the game.**
2. **Install [ViceHook](https://github.com/0x000NULL/vicehook/releases/latest)** 0.9.0 or later: open its zip and double-click `install.bat`. It finds your `mods` folder.
3. **Download** the zip from [Releases](https://github.com/bwcon/vice-mission-replay/releases) and open it.
4. **Copy** `MissionReplay.asi`, `MissionReplay.manifest.ini` and the folder `MissionReplay` into your `mods` folder. It is the folder `mods` of your game runner, the one that has `ViceHook.dll`.

   ```
   mods
   ├── ViceHook.dll        <- from step 2
   ├── MissionReplay.asi   <- copy this
   ├── MissionReplay.manifest.ini  <- this
   └── MissionReplay       <- and this folder
   ```
5. **Open** the folder `mods\MissionReplay` and double-click **Get lists.cmd**. This step is necessary: without it, the menu has no mission data.
6. **Type Y** when it asks for a download. It gets [vicerpf](https://github.com/0x000NULL/vicerpf) (5 MB), the free tool that reads your game files, and the newest names for mission parts (a small text file). Wait until it says "Done". The story pictures and recaps take one or two minutes more.
7. **Start the game.** The message "Mission & Moments Replay on" tells you that it works.

**To update the mod later:** close the game, copy the new files over the old ones, and run **Get lists.cmd** again. Your favorites, names, settings and save backups stay.

<details>
<summary>What does Get lists.cmd do?</summary>

The mission data, the story pictures and the recaps are part of the game, so they are not in this download. You make them from your own copy of the game. The script only reads the game, and puts everything in one new folder:

| In `mods\MissionReplay\game` | What it is |
|---|---|
| `starts.txt` | Where each mission starts |
| `rules.txt` | The character, the partner and the hours that a mission needs |
| `flow.txt` | What each step of the story changes |
| `details.txt`, `tiles` | The recap text and picture of each mission |
| `shared-names.txt` | The newest names for mission parts, from players. This file comes from GitHub, not from your game |

To undo it, delete the folder `game`. To make it again, run the script again.

To read the game files, the script downloads [vicerpf](https://github.com/0x000NULL/vicerpf), a free tool, and compares its checksum. It also gets the [list of names](tools/stages/player_names.txt) from this page. It asks you first. Windows can warn you about a script from the internet. You can read `tools\get-lists.ps1` in Notepad before you run it. If the script does not find your game, it asks you for the folder: choose the one with the folder `pack` in it.

You can also run it by hand in the folder `mods\MissionReplay`, with your own vicerpf. Put your own game folder in place of `GAME`. Add `-NoRecap` if you do not want the pictures and recaps, and `-NoNames` if you do not want the newest names.

```powershell
powershell -ExecutionPolicy Bypass -File tools\get-lists.ps1 -Game "GAME" -Vicerpf "C:\Tools\vicerpf.exe"
```

**Spoilers:** do not open the files in `mods\MissionReplay` if you did not finish the story. They have all missions.

</details>

## Play a mission again

1. **Save your game by hand.**
2. Get out of your car and press **F5**, or **LB + left stick click**.
3. Choose a chapter, a mission, and a part.
4. Read the page and press **Enter** or **A**. Wait about 15 seconds. Do not pause during that time.
5. Wait until the message on the screen is gone. Then go to the dot and start the mission as usual. You can land 40 m or more from it, because the game locks a mission when you arrive too close. If the mission needs your partner, the mod calls them with the "Meet Up" of the game. Wait until they arrive.
6. When you are done, **load your manual save**.
7. Wait about a minute for the message "The autosave is your real story again". Do not quit the game before that. A message at the top reminds you.

During a replay, you see a small REPLAY MODE frame on the screen. Press F5 in the mission to go to another part.

![The REPLAY MODE frame at the top right](docs/media/replay-mode.jpg)

## Your saves

**What the mod does**

- It looks for the saves folder that got a save since you started the game, by hand or as an autosave. If it finds none, or more than one, it starts no replay and tells you what to do.
- It copies that folder to `mods\MissionReplay\backups` before each replay. It never deletes a copy. One copy has about 8 MB, so delete old ones if you need the space.
- It never writes to your manual saves.
- The game makes autosaves during a replay. The mod gives them the date October 29, 2002, so that the game does not open one at its next start.
- After you load your manual save, it asks the game for a new autosave of your real story.

**What to look out for**

- You closed the game during a replay? Start it again and load your manual save.
- You see "THIS STORY IS FROM A REPLAY"? Do not save. Load your manual save.
- You saved by hand during a replay? Do not play on from that save. Load an older one, or put a backup back.

**Where your saves are**

Your saves are in a folder that ends with `data\7952987A\saves`. To find it, paste `%APPDATA%` in the address bar of File Explorer and search for `7952987A`. If nothing appears, do the same with `%LOCALAPPDATA%`. If you find more than one, use the one with the newest files. In a backup from version 1.6.0 or later, the file `from.txt` has the path of the folder that it came from.

**The mod does not find your saves**

1. Save by hand in a new slot, and start the replay again.
2. If the message comes back, find your saves folder as described above.
3. Open `mods\MissionReplay\MissionReplay.ini` in Notepad. If the file does not exist, make it.
4. Write the path under `[MissionReplay]`, for example:

   ```ini
   [MissionReplay]
   saves=D:\My runner\data\7952987A\saves
   ```
5. Start the replay again. The folder must have a save from this game session here too.

**Put a backup back**

1. Close the game.
2. Make a copy of your saves folder, to be safe.
3. Delete what is in your saves folder.
4. Open `mods\MissionReplay\backups`, then the date that you want, then the folder in it (it has the name of your runner's folder), then `saves`. Copy everything from there into your saves folder.

## Controls

| | Keyboard | Controller |
|---|---|---|
| Open or close the menu | F5 | LB + left stick click |
| Move | Up, Down | D-pad up, down |
| Change the tab | Q, E | LB, RB |
| Select | Enter | A |
| Back, close | Esc or Backspace | B |
| Parts: add or remove a favorite | Left, Right | D-pad left, right |
| Parts: give it a name | R | - |
| Start page: change the replay method | Left, Right | D-pad left, right |
| Start page: add or remove a favorite | F | - |
| Settings: change the place and the transparency of the replay text | Left, Right | D-pad left, right |

## Favorites and names

**Favorites:** select a part and press Left or Right. A star shows that it is a favorite. All of them are in the **Favorites** tab.

**Names:** most parts have no name yet, and the menu shows "Part 7". Select a part, press **R**, and type a short name in your own words.

**Share your names:** choose **Send scene names** in the **Settings** tab. Your browser opens a form on GitHub with everything filled in. Read it and press **Create**. I read each name before it goes into the list. The mod itself sends nothing.

**Get the newest names:** choose **Update scene names** in the **Settings** tab. The mod gets the list of good names from GitHub, and you see them at once. It does this only when you choose it.

If a part that you named has another name in the new list or in the mod, you see both names and the mod asks you first. Names that you sent stay while they wait for the review, if the list has no name for that part yet.

| Choice | What it does |
|---|---|
| Keep my names, add the others | Your names stay. All other names are the newest ones. |
| Use all new names | Replaces your names on that page. A copy of them goes to `mods\MissionReplay\names-old.txt`. |
| Only name parts without a name | Only parts like "Part 7" get a name. No name that you see now changes. |

## Problems

| Problem | What to do |
|---|---|
| "The mission data is missing" | Close the game and run `Get lists.cmd`, steps 5 and 6 of the installation. |
| "The list of scene names did not come" | Check your internet connection and try again. The menu works without it. |
| "Nothing was started. Save the game by hand" | Save in a new slot and try again. If it comes back, see [Your saves](#your-saves). |
| "More than one saves folder is in use" | Write the path of yours in the settings, see [Your saves](#your-saves). |
| "The jump got stuck" | Load your manual save and start the replay again. |
| You are at the mission start, not at the part | This is normal. Start the mission, then it jumps. |
| Your partner does not come | Choose "Meet Up" yourself. |
| The mission shows a lock | Walk about 50 m away and come back. If the lock stays, load your save and change the method on the start page. |
| A part goes back to the one before it | Choose one part earlier. |
| Wrong clothes, or another car than you remember | Start one part earlier. |
| A mission does not start | Load your manual save. Then open an [issue](https://github.com/bwcon/vice-mission-replay/issues) with the mission name and the file `mods\MissionReplay\replay.log`. |

**Not every mission is tested yet**, and some can have problems. If you find one, please tell me in the [issues](https://github.com/bwcon/vice-mission-replay/issues).

**What is missing:** some missions have no list of parts, so they start at the beginning. The menu does not show 46 entries, because their titles are not known. A side mission or a stranger can be in the Missed tab, also if you played it.

## More

<details>
<summary>Your car</summary>

After the jump, your car is not at the mission. So the mod parks the current car of Jason or Lucia near the start, if it finds a place. A blue dot shows it. It is a car that the character owns, not a copy, and it can be the car from that part of the story. When you load your save, it is where you left it.

</details>

<details>
<summary>Settings</summary>

The file is `mods\MissionReplay\MissionReplay.ini`. Close the game, and write the line under `[MissionReplay]`.

| Setting | What it does | Default |
|---|---|---|
| `pad` | The controller buttons for the menu, for example `pad=RB+View`. The names are LB, RB, LS, RS, View, Menu, A, B, X, Y, Up, Down, Left and Right. `none`: no buttons. | `LB+LS` |
| `car` | `0`: the mod does not bring your car. | `1` |
| `saves` | Your saves folder, only if the mod cannot find it. See [Your saves](#your-saves). | empty |
| `corner` | The place of the REPLAY MODE frame: `top left`, `top center`, `top right`, `bottom left` or `bottom right`. You can also change it in the menu, with "Replay text". | `top right` |
| `transparency` | How clear that frame is: `0`, `25`, `50`, `75` or `100`. The text always stays. You can also change it in the menu. | `75` |

</details>

<details>
<summary>The page in VISE Menu</summary>

If you have VISE Menu 0.5.0 or later, look in *Extensions & Custom Menus*, *Mission & Moments Replay*. There you can play a favorite, mark the part that you play now, send and update scene names, and change the place and the transparency of the replay text.

</details>

<details>
<summary>Remove the mod</summary>

First load your manual save and wait for "The autosave is your real story again". Then close the game, and delete `MissionReplay.asi`, `MissionReplay.manifest.ini` and the folder `MissionReplay`. Your save backups are in that folder too, so copy them if you want to keep them.

</details>

<details>
<summary>Build it yourself</summary>

You need the Visual Studio 2022 Build Tools. Run `tools\mission-replay\build.cmd`. The [developer notes](docs/DEVELOPER.md) tell how the mod works and how to make a release.

</details>

## Thanks

This mod stands on the work of others:

- **Original menu design:** [DeraFPV](https://github.com/0x-denzel) (Chidera Okonkwo), the creator of [LeonidaFPV](https://github.com/0x-denzel/LeonidaFPV). The menu of version 1.7.1 had that design, with other colors. Thank you for the start!
- **[Ethan Aldrich](https://github.com/0x000NULL)** made [ViceHook](https://github.com/0x000NULL/vicehook), which loads this mod and does the story jump. He also added the list of all 266 missions to it for this mod, and described the save format in his [save editor](https://projects.ethanaldrich.net/gta6-save-editor).
- **[vicerpf](https://github.com/0x000NULL/vicerpf)**, also by Ethan Aldrich, reads the game files. `Get lists.cmd` uses it to make the mission data, the story pictures and the recaps on your PC. Without it, the mod has no mission data.
- **[letilav0](https://github.com/letilav0)** made [VISE](https://github.com/letilav0/VISE), with the first description of mission parts, and the menu that can show our page.
- **[ragetools](https://github.com/ragetools)** made [OpenRage](https://github.com/ragetools/openrage) and [vi-natives](https://github.com/ragetools/vi-natives). Their tools and notes made the list of parts possible.
- **[PhialsBasement](https://github.com/PhialsBasement)** showed how to start a mission again without a story jump, in [gta6-mission-replay](https://github.com/PhialsBasement/gta6-mission-replay) for the PS5.
- **Everybody who works on the game runners** makes it possible to play on PC.

[THIRD_PARTY.md](THIRD_PARTY.md) lists what comes from each project, with the licenses.

## License

GPL-3.0, see [LICENSE](LICENSE).

This is a fan project. It has no connection to the makers of the game. You need your own copy of the game.
