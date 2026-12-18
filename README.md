# Landstalker Engine (prototype)

This project aims to be a re-implementation of the DDS520 Engine used by Landstalker, ported to modern systems.

## Live browser demo
The web browser demo is [here](https://lordmir.github.io/landstalker_engine/). This reflects the current state of the `master` branch.

Every branch and pull request has its own demo too, updated whenever it changes:
- a branch: `https://lordmir.github.io/landstalker_engine/branch/<branch name>/`, e.g. [add_dialogue](https://lordmir.github.io/landstalker_engine/branch/add_dialogue/);
- a pull request: `https://lordmir.github.io/landstalker_engine/pr/<number>/`, linked from a comment on the pull request.

They are removed when the branch is deleted or the pull request closed. The demo asks for your Landstalker ROM, which stays in your browser.

## Rationale

After developing the [Landstalker Editor](https://github.com/lordmir/landstalker_editor) and working on the [Landstalker Disassembly](https://github.com/lordmir/landstalker_disasm), it became apparent that the technical limitations of building ROMs for the Sega Genesis / Megadrive were too significant to allow other users to build their own versions of the game. Additionally, the data format of the extracted maps (in their original form) are too complex to be easily editable.

## Project Aims

- Universal platform to develop and play Landstalker-inspired games for the PC.
- Options to enable quality-of-life UI improvements: object shadows, customisable control schemes, etc.
- To be as developer-friendly as possible, use text-based configuration files and standardised formats wherever possible.
-- Should support assets extracted from the ROM (e.g. palette-indexed bitmaps) as well as standard file formats (e.g. PNG).
-- Should support extensions and custom scripting, e.g. for new magic swords or items.
-- Should eventually support custom tooling / formats for map generation - so as to be a lot easier to create and modify maps versus the original highly-compressed format.
- Aim for 95% accuracy; engine code will be based off of the ROM disassembly. Should be able to run the original game without significant differences.
-- It should be possible to be extract scripts and assets from the original retail ROMs (using liblandstalker from the [Editor](https://github.com/lordmir/landstalker_editor) project), to be fully playable in the engine.  
- Shouldn't be constrained by the limitations of the orignal engine and platform. E.g. no palette restrictions on graphics, much higher entity limits, higher map counts and map sizes, etc.
-- Should have optional support for extended formats - e.g. heightmaps that support additional features such as ceilings / multiple levels, sloped floors, etc.

## Current status

- 2025/10/25 - Very basic proof-of-concept build using SDL3, demonstrating text output.
- Room maps: the background and foreground layers of any room, from a ROM or an assets archive, behind the HUD and dialogue. Their animated tiles (water, lava, machinery...) play as in the game, frame for frame, and pause while the screen fades between rooms. The lava of the Lake Shrine glows as in the game, its colours stepping with the game's frame counter, and the docked ship's machinery runs as the game runs it: both come from the assets (`rooms/room_effects.yaml`), which the exporter reads from the game's code for each release.
- The player: Nigel standing in each room (where the game starts play, or at a doorway), layered among the map's tiles as the Mega Drive does it. He walks and jumps as in the game, with its animations, and the camera follows him. Higher floors stop him, he slides off their corners, he falls off ledges, and he can jump up one level. Pushing into the wall at the foot of a ladder climbs it (he hangs on while no direction is pressed, and lets go by stepping away from the wall), and he steps off at the top. Nothing else gets in his way yet (other characters, special floors). (With an assets archive that has no sprites, the view stays on the middle of the room.)
- The rooms' entities: the people, enemies, items, chests, doors and the rest stand where the game puts them as a room loads, facing their way, in their own colours (or the room's or Nigel's, as the game has them: so those change with the lava and the fades too), and in front of or behind each other and the scenery as the game draws them. Those that the game animates with nothing happening (ghosts, ink, a praying bear, Fara tied to her stake...) do. They are spawned for the game state (see [Game state](#game-state)): the ones its tables of story flags hide are hidden, and so are the items the game hides as a room loads (a Life Stock already bought there, or once the maximum health reaches 99 hearts, and an item the player can't carry another of), parked out of the room as the game parks them (key 3 shows them all), but not yet those its code for particular rooms hides or moves (e.g. in Gumi, at the Thieves' Hideout's rafts and outside the Massan waterfall). They run their behaviour scripts (`entities/behaviours/`), as the game does each frame, every entity of a room in its order (no 15-entity cap): so far the scripts' pauses, steps, turns and gotos, which walk the people and the rolling balls about the rooms, with their walk animations; the walls, the other entities and Nigel stop them, and an entity walking about carries what stands on it (Nigel too). A pit takes an entity that walks onto it out of the room. A script that reaches a command the engine doesn't run yet (talking, flags, jumping, following Nigel...) stops there, one that would hang the game (a loop that never ends its tick) stands still, and an enemy that the game moves by its own code (its enemy AI) stands where it is: each is logged once (key 5 logs where each entity's script is). They don't talk yet, nothing hurts Nigel yet, and an opened chest looks closed.
- Visual effects, as the game shows them, frame for frame, the game stopped meanwhile (its physics too; its frame counter and random numbers go on): the warp pad's sweep (81 frames), the tree warp's waves (129 frames out, 129 in: the unwaved first frame as the game uploads its scroll table, then 128 of waves), the screen flashes, and the Nole warp's star fountain (784 frames out, 455 in, the game's `Sleep` waits included). The Nole warp dims the room's colours only, as the game's 16-colour dim does (not the player's or the entities' own), writes the Kazalt colours (`graphics/palettes/KazaltWarpPalette.yaml`) into the room's colours 13 and 14 through its strobe and the whole warp in, with the Kazalt sound, and draws its stars in those colours, from the game's random numbers (`GenerateRandomNumber`, stepped at each frame's VBlank, so native and web builds draw the same stars). Its whitening covers all of the game's colours, so the HUD turns white with the room and comes back from white with it; the other effects and the fades leave the HUD alone, as the game's do. One deliberate difference: the stars' positions use signed maths, where the game's unsigned multiply and byte subtraction throw about 8.6% of them off screen.
- Room to room: Nigel goes through doors, down and up stairs, across the edges of outdoor maps and onto warp pads into the next room, falls down holes into the room below, and climbs ladders up into the room above, as the game does it (`ProcessFloorType`, `roomwarps.asm`). The screen fades out to black, the next room loads, and it fades in; ordinary warp pads sweep bands of darkness down the screen. As in the game, a warp pad's effect is chosen in the room being left: the Nole (Kazalt) sparkle warp out and in from the room the game's code names (King Nole's Cave's Kazalt warp, includes flashing lights), else the tree warp's waves out and in while the tree warp's music plays, else the sweep. Both come from the assets (`rooms/room_effects.yaml`'s `warp_pad`, `sound/room_music.yaml`), which the exporter reads from the game's code for each release. A door walks him out for the game's few steps, with the controls locked: through a door at the back of the room, the steps are in the next room, after it loads; through one at the front, he walks out of the room first. A door the game draws opens before he goes through. Not yet: platforms that carry him to the room above, locked doors, and anything that depends on the story (rooms that change as it goes on and scripted warp destinations).

### Audio

[Cube Audio Driver](https://github.com/lordmir/cube_audio_driver) plays room music, dialogue voice blips, jumps, landings, ladder climbing, falls, doors, stairs, warp pads, the visual effects' sounds and the inventory menu's through SDL3. The engine reads the selected ROM or the archive's `sound/` entries at load time. It continues silently if audio is unavailable. Each room plays the track the game's table gives its music index (`sound/room_music.yaml`), as the story flags change it (`LoadRoomMusic`): the evil village theme becomes the happy one, and the first overworld theme the second, once their flags are set, and while the intro's flag is set a room starts nothing; rooms sharing the same track keep it playing. As in the game, sounds wait in a queue of four and go to the driver one a frame.

In the web build the driver runs in an AudioWorklet, on the browser's audio thread, so the sound keeps playing while the engine is busy. It's embedded in the build: the page still has no other files. An AudioWorklet needs a secure context, so a page served over plain `http://` from another machine (e.g. a phone testing against a computer on the same network) plays the sound on the page's main thread through SDL, as does a browser without AudioWorklets; the log says which.

### Controls

| Key | Action |
|---|---|
| Arrow keys | Walk. As on the Mega Drive's pad, two keys together walk diagonally (Up+Right goes up-right on screen); one key keeps to the way Nigel faces, or turns him round |
| X | Jump (the pad's B button). Let go to jump again |
| Page Up / Page Down | Previous / next room (the window title names the room) |
| Shift + 0 / 1 | Preview the warp-pad sweep (the game's effects 0 and 1) |
| Shift + 2 / 3 | Preview the tree warp out / in |
| Shift + 4 / 5 / 6 | Preview the greyscale, inverted greyscale or red flash (eight frames each) |
| Shift + 7 / 8 | Preview the Nole/Kazalt warp out / in (includes flashing lights) |
| Shift + 9 / A | Preview the same warp at its alternate centre (includes flashing lights) |
| 1 / 2 | Show or hide the room's background / foreground layer |
| 3 | Show or hide the entities the game hides (by their own flag, or for the story so far) |
| 4 | Freeze or unfreeze the entities' behaviour scripts (the rest of the game goes on) |
| 5 | Log where each of the room's entities is in its behaviour script |
| D | Log the game state (see [Game state](#game-state)) |
| 6 / 7 | Choose the previous / next of the flags the room reads (its entity tables, its Life Stock's, the music's), logging its name and value |
| 8 | Toggle the flag chosen, and load the room again with Nigel where he stands, to see what it changes |
| 9 | Give every item, as the game's debug menu does (9 of each, or its maximum) |
| 0 | Fill or empty the sword's charge |
| G / Shift + G | Give / take 100 gold |
| H / Shift + H | Heal to the maximum / gain a Life Stock (its gain as the game's GetItem gives it, without a sold flag) |
| I or Return | Open the inventory (the pad's Start; **Start** on the touch pad) |
| Left / Right at the inventory's prompt | Point at Use or Equip, which shows behind it |
| Z or C (the pad's A or C) | At the prompt, choose Use or Equip; in a grid, use the item or wear the gear |
| X (the pad's B) | At the prompt, close the inventory |
| X, I or Return in a grid | Close the inventory |
| Arrow keys in a grid | Move between the items (held, they repeat) |
| Space | Advance dialogue; once it has ended, show the demo dialogue again. As in the game, nothing moves while it shows (its frame counter and random numbers go on), and only while it shows. Without an inventory, Return also advances it; without a player, Z, X and C too, and it goes round and round |
| Ctrl+O | Choose a different ROM or assets archive |
| Ctrl+E | Export the assets as an assets archive (see [Extracting assets](#extracting-assets)) |
| Escape | Quit (not in the browser) |

The inventory works as the game's (`CheckForMenuOpen` and what it calls), on the game state's items and gear:

- **Opening and closing:** Start opens it where the game would (the room loaded, no room change or effect under way, the menu not locked), with the game's sound, a fade of the room to black (21 frames), then the menu fading in (21 frames); closing fades the menu out and the room in again (21 + 21 frames, the game's fades both ways: there is no instant menu). The prompt reads the pad from the frame after the fade in, as the game's does. The game is stopped meanwhile, its frame counter and random numbers going on, and the rest of the frame that opened it then runs with no buttons pressed. Closing is silent. The HUD stays in place.
- **The prompt:** it opens on **Use**, pointing at it; Left and Right point at Use or Equip, and the screen pointed at shows behind the prompt. It reads fresh presses only: Z or C chooses (with the menu's sound), X closes the inventory (the prompt's pointer gone as it fades), Start does nothing.
- **The grids:** they wait for every button to be let go first. Then Z or C uses the item or wears the gear, and X or Start closes the inventory. The cursor slides from cell to cell, the list scrolls 8 pixels every 2 frames, and neither reads the pad until it has finished; a direction held repeats after the game's delays. Each grid remembers its cursor from visit to visit. The sounds come on the game's frames: a move's at once, a scroll's two frames after the press (once the list has moved 8 pixels), a buzz one frame after, and a chosen item's three frames after, as its message starts (the prompt clears from the textbox the frame after the press). The Use list's scroll arrows are the grid's own: they blink once the grid has come up, not on the prompt.
- **Use** lists the items carried, in the game's order (`entities/inventory.bin`); one used up stays, greyed, and buzzes while chosen. Using an item prints its message (the item's own, its name in it) in the menu's textbox; answered, it closes the inventory. What items do isn't there yet: the item isn't used up, and the Oracle Stone's, the Blue Ribbon's and the Spell Book's own messages wait for the game's state.
- **Equip** shows swords, armour, boots and rings in four rows (`entities/equip_inventory.bin`); gear never carried is refused, silently, as in the game. The first column of a row wears nothing. Wearing another sword empties the sword's charge, and the player's colours follow the sword and armour worn (`entities/equipment.yaml`'s lists, as the game's `UpdateEquipPal`). What the gear does in a fight isn't there yet.
- **A new game's stock:** the Statue of Jypta, used up (the intro uses it), and nothing worn; key 9 gives every item.
- **Engine choices:** the Use grid is as wide and tall as the view (the game's is 2 × 4), and its cursor keeps to the items listed (the game's can reach empty cells, which buzz); below four rows the list scrolls only to keep the cursor in view. A direction held on two axes at once (the touch pad's diagonals) counts as the one pressed last. Buttons still held as the menu closes are ignored until let go, and Start opens the menu only when pressed afresh. The frames the game spends loading the menu and the room behind a black screen are left out: the menu fades in as soon as the room has faded out (the game's screen stays black for at least another 21 frames while it loads the menu's graphics), and the room fades in as soon as the menu has faded out (the room isn't loaded again: the game reloads it, behind the black screen), and holding Start as the Equip screen comes up doesn't play the end credits (the game's, outside its debug mode).

The previews stop the game as the game's effects do, and return to it when finished; the room keys and the page's room buttons are ignored meanwhile (and while the menu shows). They play in the player's game: a ROM or archive whose player can't be loaded shows its rooms but no previews (the log says so). A flash has no length of its own in the game (it holds until the game's code clears it): a preview shows it for eight frames, a debugging choice. The demo dialogue stays outside the room effects, and the HUD too but for the Nole warp's whitening. Software renderers that lack subtractive blending approximate the sweep by blending towards black.

### Game state

The engine keeps the game's state as the game saves it (`src/state/`): the story flags (512 of them in every release), the items carried, the gear worn, the gold, the health and its maximum, the chests opened and the rooms visited, sized and ruled by the assets (`state/state.yaml`, `state/new_game.yaml`, which the exporter reads from each release's code; the flags' names are `state/flag_names.yaml`'s, from the disassembly). Each ROM or archive loaded starts a new game as the game does, as it stands once the intro is over (4 hearts, no gold, the Statue of Jypta used up), but in the demo room. Each room the game loads does the game's bookkeeping (its scratch flags, the dojo duel's health, the room visited); the room keys (Page Up and Down) and key 8 don't. The HUD shows the state as the game's does: 4 digits of gold, 2 of hearts and 1 of EkeEke, all nines past them (an option of the HUD's: more digits can be asked for). Nothing in the game changes it yet but the menu's gear (and the debug keys): no item is picked up, no gold found, nothing hurts. There are no save slots yet; D logs the state.

The window can be any size and shape: the game fills it, showing more of the room the bigger it is, with each of the game's pixels drawn as a whole number of the screen's (two to a desktop pixel where there's room, fewer on small screens, so at least the Mega Drive's 320×224 is in view).

In the browser the game fills the page, with a bar underneath for the room buttons, **Change ROM**, **Export assets**, full screen (where the browser allows it) and, on desktop, the engine's log. On phones and tablets the page also shows touch controls: a round direction pad (slide your thumb round it; the diagonals, which walk along the room's axes, are the big wedges), the A, B (jump) and C buttons, and a **Start** button. Tapping the game advances the text. Holding a direction and jumping with another finger works. They are below the game when the device is upright and either side of it when it is on its side. The controls buzz as they're pressed, where the browser can: **Buzz** in the bar turns that off (or on again), and the browser remembers it. They appear when the device's main pointer is a finger, or at the first touch on the page; add `?touch=1` to the page's address to always show them, or `?touch=0` to never show them.

## Build instructions

- Build requires [CMake](https://cmake.org/) 3.28 or newer.
- liblandstalker and Cube Audio Driver (linked statically) are git submodules in `modules/`. Clone with `git clone --recursive`, or run `git submodule update --init --recursive` in an existing clone; configuring with CMake also does this when git is available. To build the engine against your own Cube checkout instead of the submodule (to work on both), add `-DCUBE_AUDIO_SOURCE_DIR=/path/to/cube_audio_driver`. The driver's test player and test assets are not required.
- You will also need a C++ compiler. On Linux, `gcc` is recommended. For Windows builds, you can either use the [Visual Studio Community compiler](https://visualstudio.microsoft.com/vs/community/), or [gcc](https://github.com/skeeto/w64devkit/releases).
- Run the following commands to build, from within the project directory:
```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
cmake --install build --prefix ./install --config Release
```
(Change `Release` to `Debug` for a debug build)
- The built executable should be located in the `install/bin` directory.
- The game's assets are extracted at runtime from a Landstalker ROM, which you must supply yourself, or read from an [assets archive](#extracting-assets) made from one. Any release works: US, UK, French, German, Japanese or the US beta (the demo dialogue uses US string numbers, so other releases show a short English message with names from the ROM instead). On first run you are asked to choose a ROM or archive (the engine tells them apart by their contents): with a file dialog on desktop, or a file chooser on the page in the browser. It is then kept so you are only asked once: in your user data directory on desktop (e.g. `~/.local/share/landstalker_engine/dds520/` on Linux), or in the browser's local storage on the web, without being uploaded anywhere. To use a different ROM later, press **Ctrl+O**, or use the **Change ROM** button on the web page; the current ROM is only replaced once the new one has loaded.
- The engine has a few assets of its own, in `assets/` (in the [assets archive](docs/assets_format.md) layout): ASCII main and menu fonts (`MainFont_ASCII`, `MenuFont_ASCII`: a glyph for each character from U+0020 to U+007F). When a ROM is loaded, its glyph replaces the default for each character its charset has, and the rest keep the ASCII glyph, so English text written for the engine still prints with, say, the Japanese ROM loaded. A character that no font has a glyph for is printed as U+007F's box; strings in an archive can use any character, including ones the release's charset lacks. The build copies `assets/` next to the executable (embedded at `/assets` for WebAssembly builds).
- For development, a ROM can be bundled with the build instead (embedded, for WebAssembly builds). By default, `landstalker_us.bin` from a [Landstalker Disassembly](https://github.com/lordmir/landstalker_disasm) checkout alongside this one is bundled if present. To bundle a different ROM, add `-DLANDSTALKER_ROM=/path/to/landstalker.bin` to the first `cmake` command; to bundle none, add `-DLANDSTALKER_BUNDLE_ROM=OFF`.

## Extracting assets

The `extract_assets` tool, built alongside the engine (but not for the web), converts a ROM or the disassembly into an assets archive: a ZIP file of editable files (YAML, CSV, text, indexed PNG). The format is described in [docs/assets_format.md](docs/assets_format.md).
```
extract_assets landstalker_us.bin assets.zip
extract_assets ../landstalker_disasm/landstalker_us.asm assets.zip
```
It reads every release: the US, UK, French, German and Japanese ROMs and the US beta, and the disassembly's entry point for each (including the `_expanded` ones). Expanded ROMs can't be read: use their `.asm` file instead, which gives the same assets. A hack whose entity spawning code (`InitialiseSprites`) isn't the original's can't be converted either: the archive's `entities/spawn_rules.yaml` comes from that code (the engine still plays such a ROM, without its rooms' entities). Likewise a hack whose collision or gravity code isn't the original's (`entities/physics.yaml` comes from that code), and a disassembly entry point that doesn't say which build it is: `build.yaml` or its `;; BUILDOPTS` header must give `FIX_COLL_1` and `FIX_COLL_2`, which change the collision code. Add `--force` to overwrite an existing archive. The format isn't released yet and changes as the engine grows: the engine reads the archives the matching `extract_assets` makes, and refuses an older one that lacks a file it needs (saying which), so extract the assets again after updating.

The engine loads an archive just like a ROM: choose it when asked, or with **Ctrl+O** / **Change ROM**. Edit the files inside it (strings, fonts, palettes...) and the engine shows your changes. It reads a ROM the same way, through the files of the archive `extract_assets` would make from it, each made from the ROM the first time it's needed (`src/assets/`, shared by the engine and the tool), so a ROM and its archive always load alike. To edit the assets of the ROM you're playing, export them from the engine: **Ctrl+E** (or **Export assets** on the web page) saves the same archive `extract_assets` makes, or a copy of the archive loaded. An archive holds the game's own data, so, like the ROM, don't commit or publish it.

## Credits

- [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles and [emu76489](https://github.com/digital-sound-antiques/emu76489) by Mitsutaka Okazaki provide the emulated sound chips through Cube Audio Driver.

- Kan Naito and the team at Climax Entertainment for making this incredible game!
