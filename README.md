# Landstalker Engine (prototype)

A C++ SDL re-implementation of the DDS520 engine used by Landstalker, ported to modern systems. It plays the game from a Landstalker ROM you supply, or from an editable assets archive extracted from one. The assets archive is fully moddable, using YAML/CSV text files or standard formats (e.g. PNG) wherever possible.

It aims to behave as closely as possible to the original: engine code follows the [Landstalker Disassembly](https://github.com/lordmir/landstalker_disasm), and every release's own values are read from its code by [liblandstalker](https://github.com/lordmir/liblandstalker). All six releases are supported: US, UK, French, German, Japanese and the US beta.

## Live browser demo

The demo for the `master` branch is [here](https://lordmir.github.io/landstalker_engine/). Every branch and pull request has its own, updated whenever it changes:

- a branch: `https://lordmir.github.io/landstalker_engine/branch/<branch name>/`, e.g. [add_dialogue](https://lordmir.github.io/landstalker_engine/branch/add_dialogue/)
- a pull request: `https://lordmir.github.io/landstalker_engine/pr/<number>/`, linked from a comment on the pull request

Demos are removed when their branch is deleted or their pull request closed. The demo asks for your ROM, which stays in your browser.

## Rationale

The [Landstalker Editor](https://github.com/lordmir/landstalker_editor) and the [Landstalker Disassembly](https://github.com/lordmir/landstalker_disasm) showed that building Mega Drive ROMs is too limiting for people who want to make their own versions of the game, and that the original map formats are too complex to edit easily.

## Project aims

- A platform to develop and play Landstalker-inspired games on PC.
- Accurate enough to play the original game without significant differences.
- Developer-friendly: text-based configuration and standard formats (YAML, CSV, PNG), with Lua scripting for new items, swords, cutscenes and the like.
- Free of the original platform's limits: no palette restrictions, higher entity limits, bigger and more maps.
- Optional quality-of-life features: object shadows, custom control schemes and the like.
- Ability to specify more modern file formats - e.g. higher resolution PNG files for maps, sprites and tilesets; WAV, MP3 or other audio files for music and sound effects; etc.
- Eventually, easier map formats and tooling, including extended heightmaps (ceilings, multiple levels, slopes).

## Current state of progress

### World

| Feature                                   | Status             | Notes                                                                       |
|-------------------------------------------|--------------------|-----------------------------------------------------------------------------|
| Room maps and animated tiles              | :heavy_check_mark: | Lava glow and alternate sea animation included                              |
| Tile swaps                                | :heavy_check_mark: | Doors, walls and bridges, by script or by story flags on room load          |
| Doors, stairs, map edges, pits, ladders   | :heavy_check_mark: |                                                                             |
| Warp pads, tree warps, Nole/Kazalt warp   | :heavy_check_mark: |                                                                             |
| Story versions of rooms                   | :heavy_check_mark: | e.g. Mercator Castle's banquet, the drained Thieves' Hideout                |
| Room-specific code                        | :heavy_check_mark: | `rooms/room_actions.yaml`                                                   |
| Locked doors and Keys                     | :heavy_check_mark: | All 24 Key doors; an opened door stays open                                 |
| Elevator platforms                        | :heavy_check_mark: |                                                                             |
| Any window size and aspect ratio          | :heavy_check_mark: | A bigger view shows more of the room; gameplay is unchanged                 |

### Player

| Feature                                   | Status             | Notes                                                                       |
|-------------------------------------------|--------------------|-----------------------------------------------------------------------------|
| Walking, jumping, falling, climbing       | :heavy_check_mark: |                                                                             |
| Special floors                            | :heavy_check_mark: | Spikes, swamp, lava, ice (the Snow Spikes stop the slide), Nole's staircase, goddess statues |
| Picking up, carrying and throwing         | :heavy_check_mark: |                                                                             |
| Sword, charge and sword magic             | :heavy_check_mark: | Magic, Gaia, Thunder and Ice Swords                                         |
| Taking damage, death and Friday's revive  | :heavy_check_mark: |                                                                             |
| Ailments                                  | :heavy_check_mark: | Poison, confusion, paralysis and curse, with the ring's status protections  |
| Transformations                           | :heavy_check_mark: | Pockets, the dog                                                            |

### Entities

| Feature                                   | Status             | Notes                                                                       |
|-------------------------------------------|--------------------|-----------------------------------------------------------------------------|
| Spawning, story-flag hides and parking    | :heavy_check_mark: | No 15-entity cap                                                            |
| Behaviour scripts                         | :heavy_check_mark: | Every command the game's scripts use                                        |
| Script conditions                         | :heavy_check_mark: |                                                                             |
| Enemy AI                                  | :heavy_check_mark: | Every enemy and boss, as Lua                                                |
| Enemy damage, death and loot              | :heavy_check_mark: |                                                                             |
| Friday                                    | :heavy_check_mark: |                                                                             |
| Fahl's dojo                               | :heavy_check_mark: |                                                                             |

### Items and menus

| Feature                                   | Status             | Notes                                                                       |
|-------------------------------------------|--------------------|-----------------------------------------------------------------------------|
| Inventory: Use and Equip                  | :heavy_check_mark: |                                                                             |
| Using items                               | :heavy_check_mark: |                                                                             |
| Chests                                    | :heavy_check_mark: |                                                                             |
| Shops, inns and churches                  | :heavy_check_mark: |                                                                             |
| Debug menu                                | :heavy_check_mark: | F1                                                                          |
| Saving and loading                        | :x:                | A game over starts a new game                                               |
| Island map                                | :x:                |                                                                             |
| Spell Book                                | :heavy_check_mark: | The Destel church's effect                                                  |

### Story

| Feature                                   | Status             | Notes                                                                       |
|-------------------------------------------|--------------------|-----------------------------------------------------------------------------|
| Talking and signs                         | :heavy_check_mark: | Yes/No questions, gifts, cutscenes started from a talk                      |
| Cutscenes                                 | :heavy_check_mark: | 331 of 347; see below                                                       |
| Cutscene dialogue                         | :heavy_check_mark: |                                                                             |
| Transformation cutscenes (8)              | :heavy_check_mark: | Pockets, Helga's hut, the Orc King room, the Duke                           |
| Intro and title                           | :x:                | A new game starts outside King Nole's Cave, as the intro leaves it          |
| Shop events (Mercator wholesaler)         | :heavy_check_mark: |                                                                             |
| Respawn (Chicken Toss)                    | :heavy_check_mark: |                                                                             |
| Lithograph                                | :x:                |                                                                             |
| Ending                                    | :x:                |                                                                             |

### Presentation and modding

| Feature                                   | Status             | Notes                                                                       |
|-------------------------------------------|--------------------|-----------------------------------------------------------------------------|
| Visual effects and fades                  | :heavy_check_mark: | Warp sweeps, tree warp waves, flashes, Nole warp                            |
| Music and sound effects                   | :heavy_check_mark: | [Cube Audio Driver](https://github.com/lordmir/cube_audio_driver)           |
| HUD and text                              | :heavy_check_mark: | The textbox is drawn over the room (no masking sprites)                     |
| Colours and palettes                      | :heavy_check_mark: | Sprites, tilesets, HUD and menu graphics may add up to 191 own colours (8-bit PNGs); sprites, effects, HUD and menu graphics may be true colour; palette files may add own colours; the game's palette effects stay exact. True-colour room tilesets: later |
| Touch controls (web)                      | :heavy_check_mark: | `?touch=1` / `?touch=0` to force them on or off                             |
| Assets archive export                     | :heavy_check_mark: | From any release's ROM or the disassembly                                   |
| Lua scripting                             | :heavy_check_mark: | API level 16: [docs/lua_api.md](docs/lua_api.md)                            |

Known differences from the original: the Japanese and beta releases' stray blocks after a tile swap aren't reproduced, frames spent waiting on text don't feed the random number generator, and a room's load (through a door, or as the inventory menu closes) stays black for fewer frames than the game takes to unpack its graphics. The inventory menu's close takes the same time in every room (19 frames of black before the fade in), where the game's goes by the room. In views wider than 320 pixels, sprites beside the textbox stay visible.

## Controls

| Key                     | Action                                                                          |
|-------------------------|---------------------------------------------------------------------------------|
| Arrow keys              | Walk; two together walk diagonally                                              |
| Z or C                  | Action button (pad A or C): pick up, open, read, talk, swing; choose in menus   |
| X                       | Jump (pad B); back out of menus                                                 |
| I or Return             | Inventory (pad Start)                                                           |
| Space                   | Advance text                                                                    |
| Ctrl+O                  | Choose another ROM or assets archive                                            |
| Ctrl+E                  | Export the assets as an archive                                                 |
| Escape                  | Quit (not in the browser)                                                       |

Debug keys:

| Key                     | Action                                                                          |
|-------------------------|---------------------------------------------------------------------------------|
| Page Up / Page Down     | Previous / next room                                                            |
| F1                      | Debug menu                                                                      |
| F2                      | Stop the controller playback (frees a stuck lock)                               |
| F3 / Shift+F3           | Play the next / previous controller playback sequence                           |
| 1 / 2                   | Show or hide the background / foreground layer                                  |
| 3                       | Show or hide the entities the game hides                                        |
| 4                       | Freeze or unfreeze behaviour scripts and enemy AI                               |
| 5                       | Log each entity's place in its script                                           |
| 6 / 7, 8                | Choose a flag the room reads, then toggle it and reload the room                |
| 9                       | Give every item                                                                 |
| 0                       | Fill or empty the sword's charge                                                |
| G / Shift+G             | Give / take 100 gold                                                            |
| H / Shift+H             | Heal fully / gain a Life Stock                                                  |
| E / Shift+E             | Carry 9 EkeEke / none                                                           |
| J                       | Hit Nigel                                                                       |
| K                       | Toggle "no player damage" (on at start)                                         |
| L                       | Make Nigel faint                                                                |
| P                       | Give the next ailment                                                           |
| D                       | Log the game state, controller playback and cutscene                            |
| M                       | Toggle the view masks                                                           |
| Shift+0 to Shift+A      | Preview the visual effects (the Nole warp includes flashing lights)             |

## Credits

- [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles and [emu76489](https://github.com/digital-sound-antiques/emu76489) by Mitsutaka Okazaki provide the emulated sound chips through Cube Audio Driver.
- [Lua](https://www.lua.org/) 5.4 runs the scripts; its licence is installed as `bin/licenses/lua.txt`.
- Kan Naito and the team at Climax Entertainment for making the original game.

# Build

Requires [CMake](https://cmake.org/) 3.28 or newer and a C++ compiler (`gcc` on Linux; [Visual Studio Community](https://visualstudio.microsoft.com/vs/community/) or [w64devkit](https://github.com/skeeto/w64devkit/releases) on Windows).

liblandstalker and Cube Audio Driver are git submodules. Clone with `--recursive`, or run:

```
git submodule update --init --recursive
```

Then build from the project directory:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --prefix ./install --config Release
```

(Replace `Release` with `Debug` for a debug build.) The executable is put in `install/bin`.

Options:

- `-DLANDSTALKER_ROM=/path/to/rom.bin` bundles a ROM with the build (embedded for WebAssembly). By default, `landstalker_us.bin` from a disassembly checkout alongside this one is bundled if present; `-DLANDSTALKER_BUNDLE_ROM=OFF` bundles none.
- `-DCUBE_AUDIO_SOURCE_DIR=/path/to/cube_audio_driver` builds against your own Cube checkout.
- `-DDDS520_BUILD_TESTS=ON` builds the tests.

On first run the engine asks for a ROM or assets archive and remembers it. Use **Ctrl+O** (or **Change ROM** on the web page) to change it.

# Obtaining the US ROM from an existing Steam purchase

[SEGA delisted Landstalker from Steam](https://support.sega.com/hc/articles/29776767664145) in December 2024. If you already own it on Steam, you can still download it from your library.

1. Install **SEGA Mega Drive & Genesis Classics** from your Steam library. If you own the games individually, make sure Landstalker is installed under **Properties → DLC**.
2. Right-click the collection in your library and select **Manage → Browse local files**.
3. Open the `uncompressed ROMs` folder and copy [`LandStalker_USA.SGD`](https://steamdb.info/depot/71118/) into a new `roms/` folder at the root of this repository. Leave the original in Steam's installation folder.
4. Rename the copy to `landstalker_us.bin`. If your file manager hides extensions, enable them first so you can replace `.SGD`.

# Extracting assets

`extract_assets` (built alongside the engine, not for the web) converts a ROM or a disassembly entry point into an assets archive: a ZIP of editable YAML, CSV, text and indexed PNG files. The format is described in [docs/assets_format.md](docs/assets_format.md).

```
extract_assets landstalker_us.bin assets.zip
extract_assets ../landstalker_disasm/landstalker_us.asm assets.zip
```

- In [Landstalker Editor](https://github.com/lordmir/landstalker_editor), choose **File → Save Assets ZIP…** to include unsaved edits from an open project. The editor, `extract_assets` and the engine's on-demand ROM reader share liblandstalker's asset exporter. Only the editor uses wxWidgets.
- Load an archive like a ROM. Edits to its files show in the engine.
- **Ctrl+E** (or **Export assets** on the web page) exports the archive of the ROM being played.
- Expanded ROMs can't be read: use their `.asm` file instead.
- ROM hacks that change the game's code for spawning, collision, combat, enemy AI, Friday or the controller playback can't be converted; the tool names what differs.
- A ROM hack that changes the code of the island map, the lithograph or the start-up screens (logos and title) is converted without that screen. `extract_assets` and Ctrl+E warn of it, and the archive's `manifest.yaml` lists it under `left_out`. They also warn of a screen whose values the engine can't use.
- The format changes as the engine grows: extract again after updating. Add `--force` to overwrite an archive.
- An archive holds the game's own data: like the ROM, don't commit or publish it.

# Disclaimer

AI tooling was used to assist in the development of this project. AI tool use has enabled this project to be developed and debugged much quicker, allowing for more frequent updates and new features - especially as I am only able to commit a small amount of time to this project amongst my other commitments.
