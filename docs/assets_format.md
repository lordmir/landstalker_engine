# Assets archive format

**Status: draft.** The `extract_assets` tool (`tools/extract_assets/`) writes this format, for the assets listed under [First version](#first-version) and all of `sound/`. The engine loads it in place of a ROM (`ArchiveAssets`), reading the assets it uses so far.

The engine can load its assets from an **assets archive** as well as from a Landstalker ROM. An assets archive is a ZIP file. A ROM can be converted into one, using liblandstalker.

The engine's own `assets/` folder uses the same layout, for the few assets it ships with: ASCII fonts (`graphics/fonts/MainFont_ASCII.*`, `MenuFont_ASCII.*`: 96 glyphs, for U+0020 to U+007F in order, with U+007F the box printed for any character no font has). A ROM's glyphs go over them; text falls back on them for any character a ROM's fonts lack.

Inside the archive, everything a person might want to edit is a text file (YAML, CSV or plain text). Where a standard tool can edit the binary data, it is stored as a binary file: indexed PNG for graphics, raw bytes for PCM sample banks.

Where liblandstalker, the [Landstalker Editor](https://github.com/lordmir/landstalker_editor) or `landstalker_tools_python` already define a text format for something, the archive uses that format. A file exported from those tools can then be dropped into an archive, and the reverse.

## Layout

```
manifest.yaml
strings/
    charset.yaml
    main.txt
    character_names.txt
    special_character_names.txt
    default_name.txt
    item_names.txt
    menu.txt
    system.txt
    intro.txt
    end_credits.txt
    talk_sfx.yaml
graphics/
    palettes/<Name>.yaml
    tilesets/<Name>.png + <Name>.yaml
    fonts/<Name>.png + <Name>.yaml
    tilemaps/<Name>.csv
    blocksets/<Name>.csv
    sprites/sprites.yaml
    sprites/<Name>/sheet.png + sheet.yaml
rooms/
    rooms.yaml
    <RoomName>.yaml
    maps/<MapName>/foreground.csv, background.csv, heightmap.csv
script/
    script.yaml
    tables/<Name>.yaml
    behaviours/<Name>.yaml
    flags.yaml
sound/
    pcm/pcmbank0.bin, pcmbank1.bin
    pcm/samples.yaml
    instruments.yaml
    music/music<XX>.yaml
    sfx/sfx<NN>.yaml
    bank_mapping.yaml
```

The top-level folders follow the grouping used by the disassembly's `assets_packed/`.

## General rules

- **Names:** a file is named after its liblandstalker entry, e.g. `StatusBarGfx`, `MainFont`, `TextBoxTilemap`. These names stay the same across regions, and they match the names used by the editor and the disassembly. The engine looks assets up by these names, so it looks them up the same way whatever the source.
- **One asset per file**, so an archive can be diffed and a single asset can be replaced.
- **Encoding:** text files are UTF-8 with `\n` line endings. Loaders also accept `\r\n`.
- **Numbers:** a number can be written in decimal, or in hexadecimal with a `0x` prefix. The exceptions are the blockset and room map CSVs (liblandstalker's `BlocksetCmp` and `Tilemap3D` formats), whose cells are always bare hexadecimal.

## manifest.yaml

The engine reads this file first. It rejects an archive it doesn't understand with a clear error, as it does for a ROM it doesn't recognise.

```yaml
format: landstalker-assets
version: 1
language: en                # The strings/ language, matching a charset in the disassembly's metadata/: en, jp, fr or de
source:                     # Informational: what the archive was generated from
  type: rom                 # rom or disassembly
  region: USA               # USA, UK, French, German, Japanese or USA Beta
  build_date: "93/07/13 20:03"   # ROMs only
generator: extract_assets   # Tool that wrote the archive
```

Every release has the same set of files, apart from the blocksets (the Japanese release and the US beta have one fewer); their contents differ. A build of the disassembly gives the same archive as the matching ROM, apart from `source`. For the disassembly, the region comes from the entry point's `;; BUILDOPTS` comment (`REGION`, and `REGION_CHECK` for whether there are system strings), since liblandstalker can't tell the beta from the US release, or the UK release from the US one, by their files alone.

## strings/

String files use the Landstalker Editor's string import/export format (`StringEditorFrame::ExportStrings`):

- **Layout:** one string per line, in table order. The line number (counting from 1) minus one is the string's id.
- **Encoding:** text uses liblandstalker's text form for that language's charset. Control codes and characters without a printable form are written as `{XX}`, where `XX` is two hex digits. The engine also accepts characters the charset lacks, and prints them with its own ASCII glyph, or as the U+007F box if it has none; such strings can't be converted back into the release's encoding.
- **Blank lines:** a blank line is not allowed. The editor's importer skips blank lines, which would renumber every string after one. No table in any release contains an empty string.
- **Intro and end credits:** `intro.txt` and `end_credits.txt` start with a header row. Each line after it holds one string's positioning fields and its text, as written by `IntroString::Serialise` / `EndCreditString::Serialise`.

| File | Contents |
|---|---|
| `charset.yaml` | Character code → text mappings, in the disassembly's `metadata/charset_*.yaml` format (`StringData::SaveCharsets`) |
| `main.txt` | Main script strings |
| `character_names.txt`, `special_character_names.txt`, `default_name.txt` | Speaker names |
| `item_names.txt`, `menu.txt`, `system.txt` | Item names, menu strings, system messages. `system.txt` holds the region-lockout screen's text, and is empty for the Japanese release and the US beta, which have no lockout screen |
| `intro.txt`, `end_credits.txt` | Intro and end credits text, with positions |
| `talk_sfx.yaml` | Talk sound for each special character (`StringData::ExportSpecialCharTalkSfxYaml`) |

## graphics/

### Bitmaps: indexed PNG

Tilesets, fonts and sprite sheets are stored as **indexed (palette) PNGs**:

- **Pixel values:** each pixel's value is the colour number the engine uses, e.g. 0–15 for 4bpp graphics, 0–1 for 1bpp fonts.
- **Embedded palette:** only a preview. The exporter writes the asset's usual palette (e.g. `StatusBarPal` for `StatusBarGfx`) so the image looks right in a paint program. The loader ignores it and takes colours from `graphics/palettes/`.
- **Transparency:** index 0 is transparent, as on the Mega Drive. The exporter also marks it transparent in the PNG, but only for display.
- **Decoding:** liblandstalker's `ImageBuffer::ReadIndexedPNG` (libpng).
- **Rejection:** the loader rejects a PNG that isn't indexed, or that uses an index too large for the asset's bit depth.

### Tilesets and fonts

`tilesets/<Name>.png` and `fonts/<Name>.png` are a grid of tiles, read left to right and top to bottom. A `<Name>.yaml` file next to each PNG describes it:

```yaml
tile_width: 8
tile_height: 8
bpp: 4                  # Bit depth on the Mega Drive; the largest index allowed is 2^bpp - 1
tiles: 312              # Tile count; the grid's last row may have unused cells
tiles_per_row: 16       # 16, or the tile count if there are fewer tiles
block_layout: Block 2x2 # Only for tiles made of several 8x8 tiles: how the Mega Drive stores them
colour_indices: [0, 10, 11, 12]  # Only if pixel values map to other palette slots
preview_palette: StatusBarPal    # Informational: the palette written into the PNG
```

A tile made of several 8x8 tiles (e.g. the 16x16 `DownArrowGfx`) is drawn whole in the PNG, as it appears in the game. `block_layout` records how to split it back into 8x8 tiles.

The loader rejects images whose width or height isn't a whole number of tiles.

### Palettes

`palettes/<Name>.yaml` holds one palette: its colours, and the slots of the 16-colour palette line they fill. The other slots belong to the game (e.g. fixed black and white) and aren't part of the palette. Colours are written as `#RRGGBB`. When loaded, they are rounded to the Mega Drive's 3-bit-per-channel colours, so exporting and re-importing a palette reproduces it exactly.

```yaml
slots: [10, 11, 12, 13, 14]
colours: ["#482490", "#FCFCFC", "#B40000", "#FC6CB4", "#6C6C6C"]
```

### 2D tilemaps

`tilemaps/<Name>.csv`, e.g. `TextBoxTilemap` and `InventoryTextBoxTilemap`, uses liblandstalker's `Tilemap2D::ToCsv` format:

- **First row:** compression, base tile, left, top.
- **Following rows:** one CSV row per tilemap row. Each cell is a 16-bit tile word (`0x` hex): the tile index, relative to the base tile modulo `0x800`, plus the priority, palette and flip bits.

### Blocksets

`blocksets/<Name>.csv`, e.g. `BT05_10`, holds one blockset in liblandstalker's `BlocksetCmp::ToCsv` / `FromCsv` format, which the Landstalker Editor's blockset export and import also use:

- **Rows:** one row per block, in block order. A blockset with no blocks is an empty file.
- **Cells:** each row has the block's four tiles, in the order top-left, top-right, bottom-left, bottom-right.
- **Tiles:** a tile is its index in hex (at most `7FF`), followed by `H`, `V` and/or `P` when the tile is flipped horizontally, flipped vertically, or has priority. Spaces around a tile are ignored, and the flags may also come before the index.

```
   0000,   0000,   0000,   0000
  0123P,  0124P,  0123H,   0124
```

### Room tilesets and palettes

A room's tileset is an ordinary bitmap, `tilesets/Tileset<NN>.png` + `.yaml` (8x8 tiles, 4bpp; 936 tiles in every release), previewed with the palette of the first room that uses it. A room palette, `palettes/RoomPal<NN>.yaml`, fills slots 2-14 of palette line 0 (13 colours; `slots` may be left out, and if given must list 2 to 14); slot 0 is transparent, slot 1 is `0x0CCC` and slot 15 is black, as the game sets them.

### Sprites

- **`sprites/sprites.yaml`:** the sprite names in sprite-id order, so a sprite can be found by its id (0 is Nigel); its name is usually `SpriteGfx<NNN>`, but needn't be:

  ```yaml
  sprites:
    - SpriteGfx000
    - SpriteGfx001
  ```

- **`sprites/<Name>/sheet.png` + `sheet.yaml`:** one sprite's frames, in the format `SpriteData::WriteSpriteSheet` writes and the Landstalker Editor's sprite sheet import reads (`ReadSpriteSheetInfo`):
  - `sheet.png` is an indexed PNG (the palette is only a preview): a grid of equal-sized cells, one frame per cell, left to right then top to bottom, pixel values 0-15 with 0 transparent. Each frame is drawn so the sprite's position (its anchor: the point on the floor it stands on) is at the same `origin` in every cell.
  - `sheet.yaml` holds the sprite's metadata (`GetSpriteMetadataYaml`: `sprite_id`, `frame_count`, `animations`, hitbox, flags) and a `spritesheet:` block (`image`, `columns`, `rows`, `cell_width`, `cell_height`, `origin: [x, y]`). `animations` maps each animation's name to its frames (cell numbers, counting from 0), in the game's animation order.
  - Entity metadata (`GetEntityMetadataYaml`) isn't included: several entities can share a sprite.

### Player palettes

The player is drawn with palette line 2, which the game builds from three palettes (`LoadPlayerPalette`, then `UpdateEquipPal`):

- `palettes/DefaultPlayerPal.yaml`: the whole line, slots 0-15 (11-14 are black until equipment fills them).
- `palettes/ArmourPalSwaps_<N>.yaml` (slots 11-12) and `palettes/SwordPalSwaps_<N>.yaml` (slots 13-14): the colours of each armour and sword, `N` counting from 0 for nothing equipped. liblandstalker names them `ArmourPalSwaps:<N>` and `SwordPalSwaps:<N>`; `:` can't be used in a file name.

## rooms/

- **`rooms.yaml`:** the room names in room-index order, so a room can be found by its index (a room's name is usually `Room<NNN>`, but needn't be):

  ```yaml
  rooms:
    - Room000
    - Room001
    - Room002
  ```

  An archive without `rooms.yaml` has no rooms; one whose `rooms.yaml` can't be read also loads without rooms, and the engine logs why. Either way its text and graphics still work.

- **`<RoomName>.yaml`:** a room's properties, entities, warps, chests and flags, in liblandstalker's `RoomToYaml` format. Drawing the room uses its `map`, `tileset`, `pri_blockset`, `sec_blockset` and `room_palette`, which name the files below. The engine shows its `display_name` (the Landstalker Editor's room label, e.g. `Verla Mine/B1F/240 Revolving Spiked Ball Room`) in the window title. For moving between rooms it reads:
  - `warps`, in the order the game's table holds them: each `{type, direction, size: {width, height}, target, source: {x, y}, destination: {x, y}}`, with `source` this room's doorway cell and `destination` the target room's (both in the game's `Player_X`/`Player_Y` cells, the heightmap's cell + 12). Each warp is an entry of the ROM's warp table, which joins a first room (`room1`) to a second: `direction` is `forward` if this room is the entry's first room, `reverse` if the target is. Stairs (`type` 1 and 2) put the player a cell past the other room's stairs, never on them: the arrival cell moves back a cell along the stairs (−1) going from the warp's first room, and on a cell (+1) going from its second. Archives made before the `direction` key don't say which room is first, so the engine works it out from the heightmap: in the second room, the cells just before the stairs are floor within a level of them, as that's where the player arrives; in the first, they're a wall or a drop. That gives every release's table.
  - `doors`: each `{x, y, size}`, a door the game draws in the room (heightmap cell; `size` 0-3). Going through its doorway clears it from the foreground layer first.
  - `room_z_begin` and `room_z_end`: the room's lowest and highest floor levels (0-15). Gravity stops at the lowest (if it's missing, 0). Climbing a ladder past the highest takes the player to the room above, and falling down a pit into a room starts them half a level under its highest (if it's missing, 15).
  - `fall_destination`: the room a pit (floor type 7, or a ladder cell whose next cell along x or along y, i.e. at x+1 or y+1, is a pit) drops the player into, or `none` (then a pit is just floor). `climb_destination`: the room a ladder (floor types `0x0B` and `0x0C`) climbed past `room_z_end` leads to, or `none` (then the ladder goes up for ever); in the game a moving platform (floor type `0x0F`) carried past `room_z_end` leads there too, which the engine doesn't do yet as it has no platforms. Either is a room name from `rooms.yaml`, as a warp's `target` is; a missing key is `none`, and a name that isn't a room is an error.
  - `flags.room_transitions`: the room a room stands in for as the story goes on (its "original") is the `destination` of its last entry with `on_flag_set: false`. As the game does, the engine adds that room's `warps` after the room's own, and takes `fall_destination` and `climb_destination` from that room's YAML alone: the game looks them up for the original room, so a variant room's own values are never used (in the released games several variants say `none` where their original has one, e.g. `Room186`, `Room193`, `Room208` and `Room220`).
- **`maps/<MapName>/`:** a room map as three CSV layers, `foreground.csv`, `background.csv` and `heightmap.csv`, in `Tilemap3D::ToCsv` / `FromCsv` format (several rooms can share a map):
  - `foreground.csv`, `background.csv`: one row per map row, each cell a block index (bare hex; a `0x` prefix is also accepted) into the room's primary blockset followed by its secondary blockset. Every index must be a block those blocksets have, and every tile those blocks use must be in the room's tileset: the engine refuses to draw a room that breaks this (no release does).
  - `heightmap.csv`: a first row holding the map's `left,top` position, then one row per heightmap row, each cell bare hex: the properties nibble, the height nibble and the cell type byte.

## script/

| File | Contents |
|---|---|
| `script.yaml` | The main script (`Script::ToYaml`) |
| `tables/<Name>.yaml` | Script tables: actions, shops, items (`ScriptTable`) |
| `behaviours/<Name>.yaml` | Sprite behaviours (`BehaviourYamlConverter`) |
| `flags.yaml` | Progress flags (`ProgressFlags::ToYaml`) |

## sound/

### PCM samples

The sample data is kept exactly as the sound driver stores it, in two banks:

- **`pcm/pcmbank0.bin`, `pcm/pcmbank1.bin`:** the raw sample banks, as in the disassembly's `assets_packed/sound/`. Each bank is at most `0x8000` bytes (`AudioData::GetPcmBankCapacity`).
- **`pcm/samples.yaml`:** the sample table. It uses `landstalker_tools_python`'s `samples.yaml` schema (`audio.py --out-samples`), as the editor's `EmitPcmSampleTableYaml` writes it:

  ```yaml
  samples:
  - id: 1               # Position in the table, counting from 1; informational
    delay: 1            # Raw playback-rate byte; Hz from AudioData::GetPcmSampleRateHz
    bank: 0x00          # Which bank file
    length: 2386        # Bytes
    start_addr: 0x00    # Offset in the bank
  ```

  `reserved` and `reserved2` fields appear only when they are not zero.

### Music, sound effects and instruments

These use the YAML formats in liblandstalker's `landstalker/audio/` (moved there from the Landstalker Editor, which uses the same code):

| File | Contents |
|---|---|
| `instruments.yaml` | One file, three top-level keys: `ym_instruments` (YM2612 patches, `EmitYmInstrumentsYaml`), `psg_instruments` (PSG envelopes) and `instrument_params` (levels, frequency tables, pitch effects), both from `EmitInstrumentParamsYaml`. The `ym_instruments` and `psg_instruments` sections match `landstalker_tools_python`'s `instruments.yaml`, and each importer ignores the keys that belong to the other. |
| `music/music<XX>.yaml` | One music track (`EmitMusicTrackYaml`). `XX` is the first music slot that plays it, in hex, as in the disassembly's `code/audio/music/music<XX>.asm` (`MusicData::GetMusicTrackFileName`) |
| `sfx/sfx<NN>.yaml` | One sound effect (`EmitSfxEntryYaml`). `NN` is the first SFX slot that plays it, counting from `01` for slot 41h, as in the disassembly's `code/audio/sfx/` (`MusicData::GetSfxFileName`) |
| `bank_mapping.yaml` | Which track or sound effect each music and SFX slot plays (`EmitBankMappingYaml`). It refers to each track or effect by its file name without the extension, e.g. `0x16: music16`. |

## First version

The first exporter and loader cover only what the engine uses so far:

| Asset | Path |
|---|---|
| Main and menu fonts | `graphics/fonts/MainFont.png`, `graphics/fonts/MenuFont.png` |
| Status bar and textbox graphics | `graphics/tilesets/StatusBarGfx.png` |
| Continue arrow | `graphics/tilesets/DownArrowGfx.png` |
| Status bar palette | `graphics/palettes/StatusBarPal.yaml` |
| Textbox layouts | `graphics/tilemaps/TextBoxTilemap.csv`, `graphics/tilemaps/InventoryTextBoxTilemap.csv` |
| Player sprite | `graphics/sprites/sprites.yaml`, `graphics/sprites/<Name>/sheet.*` (every sprite is exported), `graphics/palettes/DefaultPlayerPal.yaml`, `ArmourPalSwaps_0.yaml`, `SwordPalSwaps_0.yaml`, and each room's `warps` and `heightmap.csv` to place it |
| Room maps | `rooms/rooms.yaml`, `rooms/<RoomName>.yaml`, `rooms/maps/<MapName>/*.csv`, `graphics/tilesets/Tileset<NN>.*`, `graphics/blocksets/<Name>.csv`, `graphics/palettes/RoomPal<NN>.yaml` |
| Moving between rooms | Each room's `warps`, `doors`, `flags.room_transitions`, `room_z_begin`, `room_z_end`, `fall_destination` and `climb_destination`, and `heightmap.csv` for the stairs, pits and ladders |
| Text | Everything in `strings/` |
| Character voices | `strings/talk_sfx.yaml` |

The rest of the layout is filled in as the engine starts using it.
