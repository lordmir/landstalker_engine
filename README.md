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
- The rooms' entities: the people, enemies, items, chests, doors and the rest stand where the game puts them as a room loads, facing their way, in their own colours (or the room's or Nigel's, as the game has them: so those change with the lava and the fades too), and in front of or behind each other and the scenery as the game draws them. Those that the game animates with nothing happening (ghosts, ink, a praying bear, Fara tied to her stake...) do. They are spawned at the start of the story: the ones its tables of story flags hide until later are hidden (key 3 shows them), but not yet those its code for particular rooms hides or moves (e.g. in Gumi, at the Thieves' Hideout's rafts and outside the Massan waterfall). They don't move, talk or get in Nigel's way yet, and an opened chest looks closed.
- Room to room: Nigel goes through doors, down and up stairs, across the edges of outdoor maps and onto warp pads into the next room, falls down holes into the room below, and climbs ladders up into the room above, as the game does it (`ProcessFloorType`, `roomwarps.asm`). The screen fades out to black, the next room loads, and it fades in; ordinary warp pads sweep bands of darkness down the screen. Tree-warp music selects the wave effect on departure and arrival. Room 170 takes precedence and uses the Nole sparkle warp in both directions of the transition (includes flashing lights). A door walks him out for the game's few steps, with the controls locked: through a door at the back of the room, the steps are in the next room, after it loads; through one at the front, he walks out of the room first. A door the game draws opens before he goes through. Not yet: platforms that carry him to the room above, locked doors, and anything that depends on the story (rooms that change as it goes on and scripted warp destinations).

### Audio

[Cube Audio Driver](https://github.com/lordmir/cube_audio_driver) plays room music, dialogue voice blips, jumps, landings, ladder climbing, falls, doors, stairs and warp pads through SDL3. The engine reads the selected ROM or the archive's `sound/` entries at load time. It continues silently if audio is unavailable. Rooms sharing the same track keep it playing. Room music uses the initial story state. As in the game, sounds wait in a queue of four and go to the driver one a frame.

In the web build the driver runs in an AudioWorklet, on the browser's audio thread, so the sound keeps playing while the engine is busy. It's embedded in the build: the page still has no other files. An AudioWorklet needs a secure context, so a page served over plain `http://` from another machine (e.g. a phone testing against a computer on the same network) plays the sound on the page's main thread through SDL, as does a browser without AudioWorklets; the log says which.

### Controls

| Key | Action |
|---|---|
| Arrow keys | Walk. As on the Mega Drive's pad, two keys together walk diagonally (Up+Right goes up-right on screen); one key keeps to the way Nigel faces, or turns him round |
| X | Jump (the pad's B button). Let go to jump again |
| Page Up / Page Down | Previous / next room (the window title names the room) |
| Shift + 0 / 1 | Preview the warp-pad sweep |
| Shift + 2 / 3 | Preview the tree warp out / in |
| Shift + 4 / 5 / 6 | Preview the greyscale, inverted greyscale or red flash |
| Shift + 7 / 8 | Preview the Nole/Kazalt warp out / in (includes flashing lights) |
| Shift + 9 / A | Preview the same warp at its alternate centre (includes flashing lights) |
| 1 / 2 | Show or hide the room's background / foreground layer |
| 3 | Show or hide the entities the game hides (by their own flag, or for the story so far) |
| I or Return | Open or close the inventory (Start on the touch pad) |
| Left / Right at the inventory prompt | Preview Use or Equip |
| Arrow keys inside a menu | Move between items |
| Z / C in inventory | Enter the highlighted menu, then select an item (A / C on the touch pad) |
| X in inventory | Close the inventory (B on the touch pad) |
| Space | Advance dialogue. Without a player, Return, Z, X and C also advance it |
| Ctrl+O | Choose a different ROM or assets archive |
| Ctrl+E | Export the assets as an assets archive (see [Extracting assets](#extracting-assets)) |
| Escape | Quit (not in the browser) |

Inventory opens on **Use**. Press Right to preview **Equip**, then Z or C to enter the grid. Each menu remembers its cursor. X or Start closes the inventory. The HUD stays in place. Re-export older archives to include the original cursor and scroll arrows.

- **Use** shows sample stock in the game’s menu order, with extra columns on wider screens. Depleted items stay visible in grey and buzz when selected. Detox Grass starts at zero in the demo. Item use is a stub. Selecting an item displays its name without consuming it.
- **Equip** shows swords, armour, boots and rings in four rows. The demo makes all gear available. The equipped item in each row is in colour, with its name on the left. Select the first column to restore the default. Changes persist between rooms and update the player’s sword and armour colours on exit. Combat and special equipment abilities are not simulated.

The previews pause the room and return to it when finished. Standalone flashes last eight ticks. The HUD and demo dialogue stay outside the room effects. Software renderers that lack subtractive blending approximate the sweep by blending towards black.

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
It reads every release: the US, UK, French, German and Japanese ROMs and the US beta, and the disassembly's entry point for each (including the `_expanded` ones). Expanded ROMs can't be read: use their `.asm` file instead, which gives the same assets. A hack whose entity spawning code (`InitialiseSprites`) isn't the original's can't be converted either: the archive's `entities/spawn_rules.yaml` comes from that code (the engine still plays such a ROM, without its rooms' entities). Likewise a hack whose collision or gravity code isn't the original's (`entities/physics.yaml` comes from that code), and a disassembly entry point that doesn't say which build it is: `build.yaml` or its `;; BUILDOPTS` header must give `FIX_COLL_1` and `FIX_COLL_2`, which change the collision code. Add `--force` to overwrite an existing archive.

The engine loads an archive just like a ROM: choose it when asked, or with **Ctrl+O** / **Change ROM**. Edit the files inside it (strings, fonts, palettes...) and the engine shows your changes. It reads a ROM the same way, through the files of the archive `extract_assets` would make from it, each made from the ROM the first time it's needed (`src/assets/`, shared by the engine and the tool), so a ROM and its archive always load alike. To edit the assets of the ROM you're playing, export them from the engine: **Ctrl+E** (or **Export assets** on the web page) saves the same archive `extract_assets` makes, or a copy of the archive loaded. An archive holds the game's own data, so, like the ROM, don't commit or publish it.

## Credits

- [ymfm](https://github.com/aaronsgiles/ymfm) by Aaron Giles and [emu76489](https://github.com/digital-sound-antiques/emu76489) by Mitsutaka Okazaki provide the emulated sound chips through Cube Audio Driver.

- Kan Naito and the team at Climax Entertainment for making this incredible game!
