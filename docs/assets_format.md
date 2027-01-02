# Assets archive format

**Status: draft.** The `extract_assets` tool (`tools/extract_assets/`) writes this format, for the assets listed under [First version](#first-version) and all of `sound/`. The engine loads it in place of a ROM, reading the assets it uses so far. The engine reads a ROM through this format too: it makes each file from the ROM, with the same code as `extract_assets`, when it first needs it (`src/assets/`: `AssetExporter`, `RomFiles`, `AssetSource`).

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
    item_articles.yaml
graphics/
    palettes/<Name>.yaml
    tilesets/<Name>.png + <Name>.yaml
    fonts/<Name>.png + <Name>.yaml
    tilemaps/<Name>.csv
    blocksets/<Name>.csv
    sprites/sprites.yaml
    sprites/<Name>/sheet.png + sheet.yaml
    effects/sword/<Name>.png + <Name>.yaml
    effects/status/<Name>.png + <Name>.yaml
    effects/SineTable.yaml
    pictures/<Name>.png + <Name>.yaml
screens/
    layout.yaml
    islandmap.yaml
    lithograph.yaml
    startup.yaml
    fades.yaml
entities/
    entities.yaml
    inventory.bin
    equip_inventory.bin
    spawn_rules.yaml
    physics.yaml
    input_playback.yaml
    equipment.yaml
    enemy_ai.yaml
    enemy_ai/<Routine>.yaml
    enemy_ai/<Routine>.lua
    combat.yaml
    friday.yaml
    behaviour_rules.yaml
    behaviours/behaviours.yaml
    behaviours/Behaviour<NNN>.yaml
    behaviours/conditions/conditions.yaml
    behaviours/conditions/Condition<NNN>.yaml
rooms/
    rooms.yaml
    room_effects.yaml
    room_palettes.yaml
    room_actions.yaml
    tile_swaps.yaml
    view_masks.yaml
    <RoomName>.yaml
    maps/<MapName>/foreground.csv, background.csv, heightmap.csv
items/
    item_use.yaml
    use/Item<NNN>.yaml
cutscenes/
    Cutscene<NNN>.yaml
    helpers.yaml
dialogue/
    script.yaml
    characters.yaml
    cutscene_dialogue.yaml
    shops.yaml
    progress.yaml
    rules.yaml
sound/
    pcm/pcmbank0.bin, pcmbank1.bin
    pcm/samples.yaml
    instruments.yaml
    music/music<XX>.yaml
    sfx/sfx<NN>.yaml
    bank_mapping.yaml
    room_music.yaml
state/
    state.yaml
    new_game.yaml
    debug_menu.yaml
    flag_names.yaml
lua/
    lua.yaml
    <a>/<b>.lua
```

The top-level folders follow the grouping used by the disassembly's `assets_packed/`.

## General rules

- **Names:** a file is named after its liblandstalker entry, e.g. `StatusBarGfx`, `MainFont`, `TextBoxTilemap`. These names stay the same across regions, and they match the names used by the editor and the disassembly. The engine looks assets up by these names, so it looks them up the same way whatever the source.
- **One asset per file**, so an archive can be diffed and a single asset can be replaced.
- **Encoding:** text files are UTF-8 with `\n` line endings. Loaders also accept `\r\n`.
- **Numbers:** a number can be written in decimal, or in hexadecimal with a `0x` prefix. The exceptions are the blockset and room map CSVs (liblandstalker's `BlocksetCmp` and `Tilemap3D` formats), whose cells are always bare hexadecimal.
- **Engine-only edits:** the engine reads some things a ROM can't hold: images with own colours or in true colour ([Bitmaps](#bitmaps-indexed-png)), and palette files and palette animations with own colours ([Palettes](#palettes)). For now liblandstalker refuses to import an archive with such an image or animation (to build a ROM, say), naming the file; of a palette file it takes the game's colours and leaves out its own ones, and it needs the file's `slots`, one for each colour and in rising order, where the engine lets them be left out. No archive extracted from a release has any.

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
# Only in an archive that isn't whole: the static screens it is without, and why
left_out:
  - screen: lithograph      # islandmap, lithograph or startup: screens/<screen>.yaml
    reason: "DisplayLithograph's code ... isn't the code this library knows"
```

**`left_out`:** a ROM hack (or a changed disassembly) may have a [static screen](#screens) whose code liblandstalker doesn't know, or whose pictures it can't compose. The archive is then made without that screen: it has no `screens/<screen>.yaml`, none of the screen's `graphics/pictures/`, and no entry for it in `screens/layout.yaml`, and its manifest lists it here. Whoever makes the archive is warned, naming the screen and the reason: by `extract_assets`, by the engine's export, and again when a copy of such an archive is exported. The engine opens it with that screen off, the reason as its error, and everything else working. Put the screen's files into the archive and it is on, whatever this list says. A whole archive has no `left_out`. Anything else that can't be read still stops the export.

A hack may also keep a screen's code but give it a value the engine can't use, such as a dot's frame past the map's sheet. That screen's files are all in the archive, nothing is under `left_out`, and the screen is off until the value is mended. `extract_assets` and the engine's export warn of this too, naming the screen, the file and the value.

Every release has the same set of files (but for what `left_out` lists), apart from the blocksets (the Japanese release and the US beta have one fewer); their contents differ. A build of the disassembly gives the same archive as the matching ROM, apart from `source`. For the disassembly, the region comes from the entry point's `;; BUILDOPTS` comment (`REGION`, and `REGION_CHECK` for whether there are system strings), since liblandstalker can't tell the beta from the US release, or the UK release from the US one, by their files alone.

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
| `item_articles.yaml` | FR and DE only: each item's article form (`Articles:`, by item id: 0 vowel, 2 feminine, 4 masculine, 6 plural, 8 none; `GetItemArticle`'s nibble table), read by the dialogue's `ByArticle`, the five-action `DisplayPriceMessage` and `rules.yaml`'s `FoundString` ([dialogue/](#dialogue)); with it, required, `FoundStringOffsets` and `UseStringOffsets` (`ItemFoundStringOffsets` and `ItemUseStringOffsets`, the words `GetItemFoundString` and `GetItemUseString` add to their string index, at the article's byte offset: five each, `[0x11, ...]` and `[0x0C, ...]` in both releases), e.g. `FoundStringOffsets: [0x11, 0x11, 0x11, 0x11, 0x11]`; each article must be even and inside both tables |

## graphics/

### Bitmaps: indexed PNG

Tilesets, fonts and sprite sheets are stored as **indexed (palette) PNGs**:

- **Pixel values:** each pixel's value is the colour number the engine uses, e.g. 0–15 for 4bpp graphics, 0–1 for 1bpp fonts.
- **Embedded palette:** for values 0-15 only a preview. The exporter writes the asset's usual palette (e.g. `StatusBarPal` for `StatusBarGfx`) in the colours the engine shows, 30 a step (white is `#D2D2D2`), so the image looks in a paint program as it does in the game; an image with no usual palette (a font) is black to white. The loader ignores it and takes colours from `graphics/palettes/`. For own colours (below) it gives the image's defaults.
- **Transparency:** index 0 is transparent, as on the Mega Drive. The exporter also marks it transparent in the PNG, but only for display.
- **Decoding:** liblandstalker's `ImageBuffer::ReadIndexedPNG` (libpng).
- **Rejection:** the loader rejects a PNG that isn't indexed, or that uses an index too large for the asset's bit depth.

**More colours (engine only).** The images below may go past the Mega Drive's 15 colours, in either of two ways. A ROM can't be built from such an image.

- **Own colours:** an 8-bit indexed PNG may use values 64-254 besides the game's (0-15, or as many as `bpp` holds). Each is a colour of the palette line the image is drawn in, if one of the line's palette files gives it (`own_colours`, see [Palettes](#palettes)), or else the PNG palette's own entry of that number, alpha included. Values 16-63 and 255, and one the PNG palette has no entry for, are refused, naming the file.
- **True colour:** with `colours: rgb` in its YAML (the bitmap's `<Name>.yaml`; for a sprite sheet, the `spritesheet:` block of `sheet.yaml`) the image is an RGB or RGBA PNG of 8 bits a channel, and each pixel is shown in its own colour. No palette file changes it, but the fades and flashes do, as they do an own colour. `colours: slots`, or no `colours`, is an indexed image. Any other value, or a PNG of the other kind, is refused, naming the file.

| Image | More colours |
|---|---|
| `StatusBarGfx`, `DownArrowGfx`, `RightArrowGfx`, `MenuCursor2BPP`, `ArrowGraphic2BPP` | Both |
| Sprite sheets, in the rooms and (the items' sheet) in the inventory menu | Both |
| Effects (`effects/sword/`, `effects/status/`) | Both; the ailments' icons, drawn as one sheet, all of one kind, and their own colours agreeing |
| The rooms' tilesets and their animated tiles | Own colours; a room's tileset and its animations must agree on each own colour's PNG entry. True colour not yet (`colours: rgb` is refused, naming the file) |
| Fonts | Neither: text is drawn in the text's colours |

A room whose tileset or animated tiles are refused can't be loaded, as with any other error in them. A sprite sheet whose pictures are refused (its PNG or its `colours`) is otherwise as its `sheet.yaml` says, so nothing the game does changes: only its frames can't be seen ([Sprites](#sprites)).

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

`effects/sword/` and `effects/status/` hold the combat effects' tiles in the same format, one bitmap each (liblandstalker's `GraphicsData::GetSwordEffects` and `GetStatusEffects`). The charged swords' (`MagicSwordGfx`, `IceSwordGfx`, `ThunderSwordGfx`) are 2 frames of 32x48 (`Block 4x6`); `GaiaSwordGfx` and `CoinFallGfx`, 3 of 32x32 (`Block 4x4`): either is the $600 bytes `LoadMagicSwordGfx` loads at VRAM $F180 for the hit overlay. The ailments' icon frames (`PoisonAnimFrame1`-`4`, `ConfusionAnimFrame1`-`4`, `ParalysisAnimFrame1`-`4`, `CurseAnimFrame1`-`2`) are one 32x32 tile each (`Block 4x4`, $200 bytes at VRAM $A280).

The loader rejects images whose width or height isn't a whole number of tiles.

### Palettes

`palettes/<Name>.yaml` holds one palette: its colours, and the slots of the 16-colour palette line they fill. The other slots belong to the game (e.g. fixed black and white) and aren't part of the palette. Colours are written as `#RRGGBB`. When loaded, they are rounded to the Mega Drive's 3-bit-per-channel colours, so exporting and re-importing a palette reproduces it exactly. These are the game's colours (its palette RAM, which its code reads and changes): every operation the game does on a palette is done on them exactly as it does it. The engine shows them at 30 a step, as the Mega Drive's DAC does: `#FCFCFC` is stored as `$EEE` and shown as `#D2D2D2` (210). A colour off the 3-bit grid (not a multiple of 36 a channel) is rounded to the nearest step; `archive_check` notes such colours.

`slots`, where a file gives it, lists each colour's slot (0-15, each once, as many as there are colours). Without it the colours go to the slots the palette's kind fills, in order. `AssetSource::GetPalette` returns the colours in the order of their slots.

```yaml
slots: [10, 11, 12, 13, 14]
colours: ["#482490", "#FCFCFC", "#B40000", "#FC6CB4", "#6C6C6C"]
```

**Own colours (engine only).** A palette of a line that images are drawn with may also give the line *own colours*: colours 64-254 of the line, which the game's code never sees (they have no slot in its palette RAM, nothing reads them, and a ROM built from the archive doesn't hold them). An image's pixel value from 64 to 254 shows the line's own colour of that number. Own colours are written as authored, `#RRGGBB` or `#RRGGBBAA` (alpha `00` is transparent), and are not rounded:

```yaml
slots: [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14]
colours: ["#6C4800", ...]
own_slots: [64, 65, 66]                              # optional: 64 up, in order, without it
own_colours: ["#5A3B12", "#C0E0FF80", "#FFFFFF"]
```

- `own_slots`, if given, lists different numbers from 64 to 254, one for each of `own_colours`. Without it the colours are 64, 65 and so on (at most 191). A list that breaks these rules is refused, naming the file.
- Own colours are allowed in the palettes that build a line drawn with images: the rooms' (`RoomPal*`), the player's (`DefaultPlayerPal`, `ArmourPalSwaps_*`, `SwordPalSwaps_*`), the entity types' (`LowSpritePal*`, `HiSpritePal*`), the status bar's (`StatusBarPal`) and the inventory menu's (`InvItemPal`, `InvPalette1`, `InvPalette2_GreyedOut`). Elsewhere (the projectiles' palettes, `ProjectilePalette2`, `KazaltWarpPalette`, `LavaPaletteRotation`, whose colours the game writes into named slots) they are refused, naming the file.
- A line's own colours come from the palette files that build it, in the game's order, later files winning (the player's line: `DefaultPlayerPal`, then the armour's, then the sword's; an entity's: its low palette, then its high). An image's own colour comes from the line it is drawn in if the line gives that number, else from the image's own PNG palette (its default). So on a line many images share (the room's, the player's), a palette file's own colour changes that number in every image drawn in it.
- Own colours follow everything the game does to the whole line: the fades (darker and whiter), the Nole warp's dimming and whitening, the screen flashes, the poison's flash, the shop's darkening, the church's cure, the menu's dimmed icons. The game's colours of the line are moved through the same operations, and an own colour moves as the nearest game colour does, keeping its offset from it (`src/PaletteOps.h`). What the game writes to named slots (the armour and sword colours, the lava, the projectiles' and Gola's colours, the Nole warp's flashing pair) changes the game's colours alone; so a palette animation's step during the poison's flash shows at once in its game colours, and in its own ones once the flash is over.
- Own colours change nothing in the game: its palette RAM, timing and random numbers are the same with them or without.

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

A room's tileset is an ordinary bitmap, `tilesets/Tileset<NN>.png` + `.yaml` (8x8 tiles, 4bpp, with own colours if it likes: [Bitmaps](#bitmaps-indexed-png); 936 tiles in every release), previewed with the palette of the first room that uses it. A room palette, `palettes/RoomPal<NN>.yaml`, fills slots 2-14 of palette line 0 (13 colours; `slots` may be left out, and if given must list 2 to 14); slot 0 is transparent, slot 1 is `0x0CCC` and slot 15 is black, as the game sets them.

### Animated tiles

A room tileset can have animations (water, lava, machinery...), which the engine plays as the game does (`LoadAnimTiles`, `UpdateAnimTiles`: `animtilesets.asm`). The tileset's YAML lists them, in the game's order. The game has two animation slots, so only the first two listed are played; no release has more:

```yaml
animations: [Tileset01Anim01]
```

Each is a bitmap of its own, `tilesets/<Name>.png` + `.yaml` (8x8 tiles, 4bpp, with own colours as the tileset's), one frame to a row, whose YAML also says how it plays:

```yaml
tiles_per_row: 16   # One frame to a row (the exporter's layout; any grid works)
animation:
  first_tile: 920   # The first of the tileset's tiles it covers
  frame_tiles: 16   # How many: tiles first_tile to first_tile + frame_tiles - 1
  frame_count: 3    # Frames: tiles is frame_count * frame_tiles, frame by frame
  frame_delay: 20   # Game frames (1/60s) each frame shows for
```

Every `frame_delay` frames the next frame is drawn over those tiles, back to the first after the last. The tileset holds frame 0, which shows until the first change. A room can run its animations with another frame count (`tile_animation_frame_count`, see [room effects](#room-effects)): aboard the ship docked at Mercator, the game runs them with two. A tileset without `animations` doesn't animate. The engine refuses a room whose tileset's played animations include one over tiles the tileset hasn't got, or one short of tiles for its frames.

### Sprites

- **`sprites/sprites.yaml`:** the sprite names in sprite-id order, so a sprite can be found by its id (0 is Nigel); its name is usually `SpriteGfx<NNN>`, but needn't be:

  ```yaml
  sprites:
    - SpriteGfx000
    - SpriteGfx001
  ```

- **`sprites/<Name>/sheet.png` + `sheet.yaml`:** one sprite's frames, in the format `SpriteData::WriteSpriteSheet` writes and the Landstalker Editor's sprite sheet import reads (`ReadSpriteSheetInfo`):
  - `sheet.png` is an indexed PNG: a grid of equal-sized cells, one frame per cell, left to right then top to bottom, pixel values 0-15 with 0 transparent. (The palette is a preview of values 0-15 alone: the sheet may also have own colours, 64-254, or be in true colour, with `colours: rgb` beside `image` in the `spritesheet:` block: [Bitmaps](#bitmaps-indexed-png).) If the PNG can't be used (missing, of another size than the grid, or with a colour it may not have), the sprite is there as `sheet.yaml` says, its frames without a pixel, and the engine logs why. Each frame is drawn so the sprite's position (its anchor: the point on the floor it stands on) is at the same `origin` in every cell.
  - `sheet.yaml` holds the sprite's metadata (`GetSpriteMetadataYaml`: `sprite_id`, `frame_count`, `animations`, `hitbox`, `animation_flags`...) and a `spritesheet:` block (`image`, `columns`, `rows`, `cell_width`, `cell_height`, `origin: [x, y]`). `animations` maps each animation's name to its frames (cell numbers, counting from 0), in the game's animation order. The order matters past a sheet's end too: the game keeps every sprite's animations in one table and their frame lists in another (`SpriteAnimations`, `SpriteAnimationFrames`), in `sprites.yaml`'s order, and checks no index, so a pose a sprite's sheet lacks is one of the sprites after it. The engine shows the player so (`ResolveGlobalPose`: one who faints transformed, whose sheet has no collapse); another sprite's shows the nearest frame of its own sheet.
  - `hitbox: {base, height}` is the size of whatever is drawn with the sprite, as the game keeps it for each sprite (`SpriteDimensionsLookup`, looked up by sprite, not by entity type; a sprite missing from it gets 8 and 16): `base` is its hitbox half-size in eighths, so `base * 8` is the game's size (`RotationAndSize & 0x3E`: in sixteenths of a cell along x and y, 8 for one cell), and `height * 16` its height (16 to a level). Both must be whole numbers of the game's units (0-255). The engine uses the size to centre wide sprites, to judge their priority against the map's tiles and to order them; the player's is 8.
  - `animation_flags` (`SpriteAnimFlags`, looked up by `LookupSpriteAnimFlags`), all seven keys required: `idle_frame_count` (1 or 2), `dedicated_idle_frames`, `dedicated_jump_frames`, `walk_frame_count` (2 or 4), `no_rotate` (never mirrored), `dedicated_damage_frames` and `full_animations`. The engine packs them as the game does, a bit each in that order from bit 0 (bit 0 set for one idle frame, bit 3 for two walk frames): with no behaviour running, a sprite whose `idle_frame_count` is 2 steps between two frames (`_idleCycle`), and the spawn rules' `animation_flags_offset` compares the packed value.
  - `compressed_frames: [n, ...]` (required; `[]` if none) lists the frames whose tiles the game keeps compressed. An entity (or the player's form) showing one of them as its room loads, or as the menu closes, gets IF_NO_ROTATE (`_roomLoadSprite`), whatever its room says: a signpost doesn't turn to its reader, and a raft isn't mirrored as it turns.
  - `frame_pieces: [n, ...]` (read only: liblandstalker writes it from the frames, `SpriteFrame::GetSubSpriteCount`, and an import ignores it) gives each frame's hardware sprite pieces, one count per frame (0-255; the game's `BuildSpritePieces` takes at most 8). The engine counts the sprite table entries the last frame's `LoadSprites` made with them (each listed, shown sprite's pieces; two for a hit overlay; one for the player's status icon): the Gaia quake's debris takes the free entries after them (`RunQuakeEffect`), so the count decides how many random numbers it draws. Edited frames need the archive re-extracted (or the ROM rebuilt) for new counts.
  - What draws with a sprite (entity types, their palettes) is in [`entities/`](#entities): several entity types can share a sprite.

### Player palettes

The player is drawn with palette line 2, which the game builds from three palettes (`LoadPlayerPalette`, then `UpdateEquipPal`). Each may have [own colours](#palettes), a later file's over an earlier one's: so an armour or a sword can change any own colour of the player's sheets, not only its two slots' parts.

- `palettes/DefaultPlayerPal.yaml`: the whole line, slots 0-15 (11-14 are black until equipment fills them).
- `palettes/ArmourPalSwaps_<N>.yaml` (slots 11-12) and `palettes/SwordPalSwaps_<N>.yaml` (slots 13-14): the colour pairs of the armours and swords, `N` counting from 0. Which pair an item selects is in [`entities/equipment.yaml`](#equipmentyaml): the `N`th entry of its lists. liblandstalker names them `ArmourPalSwaps:<N>` and `SwordPalSwaps:<N>`; `:` can't be used in a file name.

### Sprite palettes

The entity types' palettes (`SpritePaletteLo` and `SpritePaletteHi`, which `entities.yaml` names), each a file of its own named as liblandstalker names it (`LowSpritePal001` up and `HiSpritePal001` up, counting from 1, or the disassembly's labels): 80 low and 17 high in every release.

- `palettes/LowSpritePal<NNN>.yaml`: a low palette, 6 colours for slots 2-7 of the palette line it is loaded into.
- `palettes/HiSpritePal<NNN>.yaml`: a high palette, 7 colours for slots 8-14.
- `palettes/ProjectilePalette1_<n>.yaml` (CB10, `n` from 0): LoadProjectilePalette's entries (`ProjectilePalette1`, 3 in every release), two colours each, `slots: [8, 9]`: entry `n + 1`'s pair, which a caster's `ai.load_projectile_palette(n + 1)` loads into line 3's colours 8-9 (the small fireball's) and line 1's 13-14 (the player's burn). The engine reads them with the combat values (`AssetSource::GetProjectilePalettes`: consecutive files from `_0`); an entry the archive hasn't is logged once and loads nothing.
- `palettes/ProjectilePalette2.yaml` (CB12B): LoadPal3Low's four colours (`ProjectilePalette2`, Gola's flames), `slots: [2, 3, 4, 5]`, which Gola's `ai.load_pal3_low()` loads into line 3's colours 2-5 (CRAM and the room's palette). For example `slots: [2, 3, 4, 5]` and `colours: ["#FCD800", "#D89000", "#D84800", "#D80000"]`. The engine reads it with the combat values (`AssetSource::GetProjectilePalette2`); in an archive without it the call is unsupported (Gola's AI call fails and she stands, logged once).

`slots` may be left out; if given it must list exactly those slots (`InitSpritePalettes`, `spritepaletteload.asm`, writes them there). As in every palette file the engine reads with fixed slots (room, player and status bar palettes too), `colours` and `slots` are the only keys allowed, with `own_slots` and `own_colours` where the palette allows own colours ([Palettes](#palettes)).

An entity is drawn in the palette line its room gives it (`palette`, 0-3). Line 0 is the room's palette and line 2 the player's, so those entities change colour with them (the lava's colours, the fades). On lines 1 and 3 the game loads the palettes of the line's entities' types; the engine gives each such entity its own copy of the line, with its type's low palette in slots 2-7 and, on line 1 only, its high palette in slots 8-14 (the game never loads a high palette into line 3, whose slots 10-14 hold the status bar's colours, `StatusBarPal`). Slot 0 is transparent, 1 is `0x0CCC`, 15 is black, and the rest are black. A fade leaves line 3's slots 10-15 as they are until the screen is black, as the game does. `StatusBarPal`'s `slots` must be 10 to 14.

An entity type's [own colours](#palettes) are its low palette's and, over them, its high palette's, on line 1 and on line 3 alike: they have no slot the status bar's colours could take, so line 3 leaves none out (nor has it `StatusBarPal`'s). An entity on line 0 or 2 has that line's. The flames drawn over a burning sprite take the game's colours of the line alone: their own colours are their PNG's.

```yaml
slots: [2, 3, 4, 5, 6, 7]
colours: ["#FCD8B4", "#4824B4", "#486C6C", "#FC6C90", "#904800", "#D89000"]
```

## entities/

What the game keeps about each type of entity, how it spawns a room's entities, how its sprites collide and fall, what the player's equipment does, the inventory menu's tables, and the entities' behaviour scripts. The engine reads `entities.yaml`, `spawn_rules.yaml` and the palettes `entities.yaml` names when it opens the archive. If any of them is missing or malformed, or the sprites can't be read, it loads without entities (rooms and the player still show) and logs why. It reads `physics.yaml` and `equipment.yaml` then too, each on its own: the player needs them even where the entities can't be read, and without either the rooms show with neither the player nor the entities. It reads `inventory.bin` and `equip_inventory.bin` when it makes the inventory menu, which needs the entity types: without them, or with one of those files missing or malformed, there is no menu (the engine logs why). It reads [`behaviours/`](#behaviours), `spawn_rules.yaml`'s `behaviours` and [`enemy_ai.yaml`](#enemy_aiyaml) when it opens the archive, all together and apart from the rest: if any of them is missing, malformed or holds what the game's code can't run, the archive loads without behaviours, and `AssetSource::GetBehavioursError` says why, naming the file. Without behaviours the engine shows no entities (a script is part of what an entity is), and logs why; rooms and the player still show.

### entities.yaml

Every entity type, in liblandstalker's format (`SpriteData::GetEntitiesMetadataYaml`): a list whose elements are each one type's block (`GetEntityMetadataYaml`), keyed by the type's display name. Names needn't be unique (there are several "Large Grey Spiked Ball"s), which is why it is a list. The engine reads every key, refuses an unknown one, and refuses a type listed twice.

```yaml
entities:
  - Duke:
      entity_id: 112                # The type, as a room entity's `type` gives it (0-255)
      sprite: SpriteGfx012          # The sprite it is drawn with (SpriteGfxIdxLookup), a name in graphics/sprites/sprites.yaml
      low_palette: LowSpritePal001  # graphics/palettes/<name>.yaml (SpritePaletteLUT); left out: none
      high_palette: HiSpritePal001  # Likewise
      talk_sfx: 72                  # Its voice in dialogue (SpriteIdToTalkSfx), a sound effect; left out: none
      enemy_stats:                  # Left out: not an enemy (EnemyStats)
        health: 168
        attack: 12                  # 0-127
        defence: 15
        gold_drop: 1
        item_drop: 0                # An item id, 0-63
        item_drop_probability: 6    # 0-7: into spawn_rules.yaml's item_drop_chances
  - EkeEke:
      entity_id: 192
      sprite: SpriteGfx035
      low_palette: LowSpritePal002
      high_palette: HiSpritePal002
      item_properties:              # Every item has them, and only items (ItemProperties)
        use_verb: 12                # The main string saying it was used, 12-27
        equipment_index: 255
        max_quantity: 9             # 0-15
        price: 15
```

- **Items:** the types from `spawn_rules.yaml`'s `first_item_type` up (192, `0xC0`, in every release) are items, item id = type - `first_item_type`, each below [`state.yaml`](#stateyaml)'s `inventory_items` (or the game state is refused, naming `state/state.yaml`). An item's `sprite` is only used when a script changes an entity's type: an item placed in a room is drawn with the spawn rules' item sprite (the two agree in every release). No other type may have the item sprite (the file is refused, naming the type): the game counts a room's earlier items by that sprite (`InitialiseSprites`' item limit), the engine by their type.
- **Palettes:** an entity is drawn with the palette line its room entry gives. Lines 0 and 2 are the room's and the player's, so an entity on them shares those colours (and the room's palette animations and fades). On lines 1 and 3 the game loads the entity's low palette into colours 2-7 of the line, for each entity in turn, and on line 1 only its high palette into colours 8-14 (line 3's are the status bar's); the engine gives each entity on those lines a palette of its own, made from its type's palettes as the [sprite palettes](#sprite-palettes) section describes.
- **Numbers** are read as written (decimal, or hexadecimal with `0x`); `item_drop_probability` must be a number (liblandstalker also takes its name).

### inventory.bin

The Use menu's items in its order (`InventoryItems`, `BuildOwnedItemList`): one item id per byte, `0xFF` for an empty slot, which the menu skips. The game's table has 40 entries; the engine takes any number. Every other byte must be an item of `entities.yaml` (a type `first_item_type` + id with `item_properties`), or the menu is refused, naming the file and the entry. The item sprite comes from the spawn rules, with colours from `graphics/palettes/InvItemPal.yaml`.

### equip_inventory.bin

The unmodified `EquipInventoryLayout` table: exactly 20 one-byte entries, five for each of the four rows, swords, armour, boots and rings. Bits 0–6 give the item for the name and icon, which must be an item of `entities.yaml`. Bit 7 marks the row's always-available default, which equips nothing. Unequipped icons use the dim colours derived from `InvItemPal` by `InitEquipGreyedOutPal`.

### equipment.yaml

What the sword and armour the player wears do, which the game keeps as an operand and two tables in its code: liblandstalker's `SpriteData::GetEquipmentRulesYaml`, read from the code of each release and of the disassembly (`UpdatePlayerDefence` and `ArmourDefence`, `inventorymenu.asm`, with the defences from `damage.inc`; `UpdateEquipPal`, `equipmentpaletteswap.asm`). Every key is required and no other is allowed. Items are item ids, 0-255; nothing worn is item 0, as the game holds an empty slot.

```yaml
armour_defence:
  default: 0x100  # damage taken x value / 256
  items: {9: 0xE6, 10: 0xCC, 11: 0xB3, 12: 0x80}  # by armour item, consecutive
sword_palette_items: [0, 1, 3, 2, 4, 5]  # the first entry holding the item selects that colour pair
armour_palette_items: [0, 9, 10, 11, 12, 0]  # the first entry holding the item selects that colour pair
```

- **`armour_defence`:** the damage the player takes is multiplied by an armour's value / 256 (0-65535); `default` is for any armour `items` doesn't list, nothing worn included. The engine reads it (`AssetSource::GetEquipmentRules`) but doesn't hurt the player yet.
- **`sword_palette_items`, `armour_palette_items`:** the player's colours for the sword and the armour worn: the first entry holding the item selects its pair, `graphics/palettes/SwordPalSwaps_<entry>.yaml` or `ArmourPalSwaps_<entry>.yaml`. Each list must hold item 0 (the exporter refuses a game whose lists don't, rather than write an archive the engine refuses), and each pair an entry selects (the first entry of each item) must be in the archive. An item a list doesn't hold has no colours: the inventory menu refuses an `equip_inventory.bin` that offers such a sword or armour (there is then no menu, and the engine logs why, naming both files). The game's lists hold an item that is never worn (sword entry 5, the Fireproof, whose pair the end credits' coin drop uses) and an entry that is never selected (armour entry 5, item 0 again: `ArmourPalSwaps` has five pairs).
- **Limits:** the game's code takes four consecutive breastplates and lists of six items, and liblandstalker refuses other values when it writes them back into a ROM or the disassembly. The engine reads any: any armours, lists of any length.

Every release has the same rules. A missing or malformed file leaves the archive without the player (rooms still show), and the engine logs why.

### Inventory graphics

The inventory window uses `graphics/tilemaps/InvScreenTilemap.csv` (40 × 19 tiles) and `InventoryTextBoxTilemap.csv` (40 × 6), both drawn with `StatusBarGfx`. The inventory starts below the existing HUD and FPS counter, including the extra row when the counter wraps. Larger views extend the interiors of both frames.

| Tileset under `graphics/tilesets/` | Size | Palette |
|---|---|---|
| `MenuCursor2BPP` | 32 × 32 | `InvItemPal` slots 0, 5, 10, 15 |
| `ArrowGraphic2BPP` | 16 × 16 | Slots 0, 11, 14, 15 of the menu palette, flipped vertically for down |
| `RightArrowGfx` | 16 × 16 | Menu palette |

The menu palette combines `InvPalette1` (8 colours, slots 0–7) with `StatusBarPal` slots 10–14 and black at 15. Slot 0 is transparent. `InvItemPal` (16 colours) colours the items, and `InvPalette2_GreyedOut` (16 colours) the depleted ones. The menu requires every file of this section (but for the item sheet's pictures: if they are refused, the menu has no icons): without one, or with a palette of another size, a tile of another size or depth, or a tilemap smaller than 5 × 3 tiles, there is no menu, and the engine logs why, naming the file.

All of these images, and the item sheet as the menu draws it, may have own colours or be in true colour ([Bitmaps](#bitmaps-indexed-png)); a true-colour one needs no particular `bpp`. Their own colours come from:

- **The cursor and the items:** `InvItemPal`'s.
- **The arrows and the pointer:** `StatusBarPal`'s, and over them `InvPalette1`'s. The window's frames are the HUD's tiles, in `StatusBarPal`'s alone.
- **Depleted items:** `InvPalette2_GreyedOut`'s as given. An own colour it doesn't give is `InvItemPal`'s (or else the image's) turned grey as the screen's grey flash would (`BlackFlash`), and so is every pixel of a true-colour sheet.
- **Gear not worn:** `InvItemPal`'s (or else the image's), dimmed as `InitEquipGreyedOutPal` dims the game's colours.

### spawn_rules.yaml

How the game places a room's entities as it loads the room (`InitialiseSprites`, `loadroomsprites.asm`), which it keeps as its code's operands and a small table inside its code: liblandstalker's `SpriteData::GetEntitySpawnRulesYaml`, read from the code of each release and of the disassembly. Every key is required and no other is allowed. A sprite is a name in `graphics/sprites/sprites.yaml`; animations and frames count from 0, as in a sprite sheet's `animations`.

```yaml
speeds: [0, 1, 2, 4, 8, 0, 74, 18]  # The speed for each speed index (a room entity's speed): SpeedLUT. 6 and 7 read the next instruction
first_item_type: 192                # Entity types from here up are items
item:                               # Every item placed in a room is drawn with this sprite, in the pose its item id selects:
  sprite: SpriteGfx035
  animation_mask: 0x38              #   animation (id & animation_mask) >> animation_shift (shift 0-15)
  animation_shift: 3
  frame_mask: 0x7                   #   frame id & frame_mask; mirrored by its facing, whatever the sprite's animation flags
chest:                              # A chest that has been opened shows frame opened_frame of the animation its facing selects,
  sprite: SpriteGfx036              # with opened_size and opened_height in place of its sprite's hitbox
  opened_frame: 3
  opened_size: 8
  opened_height: 24
wide_sprite_centring: {min_size: 12, offset: 8}  # A sprite whose size is at least min_size moves offset sixteenths of a cell (0-15) along x and y
animation_flags_offset: {animation_flags: 3, offset: 2}  # Added to the facing's animation for a sprite whose packed animation flags are exactly animation_flags
spawn_poses:                        # A pose for every entity drawn with the sprite, in place of the facing's animation and the offset;
  SpriteGfx024: {animation: 2, frame: 0, flip_with_facing: true}   # mirrored by its facing (as other sprites are) only if flip_with_facing
  SpriteGfx027: {animation: 6, frame: 0, flip_with_facing: false}
  SpriteGfx028: {animation: 6, frame: 3, flip_with_facing: false}
item_drop_chances: [64, 128, 256, 512, 1024, 2048, 0, 1]  # For each item_drop_probability: the enemy drops its item 1 time in N; 0 never
behaviours:                         # What the spawn code does with the behaviour scripts (a script is its number, 0-1023):
  item: 2                           #   an item whose behaviour's low byte is 0 runs this script in place of its own
  stagger: {behaviour: 1, step: 3, mask: 0xf}  # each entity running script behaviour has the stagger taken off the byte after its
                                    #   first command byte, then the stagger becomes (stagger + step) & mask; step 1-8, mask 0-255
life_stock_item: 62                 # An item of this id is moved off screen as the room loads while the maximum health is
life_stock_max_health: 0x62FF       #   at least life_stock_max_health, or once the room's Life Stock is sold (its lifestock_flag)
item_limit_exempt_room: Room421     # Any other item is, if the room already places as many of it as the inventory has room for;
                                    #   but not in this room (a name of rooms/rooms.yaml)
overlap_parking_sprite: SpriteGfx024  # A sprite placed where one that spawned with this sprite already stands is moved off screen
life_stock_alarm: {beeps: 30, sound: 0x52}  # A Life Stock kept for want of a sold flag, in the game's debug mode: the sound
                                    #   (0-65535; the engine plays 0-255), a frame each, beeps times (1-65536) as the room loads
flag_hides_clear_later_slots: true  # Read-only: FIX_SPRITE_HIDE; true or false (below)
```

`behaviours` belongs to the [behaviour scripts](#behaviours): the engine reads it with them, and without it, or with it malformed, there are no behaviours, and so no entities. `item` tests only the low byte of an item's 10-bit `behaviour` (`move.b 1(a2),d2`): an item whose behaviour is 256 runs script 2 too. An `item` of 0 is the game's "none" (it then tests `tst.w BehaviourLUTIndex` and loads the entity's own `behaviour`): such an item runs its own script, 256 for 256. The stagger is 0 as a room starts loading (`clr.b (g_BehavPhaseStagger).l`) and goes over the room's entities in order, all of them, whatever their type: so entities on the same looping script start at different points of it. Next to these, liblandstalker checks the rest of the code around the script's loading is the game's: an entity of speed 0 that can't be lifted has no gravity (`_chkStatic`; the `BehavParam` it also tests is always 0 there, before the script loads), a rule the engine keeps as its own.

The last three are `InitialiseSprites`' item limits (`cmpi.b #ITM_LIFESTOCK,d0`, `cmpi.w #$62FF,(Player_MaxHealth).l`, `cmpi.w #ROOM_PALACE_STAIRCASE,(g_CurrentRoom).l`): `life_stock_item` is an item id (0-255; not necessarily [`state.yaml`](#stateyaml)'s `life_stock.item`, which is another operand, of `GetItem`), `life_stock_max_health` a health (0-65535, 256 a heart). It counts the room's items already placed by their item id and the item sprite (`item`'s `sprite`), which liblandstalker checks is the one this code tests. `item_limit_exempt_room` must name a room, so an archive without rooms has no spawn rules.

`life_stock_alarm` is the same code's alarm (`_lsBeepLoop`, `loadroomsprites.asm:149-158`: `move.w #29,d7`, then `trap #0` with `dc.w SND_SwordHit`, `WaitUntilVBlank` and `dbf d7`): `beeps` is the loop's count, one more than its word, `sound` the trap's word. It sounds only in the game's debug mode ([`state.yaml`](#stateyaml)'s `debug_mode_enable`), never in a release.

`overlap_parking_sprite` is `InitSpritePositions`' (`loadroomsprites.asm:569-586`, the game's ghost): once the room's entities are placed, it goes over them in order, each that is visible checked where it stands against the floor and the sprites (`ValidateSpritePosition`). The first sprite in the way, in slot order (the player, then the entities before it: a later one's box isn't worked out yet), decides: the player is lifted onto the entity's top; an entity that spawned drawn with `overlap_parking_sprite` has the one being placed moved off screen (its spawn place kept, as for one the flag tables hide); any other, or a floor in the way, leaves it where it is. liblandstalker checks the rest of that code is the game's.

`flag_hides_clear_later_slots` is the `FIX_SPRITE_HIDE` build option, read from `_checkAndHide`'s code (`roomspriteflags.asm:177-195`, which `CheckFlagsToHideMultipleSprites` and `CheckLockedDoorSpriteFlags` share: after `move.w #$FFFF,(a0,d2.w)` over the named slot's X:Y, the loop `addi.w #SPRITE_SIZE,d2; cmpi.w #ALL_SPRITES_SIZE,d2; bne.s _hideLoop` over every later slot up to the 16th, or the `rts`) and, in the disassembly, from that loop under `if FIX_SPRITE_HIDE` and the build's option (`build.yaml`, else the entry point's `BUILDOPTS`): true in the US, European, German and French releases, false in the Japanese release and the beta. liblandstalker refuses other code (no spawn rules) and never writes it back; the engine refuses an archive without it, naming the file. What it changes: as a room loads, a cleared room's or an opened sprite door's entry (a room's `multiple_entity_hides` and `locked_doors`) ends the room's entity list at its entity; with it the later entities' slots are written over too, and they are gone for good. Without it the game keeps them behind the end, never placed (`InitSpritePositions` stops at the end, so they have no box and are drawn, if ever, at the map's corner), and a spawn into the end slot (`FindFreeSpriteSlot` takes it; `InitSpawnedSprite` then ends the list after it only if the next slot is empty) brings them back as they were: in Room 4 (the Swamp Shrine's bubble room), entered cleared with its bubbles alive, a charged Ice Sword's projectile takes the end slot and Gate S's script runs again, with its door-lock sound; in Room 324, with its gate shown (Room 317's switch not pressed), the orcs behind the end come back the same way (with the gate hidden, `FindFreeSpriteSlot` takes the gate's slot first). The engine does as each release does.

Every release has the same rules. liblandstalker can't read them from a game whose `InitialiseSprites` isn't the original's (a hack that changed it): `extract_assets` then stops with an error, and the engine reading such a ROM has no entities.

### physics.yaml

How the game's collision, gravity, two floors' and room arrival's code works, which it keeps as its code's operands, a table inside its code, and build-time variants of its code: liblandstalker's `SpriteData::GetPhysicsRulesYaml`, read from the code of each release and of the disassembly. Every key is required and no other is allowed. Sizes, heights and steps are in sixteenths of a cell (a level is 16). A sprite is a name in `graphics/sprites/sprites.yaml`.

```yaml
player:                     # The player's hitbox (InitPlayerForRoom, mapload.asm):
  size: 8                   #   x and y from centre - size + 1 to centre + size - 1: even, 2-62
  height: 31                #   z to z + height - 1: 1-255
  tile_source: 0x439E  # read-only: written at every room load (bit 11 clear: unflipped)
gravity:                    # How far a falling sprite drops on each frame of its fall (1-255 each), the last repeating
  fall_steps: [1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]  # (FallAcceleration, ProcessGravity, gravity.asm)
hitbox:
  flat_top_sprite: SpriteGfx028                # A sprite drawn with it has a flat top at its base, to stand on (CalcSpriteHitbox)
collision:
  non_hostile_test_blocks_permanent: true      # The non-hostile test still blocks on a permanent hostile (FIX_COLL_1)
  overlapping_player_moves: test_non_hostile   # A player overlapping a sprite moves tested with the non-hostile test,
                                               # or untested (FIX_COLL_2): test_non_hostile or untested
floors:
  nole_staircase:           # Floor type $28 (HandleNoleStaircase, floortypes.asm): facing south-west (up) or north-east
                            # (down) with the sub-position's y, its low bit ignored, at sub_y (0-255), the player moves
                            # at once: x and y in cells (x added and y taken away going up, the other way down, each in
                            # a byte, 0-255), z in sixteenths (0-65535, a multiple of 16, at most 16 x); the cell's
                            # height becomes level (0-255) and the floor under them floor (0-255)
    up: {sub_y: 8, x: 17, y: 28, z: 112, level: 9, floor: 144}
    down: {sub_y: 6, x: 17, y: 28, z: 112, level: 2, floor: 32}
  goddess_statue: {effect: 5, health: 0xffff, sound: 0x5a}
                            # Floor type $2E (HandleGoddessStatue): stepped onto from another floor below full health,
                            # the visual effect (DoVisualEffect's id, 0-65535; the engine takes 0-10), then health
                            # added (0-65535, up to the maximum), then the sound (0-65535; the engine plays 0-255)
  damage:                   # The damage floors (HandleFloorSpikes, HandleFloorSwamp, HandleLava): standing on a cell
                            # of the floor type (0-63, FloorTypeDispatch's entry: read-only) with no hurt timer running
                            # queues a hit of strength (0-65535), unless the boots worn are item blocked_by (0-255: the
                            # handler's cmpi.b, a byte compare, 0 included; left out where the code has no compare)
    spikes: {floor: 0x10, strength: 0x100, blocked_by: 6}
    swamp: {floor: 0x19, strength: 0x100}   # no compare, so no blocked_by; the spikes' code runs on into it: one strength
    lava: {floor: 0x29, strength: 0x500, blocked_by: 5}
  ice:                      # The ice floors (HandleIceNE/SE/SW/NW): on a cell of the floor type (read-only), at any height,
                            # with no input playback running, the slide input_playback.yaml's uses.ice names for the way
                            # starts, unless the boots worn are item blocked_by (a byte compare as above: 0 means no boots)
    ne: {floor: 0x2a, blocked_by: 8}
    se: {floor: 0x2b, blocked_by: 8}
    sw: {floor: 0x2c, blocked_by: 8}
    nw: {floor: 0x2d, blocked_by: 8}
arrival: {pit_drop: 8, pit_fall_rate: 0x10, climb_lift: 1, elevator_lift: 7}
                            # How high the player arrives in the room a room change loads (SetPlayerArrivalZ, mapload.asm),
                            # each in a byte (0-255): down a pit, pit_drop under the room's top, falling at pit_fall_rate
                            # (its FallRate); up a ladder, climb_lift (1-8) over the highest floor under them, not falling;
                            # carried up by a platform, elevator_lift more than they were over the last room's top, over
                            # the floor of their cell
```

`blocked_by` follows the code: the swamp's handler has no compare, so it has none, and every other floor's handler has one, so liblandstalker refuses a swamp given one or another floor without one. liblandstalker reads each ice handler in two parts: the boots test (`cmpi.b`, `beq.s` to its `rts`) is `floors.ice`, the rest (the playback test and the slide) is `input_playback.yaml`'s `uses.ice`. The engine reads both, and refuses two ways on one floor type and an ice floor of a damage floor's.

On ice the slide's sequence replaces the pad as a door's walk does: 8 frames of its direction, ordinary steps that walls and sprites stop, then one frame that reads the pad (so its entropy goes into `g_RNG` one frame in nine), and the slide starts again if the player is still over ice. So they go down a slope of it whatever is held, jump, act or open the menu only on the pad's frames, and slide on to the sequence's end past its edge. A recoil or a door's walk replaces the slide; a lock keeps it from starting.

The staircase's code also moves what follows from the player's position by as much (their flattened position by z / 16, the heightmap pointer by $94 y - 2 x, the camera by 16 x - z and 16 y + z), worked out from `x`, `y` and `z`: so `y + z / 16` is at most 255 and `$94 y` at least `2 x`. The game's two moves are each other's opposites, between Room421's two flights; the cell's type stays the staircase's, so standing at the move's sub-position facing its way moves the player again on the next frame, as in the game. The statue's heal stops the game for its effect and a frame of the room's own colours, then heals, plays the sound and runs the rest of the frame; it doesn't heal again until the player has moved to a cell of another floor type and back.

`player.tile_source` is the TileSource word InitPlayerForRoom writes as every room loads (`move.w #$439E,(a1)+`, after the `andi.w #$0800,(a1)` that keeps the flip), read-only: the sprite loaders build the same word, so liblandstalker refuses another value (one the ROM's code holds is read as it is). Its bit 11 is the player's horizontal flip, clear: the engine's room load resets the player's flip from it. The engine requires it (0 to `0xFFFF`).

`arrival` is `SetPlayerArrivalZ`'s operands (`subi.b #$08,d1`, `move.w #$10,d2`, `addq.b #1,d1`, `addi.b #$07,d1`; `pit_fall_rate` must fit the word's low byte, the byte `FallRate` takes); a doorway, stairs or a warp pad keep the player as high over the floor as they were, which takes no operand. liblandstalker checks the rest of the routine is the game's (but for its call to `GetHighestFloorUnder`, whose address differs by release).

`collision` holds the two build options of the disassembly's `build.yaml` that change the collision code. A permanent hostile is one whose item drop chance (`spawn_rules.yaml`'s `item_drop_chances`, by its `item_drop_probability`) is 1 and whose `gold_drop` is 0: trees, spiked balls. The releases differ only there:

| Release | `non_hostile_test_blocks_permanent` | `overlapping_player_moves` |
|---|---|---|
| Japanese | `false` | `untested` |
| US beta | `true` | `untested` |
| US, European, French, German | `true` | `test_non_hostile` |

liblandstalker reads the code's shape for `flat_top_sprite` and `collision`, which a game's data can't change: it refuses to write other values back into a ROM or the disassembly. From the disassembly it takes the build options from `build.yaml`'s build whose `Source` is the entry point, or else from the entry point's `;; BUILDOPTS = ... /e NAME=value;...` header. It can't read the rules from a game whose code there isn't the original's, or from a disassembly that gives neither: `extract_assets` then stops with an error saying which, and the engine reading such a ROM has no physics rules (`AssetSource::GetPhysicsError` says why) and shows its rooms without the player or their entities: the entity data still loads, but the entities spawn and move with the player.

### input_playback.yaml

The input playback (`InputPlayback`, `playbackinput.asm`): scripted pad input that replaces the player's whole pad while it runs (`ProcessControlScript`, `gameloop.asm`), and what the game's code plays from it: liblandstalker's `SpriteData::GetInputPlaybackYaml`, from the table's bytes and from the code of each release and of the disassembly. The engine reads it when the archive opens, on its own, as it does `physics.yaml`; `AssetSource::GetInputPlaybackError` says why it can't, naming the file and the line; without it there's no player, as without `physics.yaml`. The player's controller playback (`src/ControllerPlayback.h`) plays it: the doors walk the player with the sequences `uses.doors` names, and `FLOOR_DOOR` waits for `uses.door_warp_timer`, with the game's tests of the lock, and the behaviours' `PlaybackInput`, `ResetPlayback` and `LockPlayerInput` play, clear and lock it (as can Lua, docs/lua_api.md); the ice floors start `uses.ice`'s slides (`physics.yaml`'s [`floors.ice`](#physicsyaml)), a hit `uses.recoil`, the player's death `uses.death` and the Massan rescue `uses.rescue_lock`. A lock a behaviour took that nothing can release any more (its script stopped, it goes round a loop that never releases it, or it was left behind in another room with no entity there that can) is released by the engine's softlock guard (`src/PlaybackGuard.h`), logged each time; the game would hang there.

```yaml
sequences:
  # 0 DoorSE: uses.doors.se; PlaybackInput in B743
  - name: DoorSE
    steps: [{buttons: [down, right], frames: 18}]
  # 4 RecoilNW: uses.recoil.nw
  - name: RecoilNW
    steps: [{buttons: [down, right], frames: 17}, {buttons: [up, left], frames: 2}]
  # 9 Lock: uses.lock, uses.rescue_lock; LockPlayerInput in 126 commands of 124 behaviours
  - name: Lock
    steps: [{buttons: [], hold: true}]
  # 16: PlaybackInput in B272
  - steps:
      - {buttons: [up, right], frames: 33}
      - {buttons: [], frames: 33}
      ...
uses: # read only: the sequences (and the timer byte) the game's code plays and tests, read from it
  doors: {ne: 2, se: 0, sw: 3, nw: 1} # HandleFloorDoorNE/SE/SW/NW: the walk through a door
  door_warp_timer: 2 # HandleFloorDoor: a FLOOR_DOOR sends the player on when a playback's timer byte is this
  ice: {ne: 54, se: 55, sw: 56, nw: 57} # HandleIceNE/SE/SW/NW: the slide, only while no playback runs
  recoil: {ne: 7, se: 5, sw: 6, nw: 4} # DamageRecoilCmd: by the player's facing after the hit
  death: 8 # PlayerDeath
  enemy_stun: {gola: 8, stone_warrior: 8} # EnemyAI_Gola, EnemyAI_StoneWarrior: their quake's stun
  lock: 9 # EB_LockPlayerInput (behaviour command LockPlayerInput)
  rescue_lock: 9 # _massanRescue: the intro's wake-up in Massan
```

- **`sequences`:** in the order the game numbers them (a behaviour script's `PlaybackInput` byte, sign-extended: 128 and over play sequence 0). Each has an optional `name` (liblandstalker's `input_script` labels: the code's uses have one, the rest none) and at least one step. A step holds `buttons` (any of `up`, `down`, `left`, `right`, `a`, `b`, `c`, each once; none is `[]`) for `frames` frames, 1-253 (the step's timer byte), or until something stops the playback with `hold: true` (the timer byte `$FE`), which must be the sequence's last step. `ProcessControlScript` counts the timer down after it gives the pad its buttons, so a step lasts `frames` frames, the last step `frames` - 1, and the frame after the sequence ends reads the real pad again. A hold keeps the buttons until a `ResetPlayback` (a behaviour command, a cutscene action, the room actions' clear of the lock), the next playback, or a door, recoil or death starting its own.
- **`uses`:** read only: the sequence indices (each below the number of sequences) the game's code plays and tests, read from its operands: the four door walks (`HandleFloorDoorNE`, ..., whose NE, SE and SW forms first test the playback for the lock, `$00FE`, and wait for it to end; NW doesn't), `door_warp_timer` (the timer byte a `FLOOR_DOOR` waits for, `HandleFloorDoor`'s `cmpi.b #$02,(g_ControllerPlayback+1).l`, not a sequence), the ice slides, the recoils (`DamageRecoilCmd`, by the facing after the hit), the collapse on death, the two enemies' quake stuns, the lock `LockPlayerInput` plays, and the intro's rescue (`_massanRescue`). The comment over each sequence lists these, the behaviour scripts that play it and, for the lock, how many `LockPlayerInput` commands there are (the rooms' cutscenes, which play sequences too, aren't listed yet).

Neither START nor `$80` can be a step's buttons (`$80` ends a sequence: `PlaybackInput` seeks the k-th sequence byte by byte, so a timer of 128 would end one too, and liblandstalker refuses it when it writes the table back into the ROM or the disassembly; the engine reads it). `frames` 254 and 255 aren't steps the game plays (`$FE` is the hold, `$FF` the table's end pad). The file's numbers are decimal (a leading 0 too: no octal) or hex after `0x`, with no sign. liblandstalker reads `uses` from the code, the table's address and its callers' shapes (each call reaching `PlaybackInput`, `j_PlaybackInput`'s included) and refuses to write back a file whose `uses` differ from the code's, or whose sequences would leave a use past the table. A game whose code there isn't the original's has no `uses`: `extract_assets` stops, saying which routine it doesn't know. Refused, naming the file and the line: an unknown, missing or repeated key, an empty sequence, a step with neither `frames` nor `hold` or both, `hold` other than `true`, a step after a hold, `start` or an unknown or repeated button, `frames` outside 1-253, and a `uses` index past the table.

### behaviours/

The entities' behaviour scripts: what each entity does on each frame, unless it is a hostile with enemy AI ([`enemy_ai.yaml`](#enemy_aiyaml)). A room entity's `behaviour` (0-1023) is the number of the script it runs. The game keeps them as a byte program (`SpriteBehaviourTable`, with a length byte per script in `SpriteBehaviourOffsets`); the archive keeps one file per script, as liblandstalker's `BehaviourYamlConverter` writes it, and the engine packs them back into the game's program (liblandstalker's `Behaviours::Pack`).

`behaviours.yaml` lists the scripts, by file name, in their order:

```yaml
behaviours:
  - Behaviour000
  - Behaviour001
  # ... every one to Behaviour1023
```

and `Behaviour<NNN>.yaml` is script `NNN` (three digits, four for 1000 up):

```yaml
Index: 1                        # The script's number: the file's
Name: "Behaviour001"            # A label for messages (the disassembly's, where it has one); any string
Script:
- MoveTimed:                    # <Command #1>
    Ticks:          16
- Pause:                        # <Command #2>
    Ticks:          64
- TurnRandom                    # <Command #3>
- GoToInstruction:              # <Command #4>
    Command:        1           # The number of a command of this script, from 1
```

A command is liblandstalker's name for it (the 104 of `Behaviours`, `$00`-`$67`), with its parameters by name; one without parameters is its name alone. Counts are the game's own: `Steps` count steps of the entity's speed, `Ticks` the entity's updates. A `Slot` (`SetEntitySpeed`, `WaitSpriteNotHostile`) names one of the room's entities by its place in the room's `entities`, from 0, and may be 0-255: the game's sprite table has 15, so liblandstalker refuses a slot over 14 only when it writes the scripts back into a ROM or the disassembly. An empty script is `Script: []`. A script whose last command moves on to the next one (no `GoToInstruction` back, no command that never ends) has a comment saying so: the game runs on into the next script's commands, and so does the engine, since it packs them as the game does. Past the last script's end, and before the first script's start (a goto that goes there), the game runs whatever bytes are there (the code after the table, the table of the scripts' lengths): the engine stops that entity's script there instead, and logs it. The engine:

- packs the scripts back to back, in order: script `N` starts at the sum of the sizes of the scripts before it (`LoadSpriteBehaviour`), an empty one where the next one starts, and a goto is a byte offset from its own command, as in the game;
- requires `behaviours.yaml` to list exactly `Behaviour000` to `Behaviour1023`, in order, each file to be there with its own `Index`, and reads each as liblandstalker does, strictly: an unknown command, parameter or key, a value out of its range or a goto past the script's commands is refused;
- refuses a script over 255 bytes, which the game's length byte can't hold, and the five commands only the game's code puts an entity on, for an object thrown, put down or dropped (`ThrownObject` `$10`, `PutDownObject` `$16`, `Loot` `$2D`, `ThrownItem` `$2F`, `PutDownItem` `$32`): no release's scripts hold them.

- with the [game state](#state) read, refuses a `SetFlag`, `ClearFlag`, `WaitForFlagSet` or `WaitForFlagClear` whose `Flag` is at or past `state.yaml`'s `flags` (512): the game (`LoadFlagCmdArgs`, `spritebehaviours.asm`) would read or write the RAM after its flags, and the engine doesn't wrap the number. No release's scripts name one.

Anything refused leaves the archive without behaviours, saying which file and command; it never runs part of them. The exporter refuses the same, rather than write an archive the engine refuses.

A `PlaySound`'s `Sound` (0-255) is any sound command, as the game's `EB_PlaySound` queues it (`trap #0`, no range test): an effect, music (the bosses' `$2F`, Kayla's `$16`) or a driver command (`$FD` fade out); see [How the engine plays them](#music-sound-effects-and-instruments). It writes no `g_BGM`.

A `TriggerTileSwap`'s `Trigger` (0-31) is the room's tile swap it applies (its `tileswaps`' `trigger`, [below](#rooms)): the script's byte is the trigger + 1, and the game finds the swap by it. A room none of whose swaps has that trigger would hang the game there (`LoadTileSwap` searches its table for ever): the engine refuses such a room as it loads (naming the room, the entity and the command) rather than run it, and no release has one.

**`behaviour_rules.yaml`** holds what the scripts' commands take from the game's code, read from it by liblandstalker (`SpriteData::GetBehaviourCodeRulesYaml`) for each release and the disassembly, and required with the scripts (without it, or with a key missing, unknown or out of range, the archive has no behaviours, saying why):

```yaml
switch_sound: 0x6C  # The sound ActivateSwitch plays (EB_ActivateSwitch's trap #0: SND_Switch); 0-255
``` Every release has 1024 scripts; the Japanese release's program is 13054 bytes, the others' 13062.

### behaviours/conditions/

The conditions a script's `WaitForCondition` (`$36`, `{Condition: n}`) waits on: met, the script goes on to its next command in the same frame; not met, the entity's frame ends and it tries again on the next (`EB_WaitForCondition`, `spritebehaviours.asm`). The game keeps them as code: a handler for each id (`TA_00` to `TA_8B`, `triggeractions.asm`), dispatched by `ProcessTriggerAction`'s table (`triggeractionjumptable.asm`). The archive keeps each as data, one file per id, written by liblandstalker (`Conditions::AllToYaml`, `ScriptData::GetConditionsYaml`), which reads them from each release's code and the disassembly's.

`conditions.yaml` lists the files, by id (ids may be sparse; up to 256, 0-255):

```yaml
conditions:
  - Condition000
  - Condition001
  # ... Condition139: $8C-$90 are the game's dead entries, and have no file
```

and `Condition<NNN>.yaml` is condition `NNN` (three decimal digits):

```yaml
Index: 10                          # The id: the file's
Name: GumiHillPathHint             # [A-Za-z_][A-Za-z0-9_]{0,63}, unique: a label for messages
Test:                              # Met when this holds
  - player: {y: 0x15, sub_y: {max: 6}, facing: NE}
  - flags:
      set: [0x012]                 # MASSAN_FARA_KIDNAPPED
      clear: [0x013, 0x014]        # GUMI_HILL_PATH_HINT, GUMI_FARA_TAKEN
Then:                              # Optional (condition 10 has none): what it does when met, in order
  - sound: 0x59
```

A file has exactly one of:
- `Test`, and optionally `Then`: met when the test holds, after running `Then`;
- `Cases`, and optionally `Otherwise`: a list of `{when: test, do: [actions], result: met / not_met}` tried in order. The first whose `when` holds runs its `do` and gives its `result` (default `met`); if none holds, the condition gives `Otherwise` (default `not_met`). `Test` + `Then` is the same as one case;
- `Lua: |` and the body of a Lua function of the waiting entity (`self`), returning whether it is met: engine-only, for conditions the vocabulary below lacks; the engine's Lua host (`src/script/`) runs it. It has no `Memory`, and liblandstalker refuses to write it into a ROM.

and optionally `Memory`, values the condition keeps from one test to the next:

```yaml
Memory:
  last_pos: {type: cell, initial: [0x00, 0x00], scope: session}
```

`type` is `cell`, `u8`, `u16` or `bool`; `scope: session` keeps the value from the game's start (or a load) through room changes, never saved; `scope: room` puts it back to `initial` on each room load.

**Tests.** A test is a list (all of its items hold), `all: [...]`, `any: [...]`, `not: test`, or a map with one subject:

| Subject | Form | Holds when |
|---|---|---|
| `player` | `{field: comparison, ...}` | every comparison holds of the player |
| `self` | the same | ... of the waiting entity |
| `entity` | `{slot: k, field: comparison, ...}` | ... of room entity `k` |
| `entities` | `{slots: [k, ...], all / any / none: body test}` | all, any or none of those entities pass the body test; without `slots`, every entity of the room, in room order |
| `bodies` | `{all / any / none: body test}` | ... of the player, then every entity |
| `flags` | `{set: [ids], clear: [ids]}` | every flag of `set` is set and every flag of `clear` is clear |
| `item` | `{id: n, carried: bool}` or `{id: n, count: comparison}` | the item is (or isn't) in the inventory; its count compares (an item never carried counts 0) |
| `playback` | `{word / input / timer: comparison}` | the controller playback's word (`g_ControllerPlayback`), its high byte (the buttons) or low byte (`g_ControllerPlaybackTimer`) compares |
| `memory` | `{name: comparison}` | the declared value compares |

A body test is a field map, or `all` / `any` / `not` of body tests. A slot `k` is a room entity's place in the room's `entities`, from 0, as a script's `Slot` (the game's sprite `k + 1`); the engine has no cap on them, but the game's code can name only 0-14.

**Comparisons.** `v` (equal), `[lo, hi]` (inclusive), `{min: n}`, `{max: n}`, `{min: a, max: b}`, `{ne: v}`, `{one_of: [...]}`, `{any_bits: m}`, `{no_bits: m}`, `{mask: m, eq: v}`. A `cell` takes `[x, y]`; a `facing` `NE`, `SE`, `SW` or `NW`; a `bool` `true` or `false`. Any number may instead be a reference to a value read as the test runs: `self.F`, `player.F`, `entity(k).F` or `memory.N`, with an optional `+n` or `-n`, `n` at most 65535 (e.g. `player: {x: [self.x-1, self.x+1]}`); a slot or offset of more than 12 digits is refused.

**Fields.** Each means what the game's code reads; the odd ones are kept as the game has them:

| Field | Of | The game's |
|---|---|---|
| `x`, `y`, `cell` | both | X and Y cell; `cell` is the pair `[x, y]` |
| `sub_x`, `sub_y` | both | SubX, SubY: the position in the cell, 0-15 |
| `fine_x`, `fine_y` | both | `x * 16 + sub_x` (`$20`'s "X below $15, or $15 with SubX below 8" is `fine_x: {max: 0x157}`) |
| `z`, `z_low` | both | Z, and its low byte (the code compares a byte) |
| `floor`, `on_floor` | both | FloorHeight; whether Z's low byte equals it (a byte compare) |
| `facing` | player | RotationAndSize's top two bits: `NE`, `SE`, `SW`, `NW` |
| `action`, `previous_action` | both | the action word (QueuedAction:Action1, the `ACT_` bits of `actions.inc`) and the one before (PrevAction:AnimAction1) |
| `fall_jump_rate` | player | the FallRate:JumpRate word |
| `hurt_timer`, `special_animation` | player | `g_PlayerHurtTimer`, `g_PlayerAnimation` |
| `standing_on` | both | what the body stands on (SpriteUnderneath): a slot, `player`, `self`, `none`, or `any` (not `none`); a list of them is `one_of` |
| `hostile` | entities | InteractFlags bit 7 |
| `invincible` | entities | CurrentHealth's high byte is `$FF` (the spiked balls and other hazards) |
| `health` | entities | CurrentHealth's high byte, in whole points (`{max: 99}` is the code's `< $6400`) |
| `parked` | entities | moved off the map: `x` (X `$7F`, Y not), `xy` (X/Y `$7F7F`), `true` (either), `false` (neither); the monster gates count an entity parked on X alone as alive |
| `gravity` | entities | FallRate bit 7 clear |
| `ground_type` | entities | GroundType's low six bits |
| `hitbox_z_end_low` | entities | HitBoxZEnd's low byte |
| `chest_opened` | entities | the bit of `g_ChestOpenFlags` its ChestIndex byte names (`CheckIfChestOpened`), read whether or not it is a chest |
| `not_solid` | entities | StateFlags bit 4: the spawn's `not_solid` (other sprites go through it) |
| `walk_backwards` | player | CombatFlags bit 1 |

**Actions** (`Then`, `do`), run in order, each seeing the writes before it:

| Action | Does |
|---|---|
| `sound: n` | queues sound command `n` (a sound effect or music, `trap #0`) |
| `set_flag: id`, `clear_flag: id` | sets or clears a flag |
| `set: {self / player / entity / entities / memory: {field: value}}` | writes `gravity`, `not_solid`, `walk_backwards` (`entity` takes `slot`, `entities` `slots`, written in order), or a declared value (a number, a cell or a reference: `{memory: {last_pos: entity(1).cell}}`) |
| `hide: [slots]` | hides each entity (`HideSprite`: hidden, and parked at `$7F7F`) |
| `if: test`, `then: [...]`, `else: [...]` | runs `then` if the test holds, else `else` |

**Numbers.** Any number may be decimal or hexadecimal. liblandstalker writes cells, Z, floors, masks, flags, items and sounds in hex, slots and sub-cells in decimal, flags, items and sounds with their names as comments (never read), keys in a fixed order and leaves as inline maps.

The engine reads the folder with the scripts, strictly (liblandstalker's `Conditions::AllFromYaml`): an unknown, repeated or missing key, a wrong type, an empty list, a value out of its field's range, `lo > hi`, a reference to an undeclared value or to a field its subject lacks, a write to a field that can't be written, a file the index lists that isn't there or whose `Index` isn't its own, a repeated `Name`, a script's `WaitForCondition` on an id without a file, and a flag or item past `state/state.yaml`'s are all refused, naming the file and the key. So is a Lua condition whose text doesn't compile (`script::CheckLuaCondition`), or any Lua condition when the archive's Lua didn't load. Anything refused leaves the archive without behaviours, as for the scripts.

The engine (`src/conditions/`, `src/BehaviourConditions.cpp`) compiles the files once, as the archive opens, and runs a condition each frame for each entity waiting on it, in the room's order, as `UpdateEntities` does: so an entity sees the flags, sounds and entity writes of those before it in the same frame. Met, the script goes on in the same frame; not met, the entity's frame ends. Its terms are read in the file's order (tests only read, so this changes no answer), and its actions' writes are undone with the rest of the frame's if the frame is undone (a loop the game would never leave). Memory values are kept in the game state's values that aren't saved, under `condition.<id>.<name>`: a `session` value until the game restarts, a `room` value until the next room loads; one not yet written reads as its `initial`. A slot past the room's entities reads as a cleared sprite slot (nothing hostile, parked or under it; logged once), and a write or hide to one changes nothing. What the engine doesn't keep yet, an entity's health (`health`, `invincible`), and, where the player's damage doesn't run (a session without a game state and the combat files), the player's `hurt_timer` and `special_animation` and a mask comparison on the player's `action` or `previous_action` that reads the damage bit (`$2000`), stops the waiting entity's script when the condition's answer hangs on it, the condition's writes undone, logged once with the condition's id, name and what it needs. A term that reads it is passed over in an `all` or an `any` (a list, a field map, a quantifier over entities or bodies): another term that decides (a false in an `all`, a true in an `any`) gives the answer, so a condition whose answer doesn't hang on it runs (`NoLiveEnemies` with no hostile entity left, or with every hostile one parked, is met). A case whose `when` hangs on it, or an `if`'s test, stops. Debug key 5 shows, for each entity waiting on a condition, the condition's terms as the room stands.

liblandstalker reads a release's conditions from its code by shape: `ProcessTriggerAction`, its exits `_met` and `_notMet` and `EB_WaitForCondition` must be the game's code, and each live table entry's handler must match, byte for byte apart from its values, exactly one of 90 templates (one per code shape of the game's 140 handlers, `ConditionTemplates.inc`, generated by `tools/gen_condition_templates.py`), every branch landing on the template's label or exit and every call on the routine the release has. The values then fill the template's condition. A handler that matches none stops the export, naming the id, its address and the first instruction that differs. A disassembly's handlers are matched the same way, by their text. Every release, and the disassembly, gives the same 140 files.

Writing them back into a ROM takes new values only, into the code they were read from (each changes only its own handler's bytes, and reads back as written); it refuses, saying why and what to do instead, a new or removed id, a Lua condition, another structure, a reference or other memory, a value the code can't hold (a slot past 14, a cell past 255, a range the code tests as a mask that doesn't fit it) and different values for two ids sharing a handler. Names aren't code: a new `Name` becomes the condition's `trigger_action` label (refused if another label holds it), and a change of names alone writes no code. Writing changed conditions into a disassembly isn't done yet: it is refused, saying so, before any file is written.

### combat.yaml

The combat values the game keeps in its code: the operands of the combat routines (`combat.asm`, `playerspecialanim.asm`, `GetEnemyStats`, `AddStatusEffect`, `FindFreeSpriteSlot`, `EB_Loot`, `GameOver`) and the charged swords' boosts (`damage.inc`'s `MAGIC_SWORD_BOOST` ... `GAIA_SWORD_BOOST`): liblandstalker's `SpriteData::GetCombatRulesYaml`, read by code shape from each release and from the disassembly (the six releases hold the same values). A map per section, every section and key required once and no other allowed; a value is a number or a list of a fixed length, each within what its operand holds (a byte, a word, a flag 0-$3FF or 0-$1FFF, a shift's count 1-8). Values marked `# read-only` are the code's structure (the decode's placement, and the masks and bit numbers: `hurt_flicker_mask`, `hit_effect_bits`, `blink_mask`, `poison_step_mask`, the status icon's `icon_period_mask`, `icon_frame_mask` and `curse_icon_frame_mask`, and `status.confusion`): liblandstalker refuses to write others. `status.poison_paralysis_ward_item` is the item that wards off both poison and paralysis (`AddStatusEffect`'s Mars Stone), `ailment_ward_item` the one for the others (the Moon Stone).

```yaml
enemy_stats:                # GetEnemyStats: how an EnemyStats entry decodes
  invincible_health: 0xff   #   the health byte that makes an enemy invincible
  defence_shift: 0x7        #   Defence = defence byte << shift
  attack_mask: 0x7f  # read-only
  attack_shift: 0x8  # read-only
player_damage:             # ProcessPlayerDamage, CalculateEnemyDamageOutput, _UpdateHurtTimer, PlayerTakeDamage
  spread: 0x60              #   the damage's spread: base + (base >> 8) * Random(spread)
  paralysis_clear_chance: [0x3, 0x2, 0x1]   # ParalysisClearChance: Random(chance) 0 clears it, by the roll's count
  hurt_timer_start: 0x1     #   g_PlayerHurtTimer after a hit
  hurt_no_rotate: 0x2       #   the timer's stages: IF_NO_ROTATE (the pose frozen) set at this,
  hurt_recover: 0x10        #     cleared (and RenderFlags' hit effect bits) at this,
  hurt_end: 0x40            #     the timer and IF_HURT cleared at this
  hurt_flicker_mask: 0x7  # read-only   (IF_NO_DRAW flips each frame past hurt_recover while RenderFlags & this is 0)
  hit_sound: 0x61           #   trap #0's word after a hit
  pose_away: 0x44           # PlayerTakeDamage: AnimationIndex facing away from the camera (NE; NW mirrored)
  pose_towards: 0x48        #   and facing it (SW; SE mirrored): multiples of 4 (the engine's pose is it / 4)
death: {sound: 0x65}        # PlayerDeath's sound
game_over: {sound: 0xfffd, wait: 0xb4}
player_attack: {max_health_shift: 0x2, minimum: 0x100, spread: 0x60}   # CalculatePlayerDamageOutput
sweep:                      # HandleAttack: the boxes, the z reach, the clink, the knockbacks, the hit sound
  box_side_a: [0x18, 0x10, 0x0, 0x0]   # the boxes {fwd, side1, side2, near}: HandleAttack picks one by the
  box_wide: [0x20, 0x10, 0x10, 0xfff8] #   action, but _CheckFullCharge loads the wide one for every swing:
  box_side_b: [0x18, 0x0, 0x10, 0x0]   #   only box_wide is used (the others are read and kept as data)
  z_reach: 0x1f             #   a sprite is reached while the player's Z + z_reach >= its Z (and Z < its ZEnd)
  clink_flag: 0x143         #   an invincible one: this flag set and this sound, each frame it's reached
  clink_sound: 0x52
  knockback: [0xd, 0xa, 0xc, 0xb]   # the knockback script (BehaviourLUTIndex) by the player's facing NW, NE, SW, SE
  ghost_graphic: 0x11       #   but for these graphics, these scripts
  ghost_behaviour: 0x268
  gola_graphic: 0x4
  gola_behaviour: 0x364
  hit_sound: 0x67           #   a hit that doesn't kill
charged:                    # The charged swords: the release frame, the boosts (by g_ChargedSword - 1), the projectile,
  boost: [0x1c0, 0x180, 0x200, 0x140]   # the quake, the hit effects
  # ...
  projectile_hitstun: 0x13e # (CB11) EB_ProjectileHitEnemies ($5A): the struck enemy's hitstun script
  projectile_hit_sound: 0x67   #   and its sound
enemy_death:                # ProcessDeadEnemies, MarkEnemyDead, _HandleEnemyDeath, SetSacredTreeCutFlag, FindTree
  duel_flag_byte: 0x5       #   the g_Flags byte whose bit 7 makes a death scripted (Fahl's duel): its sound,
  scripted_flag: 0x8        #     hostile cleared, this flag set
  tree_flag: 0x18           #   a "permanent" enemy (ItemDropProbability 1, gold 0: the Sacred Trees) is cut
  tree_graphic: 0x26        #     with this flag (its room's sacred_trees flag, counted by this graphic, as the
                            #     trees already cut are when the room loads: one value in both routines),
  respawn_health: 0x100     #     else stands again with this health
  sound: 0x66               #   the death's sound
  revive_type: 0x25         #   MarkEnemyDead: this SpriteType (Mummy 3) revives when Random(range) >= below,
  revive_range: 0x64        #     _MummyRevive's QueuedAction steps at these counts
  revive_below: 0x32
  revive_stages: [0x8, 0x10, 0x20, 0x28, 0x30, 0x38]
loot:                       # _dropCommon and EB_Loot: the item box and money bag, their drop, reach, sounds, timers
  item_box_graphic: 0x25    #   SpriteGraphic and Dialogue of a box, and of a bag
  item_box_dialogue: 0x60
  moneybag_graphic: 0x5a
  moneybag_dialogue: 0xa
  behaviour: 0x2d           #   the BehavParam word (BehavCmd $2D: EB_Loot)
  tall_height: 0x10         #   a dropper this tall or more drops from its top - drop_z, else from Z
  drop_z: 0xf
  drop_size: 0x8            #   the drop's RotationAndSize and Height
  drop_height: 0x10
  reach: 0x10               #   EB_Loot's box: the loot's centre +- reach
  item_sound: 0x69          #   the item's and the gold's sounds, an enemy's gold cap
  gold_sound: 0x6a
  gold_cap: 0xff
  blink: 0xf0               #   the timer (CurrentHealth, a frame): blinks from blink (IF_NO_DRAW when
  blink_mask: 0x3  # read-only   (t & mask) == 0), on odd counts from fast_blink, gone at expire
  fast_blink: 0x168
  expire: 0x1a4
faint:                      # LoadPlayerSpecialAnimation, OnFaint, EkeEkeRecover, _massanRescue
  animation: 0x44           #   AnimationIndex facing NE or NW (+4 facing SE or SW): a multiple of 4
  stages: [0x2, 0xf, 0x14, 0x19]   # the counts (after the addq) the four poses show at,
  frames: [0x4, 0x8, 0xc, 0x10]    #   and their AnimationFrame words (multiples of 4)
  end: 0x96                 #   the count the collapse ends at
  duel_flag: 0x2f           # Fahl's duel: its flag, the dialogue script actions at the last pose (CSA_0032)
  duel_collapse_action: 0x32   #   and at the end (CSA_0033), and the count the last pose sets
  duel_resume: 0x8c
  duel_end_action: 0x33
  rescue_test_room: 0x1aa   # the Massan rescue: in this room while this flag is clear
  rescue_done_flag: 0x4
  stall_flag: 0x1c8         # FLAG_EKEEKE_REVIVE_BLOCKED: the count held at end - 1 while set
  revive_item: 0x0          # the item the revive uses (the EkeEke), Sleep's count, the hurt timer after,
  revive_wait: 0x3c         #   and Friday's states: start, then, the spell, the one waited for (perch)
  revive_hurt_timer: 0x10   #   and the one written then (fly down)
  revive_friday: [0x1, 0x11, 0x41, 0x21, 0x31]
  rescue_room: 0x251        # the rescue's room (g_CurrentRoom and g_OriginalRoom), the cell (Player_X,
  rescue_x: 0x10            #   Player_Y: the subcell kept), the facing (RotationAndSize's DIR bits),
  rescue_y: 0xf             #   and Friday's states
  rescue_facing: 0x80
  rescue_friday: [0x21, 0x11]
spawn:
  slots: 0xf                # FindFreeSpriteSlot: how many sprite slots a spawn may take (its dbf count + 1; 1-15,
                            #   the sprite table holds no more)
  projectile_types: [0x87, 0xa6, 0xa8]   # (CB10) SpawnSmallProjectile's _projectileGraphics: the types of kinds 1-3
  projectile_z: 0x10        #   added to the caster's Z
  projectile_tiles: 0x64c0  #   the new sprite's TileSource
  projectile_behaviour: 0x21c   # its behaviour script (540: DisableGravity, ProjectileMove)
  projectile_speed: 0x4     #   its Speed
teleport:                   # (CB10) TeleportBesidePlayer (enemyteleport.asm)
  spread: 0x7               #   random(spread) + near cells from the player
  near: 0x3
  side_odds: 0x2            #   random(side_odds) not 0: the other side
  axis_odds: 0x2            #   random(axis_odds) not 0: along X, else Y
  fail_z: 0x100             #   a refused place's Z and HitBoxZEnd (hidden above the room)
  fail_z_end: 0x120
contact:                    # (CB10) ApplyContactDamage (spritebehaviours.asm)
  burn_types: [0x87, 0xa1, 0xac]   # the SpriteTypes whose touch also sets the player's RenderFlags bit
  burn_bit: 0x0             #   burn_bit (0-7: RF_HIT_MAGIC, the burn overlay)
  pass_type: 0xac           #   a type that passes through another of its type
  z_pass_type: 0xac         # (CB12B) CheckZMoveCollision: a hostile one of this type moving up or down
                            #   passes another of it (Gola's fireballs)
sword_effect:               # (CB10) LoadMagicSwordEffect (inventorymenu.asm)
  magic_item: 0x1           #   the items whose effect tiles are MagicSwordGfx and ThunderSwordGfx (any
  thunder_item: 0x3         #   other: IceSwordGfx)
  gfx_items: [0x1, 0x3, 0x4, 0x2]   # (CB11) LoadMagicSwordGfx: the swords whose tiles are MagicSwordGfx,
                            #   ThunderSwordGfx, GaiaSwordGfx, IceSwordGfx (any other but 0: CoinFallGfx)
  overlay_player_tiles: 0x24c4   # BuildVdpSpriteEntry's _chkHitOverlay: the overlay's tile words, the
  overlay_enemy_tiles: 0x478c    #   player's ($9880) and an enemy's ($F180), the odd VBlank's step,
  overlay_flicker_step: 0x18     #   its 4x4 piece at ScreenX - left, ScreenY - up and its 4x2 piece
  overlay_left: 0x10        #   at ScreenY - low_up
  overlay_up: 0x28
  overlay_low_up: 0x8
screen_shake:               # (CB12B) ScreenShake (screenshake.asm): the bosses' quake
  passes: 0x8               #   its passes (moveq #passes - 1,d7: 1-128)
  amplitude: 0x9            #   the first pass's nudge, in pixels (the planes' scroll)
  steps: 0x8                #   each pass's nudges, each two VBlanks: +amplitude, then back to 0
  decay: 0x1                #   the amplitude's drop after each pass (1-8)
quake:                      # (CB11) GaiaEffect, RunQuakeEffect, InitQuakeDebris, UpdateQuakeDebris
  sword: 0x4                #   the sword equipped while it runs (its tiles and colours), the rumble
  rumble_sound: 0x59
  debris_entries: 0x3f  # read-only   the sprite table entries from 16 it searches for a free one (Y 0)
  debris_max: 0x29          #   the pieces at most (the dbf count's cap + 1)
  rock_tile: 0xc78c         #   the pieces' tile words: from rock_tile by rock_step, rock_count of them,
  rock_step: 0x10           #     then back by rock_back
  rock_count: 0x3
  rock_back: 0x30
  y_range: 0xe0             #   a piece's start: Y Random(y_range) - y_above, X Random(x_range) + x_left
  y_above: 0x60
  x_range: 0x140
  x_left: 0x80
  wave_start: 0x1           #   the last piece's Y (the wave marker)
  shake: 0x4                #   QuakeScreenShake's d4 (the planes' scroll, + then - each frame)
  fall_tiles: [0xc78c, 0xc79c]   # UpdateQuakeDebris: the falls of these tiles' pieces, then any other's
  fall: [0x7, 0x5, 0x3]
  bottom: 0x138             #   a piece this low is recycled (Y recycle_y, X Random(..) + ..) until
  waves: 0x2                #     the marker has fallen waves times, then gone
  recycle_y: 0x88
  recycle_x_range: 0x140
  recycle_x_left: 0x80
  wave_end: 0xf8            #   the marker's Y that ends a wave, and its Y again
  wave_restart: 0x1
status:                    # AddStatusEffect, UpdatePlayerStatusEffects, the status icon, the confusion
  sound: 0x7a               #   AddStatusEffect's trap #0 word (SND_Poison)
  poison_hits: 0x8          #   g_PoisonHitsLeft as poison starts
  paralysis_time: 0x4b0     #   g_ParalysisTimer as paralysis starts (ticks)
  skip_anim_ctrl: 0x1       #   UpdatePlayerStatusEffects' first cmpi.b #imm,(Player_AnimCtrl).l: nothing runs while AnimCtrl is this
  poison_paralysis_ward_item: 0xd   # the Mars Stone
  ailment_ward_item: 0xe    #   the Moon Stone
  poison_step_mask: 0x7f  # read-only   (a hit when the step count before the step & this is 0)
  poison_damage: 0x100      #   RemoveHealth's
  poison_flash_colour: 0xeee   # g_Pal0Active's 16 colours as a hit lands
  healing_boots_item: 0x7   #   g_EquippedBoots that heal, and by how much each 256 walking steps
  healing_boots_health: 0x100
  icon_left: 0x10           # BuildVdpSpriteEntry's _chkStatusIcon: the icon's piece at ScreenX - left,
  icon_up: 0x40             #   ScreenY - up (subi.w)
  icon_period_mask: 0x7  # read-only   (LoadStatusGfx: a frame loaded when the count before & this is 0)
  icon_frame_mask: 0x18  # read-only   (the frame: (count after & mask) >> 3; 4 frames)
  curse_icon_frame_mask: 0x8  # read-only   (the curse's 2)
  confusion: [0x0, 0x2, 0x1, 0x0, 0x8, 0xa, 0x9, 0x0, 0x4, 0x6, 0x5, 0x0, 0x0, 0x0, 0x0, 0x0]  # read-only
controller_read:           # ProjectAllSprites' d6, which each frame's controller read adds into g_RNG
  d6_start: 0x80  # read-only   (move.w #SPRITE_SIZE,d6: as slot 1 is projected)
  d6_step: 0x80  # read-only   (addi.w: each slot projected after it)
  slots: 0xf  # read-only   (moveq #14,d7 + 1: the slots it looks at, up to the table's end)
```

`status.confusion` is HandleDirectionalControl's confused half (its 16 `bra.w` entries after the 16 normal ones, which HandleDirectionalInput picks with `(g_PlayerStatus & 2) << 3`), as the directions each entry's handler walks: entry N's value is the pad's direction bits (UP 1, DOWN 2, LEFT 4, RIGHT 8) of the first normal entry that branches to the same handler, 0 for `_noMove`. liblandstalker reads it from the branches' targets in the ROM, or from their labels in the disassembly (the last entry's `bra.w *+4` lands on `_noMove`'s `rts`), and refuses a confused entry whose target no normal entry has; a list of another length, or a value past 15, is refused as any value. The engine's walk, confused, takes the table's directions for the pad's (combat::ConfuseDirections), not while buttons are played.

`controller_read` is the register the controller reads leave in the random numbers. ReadControllerInput (`systemutil.asm`, from UpdateControllerInputs at ProcessControlScript's live read, `gameloop.asm`:96) adds d6 to `g_RNG` three times, the pad's raw bytes (active low) in its low byte: pad 1's, its `not.b` then `neg.b`, pad 2's. UpdateControllerInputs saves and restores d6, so its high byte is what the code before left: ProjectAllSprites (LoadSprites at :46 of the frame before), `d6_start + d6_step` for each slot from 1 projected before the table's end (an X byte with bit 7 set), at most `slots`. So each frame that reads the pad adds `$300 H + raw1 + ((raw1 + 1) & $FF) + raw2`, H = `(d6_start + d6_step * min(n, slots)) >> 8` for the n entities of the room (`(n + 1) >> 1` in the game's), raw2 `$FF` (the engine holds no second pad). A frame that plays the playback's buttons reads nothing (the frame a sequence ends reads the pad, with the last frame's H), nor does one under `_liveInput`'s lock (`g_PlayerAnimation` set: the collapse); a paralysed player's read adds as any (START alone is kept of it). The engine adds it in `RoomSession` after the player's read (`ControllerEntropy`, made from this section). A room of more than `slots` entities (the engine places them all) has the loop's bound's H: the game's code looks at no more. Not modelled, the engine taking H from the room's count on these frames too (documented in `src/ControllerEntropy.h`): the frame after a room change, whose d6 the fade-in leaves (FadeInFromDarkness' `dbf`: `$FFFF`, H `$FF`, for a door, a pit, an elevator, a ladder or a warp pad; a tree or Nole warp's visual effect's unknown); the frames after a floor handler or a menu that sets d6; and the menus', dialogue's and special animations' own reads. The dialogue's are the text's frozen frames that read the pad (`TextPrinter::LastPad`'s: the input waits, the pauses A, B or C cut short, the Yes/No prompt's polls), in talk, shops, signs and cutscene dialogue alike: each adds to `g_RNG` in the game and nothing in the engine, a known gap.

The engine reads it when it opens the archive, with the entities (`AssetSource::GetCombatRules`): an archive without it, or with a value missing, given twice or past its operand, has no entities, `AssetSource::GetEntitiesError` naming the file. The engine decodes the enemies' stats by `enemy_stats` (`EntitySpawnRules::enemy_stats`); the player's damage at :42 (`combat::ProcessPlayerDamage`, CB3) runs by `player_damage` and `death`, with `input_playback.yaml`'s `uses.recoil` (DamageRecoilCmd, by the facing after the hit) and `uses.death`, and `physics.yaml`'s `floors.damage` (the damage floors' hits at :24); the collapse after a death (`combat::LoadPlayerSpecialAnimation`, GameLoop's :45, CB4) and what ends it run by `faint` and `game_over`, with `input_playback.yaml`'s `uses.rescue_lock`, `entities/friday.yaml` (the revive's and the rescue's Friday) and `items/item_use.yaml`'s `ekeeke_heal` helper (the revive's heal, EkeEkeHealthRecover); the rest is for combat to come. What the engine can't run is refused as the session starts (`combat::MakePlayerDamageRules`: a pose word not a multiple of 4, a sound past a byte, `hurt_timer_start` 0, a sequence the playback table hasn't), and then nothing hurts the player (logged); so is a `faint` it can't run (`combat::MakeFaintRules`: a pose word not a multiple of 4, `rescue_facing` with bits below the DIR bits, a `game_over.sound` whose high byte isn't 0 or `$FF`, a `rescue_lock` past the table), and then a death leaves the player collapsed at PlayerDeath's count, logged.

What the end runs, in the game's order: Fahl's duel (CB13: its dialogue script actions, cutscenes 50 and 51, from the collapse: CSA_0032 at the last pose, which returns at once with health 0, the count then set on to `duel_resume`; CSA_0033 at the end, its `self` the stale a5, the sprite list's end (no entity: its `talkable` write lands nowhere), the frame going on at :46 once its dialogue is over; an abandon from there, which the game's stack can't take, is logged once as the game's crash; a cutscene the archive's engine refuses is logged once, the count going on as the code leaves it); the rescue (FadeOutToDarkness, the room `rescue_room` loaded with the player at its cell, hidden, facing `rescue_facing`, Friday perched, the lock `uses.rescue_lock`, FadeInFromDarkness; then CSA_001D, which the room's entity script starts, releases the lock as in the game); the stall (each frame, the pose kept); the revive (one EkeEke used, Friday's flight, `revive_wait` + 1 frames, the spell, a frame at a time until she perches, the idle pose, the heal, the hurt timer `revive_hurt_timer`: its flicker from there); or game over (`game_over.sound`'s low byte as a sound command, FadeToBlack's 7 steps of 2 frames, `wait` + 1 frames of black; then, there being no save system yet, the engine starts a new game, logged). The game stops for the revive, the rescue and game over: no frame hook, no entity, no input runs meanwhile. faint_oracle_test runs each release's own code against the engine's. liblandstalker writes changed values back into the ROM's code, or into the disassembly's lines that hold them (the rest of each file byte for byte; `damage.inc` too); `pose_away` and `pose_towards` both of PlayerTakeDamage's sites each.

The status effects (CB5) run by `status`, with `death` for a poison death: AddStatusEffect (`combat::AddStatusEffect`, from Lua's `game.inflict`, the item use modules' `inflict`, the debug key P); GameLoop's :48 UpdatePlayerStatusEffects (`combat::UpdatePlayerStatusEffects`, RoomSession after :47's tiles and before :49's lava): a walking tick (Player_Action's low nibble set, g_PlayerSpeed's low byte not 1) counts the poison's steps unless NOHEAL is set, a hit each `poison_step_mask` + 1 steps (RemoveHealth; at no health PlayerDeath, nothing after it that tick: `player_death` cause 3), else the flash (the room's palette line all `poison_flash_colour`, its DMA landing after :49's lava writes, so the whole line; GameLoop's :58 RestorePalette0, after the frame's Sleep, puts it back while g_Pal0Active's colour 0 isn't 0 and waits for a VBlank of its own, FlushDMACopyQueue's: a frame with no game code, in which `g_RNG`, the frame count, Friday and the music move on, so every flash costs the game a frame; the engine runs it as a tick of its own, `RoomSession`'s PALETTE0 step, and status_oracle_test runs each release's GameLoop tail and RestorePalette0) and a hit fewer, the poison cleared at 0; the paralysis' timer every tick, cleared at 0; the Healing Boots' count on walking ticks without NOHEAL, AddHealth (capped at the maximum) as it wraps. Paralysed, the pad holds START alone (ProcessControlScript's `_liveInput`, `combat::LiveInput`), from the tick it's set up to the tick the timer runs out. The status icon: BuildVdpSpriteEntry's `_chkStatusIcon` steps `g_StatusAnimCounter` (LoadStatusGfx) each time the player's entry is built with an ailment the icon shows (status & $0F): each frame's :46 the player is listed for (not IF_NO_DRAW, or RF_LAYOUT_DIRTY), twice as a room loads (InitRoomSpriteGfx, then LoadSprites; InitPlayerForRoom clears the count and the poison's steps first) and as the menu closes, once as the revive ends; a frame is loaded into VRAM $A280 on the period (curse first, then paralysis, confusion, poison), and the piece drawn in front of the player's, at `icon_left` / `icon_up` from their anchor, while they're drawn (the tiles at $A280 stay as they were between loads: the engine draws the last frame loaded, none before one is). The game's other LoadSprites calls step it as well: the talk turn's and each chest lid step's (playeractions.asm's, `PlayerActions`' `load_sprites`), EB_RotatePlayer's (the behaviours' `Session::load_sprites`) and a cutscene's redraw (the dialogue actions'). While Player_AnimCtrl is `skip_anim_ctrl` (1: the player in another form, its AC_FRAME_DIRTY just cleared by :46's LoadSprites) :48 does nothing: no poison, no paralysis timer, no Healing Boots; the icon still shows. The session runs none of it without the status rules (`combat::MakeStatusRules`, which refuses a `sound` past a byte and a frame mask with bits below 3: logged once when an ailment is set) or the damage rules. status_oracle_test runs each release's own AddStatusEffect, UpdatePlayerStatusEffects, LoadStatusGfx, `_liveInput` and the dispatch against the engine's. The Death Statue runs (CB5b): its roll under 8 inflicts the roll & 3 (the curse included, which the church's books cure: `RemoveStatus` by the special record's mask, then `CurePaletteEffect`).

Enemy damage (CB7) runs by `player_attack`, `sweep`, `charged`, `enemy_death` and `loot`, with `player_actions.yaml`'s `thrown.hit_knockback` and `hit_sound` and its `loot` (`found`, or the German release's `found_article`): `combat::MakeEnemyDamageRules`, which refuses a sound past a byte (then no enemy takes damage, logged once). GameLoop's :33 HandleAttack, after :33's ClearSpriteActions, and :34 ProcessDeadEnemies run in `RoomSession` (`combat::HandleAttack`, `combat::ProcessDeadEnemies`); EB_ThrownObject's `_toHitEnemy` runs where the carried object is blocked by a hostile (`combat::ThrownObjectHit`), and BehavCmd $2D (EB_Loot) is the behaviour command `Loot` (`combat::EbLoot`). They keep the game's registers where the game's results depend on them: HandleAttack's box (d1-d4) and d6, which a hit or a kill leaves raised by `z_reach` (only a miss puts it back), so a second enemy behind the first is reached a frame later; d1 and d2, which LoadSpriteBehaviour leaves as the script's offset and length; and ProcessDeadEnemies' d7, which Random, the item box scan and SetSacredTreeCutFlag leave changed, so a death can end the loop early or run it past the table's live slots. A hit (health > damage) starts the hitstun (IF_HURT, AIState 0, a charged sword's hit effect bit in RenderFlags) and the knockback script (`sweep.knockback` by the player's facing, or the object's for a thrown one: `hit_knockback` + its facing); a kill marks the enemy dead (CF_DIED; Mummy 3's revive roll) and :34 runs its death: Fahl's duel (`duel_flag_byte`), a Sacred Tree (`tree_flag`: the room's `sacred_trees` flag by the count of `tree_graphic` sprites before it, then hidden; without it the tree stands again), else `sound`, the drop roll (`spawn_rules.yaml`'s `item_drop_chances`: none when 0) and the loot: the body becomes an item box (when no other is in the table and `GetRemainingItemAllowedCount` allows the item) or a money bag (none without gold), re-posed as the game's `_dropCommon` leaves it (`RoomEntities::BecomeLoot`), its health the timer. EB_Loot gives the gold or the item to the first of the player and the hostiles in reach: the player's gold (AddGold), the player's item (GetItem, then the Found text, as the chests' `GainItem`: `PlayerActions`' text sequence), an enemy's gold (capped at `gold_cap`), an enemy's item taken away. The rules are the same in every release but for the German release's article. Mummy 3's revive runs its B routine only for a routine without a Lua body. Until an enemy's routine is ported (CB8-CB12), an EnemyTable type stands, and hurt runs its knockback script, whose RunSpecialAI (`$2B`) clears IF_HURT (the interim, design Q7); a hostile type outside EnemyTable (Lord Arthur, Golem Statue 2) isn't given it: its `$2B` dispatches itself again (the game's stack overflows; the engine stops its script, a fault) and, its IF_HURT never cleared, it is immune from then on. With enemy damage the conditions' HEALTH and INVINCIBLE fields answer (an entity's CurrentHealth high byte, and whether it is `enemy_stats.invincible_health`): NoLiveEnemies (2), 98, 67, 68, 107, 110, 125, 127, 135 and 137. enemy_damage_oracle_test runs each release's own HandleAttack, ProcessDeadEnemies, `_toHitEnemy` and EB_Loot against the engine's on generated tables.

The casters' spawns and teleports (CB10) run by `spawn`, `teleport`, `contact` and `sword_effect`, with the `ProjectilePalette1_<n>` palettes ([Sprite palettes](#sprite-palettes)): `combat::MakeSpawnRules`; an archive whose values can't be read has no spawns or teleports (logged; a caster's call then fails and it stands). SpawnSmallProjectile (`e:spawn_projectile`) takes the first of `spawn.slots` slots after the player that is free (FindFreeSpriteSlot: past the room's list's end, or a despawned sprite: X:Y `$7F7F` with SF_HIDDEN); with none, nothing is spawned (the caster's cast ends). The engine places a room's entities without the game's 15-entity cap, but a spawn looks at no more slots than the game's: a room already holding `slots` sprites refuses it. The new sprite gets the kind's type from `projectile_types`, InitSpawnedSprite's graphic, dimensions and box (the type's, from `entities.yaml` and the sprites), and is the room's from then on; one past the list's end runs that frame in UpdateEntities, after its caster. TeleportBesidePlayer (`e:teleport_beside_player`) runs by `teleport`, its place validated as ValidateSpritePosition does. ApplyContactDamage's touch by one of `burn_types` sets the player's RenderFlags bit `burn_bit`: while the hurt timer runs and the bit is set, the player is drawn as the burn (the `$9880` tiles a caster's `ai.load_sword_effect` loaded: MagicSwordGfx, ThunderSwordGfx or IceSwordGfx by `sword_effect`, two frames alternating each frame, in the burn's colours, `ProjectilePalette1_<n>`'s pair in line 1's 13-14) instead of their sprite; the hurt timer's stage `$10` clears the bits (`RenderFlags & 7`), and from then the hurt flicker shows. A `pass_type` sprite touching another of its type passes through it. The fireball's flight is its script's (`$21C`: DisableGravity, then `$63` ProjectileMove): the behaviour commands `$63` ProjectileMove (n ticks ahead along the facing; blocked by a wall or a sprite of another type it is despawned, X `$7F`), `$65`/`$66` the diagonal flights (each tick a second step with the facing turned a quarter right or left, then turned back; `$66`'s despawn, as the game's, falls into `$65`'s, which turns it back once more) and `$67` the level flight (MoveSpriteDownToFloor each tick, despawned on landing) run as the game's (`spritebehaviours.asm` 2102-2232). ai_routine_oracle_test runs each release's own Spectre, Reaper, Ninja2/3 and SmallFireball routines (their calls of SpawnSmallProjectile, TeleportBesidePlayer, LoadProjectilePalette and LoadMagicSwordEffect included) against the engine's; scenarios S-CB10-1 to -3 run a Reaper's and a Spectre's whole cast against the 68000 model.

The charged swords' releases and the hit overlays (CB11) run by `charged`, `sword_effect` and `quake`: `combat::MakeEnemyDamageRules`, `combat::MakeSpawnRules`, `combat::MakeQuakeRules` (which refuses a rumble past a byte: then a quake marks and strikes but runs no GaiaEffect, logged once). HandleAttack's `bclr #0,(g_GaiaAttackQueued).l` (the Statue of Gaia's `queue_gaia_attack`) runs `_GaiaStatueQuake` (`statue_sword` as g_ChargedSword); a swing's frame `release_frame` with ACT_ATTACK3 and the `projectile_sword` charged runs `_SpawnChargeProjectile` (when HostileEnemiesPresent: the first free slot, as SpawnSmallProjectile's, two cells ahead at Z + `projectile_z` with the player's SubX:SubY, `projectile_d2`'s type, `projectile_tiles`, `projectile_behaviour` 316 and `projectile_speed`; its first step that frame), with the `quake_sword` charged `_ScreenQuakeAttack`. The projectile's `$5A` (EB_ProjectileHitEnemies) hides it at a wall or a sprite; a hostile, not hurt, not invincible sprite it meets takes the damage with g_ChargedSword as it is then (a new swing's: unboosted after an uncharged one), the hitstun, `projectile_hitstun` and `projectile_hit_sound`, or dies. The quake marks every hostile, not hurt, not permanent sprite; one in the game's window (the last frame's ProjectSpriteToScreen: ScreenX:ScreenY not 0, `RoomSession::IsInGameWindow` from the player's anchor, whatever the view's size) and not invincible takes the damage, the hitstun and `quake_knockback` (no sound), or dies; with one marked, or in `quake_room` (the lava cave), GaiaEffect runs as a set piece of the game's VBlank waits (`RoomSession`'s QUAKE step: nothing else runs, the frame's rest after it): `sword` equipped (LoadMagicSwordGfx: a wait, its tiles, a wait), the colours, `rumble_sound`, RunQuakeEffect's debris in the sprite table's free entries (after those the last LoadSprites filled: each listed, shown sprite's frame's pieces, `frame_pieces`; two for a hit overlay; one for the status icon) and a frame each of the shake and UpdateQuakeDebris' fall until every piece is gone; then the sword back (its waits) and the colours. The hit overlays: an enemy with IF_HURT and a hit effect bit (RenderFlags & 7) is drawn as two pieces of the `$F180` tiles (LoadMagicSwordGfx's by `gfx_items` as the sword is equipped or the quake runs, a cutscene's `sword_effect_tiles`, a caster's `ai.load_sword_effect`), alternating each VBlank, in line 2 (the player's colours); the player's burn as CB10's (`$9880`). enemy_damage_oracle_test runs each release's own `_ScreenQuakeAttack` (in HandleAttack, the Statue of Gaia's queue and the off-window sprites included; GaiaEffect's call checked) and RunQuakeEffect (every count of taken entries; each frame's table, scroll and g_RNG) against the engine's; scenarios S-CB11-1 to -9 run the projectile, the quakes (a sprite outside the window, room 179 in the game's view and a wide one, the Statue of Gaia in the lava cave and elsewhere) and cutscenes 227 and 339.

The bosses' set pieces (CB12B) run by `screen_shake` and `spawn`, with `ProjectilePalette2` ([Sprite palettes](#sprite-palettes)): `combat::MakeSpawnRules`. ScreenShake (`ai.screen_shake`) is `passes` x `steps` x 2 VBlanks (128 in every release), each pass's nudges `amplitude` less `decay` a pass, alternating with 0; the game runs them inside the enemy's AI, waiting on each VBlank, so the engine shows them as frozen frames after the AI's tick (`RoomSession`'s `Pause::SHAKE`: the pad unread, nobody moving, the frame counter, `g_RNG`'s VBlank steps and the music going on; the steps' `g_RNG` taken in the tick), then runs the rest of that frame. The planes' offset is the view's (`RoomSession::GetPlaneShake`). An AI's tile swap (`ai.tile_swap`) is shown with the shake's first frame (its flushes run the DMA queue), the rest of the frame's with the frame. The stun the Warriors and Gola give a player on the floor (`e:play_input(8)`) is the controller playback's sequence 8 (`input_playback.yaml`). Gola's flame breath writes CRAM line 0's colours 0 and 15 (`ai.write_cram`: CRAM alone, the room's palette in RAM keeping its own) and LoadPal3Low (`ai.load_pal3_low`). ai_routine_oracle_test runs each release's own Ifrit, Gola, Nole and StoneWarrior routines (their ScreenShake, PlaybackInput, DoTileSwap, CRAM writes and sprite spawns intercepted) against the engine's; scenarios S-CB12B-1 to -13 run the fights (those the model can follow, to ScreenShake, against the 68000 model).

One read the engine doesn't follow: ProcessPlayerDamage's paralysis roll reads `paralysis_clear_chance` at `g_ParalysisCheckCount`, a byte that grows by 2 with each hit taken while paralysed and is reset only as a paralysis starts (`_initParalysis`), with no bound. Past the table's three words (a fourth hit in one paralysis; or the count past $7F, a negative offset) the game reads its own code's words as the chance (from the routine's next instruction on, one of them a `bsr` displacement that differs between releases: there the paralysis clears with odd odds, and always on the 14th roll, whose word is `hurt_timer_start`'s operand, 1). Those are code bytes, which the disassembly's text doesn't hold as values (the asm archive couldn't have them as the ROM's does), so the engine draws the roll's number (the seed moves on as the game's), clears nothing, and logs it once (`RoomSession`). player_damage_oracle_test counts where the game's own run would have cleared it. The stock game never gets there: the table's third chance is 1, and `Random(1)` is always 0, so the third roll of a paralysis always clears it; and a paralysis that starts through `AddStatusEffect`'s d0 2 resets the count. Only a paralysis set otherwise (`AddStatusEffect` with d0 10, 18, ...: its `bset` is modulo 8, but only d0 2 starts the paralysis' counts) or a table whose last chance is above 1 reaches past it.

### friday.yaml

Friday's overlay animation (`fridayanimation.asm`, `UpdateFridayAnimation`, which `WaitUntilVBlank` runs at the start of every frame's wait): the values its code keeps, and the 15 flight paths (`FridayAnimation1` ... `15`, `fridayanimationdata.asm`). liblandstalker's `SpriteData::GetFridayRulesYaml`, read by code shape from each release and from the disassembly (the six releases hold the same values). A map per section, every section and key required once and no other allowed, each value within what its operand holds; `# read-only` values are the code's structure, which liblandstalker refuses to change. The US release's:

```yaml
sprite:                    # the sprite table's slot she takes ($FF0588): its size and tile words,
  size: 0xa08              #   and the wing frames' load (LoadSpriteTilesQueued: the graphic, its
  tile: 0xc7f0             #   VRAM, the tiles a frame)
  graphic: 0x63
  vram: 0x7f0
  frame_tiles: 0x4
fly_up: {y: 0xc8, x: 0x118, speed: 0x2}   # the start, and the rise a frame (1-8: subq)
sway:                      # CalcFridaySway / ApplyFridaySway: the count's step a frame (1-8), the
  step: 0x4                #   X she sways about, the count ending the flight (a byte), and the
  centre: 0x118            #   sway by (count >> 2) (folded at 8): table the 8 bytes the code's
  end: 0x40                #   FridaySwayTable holds, past_end the 56 code bytes after it that
  table: [-3, -7, -10, -12, -13, -14, -15, -16]   # counts past 7 read (a byte each, signed)
  past_end: [12, 0, 0, 17, ...]  # read-only
hover: {speed: 0x1, x: 0x118}     # the bob a frame (1-8), and the X she hovers about
shake: {step: 0x1}                # the jolt a frame (1-8)
perch: {y: 0xa6, x: 0x115}        # where she perches
fly_down: {speed: 0x2}            # the fall a frame (1-8)
spell:                     # the spell: its frames' tiles, the frame at each count (a byte), the
  tiles: 0x8               #   sound with the third (trap #0's word), the count that perches her,
  second_at: 0xa           #   and the flash's colour and the two CRAM entries it writes (the VDP's
  second_frame: 0x4        #   control longs)
  third_at: 0x1e
  third_frame: 0x8
  sound: 0x76
  end: 0x3c
  flash_colour: 0xeee
  flash_cram: [0xc0000000, 0xc01e0000]
path: {flap_step: 0x4}     # the count's step a frame on a path (1-8: the wing frame is its bits 2-3)
paths:                     # FridayAnimation1 ... 15: the start's Y and X, then each move's steps
  - start: {y: 168, x: 448}   #   (0-32767: the frames to it, less one) and its X and Y, in decimal
    moves:
      - {steps: 5, x: 416, y: 176}
      # ...
  # ... (15 paths)
```

The states are fridayanim.inc's (`g_FridayAnimation1`, `$FF114B`): 0 off, 1 fly up, $11 hover, $21 perch, $22 flap in place, $23-$24 frozen, $25 shake, $31 fly down, $41 the spell, $51 + 2(N - 1) path N; anything past the last path is off. The game's code sets her state and the next one (`g_FridayAnimation2`); the engine runs the animation at each frame's end, as the game does in its frame's wait, also while the screen is held for text, but not while it is blanked (after a fade out's last frame, and as the menu's close reloads the room: `g_VDPReg10_HIntLine` `$8A18`) nor while the menu's window shows (`$921C`).

The engine reads it when it opens the archive (`AssetSource::GetFridayRules`): an archive without it, or with a value missing, unknown, given twice or past its operand, or without its 15 paths, has no Friday (`GetFridayError` names the file); the rest still runs. The spell's `flash_cram` writes reach the screen as the VDP's CRAM writes do (`RoomSession::ApplyFridayCram`): palette line 0's entries (colour 0 the backdrop, 15 the room's black), shown until the line is next uploaded (a fade, the poison's flash, `RestorePalette0`, which doesn't see them: g_Pal0Active is left), and drawn a frame ahead of the step that writes them (`RoomSession::GetShownPalette`: the game writes CRAM at the start of each frame's wait, at the top of the field that shows the previous frame's tiles, while the spell's callers only wait); a control long that isn't a CRAM write (CD 000011), or one to another line, is logged once and not shown. liblandstalker writes changed values back into the ROM's code, or into the disassembly's lines that hold them (`fridayanimation.asm`, the rest of the file byte for byte), and the paths into the ROM's path tables (laid out anew) or `fridayanimationdata.asm` and its `.bin` files.

### player_actions.yaml

The values the player's action button code keeps (`ProcessActionButton`, `_interactScanInit`, `CheckPickUpEntity`, `CheckTalk` (its wall signs too), `CheckOpenChest`, `SwordSwing`, `_swingAdvance` and `_swordWallCheck` in `playeractions.asm`; `OpenChest`, `openchest.asm`; the chests' refill in `LookupSpriteGfxIndex`, `loadroomsprites.asm`; `ClearTextboxTiles`, `textbox.asm`; `IncrementSwordCharge`, `playerstats.asm`; `PlayerAttack`, `playeranim.asm`; the carry, `_carryUpdate` and its put-down and throw in `playeractions.asm`, `HandleJump`'s carry test in `playerjump.asm`, `UpdateCarriedSpritePos`, `ThrowSpeedTable`, `EB_ThrownObject`, `EB_PutDownObject`, `EB_Item` and `EB_SpecialAnimation` in `spritebehaviours.asm`; `GainItem`, `shops/shopactions.asm`): liblandstalker's `SpriteData::GetPlayerActionRulesYaml`, read by code shape from each release and from the disassembly. A map per section, every section and key required once and no other allowed, a value a number, `true`/`false` or a list of a fixed length, each within what its operand holds; `# read-only` values are the code's structure, which liblandstalker refuses to change. The US release's:

```yaml
probe:                     # _interactScanInit and the scan loops
  steps: [0xffff, 0x1, 0x1, 0xffff]   # _InteractOffsets' step by facing (NE, SE, SW, NW), a word
  inset: 0x3               # the lateral overlap's inset (addq/subq: 1-8)
  reach: 0x2  # read-only  # positions the pick-up and chest probes compare
  talk_reach: 0x4  # read-only
talk:
  counter_floor: 0xe       # FLOOR_COUNTER: the floor type the talk probe crosses, a cell at a time
  pose_ne_nw: 0x0  # read-only   # the talker's AnimationIndex for its new facing (_setNpcTalkPose)
  pose_se_sw: 0x4
chest:
  graphic: 0x24            # SpriteB_Chest: what the probe takes for a chest
  opened: 0xff             # the contents OpenChest leaves
  empty: 0x3f
  life_stock: 0x3e         # a chest's Life Stock: no full test, its own gains (no sold flag)
  max_health_gain: 0x100
  health_gain: 0x100
  gold_first: 0x3a         # contents from here on are gold: gold_amounts by contents - gold_first
  gold_amounts: [0x5, 0x14, 0x32, 0xc8]
  full_count: 0x9          # an item held exactly this many times doesn't fit
  jingle: 0x5              # SND_MusicChestOpen (trap #0's word)
  never_marked_room: 0x188 # OpenChest marks nothing opened in this room (ROOM_LABRYNTH_CHURCH)
  refill_room: 0x291       # this room's opened chests close again as it loads (ROOM_CRYPT_6_LARSON_E)
chest_strings: {found: 0x11, full: 0x12, empty: 0x14, gold: 0x15}
  # The German release instead: found_article: 0x0 (read-only), full_article: 0x1 (GetItemFoundString's
  # index, the string chosen by the item's article)
chest_lid:                 # the lid's AnimationFrame / 4 and Sleep, Height and HitBoxZEnd's moves
  open: [0x1, 0x2]
  opened: 0x3
  empty: [0x4, 0x3]
  close: [0x1, 0x0]
  step_wait: 0x4           # Sleep(4): 5 frames a step
  open_height: 0x18
  open_raise: 0x8
  empty_height: 0x18
  empty_raise: 0x8
  close_height: 0x10
  close_lower: 0x8
text:
  waits_for_block_copies: true  # read-only: ClearTextboxTiles' wait (false in the Japanese release and the beta)
signs:                     # CheckTalk's wall signs: two banks of floor types (Player_GroundType & $3F)
  first: [0x11, 0x1e]      # each bank's first type (cmpi.b / bcs) and last (cmpi.b / bls)
  split: [0x15, 0x22]      # below it read facing NE (andi.b #$C0 / bne), from it on facing `facing`
  last: [0x18, 0x25]
  base: [0x1, 0x22]        # the slot: (type - base) & slot_mask (subq.b / subi.b), the second bank's + offset
  slot_mask: 0x3
  offset: 0x4              # addq.b: 1-8
  facing: 0xc0
sword:                     # SwordSwing, _swingAdvance, _swordWallCheck, ProcessActionButton's cost
  start: 0x1               # g_SwordSwingFrame at the press
  attack2: 0x5             # from these frames ACT_ATTACK2, 3, 4 (the wall check from attack2 on)
  attack3: 0xa
  attack4: 0xf
  end: 0x14                # the swing over
  wall_reach: 0x10         # the wall check's box grown forward and to one side (six sites, one value)
  swing_sound: 0x51        # SND_SwordSwing (trap #0's word)
  clink_sound: 0x52        # SND_SwordHit
  cost: 0x6400             # DecreaseSwordCharge at the press, unless the Golden Statue's timer runs
  prime_at: 0x3200         # g_ChargedSword: from this meter on, the sword if one of primes, else prime_default
  primes: [0x1, 0x4, 0x3]  # ITM_MAGICSWORD, ITM_GAIASWORD, ITM_THUNDERSWORD
  prime_default: 0x2       # ITM_ICESWORD
sword_charge:              # IncrementSwordCharge's rate a frame (the full value is state.yaml's sword_charge_full)
  statue_rate: 0xa00       # while g_GoldenStatueTimer runs (counted down)
  rings: [0x10, 0xf]       # ITM_VENUSSTONE, ITM_SATURNSTONE
  ring_rates: [0x60, 0x40]
  base_rate: 0x20
sword_pose:                # PlayerAttack: AnimationIndex / 4 and AnimationFrame / 4
  away: 0xe                # facing NE (NW mirrored)
  towards: 0xf             # facing SW (SE mirrored)
  frames: [0x1, 0x2, 0x3]  # ACT_ATTACK2, 3, 4's frames (ACT_ATTACK1's is 0: clr.w)
carry:                     # CheckPickUpEntity's grab and _carryUpdate: g_CarryPhase, counted up a frame
  start: 0x1               # the phase at the press
  grab: 0x2                # SF_GRABBED; the crouch pose ($40)
  lift: 0x8                # the object lift_height above the player's feet, gravity off; pose $80
  lift_height: 0x18
  carried: 0x10            # SF_CARRIED (on the head: UpdateCarriedSpritePos); pose $C0
  hold: 0x18               # A/C from here: put down (on the ground) or arm a throw (in the air)
  held: 0x17               # the phase stays here while held (HandleJump starts no jump below it)
  release: 0x1e            # the throw lets go: the word armed, the head down, throw_sound
  end: 0x26                # the put-down or throw over
  grab_sound: 0x5d
  drop_sound: 0x63         # the put-down's, unless silent_flag is set
  throw_sound: 0x56
  silent_flag: 0x13b
  put_down_step: 0x10      # the put-down: this far forward, put_down_raise up, then validated
  put_down_raise: 0x1
  delay: 0xff              # the put-down's word param on a moving platform (EB_PutDownObject waits)
  checks_headroom: true  # read-only   # FIX_COLL_2: the throw raises the object throw_raise and validates
  throw_raise: 0x20        # (both absent from, and false in, the Japanese release and the beta)
  keeps_facing_graphic: 0x61   # UpdateCarriedSpritePos turns every carried sprite with the player but this graphic
carry_commands:            # the behaviour words the carry writes and EB_ThrownObject/EB_PutDownObject restore
  thrown: 0x10  # read-only
  put_down: 0x16  # read-only
  item: 0x2e  # read-only
  thrown_item: 0x2f  # read-only
  put_down_item: 0x32  # read-only
  special_animation: 0x55  # read-only
thrown:                    # EB_ThrownObject, by its param (counted up a frame)
  speeds: [0x8, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x1, 0x1, 0x1, 0x1, 0x1, 0x8, 0x8, 0x8, 0x8, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x4, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x2, 0x1, 0x1, 0x1, 0x1]
  aimed: 0x17              # an aimed throw ($17xx: a direction held) starts its param here
  ride: 0x3                # it moves with the jumping player while param < ride, or aimed <= param < aimed_ride_end
  aimed_ride_end: 0x1a
  drop_settle: 0x9         # not in the air the frame before: settles from drop_settle (dropped) or aimed_settle
  drop_end: 0x17           # settled anyway at drop_end (dropped) or from aimed_end
  aimed_settle: 0x20
  aimed_end: 0x39
  block_sound: 0x4b        # blocked: this sound; break_graphic breaks (special_animation), any other bounces
  break_graphic: 0x59      # SpriteB_Vase
  hit_knockback: 0xa       # a struck enemy: BehaviourLUTIndex = the object's facing (0-3) + hit_knockback
  hit_sound: 0x67          #   and this sound if it lives (StartEnemyHitstun); killed, MarkEnemyDead
item:                      # EB_Item
  pose: 0xc0               # the player's previous action & pose == pose: the item is held
  consumed_head: 0x10      # an item used up: the head down this much, the sprite hidden
  counter_floor: 0xe       # an item put down on this floor runs the shop's put-down
special_animation:         # EB_SpecialAnimation (the vase breaking), by its param
  sound: 0x6e
  animation: 0x2
  frame_1_at: 0xa
  frame_1: 0x1
  frame_2_at: 0x14
  frame_2: 0x2
  shrink: 0xc              # Height and HitBoxZEnd down at frame_2_at; then IF_NO_DRAW flickers
  hide_at: 0x1e
gain_item:                 # GainItem (an item lifted outside a shop)
  full: 0x12               # the item at the full count: this string, the item stays carried
  intro: [0x17, 0x18]      # with intro_flag set: these strings and Sleep intro_sleep, the item not given
  found: 0x11              # otherwise: jingle, the item given, found then got, RestoreBGM
  got: 0x13
  intro_flag: 0x13b
  intro_sleep: 0x77
  jingle: 0x5
loot:                      # EB_Loot (a dropped item or money bag)
  found: 0x13              # the player picks up an item: this string (the item its g_CurrentTextItem)
shop:                      # the shops (shopentry.asm, floortypes.asm, shoppricing.asm)
  door_events: true  # read-only   # _doorEnter runs CheckShopExit before DoorWarp and CheckShopEnter after it
  steal_pose: 0xc0         # CheckShopExit: Player_Action+1 & steal_pose == steal_pose (carrying) is the steal
  stairs_farewell_room: 0x295   # HandleFloorStairs: in this room (g_CurrentRoom) the stairs run RunShopFarewell
  lifestock: 0x3e          # GetItemShopSellPrice: this item (the whole id) takes lifestock_price_modifier
  price_shift: 0x4  # read-only    # the price: price * modifier >> price_shift
  item_mask: 0x3f  # read-only     # GetItemProperties: the item id & item_mask
room_change:               # the end of a room change (floortypes.asm)
  bell_item: 0x35          # CheckBell: this item (the Bell) ever carried, CheckForLifestock chimes for a Life Stock in the room
sprite:                    # the player's sprite (playeranim.asm, spriteanimation.asm)
  own_graphic: 0x0         # UpdatePlayerSprite: the player's own frames (UpdatePlayerSpriteFrame) run only while its
                           #   SpriteGraphic is this (SpriteB_Nigel); in any other form UpdateSpriteFrame's, as any sprite's
  hurt_flicker_mask: 0x7  # read-only   # UpdateSpriteFrame: a hurt sprite's IF_NO_DRAW flips each frame unless its
                           #   RenderFlags & this (the hit effect bits) is set
```

The signs, the sword, the charge and the poses are the same in every release. The carry's values are too, but for `checks_headroom` (`false`, with no `throw_raise`, in the Japanese release and the beta: no FIX_COLL_2). The French and German releases' `gain_item` holds article indices instead of strings, as `chest_strings` does: `full_article: 0x1`, `intro_article: [0x6, 0x7]`, `found_article: 0x0` (read-only), `got_article: 0x2`. So does the German release's `loot`: `found_article: 0x2` (`GetItemFoundString`'s index) instead of `found` (one or the other is required). The engine plays `GainItem` as the game does, the game stopped inside the entities' update and resumed with the entity after the item's; an item lifted in a room whose original room has a shop record ([`dialogue/shops.yaml`](#dialogue)) runs the shop's pick-up instead, and one lying on a counter floor (`item.counter_floor`) the shop's put-down. `shop` is the same in every release.

`CheckBell` is the end of a door's, the stairs', a pit's, an elevator's and a ladder's room change, and of an item's or a cutscene's `load_room` with `bell: true`; a warp pad, the Nole warp and the debug menu's warps don't come to it. Its scan and its sound are [`item_use.yaml`](#item_useyaml)'s `life_stock_nearby`. It runs in the frame after the fade in's last, before the shop's welcome.

The shops' events, as the engine runs them (`PlayerActions::RunShopDialogue`, the game's `RunShopDialogue`, `shops/shopactions.asm`): the shopkeeper is the room's first talkable sprite (`IF_TALKABLE`) whose `dialogue` is slot 0, a parked one ($7F7F) passed over and a hidden one not (`GetSpriteDialogue`); the speaker is the original room's (`g_OriginalRoom`) character 0, with that sprite's voice (`GetSpeakerCharacter`); the record is the original room's (`FindShopOrError`: [`dialogue/shops.yaml`](#dialogue)'s first for it). Without any of the three nothing happens (logged). The item events (pick-up, put-down, steal) price `g_ShopItemId` (`GetItemShopSellPrice`: the item's `price`, a signed word, times the room's modifier, `lifestock_price_modifier` for `lifestock`, `>> price_shift`) and take the first special item record for it (its action for the event: `actions`' first for the pick-up, second for the put-down, third for the steal), else the record's own word. The door events: through a door (floor types `0x01`, `0x04`, `0x06`, `0x09`, `0x0D`) out of a room whose `is_shop` is set, facing SE or SW, `on_leave` (`on_steal` when carrying) before the door's sound and fade; into a room whose `is_shop` is set, facing NE or NW, `on_enter` once it has faded in; onto stairs (floor type `0x05`) in `stairs_farewell_room`, `on_leave` whatever the facing. An action that jumps to a function holding only `Return` (the game's `CS_NULL`) does nothing; every other action runs the record's script from `dialogue/shops.yaml` (its shop or special item function, `GainItem` the game's built-in), in the textbox, the game stopped until it closes: prices, gold, the bought item, the inn's stay and the church's cures as the game does them. Only if the archive's scripts can't run it (logged, with why) does the shopkeeper say a placeholder text in its place (the event, the item and its price, the room, the modifier and the action; for a `Shop_` put-down whether the gold is enough), which takes no gold and gives, consumes or removes nothing; the engine plays no game from an archive whose `dialogue/` doesn't read, so that is a bug's path. The wholesaler's downstairs room (Room661) has no door: `Behaviour602` starts `Cutscene240` as the room is entered (`shop_event: welcome`, `on_enter`) and, with the stock not all bought (flag `0x154`), `Cutscene241` when the player stands on the last step facing the stairs: input playback 3 (DoorSW, back down the steps, played once the text is over), then `shop_event: steal` (`on_steal`) when carrying (Player_Action's bits 6 and 7), else a frame and `shop_event: farewell` (`on_leave`). They are the same shop events with the same frames; nothing is taken, paid or flagged by them: walking the player back is all the game does about an unpaid item there.

The engine reads it when it opens the archive (`AssetSource::GetActionRules`): an archive without it, or with a value missing, unknown, given twice or past its operand, has no action button (`GetActionRulesError` names the file); the rest still runs. liblandstalker writes changed values back into the ROM's code, or into the disassembly's lines that hold them (the rest of each file byte for byte).

### enemy_ai.yaml

The entity types with enemy AI, in the order of the game's `EnemyTable` (`DispatchEnemyAI`, `enemyaidispatch.asm`), which it keeps inside its code: liblandstalker's `SpriteData::GetEnemyAiTypesYaml`, read from the code of each release and of the disassembly.

```yaml
types:
  - 4  # Orc 1
  - 5  # Orc King
  # ...
routines: [Orc1, Orc2, Orc3, ...]
```

An entity that starts hostile and whose type (0-255) is the `N`th listed runs the `N`th pair of the game's AI routines in place of its script; one whose type isn't listed runs its script. Every release has the same 70 types, among them 0 (`SPR_NIGEL`, paired with Miro's routines). `types` and `routines` are required, and no other key is allowed; a type may be listed once (the game's search would never reach a second). `routines` names the pair of AI routines each type runs, one per type in the same order: the name of one of the game's stock routines, the `<Name>` of its labels `EnemyAI_<Name>_A` and `_B` (the bank's 61, liblandstalker's `SpriteData::GetStockEnemyAiRoutines`; types may share one). liblandstalker reads them from `EnemyAIHandlers`' `bra.w` pairs, and only from a bank whose code is the stock routines (an FNV-1a hash of it, its tables and the input playback's operands left out and the routines ported to Lua taken with their stock values, so neither a values edit nor porting another routine changes it; from the disassembly, the labels); it writes them back as the pairs' displacements or labels. The engine reads any number of types; liblandstalker checks the code around the table is the game's (the type is `Dialogue & $3FF`, the table ends in `$FFFF`, and `EnemyAIHandlers`, right after it, has a pair of `bra.w` for each type), and writes back as many types as the table holds.

### enemy_ai/

The AI routines the engine runs (API 10: [lua_api.md, Enemy AI](lua_api.md#enemy-ai-api-10)), each as a pair of files: `<Routine>.yaml`, its values, and `<Routine>.lua`, its body. `ai_common` is the routines' shared code (`enemyaicommon.asm`'s `StartEnemyChase` and `RunChaseBehaviour`). So far: `ai_common`, `Orc1`, `Giant1`-`Giant3`, `Knight1`-`Knight3`, `Golem1` and `Golem2` (Golem 3 runs Golem2's), `Orc2` and `Orc3`, `Lizard1`-`Lizard3`, `Skeleton1`-`Skeleton3`, `Unicorn1`-`Unicorn3`, `Ninja1`, `Bubble1`-`Bubble3` (Bubble4-6 run Bubble3's) and the unused `Harpy1`-`Harpy3`; (API 13) the ambushers and drainers `Mushroom1`-`Mushroom3`, `Worm1`-`Worm3`, `Mimic1`-`Mimic3`, `Ghost1`-`Ghost3`, `GhostGen` and `Mummy1`-`Mummy3` (Ghost2 and Ghost3 share `Ghost.lua`, Mummy1 and Mummy2 `Mummy.lua`), with CB10's casters and projectiles, `Spectre1`-`Spectre3` (`Spectre.lua`), `Reaper1`-`Reaper3` (`Reaper.lua`), `Ninja2`, `Ninja3` and `SmallFireball` (whose values file is empty: the fireball's code is its behaviour script's). (API 14, CB12A) The duel bosses: `Miro` (Nigel-Miro runs it too), `Mir`, `Duke`, `Zak` and `Spinner` (Spinner 1 and 2). liblandstalker writes both from its templates of the bank's code (`tools/enemy_ai_templates.yaml`, generated from the disassembly's listing): the values read from each release's code by its shape (or from the disassembly's lines), the body its canonical text, the same in every release.

```yaml
# Orc1's values (code/gamelogic/ai/enemies/orc1.asm), which entities/enemy_ai/Orc1.lua reads as P
detect: {ahead: 0x60, behind: 0x20, side: 0x30}
pounce:
  outer: {ahead: 0x50, behind: 0x50, side: 0x50}
  inner: {ahead: 0x38, behind: 0x38, side: 0x38}
  odds: 1000
  max_roll: 12
  behaviour: 14
# ... standoff, retreat, swing
club:
  windup_action: 0x100
  step: 1
  windup_end: 0xf
  hit_box: {reach: 0x19, behind: 0x9, side: 0x9}
  strike_action: 0x200
  swing_end: 0x1e
```

```lua
-- ai_api: 10
-- ai_common: the chase idioms the enemy AI bank's routines share ...
local P = ...
local M = {}
function M.start_chase(e)
    e:load_behaviour(P.start_chase.behaviour)
    e.ai_state = 0x10
    e.hurt = false
end
-- ...
return M
```

```yaml
# Ninja1's values (code/gamelogic/ai/enemies/ninja1.asm): the stance it takes facing the player (a
# pick-up pose: its action's low byte $FF, its PrevAction the frame), the leap, the slash
stance:
  box: {ahead: 0x40, behind: 0xffc8, side: 0x20}  # a word: $FFC8, behind it by -$38
  odds: 1000
  max_roll: 37
  behaviour: 0
hold:
  box: {ahead: 0x40, behind: 0xffc8, side: 0x20}
  step: 1
  give_up: 0x80
  flip_at: 0x1    # at the count's low nibble 1 (each 16 counts) the frame flips (the count's $10)
  action: 0xff
  pose: 0x10
# ... detect, retreat, leap, melee, slash
```

```yaml
# Mushroom3's values (code/gamelogic/ai/enemies/mushroom3.asm): it rises from the floor (the rise
# lifts Z and HitBoxZEnd), takes its second animation bank buried, and its spore rolls a status
# (AddStatusEffect: poison, paralysis, confusion, curse, by one roll of 100)
detect: {ahead: 0x50, behind: 0x10, side: 0x20}
chase: {behaviour: 6}
# ... morph, reveal, wait, spore, melee, shrinking
rising: {at: 0x20, lift: 0x20, lift_less: 1, back: 1, frame1: 0xc0, frame2_at: 0x28, frame2: 0x80, end_at: 0x30, end_pose: 0x40}
spore_attack: {step: 1, action: 0x300, end_at: 0x20, odds: 100, poison_below: 30, paralysis_below: 50, confusion_below: 65, curse_below: 70}
```

```yaml
# Ghost2's values (code/gamelogic/ai/enemies/ghost2.asm): a drain holds the player (RemoveHealth
# each wait, PlayerDeath at 0), and a ghost that strikes vanishes (MoveSpriteOffscreen: parked)
materialise: {behaviour: 0}
chase: {behaviour: 6}
# ... grab, materialising
draining:
  hold_box: {ahead: 0x19, behind: 0x9, side: 0x9}
  step: 1
  amount: 0x100
  wait: 0x3c
vanishing:
  hit_box: {reach: 0x29, behind: 0x29, side: 0x19}
  action: 0x500
  step: 1
  gone_at: 0xf
  fade_at: 0x2
```

```yaml
# GhostGen's values (code/gamelogic/ai/enemies/ghostgen.asm): its stand, and the respawn's
# graphics (CheckRespawnGhost, ghostgen.asm:31-75, which the engine runs for a parked enemy: one
# that spawned with graphic ghost_graphic respawns while an entity of generator_graphic, not
# parked, is in the room)
stand: {behaviour: 0}
respawn: {ghost_graphic: 24, generator_graphic: 17}
```

```yaml
# Reaper1's values (code/gamelogic/ai/enemies/reaper1.asm), which entities/enemy_ai/Reaper1.lua reads as P
detect: {ahead: 0x100, behind: 0x100, side: 0x100}
hide: {step: 1, wait: 0x3c, z: 0x100, z_end: 0x120}
wait: {z: 0x100, z_end: 0x120}
cast_in_place:
  box: {ahead: 0x60, behind: 0xffb8, side: 0x10}
  behaviour: 0
behind: {odds: 1000, max_roll: 200, behaviour: 0}
front: {odds: 1000, max_roll: 200, behaviour: 0}
spot: {se: 0x68, ne: 0x68, sw: 0x68, nw: 0x68, z_end: 0x1f}
fail: {z: 0x100, z_end: 0x120}
cast: {z_end: 0x1f, step: 1, effect_at: 0x1, windup_action: 0x100, effect_sword: 1, palette_at: 0x2, palette: 0x1, throw_at: 0x2d, throw_action: 0x200, projectile: 0x1, strength: 0x300, recover_action: 0x200, end: 0x46}
```

```yaml
# (CB12A) Zak's values (code/gamelogic/ai/enemies/zak.asm), which entities/enemy_ai/Zak.lua reads as P:
# the chase's boxes, odds and behaviours; the flight up (fly: its addq step, its end, Z and HitBoxZEnd's
# rises), the dive (dive.at the counter it turns at; the commit height, low or high by random(odds),
# kept in RepeatPtr's high word, repeat_word), the slashes (their windup action, step, strike frame,
# TryHitPlayer box, strike action and end), and the boomerang (SpawnSmallProjectile's kind and strength,
# then its TileSource, Speed and behaviour)
detect: {ahead: 0x60, behind: 0x40, side: 0x30}
boomerang:
  box: {ahead: 0x80, behind: 0xffc0, side: 0x10}
  odds: 1000
  max_roll: 16
  behaviour: 0
fly: {step: 1, rise_end: 0x1f, rise: 4, rise_top: 0x4}
dive: {at: 0x20, odds: 2, low: 0x40, high: 0x58, step_back: 1, commit_action: 0x300}
throw: {windup_action: 0x200, step: 1, at: 0xf, action: 0x300, projectile: 0x3, strength: 0x1400, tiles: 0x44c0, speed: 0x4, behaviour: 874, recover_action: 0x300, end: 0x3c}
# ... fly_up, leap_slash, advance_slash, melee, stand_slash, slash
```

A routine's `step` read from an `addq` (Zak's `fly.step`, Mir's `cast.step`) is 1-8, the quick operand's range. Mir's `cast.palette` and `cast.projectile`, Zak's `throw.projectile` are 1-3, as the casters' (below).

(CB10) A value that indexes one of the game's tables has the table's range, not its operand's: a cast's `palette` (LoadProjectilePalette's `moveq`, 1-3: the three `ProjectilePalette1_<n>` entries) and `projectile` (SpawnSmallProjectile's d0, 1-3: `combat.yaml`'s `spawn.projectile_types`) in Spectre1-3 and Reaper1-3. liblandstalker's templates give such a range (`min:`/`max:` in `tools/enemy_ai_templates.yaml`, the stock value checked to be within it), and a value past it is refused as any value is.

A routine whose code the bank repeats with other values (Unicorn1-3, Harpy1-3, Golem1-2, Ghost2-3, Mummy1-2) has one body in liblandstalker (`tools/enemy_ai/Unicorn.lua`, `Harpy.lua`, `Golem.lua`), written as each routine's own `<Routine>.lua` under its name; each routine's values are its own code's (Unicorn3's `stare.pose` is `0x200`, Unicorn1's and 2's `0x300`).

- **The values** are read strictly (liblandstalker's `EnemyAi::FromYaml`): each key the routine's schema has is required, once (a repeated key is refused), no other is allowed, and each is an integer in its range (the operand's: a byte, a word, a `moveq`'s or an `addq`'s), decimal or `0x` hex. They are everything in the routine's code that is a value: its boxes, odds, rolls, the behaviours it loads, its counts and the actions it queues. The state codes (`AIState`'s `$10`, `$20`-`$24`), the bits, the masks and the code's comparisons are its structure, not values. A changed value is written back into the ROM's code (only the operands' bytes) or the disassembly's lines; a ROM whose bank's code isn't the routine's template (a hack) is refused, naming the routine, its address and the first line that differs.
- **The body** is the routine in Lua, the kit's calls in place of the code's (`e:player_in_range`, `e:try_hit_player`, `e:load_behaviour`, `e:on_tick`, `ai.random`). liblandstalker keeps the canonical text (`EnemyAi::CanonicalBody`); the archive's copy is a mirror of it. A body that isn't the canonical text (an edit, even a comment) runs as a mod's Lua under its routine's name, logged once, and writing the archive back to a ROM or the disassembly refuses it: liblandstalker's `SpriteData::ApplyEnemyAiFiles`, which writes a routine's pair back, checks the body (`EnemyAi::CheckBody`, line endings aside) and refuses an edited one, naming the routine and its first line that differs. Its values file still applies. A body starts `-- ai_api: N`, the Lua API level of the kit it is written for; a body whose header names a level past the engine's is refused as the archive opens.
- **A box reaching in front.** A box's `behind` is a word the code adds to the centre: past `0x7fff` it wraps, so the box starts in front of the entity, a band ahead (Giant1's threat: `box: {ahead: 0x50, behind: 0xffb8, side: 0x20}`, the player from `0x48` to `0x50` ahead and `0x20` to either side).
- **Names that would be Lua's keywords** take their thing's name: a lunge's last AnimPhase is `lunge_slash.lunge_end` (Lizard3), a thrust's `lunge_thrust.thrust_end` (the Skeletons), a block's `block_hold.hold_end`.
- **Code no run reaches** keeps its operands as code, not values: Skeleton1's bone throw (the code after its lunge's last branch, `$1A956C`-`$1A95D7`, which no branch reaches) is part of its template, its graphic, offsets and speed checked as the code's bytes like the structure (a patched one refuses the ROM, as a patched comparison does).
- **The rushes' count.** Lizard3's and Skeleton3's rushes strike only in their walk's last ticks: `rush_slash.below: 8` (`cmpi.b #8,BehavParam(a5)`: the walk's count left, `behaviour_param` in Lua) and `rush_thrust.below: 0x18`.

- **Reading.** The engine reads both files of each routine liblandstalker has as it opens the archive, with the scripts (`lua/`). Each pair is required: an archive without one, or with values that can't be read, runs no enemy AI (the scripts' error says why, naming the file); its other Lua still runs, and its enemies stand.

## rooms/

- **`rooms.yaml`:** the room names in room-index order, so a room can be found by its index (a room's name is usually `Room<NNN>`, but needn't be):

  ```yaml
  rooms:
    - Room000
    - Room001
    - Room002
  ```

  An archive whose rooms can't be read (no `rooms.yaml`, or one that can't be read, or a missing or malformed `room_effects.yaml`, `view_masks.yaml`, `sound/room_music.yaml` or `graphics/palettes/KazaltWarpPalette.yaml`) loads without rooms, and the engine logs why: its text and graphics still work.

- **`<RoomName>.yaml`:** a room's properties, entities, warps, chests and flags, in liblandstalker's `RoomToYaml` format. Drawing the room uses its `map`, `tileset`, `pri_blockset`, `sec_blockset` and `room_palette`, which name the files below. The engine shows its `display_name` (the Landstalker Editor's room label, e.g. `Verla Mine/B1F/240 Revolving Spiked Ball Room`) in the window title. Its `bgm`, required, is its music index: an index into [`sound/room_music.yaml`](#room_musicyaml)'s `tracks`, whose entry the room plays (and which chooses its warp pads' effect). For moving between rooms it reads:
  - `warps`, in the order the game's table holds them: each `{type, direction, size: {width, height}, target, source: {x, y}, destination: {x, y}}`, with `source` this room's doorway cell and `destination` the target room's (both in the game's `Player_X`/`Player_Y` cells, the heightmap's cell + 12). Each warp is an entry of the ROM's warp table, which joins a first room (`room1`) to a second: `direction` is `forward` if this room is the entry's first room, `reverse` if the target is. Stairs (`type` 1 and 2) put the player a cell past the other room's stairs, never on them: the arrival cell moves back a cell along the stairs (−1) going from the warp's first room, and on a cell (+1) going from its second.
  - `doors`: each `{x, y, size}`, a door the game draws in the room (heightmap cell; `size` 0-3). Going through its doorway clears it from the foreground layer first.
  - `room_z_begin` and `room_z_end`: the room's lowest and highest floor levels (0-15). Gravity stops at the lowest (if it's missing, 0). Climbing a ladder past the highest takes the player to the room above, and falling down a pit into a room starts them half a level under its highest (if it's missing, 15).
  - `fall_destination`: the room a pit (floor type 7, or a ladder cell whose next cell along x or along y, i.e. at x+1 or y+1, is a pit) drops the player into, or `none` (then a pit is just floor). `climb_destination`: the room a ladder (floor types `0x0B` and `0x0C`) climbed past `room_z_end` leads to, or `none` (then the ladder goes up for ever); in the game a moving platform (floor type `0x0F`) carried past `room_z_end` leads there too, which the engine doesn't do yet as it has no platforms. Either is a room name from `rooms.yaml`, as a warp's `target` is; a missing key is `none`, and a name that isn't a room is an error.
  - `entities`: the room's entities (people, enemies, items, chests, doors...), in the game's slot order (`RoomSpriteTable`; the game has 15 slots, the engine takes any number). Required, as a list; liblandstalker leaves it out only when the ROM's sprite data can't be read, and then (the archive's `graphics/sprites/sprites.yaml` can't be read either) the room shows with no entities. Each entry, every key required but `chest_contents`, and no other allowed:

    ```yaml
    - type: 4                        # An entity_id of entities/entities.yaml (0-255)
      position: {x: 28.5, y: 42.5, z: 2}
      orientation: SW                # NE, SE, SW or NW: which way it faces
      palette: 1                     # The palette line it is drawn with, 0-3 (see entities.yaml)
      speed: 1                       # Speed index, 0-7: into spawn_rules.yaml's speeds
      behaviour: 1                   # 0-1023
      dialogue: 0                    # Which of the room's characters it talks as, 0-63
      flags: {hostile: true, no_rotate: false, no_pickup: true, has_dialogue: false, no_friction: false,
              invisible: false, not_solid: false, no_gravity: false, reserved: false, tile_copy: false}
      copy_source: 0                 # 0-15: with tile_copy, the entity whose sprite tiles it shares
      chest_contents: 50             # Chests only (type 18): a copy of the room's chests list's entry
    ```

    - `chest_contents` is a copy of the room's `chests` list's entry for the chest (in entity order), for reading the room's file alone: the engine doesn't use it, and liblandstalker's import refuses one that isn't the list's entry when both are given (with no `chests` list, the entities' `chest_contents` are the list). The engine derives each chest's index and contents from the rooms' `chests` lists, as the game sets a chest up while the room loads (`LookupChestContents`, `chestlookup.asm`): its index into the chests table (and its bit of the chests opened, `g_ChestOpenFlags`) is `RoomChestOffsets`' byte for the room this one stands in for (`GetOriginalRoomNum`: its original, see `room_transitions`), plus the count of chests set up before it in the room, as a byte; what it holds is `ChestContents`' byte at that index (nothing past the table's end; the engine logs it). A chest is an entity whose type's sprite is `spawn_rules.yaml`'s chest sprite. So a variant room's chests are its original's (the US `Room712`'s chest gives `Room711`'s Thunder Sword, index 194, though its own list says 63), and an edit of a room's list is what its variants' chests hold. The engine spawns a chest with those; one whose bit is set spawns opened (`spawn_rules.yaml`'s `chest` frame, size and height, contents `chest.opened`), but in `player_actions.yaml`'s `chest.refill_room`, where the bit is cleared instead.

    - `position`: `x` and `y` in cells, in half-cell steps from 0.5 to 64, in the game's map space (the heightmap's cell + 12, as warps give them); `z` in levels, in half-level steps from 0 to 15.5. The game holds `x` as a cell and a sixteenth within it (`SubX`) with `x * 16 = cell * 16 + SubX`: so 28.5 is cell 28 at its centre (`SubX` 8) and 26 is the corner of cell 26 (`SubX` 0); likewise `y`, and `z * 16` is its height (`_chkHalfX`, `_readZ`). Wide sprites are then moved by `spawn_rules.yaml`'s `wide_sprite_centring`.
    - `flags` each say what is true of the entity (liblandstalker's `RoomToYaml.h`): `hostile` (an enemy), `no_rotate` (keeps one orientation; so, in the game, does an entity that can be picked up and has speed 0, and one whose sheet has its frame in `compressed_frames`), `no_pickup` (can't be lifted), `has_dialogue` (can be talked to), `no_friction` (not carried along by a platform), `invisible` (hidden: not drawn), `not_solid`, `no_gravity`, `reserved` (byte 3 bit 5) and `tile_copy` (it has no sprite tiles of its own: it draws from `copy_source`'s, or from those `copy_source` draws from, and every entity drawing from them shows the frame the last of them loaded there, as the game's switches' copies light up with the one pressed. In the game one naming itself draws from VRAM tile 0 (the room load clears its tile base before it reads it back) and one naming a later entity from whatever that entity's tile base held; the engine draws each of those from tiles of its own).
  - The entity tables in `flags`, each entry naming an entity by its position in `entities` (counting from 0; 0-31, and one naming no entity does nothing) and a flag of the game's story flags (byte * 8 + bit). `flags` is a map, and each of these six lists is required, but in a room whose `entities` may be left out (above). `flags` holds no keys but these and `room_transitions`, `tileswaps`, `locked_door_tileswaps` and `tree_warps` (the [tile swaps](#tile-swaps) the room's flags apply). In each entry every key is required and no other is allowed:
    - `entity_visibility`, each `{flag, entity, hide_on_flag_set}` (`SpriteVisibilityFlags`, `CheckSpriteVisibleFlags`): the entity is hidden when the flag (0-1023) is set, or, with `hide_on_flag_set: false`, when it is clear.
    - `one_time_events`, each `{on_flag, on_flag_set, off_flag, off_flag_set, entity}` (`OneTimeEventFlags`, `CheckOneTimeEventFlags`): the entity is hidden when both conditions hold, a condition holding when its flag (0-1023) is set, or, if its `*_flag_set` is false, clear.
    - `multiple_entity_hides` `{flag, min_entity}`, `locked_doors` `{flag, door_entity}` and `permanent_switches` `{flag, switch_entity}` (flags 0-2047): with the flag set the game removes the entity (the cleared room's entities from `min_entity`, or the unlocked door) and with it every later one, or shows the switch pressed. The US, European, German and French releases move each of those entities offscreen (`FIX_SPRITE_HIDE`, `roomspriteflags.asm`: [`spawn_rules.yaml`](#spawn_rulesyaml)'s `flag_hides_clear_later_slots`); the Japanese release and the beta move only the named one, whose cleared slot then ends the room's entity list for the routines that stop at its end. The game looks only at the room's first entry of each of the first two. `sacred_trees`, each `{flag}`: with the flag set, the room's nth sacred tree has been cut down (`combat.yaml`'s `tree_flag` lets it be, and the cut sets the flag).
    - The engine reads all of these, and refuses a room whose tables don't read. As a room loads it applies `entity_visibility` and `one_time_events` (each entity they name hidden), then `multiple_entity_hides` (the room's first entry, its flag set: its entity and every later one gone, as the end of the room's entity list), then `locked_doors` (the same for the room's first entry: a door the Key opened, and every later entity, gone), then `permanent_switches` (each entry whose flag is set: its switch faces SW in its pressed pose, `AnimationIndex` 4, shown, its script halted), then `sacred_trees` (the nth entry's flag set: the nth entity drawn with [`combat.yaml`](#combatyaml)'s `enemy_death.tree_graphic` hidden as `entity_visibility` hides, one already hidden or behind the list's end counted too), in the game's order (`CheckFlags`). A tree hidden over the entity that ended the list reopens it, up to the next ended slot (the next entity where `flag_hides_clear_later_slots`, else the room's end); only Room 564 has both tables, and nothing in the game sets its trees' flags. With more entries than the room has trees the game scans past its sprite table; no room has, and the engine hides nothing for them. A tree cut in the room is hidden by its death; the menu's close loads the room's map and tiles again but runs none of these tables. The two builds of `multiple_entity_hides` and `locked_doors` end the list at the same entity; what lies behind the end is [`spawn_rules.yaml`](#spawn_rulesyaml)'s `flag_hides_clear_later_slots`: the US, European, German and French releases' later entities are gone for good, the Japanese release's and the beta's are kept, unplaced, and come back if a spawn into the end slot reopens the list (the engine does as each release does).
    - **The end of the list at run time.** The Key on a sprite door (`unlock_door: sprite`, [items/](#items)) and a cutscene's write of an X with bit 7 set ([cutscenes/](#cutscenes)) end the list mid-room, as the game's `$FFFF` over the slot's X:Y does (`RoomSession::EndSpriteList`). From then on that entity and every later one are out of the room for each routine that stops at the list's end: UpdateEntities, the collision tests, the sprite projection (and with it the controller reads' input to the random numbers), the talk, pick-up and chest scans, HandleAttack's sweep, the loot, CheckForLifestock and the conditions' tests over every entity. Those that count fixed slots go on: GetSpeakerSpriteId, and the conditions' `slots` tests. The bodies keep their bytes (the end's X and Y read `$FF`); a spawn into the end's slot (`FindFreeSpriteSlot` takes it) or a hide of it (`$7F7F`) reopens the list, and the later entities go on as they stood. The menu's reload keeps the end (it doesn't load the sprites again); the room's next load applies the tables above instead. As in the game:
      - Room 228's door is its entity 0, so the four Giants and the room-clear watcher (Behaviour783) leave with it, alive or not, and the room-clear flag (`$06A`, its `multiple_entity_hides` entry) is never set.
      - Room 317's door is its entity 0 too: the Square Switch and Gate S leave with it, which opens the way to Room 324 without the switch (flag 401 never set).
      - Room 30's room-clear entry `{54, min 0}` shares the door's flag: the Key takes only the door, the next load the whole room.
      - Room 488: Cutscene234 (`CSA_00EA`, `move.w #$FFFF,(Sprite2_X)`, after the Duke's dialogue) ends the list at entity 1, a Raft, so the other rafts, the Duke Chair and the four soldiers leave the room with it; its room-clear entry `{327, 1}` ends the list there again as the room next loads.
  - `no_chests_flag` (`true` or `false`) and `chests` (a list of item ids, 0-255; `[]` for none), both required: the room's entries of the game's chests table, which liblandstalker writes as `Chests::GetData` lays them out and the engine reads the same way as the archive opens: `ChestContents` is every room's list in room order, and `RoomChestOffsets` each room's start in it as a byte, but 0 for a room with `no_chests_flag` (which must have no chests). The lists are the only source of what a chest holds (see `chest_contents` above). The engine refuses rooms whose lists don't read.
  - `characters`, a list of character ids (the game's `RoomDialogueTable` runs, a dialogue slot each, which `GetDialogueForRoom` finds by room): who an entity of this room talks as (its `dialogue` slot), looked up by the original room (`g_OriginalRoom`) as the player talks. Missing or empty: the room has no entry, and a talk there says nothing (`AssetSource::GetRoomCharacters`).
  - `room_visit_flag` and `lifestock_flag`, both required: the room's bit of the rooms visited (`SetRoomVisited`, `RoomVisitedFlagLookup`), and the flag that says the Life Stock sold in it has been bought (`LifestockSoldFlags`), or `-1` for none. `lantern_flag`, required too, is the flag the Lantern sets in one of the dark rooms (`LightableRooms`), which then loads `room_palettes.yaml`'s lit palette, or `-1`. With the [game state](#state) read, the engine refuses a room whose `room_visit_flag` is at or past `state.yaml`'s `rooms_visited`, or whose `lifestock_flag`, `lantern_flag` or entity tables' flags are at or past its `flags` (no release has one).
  - `has_warp_tree`, required, `true` or `false`: the room is one of the game's `BigTreeLocations` (ten rooms in every release), which `DoCustomRoomActions`' tree-warp branch compares the room loaded (`g_CurrentRoom`) with: while the tree-warp music plays, a room in the list keeps its hostiles, and any other has them hidden once the tree warps are open (`customroomactions1.asm` and `2`: `rooms/room_actions.yaml`'s `tree_warp_clearing`). The engine refuses a room without it, or whose value isn't `true` or `false`.
  - `is_shop`, required, `true` or `false`: the room is one of the game's `Shops` list (`CheckShopExit`, `CheckShopEnter`: compared with `g_CurrentRoom`, so each variant has its own; 31 rooms in every release), whose doors run the shop's farewell or steal on the way out and its welcome on the way in (see [`player_actions.yaml`](#player_actionsyaml)'s `shop`). The engine refuses a room without it.
  - A room has no `shop` key: its `ShopScript` record (`shops/shoptable.asm`; 28 rooms in every release, `Room041` the first), which `FindShopForRoom` and `FindShopOrError` find by the original room (`g_OriginalRoom`), and the `ShopSpecialItemsScript` records that apply in it are [`dialogue/shops.yaml`](#dialogue)'s alone (`Room:` the original room). The engine refuses a room file with a `shop` key, and so does liblandstalker's import, rather than keep a second copy of the records.
  - `flags.room_transitions`, required (a list, maybe empty): the game's `RoomTransitionLookup`, the story's variants of rooms, each entry `{flag, on_flag_set, destination, order}`, every key required and no other allowed. The game's table is one list of `{room, variant, flag}` entries in an order that matters; each entry is written in both rooms' lists: in the room's, with `on_flag_set: true` and the variant as `destination`, and in the variant's, with `on_flag_set: false` and the room as `destination` (once, `on_flag_set: true`, if they are the same room: such an entry written with `on_flag_set: false` is refused). `flag` is the story flag (byte * 8 + bit, 0-2047; the game's test reads only the bit's low three bits, so liblandstalker refuses a ROM entry whose bit is past 7), `destination` a room in `rooms.yaml`, and `order` the entry's place in the game's table (0-65535; the archive's numbers are 0 to 95), which within a list must go up. The engine rebuilds the table when the archive opens, from every room file, in `order`: it refuses an archive where an entry is written in only one of its two rooms, where the two disagree (flag or rooms), or whose `order`s aren't the places 0 to the count of entries less one, each once (so two entries can't share one, and a gap is refused: an entry taken out means renumbering those after it, as an export would), naming the file and the entry, and, with the [game state](#state) read, one whose `flag` is at or past `state.yaml`'s `flags`.
    - What the game does with the table (`CheckForRoomTransition`, `roomwarps.asm:286-308`): a room change by a doorway, stairs or warp pad with an entry in the room's warps, a pit, a ladder or a platform takes the room it names and goes through the whole table once, in order: each entry whose room is the room so far and whose flag is set replaces it with its variant, which the later entries then compare with. So a chain (`Room059` to `Room060` to `Room061` to `Room062`) needs its entries in that order, a cycle (`Room660` and `Room661`) works, and an entry for a room already replaced no longer applies. The room named is kept as the "original" (`g_OriginalRoom`). A doorway with no entry for the cell, the start of the game, a loaded save and the menu's close load their room as it is.
    - A room's original (`GetOriginalRoomNum`, `:316-338`) is the room of the table's last entry whose variant it is, whatever the flags, one step back; a room no entry names is its own. As the game does, the engine adds the original's `warps` after the room's own, and takes `fall_destination` and `climb_destination` from the original's YAML alone: the game looks them up for the original, so a variant room's own values are never used, though a name there that isn't a room is still an error (in the released games several variants say `none` where their original has one, e.g. `Room186`, `Room193`, `Room208` and `Room220`). An entry that no room change can apply (the released games' `Room695` to `Room696`, after `Room695` to `Room697` on the same flag) still makes its variant's original.
    - liblandstalker writes `order` from the ROM and, on import, puts the entries back in the table where they were (an entry edited in place keeps its place; one added goes at the end); its import refuses a list whose `order`s don't go up, or one whose `order`s aren't the places it gives the entries (so a ROM made from an archive the engine reads has the table in the engine's order; a room's entries can change places among themselves, but an entry added must be last, and one taken out means renumbering those after it in every file and, as the rooms are imported one at a time, importing its rooms before the others), and its ROM read refuses a release whose `CheckForRoomTransition` or `GetOriginalRoomNum` code isn't the game's (`code/maps/roomwarps.asm`), as the table's layout depends on it.
- **Tile swaps** (`tileswaps`, required, a list, and `flags.tileswaps`, `flags.locked_door_tileswaps`, `flags.tree_warps`): see [Tile swaps](#tile-swaps).
- **`maps/<MapName>/`:** a room map as three CSV layers, `foreground.csv`, `background.csv` and `heightmap.csv`, in `Tilemap3D::ToCsv` / `FromCsv` format (several rooms can share a map):
  - `foreground.csv`, `background.csv`: one row per map row, each cell a block index (bare hex; a `0x` prefix is also accepted) into the room's primary blockset followed by its secondary blockset. Every index must be a block those blocksets have, and every tile those blocks use must be in the room's tileset: the engine refuses to draw a room that breaks this (no release does).
  - `heightmap.csv`: a first row holding the map's `left,top` position, then one row per heightmap row, each cell bare hex: the properties nibble, the height nibble and the cell type byte.

- **`room_effects.yaml`:** what the game does in particular rooms, which it keeps in its code rather than in a table: liblandstalker's `RoomData::GetRoomEffectsYaml` format, read from the code's operands (`CheckAndDoLavaPaletteFx`, `lavapalette.asm`; `LoadAnimTiles`, `animtilesets.asm`; `HandleFloorWarpPad`, `floortypes.asm`) for each release and the disassembly. See [Room effects](#room-effects).

### Tile swaps

A tile swap copies a rectangle of a room's map onto another place of it, and a rectangle of its heightmap likewise: so a door opens, a wall rises or a floor appears (`TileSwaps`, `DoTileSwap`, `mapflagchanges.asm`). It is a copy, not an exchange: undoing one takes another swap copying back. A room's `tileswaps` lists its swaps, as liblandstalker's `RoomToYaml` writes them, each key required and no other allowed:

```yaml
tileswaps:
  - trigger: 0                 # 0-31: what names it (a TriggerTileSwap's Trigger, the flag tables' entries)
    active: true               # false: not in the game's table (the engine ignores it)
    map: {src_x: 38, src_y: 9, dst_x: 26, dst_y: 22, width: 4, height: 8}         # map cells (0-127), sizes 1-128
    heightmap: {src_x: 31, src_y: 2, dst_x: 19, dst_y: 15, width: 2, height: 4}   # heightmap cells (0-115), 12 less than the map's; sizes 1-128
    mode: 2                    # 0 floor, 1 north-east wall, 2 north-west wall
```

- **The ranges** are what the game's entry bytes say as positive numbers (it sign-extends each: `GetMapOffsets`, `GetHeightmapCoordOffset`). The game's map buffers are 74 cells square; a copy reaching past them, which in the game would run on into the buffer's next row, copies cells of the engine's map space instead, which is as wide as its maps (`left` up to 63, 64 cells). No release has one.
- **The heightmap** is copied cell by cell, row by row (`SwapHMTiles`); its cells are the heightmap's own (the map's cell - 12, as `heightmap.csv` counts them).
- **The map's layers**, by `mode` (`DoMapTileSwap`): `0`, row by row, both layers the same cells; `1` (a north-east wall), `height` diagonal strips of `width` cells each, strip `r`, cell `i` from `(x + r + i, y + r)`, the foreground one cell further along x; `2` (a north-west wall), `height` diagonal strips going down, strip `k`, cell `i` from `(x + k, y + k + i)`, the background one row further down. Cells are copied in the game's order, a cell outside the map reading as empty and a write outside it dropped; the engine grows the room's map so that every swap's cells lie inside it.
- **When:** a behaviour script's `TriggerTileSwap` applies one at once, in the entity's tick; the player walks on the new heightmap from the next frame (they move before the entities), and the view draws it that frame. As a room loads (and as the menu closes, when the game loads the room again), the swaps the room's flag tables call for are applied, in order, before anything runs: those in `flags.tileswaps` (`RoomGfxSwapFlags`), then `flags.locked_door_tileswaps` (`LockedDoorGfxSwapFlags`), each `{flag, always, tileswap_index}` applying, if `always` or if the flag (0-2047, and below `state.yaml`'s `flags`, 512: see Refused) is set, the swap whose trigger is `tileswap_index - 2` (`tileswap_index`, 1-32, is liblandstalker's number for the entry's swap id byte, `(byte >> 3) + 1`; the game takes `((byte & $78) >> 3) - 1`, so 1 names trigger 31 and only the low four bits count); then the room's tree warp entry (`flags.tree_warps`, at most one, `{flag, destination}`, the flag even) applies `rooms/tile_swaps.yaml`'s `tree_warp.trigger` if that file's `gate_flag` is set and so are `flag` and `flag + 1` (`CheckTreeWarpFlags`). A swap a script made is lost when the room loads again, unless the flags call for it. The Key's (`UnlockDoorTileSwap`, [items/](#items)) is applied at once too, after it sets its entry's flag, so `flags.locked_door_tileswaps` applies it again at every later load and at the menu's close.
- **Refused** (the room isn't loaded, naming it): an entry whose swap the room hasn't, a flag at or past `state.yaml`'s `flags` with the game state read, and a script of the room's entities applying a swap it hasn't (above). That check is conservative: it looks at every record of each entity's own script, so it refuses a `TriggerTileSwap` no run reaches (after a `Pause 0`, say), which the game would never hang on, and it doesn't see one a script reaches by running past its end or by a goto into another script (the engine then waits there for ever and logs it). A trigger names the room's first swap with it (`LoadTileSwap`); a later one with the same trigger is never applied. The JP release and the beta don't clear the game's queue of block copies as a swap starts (`FIX_TS_GLITCH`, `rooms/tile_swaps.yaml`'s `clears_pending_block_copies`, below), so an HBlank that comes during a swap can leave stray blocks on screen, and some of the swap's blocks undrawn, until the camera draws those places again: the engine, with no such queue and no cycle timing, keeps the release's value but doesn't reproduce that (below).
- **Drawn in a wider view:** the blocks a swap copies from (its source, laid out by `mode` as above) usually sit where the game's camera, which always follows the player, never shows them; a view bigger than the game's screen would. [`rooms/view_masks.yaml`](#view-masks) lists, per room, the blocks the engine doesn't draw.

**`rooms/tile_swaps.yaml`** holds what the game's code fixes for every room, read from it (`CheckTreeWarpFlags`, `DoTileSwap`) by liblandstalker (`RoomData::GetTileSwapRulesYaml`) for each release and the disassembly, and required with the rooms (without it, or with a key missing, unknown or out of range, the archive has no rooms, saying why):

```yaml
tree_warp:
  gate_flag: 0x127  # A room's tree warp entry applies its swap only while this flag is set (TREE_WARPS_OPEN); 0-0x7FF
  trigger: 0        # The swap it applies (move.b #$08,d0: the trigger + 1, << 3); 0-31
clears_pending_block_copies: true  # Read-only: FIX_TS_GLITCH; true or false
```

`clears_pending_block_copies` is the `FIX_TS_GLITCH` build option, read from `DoTileSwap`'s code (`spriterender.asm:1096-1119`: `clr.b (g_PendingBlockCopies).l` after the count is saved, or not): true in the US, European, German and French releases, false in the Japanese release and the beta (each ROM's code and `build.yaml` agree). What it changes:

- The game sends map blocks to the screen through a queue: the camera's strips (`loadblockstrips.asm`, as it crosses a block edge) and a swap's blocks that are on screen (`_queueSwapBlockPair`, `spriterender.asm:1233-1262`) append VDP writes to `g_ScreenBuffer`, `g_PendingBlockCopies` counts them, and the HBlank interrupt sends them all and empties the queue, its write position back at the buffer's start (`ProcessPendingBlockCopies`, `mapload.asm:38-65`, from `interrupts.asm:22`: at line 184 in play; at line 24 as a room loads or fades, and in a dark room, where it comes again every 25 lines, the VDP reloading its counter; at 176 in the menu's text area; and never while the dialogue box's HBlank at line 160 is set, `interrupts.asm:12-13`).
- `DoTileSwap` runs for a behaviour script's `TriggerTileSwap` (`spritebehaviours.asm:2039`), a key used on a locked door (`UnlockDoorTileSwap`, `mapflagchanges.asm:264`), the Idol Stone (`itempostuse.asm:88,92`), Gola (`gola.asm:360`) and the cutscenes' dialogue actions (`dialogueactions.asm`); the swaps a room applies as it loads don't go through it. It saves the count, queues the swap's blocks (counting them in the saved count), and at the end puts the saved count back (`:1118`). With the fix it also zeroes the count meanwhile, so an HBlank during the swap sends nothing and the queue stays whole.
- Without it, an HBlank that comes during the swap, while copies were already queued as it began (say the camera crossed a block edge that frame, before the entities' scripts ran: `gameloop.asm:32,37`), sends those, empties the queue, and the swap's remaining blocks are written from the buffer's start; the count put back is still the old copies plus all the swap's. The next HBlank, a frame later, sends that many entries from the buffer's start: the swap's later blocks, then entries no longer queued (the copies already sent, the swap's first blocks, and whatever the buffer held past them: earlier frames' copies, or the dialogue box's glyph pixels, which share `g_ScreenBuffer`, sent to the VDP as if they were copies), while those of the swap's first blocks that its later ones wrote over are never sent. On screen: blocks out of place (an old copy whose VRAM slot now shows another part of the map, or the swapped place's old look), garbage, and swapped blocks still showing their old look; they stay until the camera draws those places again or the room loads again. An HBlank during the swap with nothing queued as it began changes nothing (the count is 0), as does one after the swap's last block was queued with nothing more queued before the next. The fix leaves one gap: an HBlank between the save and the clear.
- Whether the HBlank lands inside `DoTileSwap` depends on how long that frame's code has run, to the 68000's cycle. The engine runs a frame's logic and then draws the map as it is, with no block queue, VRAM planes or cycle timing, so it can't tell when that would happen: it draws every swap as the game does when no HBlank lands in it, the same with either value. The value is kept as the release's (`AssetSource::GetTileSwapsClearPendingBlockCopies`, logged as the assets load when it is false), and liblandstalker doesn't write it back.

### Room effects

`rooms/room_effects.yaml` maps a room name (from `rooms.yaml`) to its effects:

```yaml
Room170:
  warp_pad: nole_warp             # Its warp pads take the Nole warp, out and in, whatever music plays
Room493:
  tile_animation_frame_count: 2   # Each of its tile animations runs with this many frames, whatever its own count
Room524:
  palette_animation:
    palette: LavaPaletteRotation  # graphics/palettes/<palette>.yaml: its steps
    slots: [8, 9]                 # The colours it writes: palette line * 16 + colour (0-63), or own colours (64-254)
    frame_delay: 16               # Game frames between steps
```

- **Read from the code:** liblandstalker reads the effects from the routines that hold them (`CheckAndDoLavaPaletteFx`, `LoadAnimTiles`, `HandleFloorWarpPad`), from a ROM or the disassembly; in the disassembly, an operand may be a `rooms.inc` constant, a number, or any value the disassembly's defines give. If one of the routines isn't the code liblandstalker knows, the exporter writes no archive and says which: nothing would say which rooms have that effect.
- **Warp pads:** a warp pad takes the player to the next room with an effect chosen in the room being left (`HandleFloorWarpPad`): the Nole warp out and in, in a room whose `warp_pad` is `nole_warp` (the only value); else the tree warp out and in, while `sound/room_music.yaml`'s `tree_warp_track` plays; else the pad's sweep of darkness out and the fade in.
- **Palette animation:** on each game frame whose count is a multiple of `frame_delay`, step `(count / frame_delay) mod steps` is written, its first colour to the first slot and so on. The count is the game's frame counter, which runs on whatever the player does (so the lava can be on any step when the room is entered); until the first step, and again from the first frame of a fade or a warp pad's sweep, the room's own colours show. While a room change stops the game, it doesn't step. The engine draws the room with palette line 0 alone, so slots 16-63 don't show yet. Slots 64-254 are own colours of the room's line (engine only, [Palettes](#palettes)), which may be listed with the game's in any order, or alone; they step on the same frames, over the room palette's own colours and the tileset's.
- **`graphics/palettes/<palette>.yaml`:** a palette animation's steps, each a list of colours, one for each slot (`"#RRGGBB"`, rounded to the Mega Drive's colours): the lava's is `LavaPaletteRotation`, liblandstalker's `RoomData::GetMiscPalette(LAVA)`, the game's 8-step table. The colour of a slot from 64 up is an own colour: `"#RRGGBB"` or `"#RRGGBBAA"`, shown as written. `LavaPaletteRotation` is the ROM's table, so an animation that uses it can't list own slots: give the animation a palette file of another name.

  ```yaml
  steps:
    - ["#B40000", "#FC9000"]
    - ["#900000", "#FC6C00"]
  ```

- **`graphics/palettes/KazaltWarpPalette.yaml`:** the Nole (Kazalt) warp's colours, in the same format, two colours a step: liblandstalker's `RoomData::GetMiscPalette(WARP)` (9 steps in every release). On each frame of the warp out's strobe and of the whole warp in, the effect writes step `(timer >> 2) & 7` to the room's colours 13 and 14 (`NoleWarpKazaltFlash`, `nolewarpfx.asm`), whatever else it does to the palette; its stars are drawn in those two colours. The engine reads it with the rooms and requires it, with at least 8 steps: without it, or with fewer, the archive loads without rooms, and the engine logs why.
- **`graphics/palettes/LabrynthLitPal.yaml`:** the palette a lit room loads (the Lantern), in a room palette's form (slots 2-14, 13 colours): liblandstalker's `RoomData::GetMiscPalette(LANTERN)`, exported and imported like the room palettes (a fixed 26 bytes, written only when changed). A lit room's own colours are its `room_palette`'s, with this palette's over them.
- **`rooms/room_palettes.yaml`:** `SetRoomPal` (`mapload.asm`), which every room load runs, read by its code by liblandstalker (`RoomData::GetRoomPaletteRulesYaml`, imported by `ApplyRoomPaletteRulesYaml`):

  ```yaml
  lit_palette: LabrynthLitPal                     # read-only: the lea's; a room whose lantern_flag is set loads it in place of its room_palette
  fixed_colours: {0: 0x000, 1: 0xCCC, 15: 0x000}  # every room palette's: 0 and 15 read-only (clr.w); 1 is move.w #$0CCC's operand
  ```

  Colour 1 is a Mega Drive colour (0BGR, each nibble even, 0 to 0xE) and is written back into the `move.w`; another `lit_palette`, a changed colour 0 or 15, or an unknown or missing key is refused. Written back, the lantern and Life Stock flag tables keep the game's order (an added room goes last). The engine makes every room's palette with `fixed_colours`, and reads the lit palette with each room that has a `lantern_flag`; it requires the file with the rooms: without it the archive loads without rooms, and the engine logs why. A room whose flag is set shows in the lit palette from every load (a door, a fall, a cutscene's, the menu's close); the Lantern's own room from the menu's close, which loads it again. The game skips loading a palette it has already, so there a door from a lit room to an unlit one of the same palette leaves it lit; the engine doesn't.
- **Limits:** the game's routines test one room each, and liblandstalker refuses values they can't hold when it writes them back into a ROM (one room per effect, the lava's table, `frame_delay` 8, 16 or 32, two slots). The engine reads any: any rooms, any number of slots (1 or more, different, 0-63 or 64-254), `frame_delay` 1-65535, 1-256 steps, frame counts 1-255. It refuses an unknown room or key, a room or a key given twice (then it loads without rooms, saying why), and a room whose palette animation's steps don't have a colour for each slot.

### Room actions

`rooms/room_actions.yaml` is the game's per-room fixups as data: `DoCustomRoomActions` (`customroomactions1.asm` and `customroomactions2.asm`), a chain of guarded branches the game runs as a room's entities spawn, after `InitialiseSprites` and before the flag tables (`CheckFlags`). liblandstalker writes it (`RoomActions::ToYaml`, `ScriptData::GetRoomActionsYaml`), reading each release's chain and the disassembly's by shape; every release, and the disassembly, gives the same 36 entries.

```yaml
room_actions:
  - original_room: Room630           # Run when g_OriginalRoom is Room630 (the room asked for at the last room change that wrote it)
    continue: true                   # The chain goes on to the next entry (default: it ends at the first met guard)
    do:
      - clear_flag: 0x14B            # MERCATOR_CASINO_ADMITTED
  - room: Room426                    # Run when the room entered is Room426
    if: {not: {player: {y: [0x22, 0x27]}}}
    then:
      - hide: [0, 1]
  - room: Room449
    if: {flags: {set: [0x016]}}      # GUMI_LANDSLIDE_CLEARED
    then:
      - set: {entity: {slot: 1, cell: [0x21, 0x19], z: 0x00}}
  - tree_warp_clearing: {music: 0x1D, flag: 0x127, scan: 15}
```

The entries are run in the file's order. Each has one key:
- `room: Name` (the room entered: the story's variant loaded) or `original_room: Name` (`g_OriginalRoom`: the room asked for at the last room change that wrote it, before the story chose a variant; a warp straight into a variant writes the variant, and the debug room stepping leaves it as it was), a `rooms.yaml` name, and one body: `do: [actions]`, or `if: test` with `then: [...]` and optionally `else: [...]` (the same as `do: [{if, then, else}]`), or `lua: |` (a mod's Lua body; see below), or `raw:` (below). A met guard ends the chain after its body unless `continue: true`.
- `tree_warp_clearing: {music, flag, scan}`: on a room entered while `music` plays (the previous room's track: the game's music changes later), that isn't a big-tree room (`has_warp_tree`), with flag `flag` set, every hostile, not invincible entity among the first `scan` slots is hidden, the walk stopping at the end of the list; the chain then ends, unless the walk went through all `scan` slots. Its `music` and `flag` are this code's own: `sound/room_music.yaml`'s `tree_warp_track` and `rooms/tile_swaps.yaml`'s `gate_flag` hold the same values for other code (archive_check warns if they differ). The big-tree rooms it skips are `has_warp_tree`'s: the file doesn't hold them.

Tests and actions are the conditions' (`behaviours/conditions/` above), with these differences:
- **Tests:** no `self` (no entity is waiting) and no `memory`; an entity's placed fields (`floor`, `on_floor`, `ground_type`, `hitbox_z_end_low`) can't be read (the entities aren't placed yet). Two tests of their own: `flag_number: {low: id, bits: n, value: comparison}`, the number flags `low` to `low + n - 1` make, `low` the least significant (`n` 1-16; e.g. room 694's `{low: 0x09D, bits: 3, value: {min: 3}}`: flags `0x09D`-`0x09F` as a number at least 3), and `pad: {port: 2, state: s}`, the second controller's state byte equals `s` (the game reads it in one room; the engine never holds it). `port` must be 2: the game's chain tests the second controller alone, and the first's buttons as a room loads aren't kept, so a test of port 1 is refused.
- **Fields:** `hidden` (StateFlags bit 0) and `behaviour_word` (the word at `$2A`, BehavParam:BehavCmd) are a room action's alone, and `set` writes an entity's `cell`, `z`, `facing`, `parked` (`x` only), `hidden` and `behaviour_word` as well as the conditions' three, values not just `true`: `set: {entity: {slot: 7, cell: [0x1F, 0x23], z: 0x10, facing: NW}}`. A cell's X must be below `0x7F` (`0x7F` parks it), its Y at most `0xFF`. Fields are written in the table's order whatever the YAML's.
- **Actions:** no `sound`; `set: {playback: {word: n}}` writes the controller playback word; `end_list: k` writes `$FFFF` to slot `k`'s X/Y, ending the room's entity list there (every later walk of the list stops at it); `retype: {slots: [k...], type: t, graphic: g, palette: p, height: h, rotation_and_size: r}` gives each slot a new entity type and look (the game's chickens race in room 665).

**How the engine runs them.** Every room load runs the chain over the entities' spawn records (`RoomSession`: after `InitialiseSprites`, before the flag tables and `InitSpritePositions`; a mod's `lua:` entries in their places, then its Lua `room_spawn` hook, still before the tables), the debug loads too (Page Up and Down, a flag toggled), which log each flag an entry changed; the debug keys that step through a room's flags list those its entries test or write. The keys are the room loaded (the story's variant), `GameState`'s original room and the previous room's track (`g_BGM`, as the room's music starts after); the second controller is never held. What the entries write is what the game's code writes: a facing poses the entity for it (`SetSpriteRotationAnimFlags`), a retype doesn't (its pose and animation flags stay as it spawned, as do its stats, interact flags and script; it is drawn with its new sprite, in its new type's colours on line 3, its size and height the record's, and its AI follows the new type), a cleared `behaviour_word` is what its script starts with, and `Init*` (where `ResetToInitParams` takes it back) stays as it spawned. The tree-warp clearing's full walk of `scan` slots, after which the game's later entries would write past its sprite table, is logged; the engine writes the slots they name.

**`raw:`.** An entry whose code liblandstalker can't read as data is kept as `raw: {reason: why, bytes: "XXXX XXXX ..."}` (a ROM's) or `raw: {reason: why, asm: | ...}` (a disassembly's text), so that the archive can still be written back. The engine refuses to play an archive with a raw entry, saying which entry and why (`GameRoomActions`).

**Lua.** A `lua: |` entry's body is a mod's (engine only: ROM and disassembly write-back refuse it): the body of a function of `room` and `original_room`, run in its place in the chain with the `room_spawn` API ([lua_api.md, Room spawn](lua_api.md#room-spawn)), its key and `continue` the chain's like any entry's. A mod adds, replaces and removes room actions by editing this file in its archive; there is no other way to cancel a stock entry.

```yaml
  - room: Room044
    lua: |
      if flag("KAZALT_WARP_OPEN") then entity(0):hide() end
```

Each runs as a Lua call over the room's spawn records: all or nothing (a failure's writes undone, logged, and the entry passed over at later loads of the session), on `lua.yaml`'s `limits.hooks.room_spawn` (else `limits.instructions`), sharing the load's dispatch total with the `room_spawn` hook. The flags it changes are logged on a debug load like an action's (and the `room_spawn` hook's after them). An archive whose Lua doesn't load (`lua/lua.yaml`) runs its other entries, and logs each `lua:` entry once. Its messages name it short: `Lua: room_actions.yaml: entry 36 (room Room044) (Lua) line 1: ...`.

**Reading and writing.** The engine reads the file strictly with the rooms and the state (liblandstalker's `RoomActions::FromYaml`): an unknown, repeated or missing key, an entry with no key or two, a room `rooms.yaml` lacks, two bodies or none, `continue` on a tree-warp or raw entry, any test, field or action not of the room actions' vocabulary, and a flag past `state/state.yaml`'s are refused, naming the file, the entry and the key. The game's own per-room fixups can't be left out of a game: an archive with rooms whose room actions can't be read (no file, or any of those) is refused when it is opened to play, with a message saying why (`GameRoomActions`; the tools still read the rest of it, and `GetRoomActionsError` says why). archive_check also checks that every slot an entry names is one of its room's entities (an `original_room` entry's: of every room standing in for it), and warns of a room keyed after the tree-warp clearing with as many entities as it scans (had it walked all of them, the game's next entries would write past the sprite table).

liblandstalker reads the chain from a ROM by shape, starting from `CheckFlags`' code, each entry's body matching exactly one of 25 templates byte for byte apart from its values (`RoomActionTemplates.inc`, generated by `tools/gen_room_action_templates.py` from the disassembly and `tools/room_action_templates.yaml`), its branches landing on the template's labels or `_Done`, its calls on the release's routines (`HideSpriteAtD0`, `MoveSprite`, `SetSpriteZ`, `SetSpriteFacing`, `HideSprite`, `SetSpriteRotationAnimFlags`, checked by their bytes too). A disassembly's text is matched the same way. Writing back into a ROM takes new values only, into the code they were read from (the same entries, in the same order, of the same shapes); it refuses, naming the entry and saying why, anything else, including values a template ties together (`where`: e.g. a slot's hide and move in one entry). The big-tree list's address and count sit in the tree-warp clearing's code but are `has_warp_tree`'s: writing a ROM refuses another number of big-tree rooms. Writing into a disassembly splices the text: an unchanged entry keeps its text, a changed one keeps its text with new operands, a moved one keeps its text with its `bne` retargeted, and a new one is written from its shape's preferred template; a `lua:` or ROM-raw entry is refused before any file is written, and the big-tree count is written with the list (`move.w #count-1,d7`). The two files are written by one writer, and only when changed; changing them both as data and as text before a save is refused before any file is written. Writing the stock file back over an edited disassembly gives the original bytes when the edit kept every entry (values changed, entries moved); an entry that was removed and comes back is written afresh (its guard a `bne.w`), so it reads back the same but its bytes may differ.

### View masks

`rooms/view_masks.yaml` lists, per room, rectangles of its map's blocks that the engine doesn't draw. Rooms keep the sources of their tile swaps ("stashes": a door's other state, a broken wall, a bridge) in parts of the map the game's camera, which follows the player, never shows; the engine's view can be bigger than the game's 320×224 screen, and would show them. The game has no such list (it never needs one): liblandstalker keeps the game's (`ViewMasks::GameList`, `landstalker/src/rooms/ViewMaskData.inc`) and writes it for each release and the disassembly (`ViewMasks::ForGame`, `ToYaml`): the rooms of it that have tile swaps and whose map holds all of their rectangles. That is 98 rooms and 357 rectangles in the US, European, German and French releases, and 97 and 356 in the Japanese release and the beta, whose Room698 has neither the swap nor the map rows its stash is in. A mod that changes a room's map can change its entry here.

```yaml
Room001:  # Swamp Shrine/1F/001 Room with Platforms and Locked Door (a comment: the room's label)
  - {x: 50, y: 11, width: 7, height: 6, layer: both}
Room143:
  - {x: 47, y: 16, width: 12, height: 13, layer: foreground}
  - {x: 25, y: 29, width: 36, height: 28, layer: foreground}
```

- **A rectangle:** `x`, `y` (its first cell), `width` and `height` (in cells, 1 up; whole numbers, in decimal or as hex with `0x`), every key required, in the room map's cell space (the space its tile swaps' `map` rectangles use: the map's `left` and `top` included), and `layer`: `foreground`, `background` or `both`, the layers whose blocks in it aren't drawn. A room has one or more; they may overlap. An empty file, or `{}`, masks nothing.
- **What it does:** the view draws the room with each masked block blank (block 0), whatever the map holds there, its tile animations too; nothing else reads the file: the map, the heightmap, the swaps, collision and the entities are as the room has them. A swap that copies a stash onto the floor shows it there as ever (no rectangle may hold a cell a swap writes). **M** turns the masks off and on.
- **Refused:** the engine reads it with the rooms and requires it. It refuses, naming the file and the line, a missing file, a room `rooms.yaml` lacks or one named twice, an empty list, an unknown, missing or repeated key, a value out of range (`x`, `y` 0-511, and a rectangle ending by 511) or more than 256 rectangles in a room; the archive then loads without rooms, saying why. As a room loads, a rectangle not wholly inside its map (as its swaps grew it) or holding a cell, in a layer it masks, that one of the room's swaps writes is refused, naming the file and the room: that room doesn't load.
- **The game's list:** made, for each room with tile swaps, from what the game can show of it: the cells the player can reach (from the room's warps and entities, through passable cells and those a swap's heightmap copy makes passable), at every sub-position and height, a jump's rise included; round each, the game's 320 pixels across and the lines it shows its map on (24-184 of its screen, 184 in part), 4 more below for the Gaia Sword's quake, a pixel more each way for the scroll's rounding, and in a tree-warp room as far again each side as the warp's waves draw. The blocks of the swaps' sources, and of the rest of their stashes, that the game shows no pixel of are masked, merged into rectangles; a block the game shows any pixel of isn't (a block with an animated tile counts as drawing all of its square). So a room drawn at 320×224 is unchanged on the lines the game shows its map on, and a stash the game shows part of keeps those blocks. Room143 (the intro's giant bird) masks its foreground alone: its background there is the sea, kept whole. The engine's tests hold the list to that (`view_masks_check`: no masked pixel may be one the game can show) on each release's archive, and count, for information, the pixels left drawn of the swaps' sources and of the other blocks beside the masks.

## items/

The game's item use as data: `UseItem` (`itemdispatch.asm`), the handlers its `PreUseItemTable` names (`itemuse1.asm`, `itemuse2.asm`), `RunItemPostUse` and its `PostUseItemTable` (`itempostuse.asm`), and the menu's extra texts (`ItemMenuSelect`). liblandstalker writes them (`ItemUse::AllToYaml`, `ScriptData::GetItemUseYaml`), reading each release's code and the disassembly's by shape; every release, and the disassembly, gives the same 23 files (the US gives Item032 a `clear` of flag `0x130` the JP and BETA haven't).

### item_use.yaml

The module file: what the handlers share.

```yaml
NothingHappened: 0x16                # ReturnFailure's string
MenuText:                            # ItemMenuSelect's extra text, printed after the use string
  - Item: 0x30
    ExploredPercent: {String: 0x19, Flags: 643, Start: 3, Scale: 100, Divisor: 642, Cap: 100}
  - {Item: 0x18, String: 0x1A}
  - {Item: 0x24, String: 0x1B}
Helpers:                             # code more than one handler runs (call: {helper: name})
  ekeeke_heal:
    File: itemuse1
    After: Item000
    Do:
      - health: {add: {max_health: {shift: 1}, at_least: 0x0A00}}
Tests:                               # the game's tests the handlers call, and their operands
  lantern: {File: itemuse1, After: Item026}
  life_stock_nearby: {File: itemuse2, After: Item053, Item: 62, Slots: 15, Sound: 0x69}
Unreachable:                         # code no table entry reaches, kept for the write-back
  - {File: itemuse2, After: Item028, Size: 20}
```

`ExploredPercent` is SetNumber's value for string `0x19`: `(rooms visited + Start) * Scale / Divisor`, at most `Cap`, the rooms counted over the first `Flags` of `RoomVisited`. `File` and `After` place the code in the disassembly's text for the write-back.

### use/Item\<NNN\>.yaml

One file per item with a handler, `Index` its id (0-63: the inventory's), `Pre` the `PreUseItemTable` handler (run by `UseItem` as the menu's use string has been answered) and optionally `Post` (`PostUseItemTable`'s, run by `RunItemPostUse` after the menu has closed and the room faded in, if `Pre` ended with `succeed: post`).

```yaml
Index: 49
Pre:
  Do:
    - require: [{flags: {clear: [0x006]}}, {room: Room433}, {player: {x: {max: 0x0F}, y: [0x19, 0x1B]}}]
    - succeed: post
Post:
  Do:
    - sound: 0x59  # <59> Rumble
    - tile_swap: 0
    - wait: 31
    - tile_swap: 1
    - set_flag: 0x006  # SWAMP_SHRINE_OPENED
```

A pass has one body: `Do: [steps]`, `Lua: |` (a mod's, below) or `Raw:` (below), and optionally `Data: {name: [bytes]}`, tables its `table` values index. Steps, run in order:
- `succeed` (`ReturnSuccess`), `succeed: post` (`ReturnSuccessAndEnablePostUse`: bit 7 of `g_ItemBeingUsed` armed), `fail` (`ReturnFailure`: `NothingHappened` printed); a pass that runs off its end succeeds.
- `require: test` (if it doesn't hold: `fail`), `if: test, then: [...], else: [...]`, `let: {name: value}`, `call: {helper: name}`.
- `wait: n` (frames: `Sleep(n - 1)`), `sound: n`, `set_flag: id`, `clear_flag: id`, `consume` (`ConsumeItem`, 2 frames), `message: string` (into the menu's text box, waiting for its prompt), `set_item: {item: value, count: n}` (`SetItemQuantity`, clamped to the item's maximum), `health: {add: value}` (`AddHealth`), `inflict: ailment | {local: name, mask: m}`, `set: {...}` (`status: {poison: false}`, `golden_statue_timer: n`, `room`, `player: {cell, position, no_draw, health, ground_height}`), `tile_swap: n` (`DoTileSwap((n + 1) * 8)`), `drain_health_for_gold: {step, gold, floor, sound, wait}` (the Pawn Ticket's loop), `light_room`, `queue_gaia_attack`, `unlock_door`, `fade: {out: dark}`, `load_room: {display: fade_in, bell: bool}`, `restart_bgm`, `dialogue: id`.

Tests: a list (all), `any: [...]`, `not: test`, `flags: {set: [...], clear: [...]}`, `player: {x, y, floor, status, ground_type: comparison}`, `room: Name` (`g_CurrentRoom`, a `rooms.yaml` name), `{local: name, <comparison>}`, `any_hostile_enemies`, `locked_door: unlockable`, `lantern: unlit`, `life_stock_nearby` (`CheckForLifestock`: the first `Slots` entities, a placed item `Item` or a chest holding it; it plays `Sound` when found). A comparison is `n`, `[min, max]`, `{min}`, `{max}`, `{one_of: [...]}`, `{any_bits: m}` or `{mask: m, equals: n}`. Values: `n`, `{random: n}` (0 to n - 1), `{player: position}`, `{local: name}`, `{table: name, index: {local: name, plus: k}}`, `{max_health: {shift: k}, at_least: m}`.

**How the engine runs them.** Choosing an item in the menu prints its use string; then its extra text (`MenuText`) if it has one, answered with B or Start held skipping the use (no `UseItem`, no post-use: the game's `ReadMenuExitButtons`); then `UseItem` sets `g_ItemBeingUsed` and runs `Pre` a frame at a time in the menu, its texts in the menu's text box (`items/ItemUseRunner`). An item with no file prints `NothingHappened`. The menu then closes (`_cmReload`: black for `LoadRoom`'s and `InitRoomDisplay`'s 16 frames plus what the engine's load frames allow for unpacking, 19 in every room, `RoomSession::GetReloadFrames`; the fade in; then `LoadMagicSwordGfx`'s frame, 2 with a sword); with `succeed: post`, `Post` runs next, as the room's frames, the player's controls back the frame it ends (`g_Controller1State` as the pass leaves it: nothing held, `_closeMenu` cleared it, or a dialogue's last read of the pad). A handler that needs what the engine doesn't do isn't run at all: the menu shows `Item N (Name) can't be used yet: needs ...`, nothing is consumed, and the log says so once a session (today none, with the archive's dialogue scripts); so is one with a `dialogue` that can't run (as a cutscene's: no such entry, or one needing what the engine doesn't run). The Lantern (item 26) runs: `lantern: unlit` is `CheckIfRoomIsLit` (the room has a `lantern_flag`, and it is clear), `light_room` sets that flag, and the menu's close loads the room lit ([`room_palettes.yaml`](#rooms)). The Short Cake (item 54) runs: a `Post`'s `dialogue: id` is `PostUseShortcake`'s `j_FlushDMACopyQueue` (a frame), then `j_PlayCutsceneScript`: the entry of [`dialogue/cutscene_dialogue.yaml`](#dialogue) runs as a cutscene's `dialogue:` does (in the script textbox, nothing set up before it, the Lua `dialogue` hook's kind 4 with the item), its waits and prompts read from the hardware pad (not the post-menu mask that hides the buttons held through the menu's close); the steps after it run in the frame its box is over in, and that frame goes on (`gameloop.asm:28` on) with the controls its last read of the pad left (the last wait's press: an A swings the sword, a B jumps, a direction turns and steps the player in it). A dialogue that stops with an error faults the pass (logged), nothing after it done. It runs where the archive has the dialogue scripts (the engine sets `CUTSCENE_DIALOGUE` with them; without them items 54 and 32 are refused as above). The Einstein Whistle (item 32) runs with it too: its `Post` loads a room and comes back. `let: {spot: {player: position}}` keeps the player's X, Y and sub-positions; `set: {room: RoomNNN}` writes `g_CurrentRoom` alone (a `room:` test reads it, the room shown stays) and `player: {cell: ...}`, `{position: ...}` and `{no_draw: ...}` the player's RAM, at once; the view and the sprites drawn stay as they were until the next load, as the game scrolls only in its loop and as a room is displayed (`RoomSession::GetCameraAnchor`). `fade: {out: dark}` and `load_room: {display: fade_in, bell: true}` are `WarpToRoom`: `FadeOutToDarkness` (21 frames, the screen blanked after them); `LookupWarpDestination` at the player's cell (a warp there wins over the room written; the whistle's cells have none), `LoadRoom_0` with mode 0 (the height above the floor kept, the room's music started), black for the engine's load frames, then `FadeInFromDarkness` (21). `bell` is `CheckBell`, as the fade in's last wait returns: with the Bell ever carried (`player_actions.yaml`'s `room_change`), `life_stock_nearby`'s scan and chime. `restart_bgm` queues `g_BGM` again. A room that can't load ends the pass with the error. The Lua hooks see each load: `room_leave` for each room left, `room_load` only for the room a game frame next runs in (564 again, never 560). The Key (item 50) runs: `locked_door: unlockable` is `CheckUnlockDoor` (the room's first `flags.locked_doors` entry, its flag clear: Room 210 has a sprite door's floor, `0x27`, and no entry, so the Key prints `NothingHappened` and is kept); `unlock_door: sprite` is `UnlockDoor`: that entry's flag set, then the list ends at its door entity (`$FFFF` over its slot's X:Y: the door and every later entity out of the room, see [rooms/](#rooms)), no ground refresh; `unlock_door: {tileswap: player.ground_type-26}` is `UnlockDoorTileSwap` with the ground type less the base (26, `subi.b #$1A`): the room's first `flags.locked_door_tileswaps` entry of that id (`(type - base) * 8 + 8`, as its byte's `& 0x78`), its flag set and its swap applied at once, nothing at all with none (the Key spent: Rooms 159 and 226); then `set: {player: {ground_height: from_heightmap}}` reads the ground word again from the swapped heightmap, so the player walks out through an opened door from the next frame. The menu can't be opened on a sprite door's floor while its door walk's controller playback runs (`HandleFloorDoorSE`/`SW`: its sub-cell position past 9, facing out): the playback holds the pad, Start included. The Statue of Gaia (item 19) runs (CB11): `any_hostile_enemies` is AnyHostileEnemies over the room's sprites, and `queue_gaia_attack` sets g_GaiaAttackQueued's bit 0, which the next HandleAttack (the rest of the menu's frame) takes for the quake (`combat.yaml`'s `quake`). The Death Statue (item 44) runs (CB5b): its curse is the church's to cure (`dialogue/shops.yaml`'s status-cure records, `CurePalette`). The Golden Statue (item 20) runs: its `golden_statue_timer` is the one the sword charge counts down (`player_actions.yaml`'s `sword`).

**`Raw:`.** A pass whose code liblandstalker can't read as data is kept as `Raw: {reason: why, bytes: "..."}` (a ROM's) or `Raw: {reason: why, asm: | ...}` (a disassembly's), for the write-back. The engine refuses to play an archive with a raw pass (`GameItemUse`), naming the file.

**Lua.** A `Lua: |` pass is a mod's (engine only: write-back refuses it): the body of a function of the `item` table, run in one call as the pass starts, with the API of [lua_api.md, Item use](lua_api.md#item-use).

```yaml
Index: 52
Pre:
  Lua: |
    if game.health >= game.max_health then return item.fail() end
    game.add_health(0x200)
    item.consume()
    item.succeed()
```

**Reading and writing.** The engine reads the module file and every file of `items/use/` strictly with the rooms and the state: an unknown, repeated or missing key, a file in a subfolder, an id past the inventory's 64, two bodies or none, a room `rooms.yaml` lacks, a flag past `state/state.yaml`'s and any step or test not of this vocabulary are refused, naming the file and the key. An archive whose item use can't be read can't be played (`GameItemUse`; `GetItemUseError` says why). liblandstalker reads a ROM's handlers by shape (`ItemUseTemplates.inc`, generated by `tools/gen_item_use_templates.py` from the disassembly and `tools/item_use_templates.yaml`), each a whole handler body matching one template byte for byte apart from its values, its calls on the release's routines. Writing back into a ROM takes new values only, into the code they were read from; writing into a disassembly splices the values into the text, the `FIX_WHISTLE_CHECK` build option's lines in Item032 included, and refuses a change of structure (a step added, removed or of another kind), before any file is written; files are written only when changed. The US Item032's `clear` of flag `0x130` is that option's code as the US ROM was built.

## cutscenes/

The game's cutscene actions as data: the `CSA_xxxx` handlers `ProcessDialogueScriptAction` dispatches (`dialogueactionjumptable.asm`'s 347 slots, `dialogueactions.asm`), started by the entity scripts (`StartLoCutscene` 0-255, `StartHiCutscene` 256 up) and the dialogue scripts, and the module's shared subroutines (`dialogueactionshelpers.asm` and those in `dialogueactions.asm`). liblandstalker writes them (`Cutscenes::ToYaml`, `ScriptData::GetCutsceneData`), reading each release's code and the disassembly's with statement templates; every release reads with no `Raw`, and the six differ only in `Cutscene135` (the Armlet's hidden entities: `[9, 11]`, JP and BETA `[9]`) and `Cutscene340` (the ending: `coin_gold` `{amount: 13, add: true}` US and EUR, `{amount: 13, add: false}` FR and DE, `none` JP and BETA; `pose_target` `caller_a0` with `FIX_GOLA_BUG`, else `rom_address`).

### Cutscene\<NNN\>.yaml

One file per handler, `NNN` its index in decimal (`Cutscene000` to `Cutscene346`, no gap), with one body: `Do: [steps]`, `Lua: |` (a mod's: engine only) or `Raw:` (code liblandstalker couldn't read: `{reason, bytes}` a ROM's, `{reason, asm}` a disassembly's). A `Lua:` body (API 12) runs as a coroutine on the archive's Lua host wherever the steps' would ([lua_api.md, Lua cutscenes](lua_api.md#lua-cutscenes-api-12)): its waits are the steps' frozen frames, a part of it that fails undoes its writes and stops the caller on its record (`Stop::FAULT`); liblandstalker never writes one to a ROM or the disassembly, and the intro's end (`intro_end`) can't be one.

```yaml
# cutscenes/Cutscene275.yaml (CSA_0113)
Index: 275
Do:
  - set: {room: Room148}
  - set: {player: {cell: [0x20, 0x26]}}
  - set: {player: {sub: [0x08, 0x08]}}
  - set: {player: {facing: SW}}
  - clear_flag: 0x13B  # INTRO_IN_PROGRESS
  - set: {player: {z: 0x0090}}
  - fade: {out: dark}
  - load_room: {display: start_game}
  - abandon
```

Steps, run in order (the vocabulary `Cutscenes::StepNames` lists):
- Text: `dialogue: id` (`LoadCutsceneDialogue`), `dialogue: {id, hold: n}` (`ShowCutsceneDialogueAndWait`: shown, held n frames, `Sleep`'s d1 + 1: at least 1), `dialogue: {local: d0}` (the id a register holds: `Cutscene050`, `266`, `344`), `textbox: clear | open | display` (`clear`: `j_ClearTextbox`, the box emptied and closed, its up bit cleared, no frames when it is already down; `open`: `CSA_0058`'s `SetUpTextbox`, the box shown without the up bit; `display`: `CSA_0059`'s `SetUpTextDisplay`, the box hidden, the up bit kept, so a later `clear` still takes its frames).
- Flow: `if: test, then: [...], else: [...]`, `wait: n` (frames: `Sleep(n - 1)`), `wait_until: test` (a frame at a time), `repeat: {count: n, do: [...]}` or `{until: test, do: [...]}`, `let: {d0: value}` (a register's value: `{from: place}`, `{local: d1, and|or|xor|add|sub|shl|shr|times: v}`, `{local: d1, extend: w | l}`, `{local: d1, negate: true}`, `{random: n}`; `saved_d0` ... `saved_d7` are the copies a `movem` keeps for a restore into another register), `call: Cutscene346 | {helper: name}`, `goto: Cutscene346 | {helper: name} | {cutscene, at: label}` (the body ends), `label: name`, `return`, `abandon` (the caller's registers popped: the dialogue script ends here, as after a room load).
- State: `set_flag`, `clear_flag`, `take_item: item` (`CheckAndConsumeItem`), `gold`, `health`, `set: {...}` and `add: {...}` on `room`, `original_room`, `music`, `number`, `status`, `locks`, `playback: {word}`, `player`, `self` (the talking entity, a5), `entity: {slot: n}`, `flag_number: {low, bits, value}` (a flag byte as a number) and `ram: {name}`; `hud: mark | refresh | health | ekeeke | {fill, words}`.
- Entities: `hide: [slots] | self`, `handover`, `skip_records`, `set_behaviour`, `for_each_entity: {from, count, do}` (`each`), `rotate`, `refresh: idle_pose | pose_target | {idle_frame: self | player | slot}` (`ForceIdleFrame` on the entity the code last pointed a0 at; `pose_target` only where the code leaves a0 unknown, after the ending's `EndingSequence` in `Cutscene340`: with a0 pointed at an entity, `ori.b #(1<<AC_FRAME_DIRTY),AnimCtrl(a0)` reads as that entity's `set: {player: {frame_dirty: true}}`, as in `Cutscene047`, `067`, `194` and `198`), `respawn: each` (CSA_0157, `Cutscene343`: the entity's X:Y, SubX:SubY, RotationAndSize:Height and Z from its Init fields, its box recomputed; its script, speed, flags, action and fall stay. The test `placed` after it is ValidateSpritePosition's of **the cutscene's caller**, not of the entity moved: in the chicken toss always valid, so a chicken comes back and counts even where another one stands. When the caller overlaps the player the `for_each_entity` ends after that entity's steps, the routine leaving the game's loop counter at 0), `swap_appearance`, `open_door: {cell}`, `tile_swap: n` (`DoTileSwap((n + 1) * 8)`), `friday: {current, next} | hide`, `playback: {start}`.
- Sound and screen: `sound: n`, `restart_bgm`, `restore_bgm`, `fade: {out: dark | white | black} | {in: ...}`, `darken: {steps} | prepare`, `visual_effect`, `palette: player | equipment | restore`, `redraw` (`| full | dma`), `load_room: {display: plain | fade_in | start_game, bell, reload_graphics, lookup_warp}` (must be followed by `abandon`, the ending or the credits).
- Set pieces (a whole routine as one typed step with its values): `retype_enemy` (Fahl's duels, CB13: CSA_0031 `{slot: 0, speed, hostile: true, by_wins: 0x1D0, sound, run_ai: true, enemies: [0x04, ...]}`, the entity slot given Speed, IF_HOSTILE in InteractFlags and InitInteractFlags, IF_TALKABLE cleared, and the type `enemies` (FahlEnemyList, 50 in every release) has at the flag byte `by_wins` / 8 (a flag number: the wins byte, g_Flags + $3A), its enemy stats, then `_fahlApplySprite`: GetSpriteDims on the d0 GetEnemyStats leaves (twice the stats' drop chance index, or the type without stats: that sprite's size ORed into RotationAndSize, its Height; no hitbox), the sprite's AnimFlags, the pose for its facing, its palette in its line, `sound`, RF_LAYOUT_DIRTY and LoadSprites; then RunEnemyAI_B on the caller with `run_ai`; a count past `enemies` is logged and nothing done, the game reading on into CSA_0032's code. CSA_0032's first step `{slot: 0, to: 0x01, hostile: false}`: BehavParam cleared, IF_HOSTILE cleared in both, the type `to`, its graphic, `_fahlApplySprite` on it, with CSA_0031's `sound`. The rest of CSA_0032 is the generic steps: `if: {player: {health: 0}}, then: [return]`, the wins byte counted (`add: {flag_number: {low: 0x1D0, bits: 8, value: 1}}`), at 5, 10, 20, 30 and 40 `let: {d0: dialogue}` and `goto: {cutscene: Cutscene050, at: ask}` (the question only with health `0x00FF`; Yes returns), at 50 its dialogue and `goto ... at: end`: the flags, the health from `temp_health`, the HUD, the player's and the two slots' resets, `abandon`; a goto's local reaches its label: liblandstalker's check takes the locals every goto to a label of the same cutscene has), `motion_program` (Zak's flight, CSA_00B2: `{pair: self | index, hitbox_offset, program: [[routine, count]...]}`, the pair's boxes moved by `hitbox_offset`, then each routine 0-10 of CSA_00B2's table run count + 1 frames with ZakFlapWings, up to a count with bit 7 set; the engine runs it from CB12A, a frame a step. The routines are the step's own code: liblandstalker reads CSA_00B2 as this step only where the table and its routines are the game's shape (else raw, refused by name). ZakFlapWings is the helper `zak_flap_wings` (cutscenes/helpers.yaml, which goes to `flap_common`): the engine runs it inside the step, self the pair's first, so an edit of it changes the flight's flaps; a set without it, or with it raw, refuses the cutscene; a step of it that waits faults it), `sword_effect_tiles`, `heightmap` (CSA_014E, Nole's corridor: `{or: v, columns: [[x, y], [x, y], [x, y]], rows: 17}`, `v` ORed into the heightmap words of three columns of 17 cells from each `[x, y]` down, the cells in the game's map space (g_HeightMap's cell + 12, as `Player_X`/`Player_Y`: liblandstalker's `heightmap_cell` hole, an address of g_HeightMap read as its cell, 74 words a row); the engine runs it from CB12B: `heightmap: {or: 0x4000, columns: [[29, 34], [29, 35], [29, 36]], rows: 17}` marks map column 29's rows 34-52), `intro_text`, `island_map`, `lithograph`, `shop_event: welcome | farewell | steal` (RunShopWelcome, RunShopFarewell and RunShopSteal, jumped to: the cutscene ends with it; see [the shops' events](#player_actionsyaml)), `ending: {coin_gold, pose_target}`, `credits`, `end_game`.

Tests: `flags: {set | clear: id}`, `yes_no: bool`, `friday: {current}`, `player`, `self`, `entity`, `{local: d0, <comparison>}`, `not`, `any`, `all`; comparisons as the conditions' (`n`, `{min}`, `{max}`, `{ne}`, `{one_of}`, `{any_bits}`, `{no_bits}`, `{mask, eq}`), and `{above: v}` / `{below: v}` (strictly, against a value read: `{from: ...}`, which can't be moved by one as a number is).

Field keys are the entity struct's (`entity.inc`) in snake case (`anim` is `AnimationIndex`, `frame` `AnimationFrame`, `health` `CurrentHealth`, `rotation` `RotationAndSize`, `behaviour_word` the BehavParam/BehavCmd word, `cell` / `sub` the X/Y and SubX/SubY words as `[x, y]`), the player's own RAM (`hurt_timer`, `pending_hit`, `special_animation`), and bits by the disassembly's names: `IF_` (`talkable`, `hostile`...), `init_` + `IF_` (InitInteractFlags), `RF_`, `CF_`, `AC_`; the action words' bytes are `ACTBH_` for their high byte (`damage`: QueuedAction's, `previous_damage`: PrevAction's) and `ACTB_` for their low byte (`jump`: Action1's), as a bit operation on memory reaches one byte.

**How the engine runs them** (`src/cutscenes/CutsceneRunner`, started by the entities' `StartLoCutscene` and `StartHiCutscene` in `RoomSession`: `src/RoomCutscenes.cpp`). A handler runs synchronously in the game, inside UpdateEntities; the runner runs it a frozen frame at a time: each frame it waits (`wait: n` n frames, a dialogue 1 + the box's frames, `hold: h` h more, an event's frames, `wait_until` a frame before each test) is a `Step` the caller ends with the VBlank side; the steps between two waits run in one `Step`, the last ones in the `Step` that ends it. The steps after a dialogue run in the `Step` that finds its box over, as the CSA's code goes on in the frame of the script's last VBlank (with a hold, that `Step` is the hold's first frame). Sizes come from the operands: a hexadecimal immediate of 2, 4 or 8 digits is a byte, word or long access (a `let` of one replaces only those low bits, as `move.b`/`move.w`/`clr` do: `let: {d0: 0x0000}` is `clr.w d0`); a decimal is `moveq`'s sign-extended long in a `let`, else the field's own size; `{local}` and `{from}` stores take the field's size (`cell`/`sub`/`anim`/`frame`/`z`/`health`/hitbox words, the rest bytes); comparisons are unsigned at the immediate's size or the field's. d0 starts as the dispatch leaves it (the id times 4 in its low word). `abandon` doesn't end the body: the steps after it run, and the caller's record is kept. The cutscene dialogue is the game's: the entry of [`dialogue/cutscene_dialogue.yaml`](#dialogue) runs on the talks' script runner in the script textbox (as `LoadCutsceneDialogue` runs it: nothing set up before it, so the box, the speaker, the items and the number stay as they were; its prompts answered by the hardware pad, `g_YesNoPromptResult` as it leaves it), the frames 1 (the flush) + the box's; the box is held from the cutscene's start to its end and nothing closes it at the end (the next talk or cutscene finds it as the cutscene left it). `textbox: clear | open | display` (`ClearTextbox`, `SetUpTextbox`, `SetUpTextDisplay`) and `set: {number}` (`g_PrintNumericDwordValue`) act on that box, their frames the box's. A cutscene whose dialogue can't run (no dialogue scripts or textbox, an id past the table, an entry needing what the engine doesn't run; a computed id needs every entry) is refused before any of it runs. A cutscene that needs a step the engine doesn't run (through its calls and gotos) is refused before any of it runs (a `Lua:` body is checked as it asks, and refused without the archive's Lua host). `cutscene_oracle_test` runs every handler of each release against the runner (frames, the routines it calls, the abandon and RAM).

In play, an entity's `StartLoCutscene` / `StartHiCutscene` holds the frame where its script stands (the game's handler runs inside UpdateEntities, :37): the entities before it have run, the rest of the frame waits. From that frame on each of the cutscene's frames is a frozen frame (`RoomSession`'s `Pause::CUTSCENE`): the pad isn't read, nobody moves, the sprite list stays the one the last full frame made until a `redraw` lists the sprites again (LoadSprites), while the frame counter, `g_RNG`'s VBlank step, the music, Friday's animation (and her sprite) and the cutscene's fades go on. On the frame after its last the caller's record is done and its next commands run that tick (`_runScript`'s ProcessNextCmdImmediately_2), then the entities after it. The world the steps act on is the session's: the flags, items, gold and health of the game state; sounds and the music (`restore_bgm` waits for the driver, as WaitUntilZ80Ready); entity and player fields by their `entity.inc` names (the hitbox and centre words as written, the X byte `$7F` parking the sprite and one with bit 7 set ending the room's entity list there, as the Key's door does ([rooms/](#rooms)), BehavParam and the command byte the script's; the player's `AnimCtrl`, `SpriteGraphic`, `SpriteType` and `AnimFlags` are their appearance, which the transformations write (`anim_ctrl: 0x8141`, a word, is the first two) and which stays after the cutscene; a new graphic is drawn from the next `redraw`, or from the end of the frame the cutscene ends in; the player's `QueuedAction` and `PrevAction` are their own action, which the frame's pose comes from: `damage: true` shows the damage pose for a frame, as `Cutscene087` does; a write of a field the engine doesn't keep refuses the cutscene before any of it runs: an entity's `SpriteGraphic`, `SpriteType` and `TempHealth`; the player's `CentreX`, `CentreY`, X and Y hitbox words, BehavParam/BehavCmd word, `RepeatCount`, `moved_dir` and Init* fields; either's `TileSource` and `Dialogue`; so does a player's field it reads that the engine doesn't keep; the slot after the room's last entity reads X and Y `$FF`, the list's end, which stops a `for_each_entity`); `hide`, tile swaps, doors, the visual effects, the fades (to and from darkness 7 x 3 frames, white 7 x 5, black 7 x 2, `darken` n x 21), the controller playback (`playback: {start}`, `set: {playback: {word}}`), the hand-over of a script (`handover`, `skip_records`, `set_behaviour`: a target stopped by the engine runs its new record); Friday (`friday:` writes her state, `wait_until: {friday}` polls it). `load_room` loads `g_CurrentRoom` (`set: {room}`, or its transition) as WarpToRoomNoFade does: LookupWarpDestination at the player's cell (unless `lookup_warp: false`), which on a warp writes `g_OriginalRoom`, the story's variant and the player's arrival; the engine's load frames (the door loads'); then the fade in. The view stays where it was from the first write of the player's place (`player`'s `cell`, `sub`, `x`, `y`, `z`) to that load, or to the cutscene's end: the game scrolls in its loop and as a room is displayed, not during a fade or an effect. The cutscene is abandoned after it (the room the caller stood in is gone): the frame goes on at :38 in the new room. `swap_appearance: [a, b]` (SwapSpriteAppearance; `[self, {self_plus: k}]` counts from the caller's index) exchanges two entities' looks: the frames built and the priority stored with them, the size and height, the facing, the sprite and its sheet, the palette and its line, the tile slot, the pose, AnimCtrl (its frame mark), AnimFlags and the SpriteType (the scripts' type, Dialogue & $3FF: the AI dispatch's, Lua's, the talk voice's), but not where they are or their scripts; a resting sprite keeps the other's priority until it is reloaded, moves or comes back on screen, two sharing a tile slot show the frame the last of them loaded, and the menu's close gives the tile slots out by index again (the swapped sprites kept). The player as an operand, an index the room hasn't, or another form is refused; a `self` one, known only as it runs, that names the player or no entity faults the cutscene (its caller stopped on the record, logged). `shop_event` takes the shop's text through the action button's sequence, the game stopped until its box closes; any other event (`pick_up`, `put_down`: the game has no such cutscene) is refused. A talk's cutscene (or `cutscene.start`'s) can't have either `shop_event` (it runs inside that sequence) or `respawn` (no caller to validate): refused, or a fault where only a Lua body's `cutscene.run` reaches it. A cutscene that a hostile entity's script starts inside its enemy AI's tick runs there, as the game's does (Room226's knight, `Behaviour161`): after it the script's tick goes on, then the AI's from its `on_tick`, then the entities after it (so does `PrintText`; [lua_api.md](lua_api.md), A held tick, says where an AI can't wait: the script then stops on the record). `load_room: {display: start_game}`, `hud: {fill}` and `refresh: pose_target` (the ending's, `Cutscene340`) are refused. When the archive opens, a cutscene or helper that names a field, a `set`/`add` target or value, a `ram:` name, a test, a dialogue key or a fade colour the runner doesn't know, or a dialogue at or past `dialogue/cutscene_dialogue.yaml`'s table, makes the engine play no game from it, naming the file and the step (`cutscene::CheckVocabulary`); liblandstalker's `Check` doesn't look at these. A refused cutscene stops its caller on the record, logged once, nothing of it run, as for a command the engine doesn't run. The guard on the controller playback's lock (`PlaybackGuard`) walks a cutscene as the engine runs it: one it can't run stops the walk; one that stops the playback, or starts a sequence that ends live, releases the lock; any other goes on past its record.

A talk's queued cutscene (a script's `Cutscene: n` or a character function's `QueueCutscene: n`, which `_processPendingDialogue` runs after the talk's script, at :31) has no caller, so one with a `self`, a rotation of the caller or a `handover` is refused. `abandon` is CSA_00D2's four pops: they drop the talk's frames, so the talker isn't turned back, `_talkFinish`'s masks and UpdateSwordCharge are skipped, and the frame goes on at :32 with `g_Controller1State` unmasked, as the talk's last read of the pad left it (a text's input wait or poll; :26's if none read it). A sign's talk pushes nothing for the pops: its `abandon` is refused. A talk's `load_room` runs only if every path from it reaches an `abandon`, and after it comes no `goto` and nothing that names the `talker` (`g_TalkingSprite`, a sprite of the room left); the frame then goes on at :32 in the new room, in the tick the load's frames are over. The paths go through branches, loops and helpers, whose `return` goes back to their call. A sign's and `cutscene.start`'s are refused any `load_room`. Of the 44 cutscenes the scripts queue, `Cutscene210` (the ship to Verla) alone loads a room or abandons, in every release.

### helpers.yaml

The module's shared subroutines, by name, each placed in the module (`File`: `DA` or `DAH`; `After`: the handler or helper it follows) for the write-back: a body that runs into the next routine ends with a `goto` it.

```yaml
Helpers:
  friday_wait:  # FridayWait
    File: DAH
    After: friday_cast_spell
    Do:
      - wait_until: {friday: {current: [PERCH, FLAP]}}
```

**Reading and writing.** The engine reads every cutscene file and `helpers.yaml` strictly (`CutsceneFiles`): a missing file (a gap), an unknown key, a step or test not of the vocabulary, a local read before its `let`, a `call` or `goto` of a cutscene, helper or label there isn't, a room loaded and not abandoned, a room `rooms.yaml` lacks, a flag past `state/state.yaml`'s, an item past the inventory's and `Raw` code are refused, naming the file; the rest of the archive reads (`GetCutscenesError` says why). liblandstalker reads a ROM's module from the dispatch's table to the module's end, decoding every routine, and a disassembly's three files with the same templates (`CutsceneTemplates.inc`, generated by `tools/gen_cutscene_templates.py` from the disassembly and `tools/cutscene_templates.yaml`): statement templates, longest first, then the structure (if/else, loops, calls) and the entity, flag and RAM writes. Writing back into a ROM takes new values only, into the code they were read from; into a disassembly, the values are spliced into the text (`$`hex with the value's digits); a change of structure (a step added, removed or of another kind, a new helper, Lua, a changed `Raw`) is refused before anything is written.

## dialogue/

The game's dialogue scripts as data: one script system for talking to characters, signs, shops, the cutscene actions' dialogue and the item post-use messages (`code/script/<lang>/`, `assets_packed/script/script.bin`, the interpreter in `code/scripthandling/`). liblandstalker writes them (`Dialogue::AllToYaml`, `ScriptData::GetDialogueYaml`), reading each release's ROM and disassembly by code shape (`DialogueCode.h`); every release reads with no `Raw`, and a disassembly reads as its ROM.

| File | Contents |
|---|---|
| `script.yaml` | The `Script` word blob, one entry per word (`Words:`) |
| `characters.yaml` | `CharacterScriptTable` (`Table:`, entry n = character n of the rooms' `characters` lists; 324) and the character functions (`Functions:`) |
| `cutscene_dialogue.yaml` | `CutsceneScriptTable` (`Table:`, by cutscene-dialogue id: the cutscenes' `dialogue: id`; 340) and its functions |
| `shops.yaml` | `ShopScript` (`Shops:`, 28 records), the shop functions (`ShopFunctions:`), `ShopSpecialItemsScript` (`SpecialItems:`, 19) and their functions (`SpecialItemFunctions:`) |
| `progress.yaml` | `GetFlagProgress`'s flag lists |
| `rules.yaml` | The interpreter's values, read from the release's code |

**Actions.** A table entry, a record's column and a statement's operand run one of: `{ScriptID: 0x10E}` (a word index into the blob: the run from there to the word with `End`), `{Jump: <function>}`, or the builtins `{Jump: ClearTextbox}` / `{Jump: GainItem}` (engine routines matched by their code). In the code each is a word relative to its site (the table's start, the special record's start, the inline block's, the `trap #1` word's own, a local table's), which liblandstalker converts both ways.

**`script.yaml`.** One flow map per word, in blob order (the index is the word's identity: `ScriptID`s name it, and runs may be entered mid-way): `String: n` (the absolute `strings/main.txt` id: the word's 13 bits plus `rules.yaml`'s `StringsBegin`), `LoadItem: n` / `LoadGlobalChar: n` with `Slot: 0-3` (the text-item slot, 0-based: 0 is `g_CurrentTextItem`), `LoadNumber: n` (0-1022), `SetFlag: f` (below 1000), `GiveItem: ~` (1000), `GiveMoney: ~` (1001), `Special: n` (1002 up: `rules.yaml`'s `SpecialActions`), `SetSpeaker: c`, `SetGlobalSpeaker: c`, `Cutscene: n` (queues cutscene n, `cutscenes/Cutscene<NNN>.yaml`, to run after the talk); `Clear: true` clears the box after the word, `End: true` ends the run. The argument `$3FF` (an indirect value) is refused: no release uses it.

```yaml
# dialogue/script.yaml (US)
Words:
  - {String: 77, Clear: true, End: true}  # 0x0000, "? ERROR 7{5E}"
  - {String: 78, Clear: true, End: true}  # 0x0001, "{5B}May I help you?{5E}"
  ...
  - {Cutscene: 121, Clear: true, End: true}  # 0x00C4
  ...
  - {SetFlag: 0x1C6}  # 0x00FF
  ...
  - {LoadItem: 40, Slot: 0}  # 0x0115, Red{6A}Jewel
  - {GiveItem: ~}  # 0x0116
```

**Functions.** Flat, in code order, one list per code module: a function is the code from one label to the next. One whose last statement doesn't end it (`Return`, `Branch`, `ProgressDependent`, `DisplayPriceMessage`, `Shop`, `EndGame`) names the next function of its list in `FallsInto`; nothing else may follow. Names are generated, the same from a ROM and a disassembly: the function an entry runs is named after it (`Character<NNN>` decimal, `Dialogue<HHH>` hex, `Shop<room>_<Enter|Leave|PickUp|PutDown|Steal>`, `ShopItem<NN>_<PickUp|PutDown|Steal|ColumnXX>`), the other blocks `<owner>_<k>` in code order (the first owner in the order characters, cutscene dialogue, shops, special items). A function's `Raw:` (`{Reason, Bytes}` from a ROM, `{Reason, Asm: |}` from a disassembly) holds code no statement reads; the engine refuses an archive with one.

```yaml
# dialogue/cutscene_dialogue.yaml (US), the roulette
  - Function: Dialogue122
    Statements:
      - Action: {ScriptID: 0x9F7}  # "{5B}Welcome!{57}Let's play Roulette!{62}"
      - Let: {amount: 50}
    FallsInto: Dialogue122_1
  - Function: Dialogue122_1
    Statements:
      - Ask: {IfNo: Dialogue122_4}
      - RemoveGold: {Amount: {local: amount}, IfShort: Dialogue122_2}
      - Action: {ScriptID: 0x9FC}  # "{5B}Good luck!{5E}"
      - Branch: Dialogue122_3
```

Statements (each one idiom of the code):
- Text: `Action: action` (`trap #1`), `Question: {Prompt, OnYes, OnNo}` (`HandleYesNoPrompt`), `SetFlag: {Flag, OnClear, OnSet}` (`SetFlagBitOnTalking`: OnClear the first time, setting the flag), `CheckFlag: {Flag, OnClear, OnSet}`, `ProgressDependent: [{Quest, Progress, Action}]` (the last record whose threshold is at most the quest's progress byte), `RandomAction: [actions]`, `ClearTextbox`, `CustomItemAction: offset` (`trap #2`: the special record's column).
- Flow: `If: {Test, Goto}`, `Branch: function`, `Return`, `Ask` / `Ask: {IfNo | IfYes: function}` (`GetYesNoAnswer`), `Answer: yes | no | {local: x}` (the Yes/No latch), `Let: {name: value | yes | no}` (a local: d0, alive across `FallsInto` and `Branch` until something else loads d0), `Call: {Function, IfFalse}` (`bsr`; `beq`: the result is the last `If` test or `Answer` the callee ran).
- Tests: `{flags: {set | clear: [flag]}}`, `{item: {id, carried: bool}}`, `{item: {id, room_for: bool}}`, `{player: {status: {any_bits | no_bits: mask}}}`, `{flag_word: {word, min | below: n}}`; a value is a number, `{local: x}`, `{text_item: k}` (the text-item slot k) or `{record: offset}` (the special record's byte).
- State: `Do: [{set_flag: f}]`, `QueueCutscene: n`, `RemoveGold: {Amount: n | {local} | number | price | all, IfShort | IfPaid: function}`, `TakeItem: i` (one less if any; the item is the d0 the test before it loaded), `SetNumber: n`, `RemoveStatus: mask | {record: offset}`, `Save: [registers]` / `Restore: [registers]` (the code's pushes and pops: no effect, kept for the write-back; every path that returns restores what it saved).
- Shops: `DisplayPriceMessage: action` (FR, DE: five, by article), `Shop: {OnSalePrompt, OnSaleConfirm, OnNoMoney, OnSaleDecline}`, `Church: {NormalPriest, SkeletonPriest}`, `Price`, `ShopItemText: k`, `ByArticle: [5 actions]`, `NoMoney: on | off`, `ConsumeShopItem`.
- Sound and set pieces: `PlaySound: n`, `Sleep: n`, `RestoreBGM`, `RestartBGM`, `Fade: {out | in: black}`, `CurePalette`, `IslandMap: n`, `SpellbookEffect`, `SaveGame`, `EndGame`.

**`shops.yaml`.** A shop record has `Room` (a `rooms.yaml` name: `g_OriginalRoom`), `ItemMarkup` and `LifestockMarkup` (the bytes: sixteenths, the price is `price * markup >> 4`) and five actions (`OnEnter`, `OnLeave`, `OnPickUp`, `OnPutDown`, `OnSteal`); the game takes the first record for the room. A special record has `Item`, `Room` (omitted: any room), `OnPickUp`, `OnPutDown`, `OnSteal` and `Record:` (the columns past them by byte offset: an action, or `{Data: 0x0100}` a word the handler reads as bytes); the first record for the item and the room wins; its length is its last column's end, and the columns have no gap.

**`progress.yaml`.** `Quests: [{Quest: n, Flags: [{Flag, Progress}]}]`: per quest (its `g_GameFlagProgress` byte), the flags in code order; the first set flag gives the byte (none: 0). Recomputed at every `ProgressDependent`.

**`rules.yaml`.** `StringsBegin` (`DisplayTextFromScriptWord`'s `addi.w`: 0x4D, FR and DE 0x4E), `SpecialActions` (`ActionPointerList` from 1000: `{ReceiveItem: {Sound, String | FoundString}}`, `{ReceiveGold: {Sound, String}}`, `{PlayMusic: n}`), `YesNo` (`YesNoPrompt`: `Strings`, `TextX`, `CursorX`, `CursorY`, `CursorSize`, `CursorTile`, `BlinkStep`, `ConfirmSound`), `SpeakerName` (`HandleSpeakerName`'s form: `Newline`, `TalkMode`, `ResetItems`), `SkeletonPriestSprite`, `ErrorScripts` (`{Room, Slot, Speaker, Progress, Shop}`: the debug-mode error scripts), `TextboxWaitsForBlockCopies` (`ClearTextboxTiles`' wait: US, EUR, FR, DE; the engine never has copies pending, below), `NoMoney` (`{StopSound, RestoreSound}`: `NoMoneyEffect`'s sound before the palette darkens, $FE, and `RestoreFromNoMoneyEffect`'s after it brightens, $05, before RestartBGM; e.g. `NoMoney: {StopSound: 0xFE, RestoreSound: 0x05}`) and `SpellBook` (`SpellBook`, `script_visualfx.asm`, the Destel church's set piece; the same in every release):

  ```yaml
  SpellBook:
    Buffer: {Clear: 1120, Wave: 160}   # g_Buffer's words cleared (move.w #1119,d1; dbf); the wave's first (lea g_Buffer+$140)
    Wave:                              # _buildWaveTable's two runs (_spellBookWave, by the lea); the second sets these two, the rest carry on
      - {Phase: 0x0000, Step: 0x0008, StepGrowth: 0x0002, Amplitude: 0x0100, AmplitudeStep: 0x0004, AmplitudeGrowth: 0x0000, Count: 0x027F}
      - {AmplitudeStep: 0xFFF0, Count: 0x009F}
    Pulse: {Step: {Red: 1, Green: 0, Blue: 1}, Lines: 0x1, Sleep: 1, Steps: 8}   # _palAdd: d1 ($00BBGGRR, signed bytes), d2, d3, d4 + 1
    Frames: 960                        # the ripple's frames (move.w #959,d1; dbf)
    Rows: {First: 24, Count: 161, Shift: 8}   # the H-scroll lines rippled ((g_HorizontalScrollData+$60)/4; move.w #160,d2); asr.w #Shift
    Settle: {Step: {Red: 1, Green: 0, Blue: 1}, Lines: 0x1, Sleep: 1, Steps: 8}  # _palSubToSaved
  ```

  liblandstalker refuses (on read and write) runs that end past `Clear` (`Wave` + the two `Count + 1`), a ripple that reads past it (`Frames - 1 + Rows.Count`), rows past the H-scroll table's 256, `Shift` outside 1-8, `Steps` outside 1-128, `Lines` outside 0-15, `Sleep` outside 0-127 and channel steps outside -128..127. (Steps past 112 in the pulse, or under -112 in the settling, overflow the game's signed byte and give other colours there; the engine clamps them as it does any other.) The engine runs it by these values (`dialogue::SpellBookEffect`), the ripple over the whole room view: above and below `Rows` the same wave goes on, and each line moves to a part of a pixel. It shows the flash on palette lines 0 and 2 (the room's and the player's) only: with another bit in a `Lines` the set piece isn't run, and the engine logs why.

  `CurePalette` is the church cure's flash (`CurePaletteEffect`, `script_visualfx.asm`; the same in every release): two `_palAdd` runs, then `_palSubToSaved` back to the colours it found, with the same limits:

  ```yaml
  CurePalette:
    Lines: 0x5                         # d2: the palette lines (0 and 2), a bit each
    Sleep: 1                           # frames slept after each step (d3)
    Steps: 8                           # each run's (d4 + 1)
    Rise:                              # _palAdd's two runs: d1, as above
      - {Red: 0, Green: 1, Blue: 2}
      - {Red: 2, Green: 1, Blue: 1}
    Settle: {Red: 2, Green: 2, Blue: 2}   # _palSubToSaved
  ```

**The textbox and the sprites.** The engine draws the textbox over the room and its sprites, and every pixel of the box is opaque, so it hides what is behind it. The game's sprites always show over the window plane, which holds its box, so it needs masking sprites to hide them on the box's lines (`TextBoxSprites`, the sprite table's 3 to 6; the HUD's are 0 and 1): the engine has neither, and the archive says nothing of them. In a view wider than the game's the room and its sprites show beside the box.

**Release data the engine reproduces.** Every difference between the releases' cutscene dialogues is their data, and the engine runs each release's as it is, a bug included. In the beta, `Dialogue12B` (the Labyrinth's tree guard, `Cutscene312`) prints its "There's one lone tree..." run when `$0E0` is clear, but that run lacks its `End` bit (`code/script/en_beta/cutscenes/script_cutscenes.asm`: `XS_012B_2`), so the words after it run too: they set `$0E1` (`TALKED_RAFT_SON`) and print "You met my father...", with the latch still No. Spoken to before his father, the guard then finds `$0E1` set at every later talk, answers No ("I wish we could grow more trees..."), and `Cutscene312` never sets `LABYRINTH_TREE_GUARD_MOVED` (`$14C`): a beta game that does this can't pass him. The other releases' run ends there, as the `CD-14-tree-guard` scenario shows in all six.

The engine doesn't make `ClearTextboxTiles` wait for pending block copies (`TextPrinter::SetBlockCopiesPending` is never set): the game's queue (`g_PendingBlockCopies`: the camera's strips, `loadblockstrips.asm`, 12 a strip as the player's flattened position crosses a block edge, `playermovement.asm`; a door's `QueueClearMapBlock`, `spriterender.asm:1067-1089`; a tile swap's blocks, its count saved and restored by `DoTileSwap`) is emptied by the HBlank interrupt at the raster split's line (`interrupts.asm:10-29`: 184 in play, never while the box's line 160 is set). Whether copies queued in a frame are still pending when `ClearTextboxTiles` runs in that frame depends on whether the 68000 has yet reached the split's line, how long that frame's code has run to the cycle, as for the tile swaps' `FIX_TS_GLITCH` (above); the engine has no block queue (it draws the whole map) and no cycle timing, so it can't tell, and it doesn't guess: the box opens, clears and closes in the frames the game takes with nothing pending.

**Reading and writing.** The engine reads the six files and `strings/item_articles.yaml` strictly with the rooms and the state (`DialogueFiles`): a missing file, an unknown, repeated or missing key, a `FallsInto` that isn't the next function, a `Jump`, `Branch`, `Goto` or `Call` naming no function, a `ScriptID` past the blob or whose run doesn't end in it, a string outside `StringsBegin`'s range, a local read on a path with no `Let` for it, an unbalanced `Save`, a `Call`ed function returning without a result, a `CustomItemAction` column or record byte the record lacks, a room `rooms.yaml` lacks, a flag past `state/state.yaml`'s, an item past the inventory's and `Raw` code are refused, naming the file; the rest of the archive reads (`GetDialogueError` says why). liblandstalker reads a ROM from its code: the tables by the code that reads them, the blob from `FindShopOrError`'s inline `ScriptID 0` to `ProcessScriptWord`, the functions walked from every table word, inline jump and branch, the routines they call found by their own bytes (`DialogueHelpers.inc`, generated by `tools/gen_dialogue_helpers.py`); a disassembly with the same idioms over its files' text. Writing back into a ROM takes new values only (ids, flags, items, thresholds, amounts, sounds, the rules' values) into the code they were read from, refusing a change of structure and a value the code can't hold (`ErrorScripts.Shop` too: it is how a ROM's blob is found); into a disassembly, values are spliced into their operands (labels, symbols and comments kept) and a module, table or list whose structure changed is written whole from the statements' idioms, its labels kept; either way an unchanged archive writes nothing. The archive form written into a disassembly assembles to the original ROM in all six releases.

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

The engine requires every file above (both keys of `bank_mapping.yaml`, each file it names, the samples and both banks): without one, it plays no sound at all, and logs why, rather than leave a slot silent.

**How the engine plays them.** As the game does (`Trap00Handler`, `startup.asm`; `ProcessSoundQueue`, `interrupts.asm`; the same bytes in every release), every sound command goes the one way: `trap #0` puts its word (the param byte, then the id) in a queue of four (the fifth overwrites the fourth), and each VBlank sends one entry on to the driver (`src/SoundQueue.h`). Effects, music and the driver's commands are sorted only there:

- a track (below `$40`) is sent and pushed onto a stack of ten (`g_BGMStack`), unless it equals the stack's top, the music last sent: then it is dropped, its VBlank used up. The check is against the stack, never against `g_BGM`, the room's music;
- `$FD` fade out, `$FE` stop and `$FF` mute go straight to the driver and leave the stack as it was; `$FB` pops it and sends the track below again; `$F0` waits for the driver; `$FC` sets the music's level; bit 7 sends the param as the track's fade-in.

Only a room's load (`LoadRoomMusic`, `room_music.yaml`), the intro and one cutscene write `g_BGM`. So music a behaviour (`PlaySound`), a condition (`sound:`), an item or Lua starts, a boss's `$2F`, plays on until the next room load (a door, a warp, a fall, a cutscene's `load_room`: the new room's track is sent even if it is the old room's, the stack's top being the boss's) or the next `RestoreBGM`/`RestartBGM` (a boss's death cutscene's `restart_bgm`, a chest, an item picked up, a script), which sends `g_BGM` again. The menu's close reloads the room without its music, so the boss's goes on through it, and nothing plays while `silent_while_flag` is set. A frame's sounds are queued in the order the game's code comes to them: the player's, the entities' scripts in turn (a cutscene's one of them starts, at that entity's place), the hit's, the collapse's, the poison's, and a room's music where the room loads. The driver gets only the command: every id the data queues gives the fade-in the driver's default (`$0F`).

### room_music.yaml

What the rooms play, which the game keeps as a table and operands in its code: liblandstalker's `RoomData::GetRoomMusicYaml`, read from the code of each release and of the disassembly (`LoadRoomMusic` and `RoomMusicLUT`, `mapload.asm`; `HandleFloorWarpPad`, `floortypes.asm`). Every key is required and no other is allowed.

```yaml
tracks: [0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26, 0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF]  # the sound command for each room music index
tree_warp_track: 0x1D  # warp pads play the tree warp while this plays
silent_while_flag: 0x13B  # nothing plays while this flag is set
swaps:
  - {track: 0x23, flag: 0x015, plays: 0x24}  # then: this track plays that once the flag is set (SWAMP_SHRINE_FARA_RESCUED)
  - {track: 0x13, flag: 0x144, plays: 0x12}  # then: this track plays that once the flag is set (SAILED_TO_VERLA)
```

- **`tracks`:** for each room music index (a room's `bgm`, counting from 0), the sound command the room plays as it loads: a music track (`0x01`-`0x40`, the music slots of `bank_mapping.yaml`) or one of the sound driver's commands (`0xFD` fade out, `0xFE` stop, `0xFF` mute). The game's table has 20; the engine takes any number (1 or more), and refuses a room whose `bgm` has no entry. A room whose track is already playing keeps it playing.
- **`tree_warp_track`:** while this track plays, warp pads take the tree warp, out and in (see [Room effects](#room-effects)). Any of the commands `tracks` may hold.
- **`silent_while_flag`:** while this story flag is set (`TestFlag FLAG_INTRO_IN_PROGRESS; bne _musicDone`), a room's load starts nothing, and the track that was playing goes on (so the tree warp test compares with it).
- **`swaps`:** then, in order, each applied to the track the one before left: a track equal to `track` becomes `plays` if `flag` is set (`cmpi.b #track,d0; bne; TestFlag flag; beq; move.b #plays,d0`). The game's are the village theme once the Swamp Shrine's boss is dead, and the overworld once Nigel has sailed to Verla. The code has exactly two, so the list has exactly two entries, each `{track, flag, plays}`, every key required: `track` any byte (a track no room plays is never swapped), `plays` one of the commands `tracks` may hold. Each flag is a story flag (byte * 8 + bit), which the engine refuses at or past [`state.yaml`](#stateyaml)'s `flags` (the game state is then unavailable).

Every release has the same table, track and flag tests. Without the file, or with one that is malformed, the archive loads without rooms, and the engine logs why. The exporter refuses, saying why, a game whose table or tree warp track holds anything else than the commands above, or a room whose `bgm` is past the table (the game would read the bytes after it), rather than write an archive the engine refuses.

## screens/

The static screens: the island map, the lithograph, and the start-up's (the Sega and Climax logos and the title). `islandmap.yaml`, `lithograph.yaml` and `startup.yaml` have the values each screen's code keeps in its operands and tables, `fades.yaml` the palette fades all of them use, and `layout.yaml` (engine only) where each screen's `graphics/pictures/` go. Each file's comments describe its keys. A screen with anything missing or wrong is off, and the engine says why; the others still work. An archive may be without one from the start: [`left_out`](#manifestyaml).

**`islandmap.yaml`'s `loading`** is engine only: the frames the game's code works for while it loads the island map, on a black screen, before the map shows. They add to the random numbers' count and the play clock.

```yaml
loading: {locations: [12, 11, 12, 12, 12, 12], other: 11}  # US
```

- `locations`: a number for each position in `friday_coords`, as the time depends on the name drawn there; `other`: for a room with no place. Each is 0 to 65535, and the key is required.
- The ROM doesn't hold them: they are the time its code takes. liblandstalker has them for each release:

  | Release | Massan | Gumi | Ryuma | Mercator | Verla | Destel | other |
  |---|---|---|---|---|---|---|---|
  | US, US beta | 12 | 11 | 12 | 12 | 12 | 12 | 11 |
  | Europe (English), French | 8 | 8 | 8 | 9 | 8 | 9 | 7 |
  | German | 9 | 8 | 9 | 9 | 9 | 9 | 8 |
  | Japanese | 11 | 11 | 11 | 12 | 11 | 12 | 11 |

- They were measured with each release's ROM in an emulator, BlastEm 1.0.0 (the European ones at 50 Hz): how far the game's VBlank counter goes from the screen's start to the end of its loads, less the code's own waits. No console was measured. Some of the counts are close to a frame's edge, so a console may differ by one, above all at 60 Hz and for Gumi on the US releases.
- A ROM hack gets the values of the release it is made from, even if its map or names take another time to load: liblandstalker doesn't time them. Edit the numbers if that matters.
- An edit stays in the archive: applying the file to a ROM or the disassembly checks `loading` and leaves it out.

## state/

The game state: the player's progress, as the game saves it (`SaveGameRamPtrs`, `savegame.asm`), and how a new game starts. The game keeps all of it in its code's operands, but for `state.yaml`'s `debug_mode_enable`, a word of the ROM header: liblandstalker reads it from the code of each release and of the disassembly, checking that each routine is the one it knows (all of its bytes but the operands), and can write it back within the instructions' widths. Every release has the same values. The three files are read together when the archive opens: if any of them is missing or malformed, or names a flag, item or room the state doesn't have, the engine runs without a game state and logs why (the rest of the archive still works). The exporter stops, saying why, with a game whose code liblandstalker can't read (a hack that changed one of these routines, or a disassembly built with `DISABLE_INTRO`, whose `LoadGame` and `ClearGameData` differ).

Flags are the story flags: a flag is its byte * 8 + its bit in `g_Flags`, written as three hex digits (`0x13B` is bit 3 of byte `0x27`, as `SetFlag`/`TestFlag` address it). Rooms are names of `rooms/rooms.yaml`. Every key is required and no other is allowed, in every map.

### state.yaml

liblandstalker's `RoomData::GetGameStateRulesYaml`:

```yaml
flags: 512                 # The story flags, bits (g_Flags and g_AdditionalFlags: SaveGameRamPtrs)
inventory_items: 64        # Items, a nibble each holding count + 1 (GetItemInventoryQty)
chests: 512                # The chests opened, bits (g_ChestOpenFlags)
rooms_visited: 800         # The rooms visited, bits (g_RoomVisitedFlags)
room_load:
  scratch_flags: 0x01      # LoadRoom_0 clears this flag byte (flags 8n to 8n+7)
  duel_flag: 0x02F         # CheckTempHealthRestore: if set, cleared and the health restored (FAHL_DUEL_ACTIVE)
  pockets:
    flag: 0x01C  # CheckPocketsTransform (InitPlayerForRoom's first call) acts only while this is set (PLAYER_IS_POCKETS)
    form: 0x0141  # the player's AnimCtrl:SpriteGraphic word written in any other room
    sprite_type: 0x7A  # its SpriteType written (InitPlayerForRoom's reset clears it straight after)
    revert_rooms: [Room630, Room638, Room454]  # RoomsPocketsXformReversed: in these instead
    revert_form: 0x0000  # the AnimCtrl:SpriteGraphic word
    revert_anim_flags: 0x00  # AnimFlags
    revert_locks_and: 0xF8  # g_LockPlayerActions &= this; then the flag cleared and LoadPlayerPalette
gold_limit: 0xFFFF         # AddGold saturates here
sword_charge_full: 0x3200  # IncrementSwordCharge fills the charge to this
life_stock:
  item: 62                 # GetItem: this item is a Life Stock, not stored
  max_health_gain: 0x100   # added to the maximum health
  health_gain: 0x100       # added to the health
hud_item: 0                # UpdateEkeEkeHUD: the HUD shows this item's count
debug_mode_enable: 0xFFFF  # DebugModeEnable, the ROM header's word: the debug paths test it (e.g. the Life Stock alarm unless negative, the debug menu while clear)
```

- **`flags`, `chests`, `rooms_visited`:** how many there are, in bits, from the sizes of the RAM blocks `SaveGameRamPtrs` saves that the code uses for them (the flags are two blocks of `0x20` bytes, `g_Flags` and `g_AdditionalFlags`, which `g_Flags+(flag >> 3)` addresses as one). Each is a multiple of 8. `inventory_items` is the item id mask of `GetItemInventoryQty` and `UpdateItemQtyInInventory` plus one (`andi.w #$003F`), each item a nibble of `g_Inventory`. These four are the RAM's layout: liblandstalker can't change them. Nor can it change `gold_limit`, which is the 16-bit word's carry (`add.w`; `bcc`; `move.w #$FFFF`), or `hud_item`, as the item routines refresh the HUD for their own items. Every item the archive has (the item entity types, so the menus' tables too, and `spawn_rules.yaml`'s `life_stock_item`) must be below `inventory_items`: the game masks an item id with it, so one past it would share another's count, and the engine refuses such an archive's game state rather than model that.
- **`room_load`:** what every room load does to the flags: `scratch_flags`, a flag byte (0 to `flags / 8 - 1`, the operand an address, so past `0xFF` too) it clears; `duel_flag`, a flag it clears, restoring the health saved in `Player_TempHealth` if it was set (Fahl's duel); `pockets`, `CheckPocketsTransform` (`mapload.asm`, the first thing `InitPlayerForRoom` does, so before its reset of the player's sprite fields): while `flag` (one of the flags) is set, the player's `AnimCtrl:SpriteGraphic` word becomes `form` and its `SpriteType` `sprite_type` (a byte, which the reset clears straight after); in a room of `revert_rooms` (the `RoomsPocketsXformReversed` words straight after the routine, by name) instead the word becomes `revert_form`, `AnimFlags` `revert_anim_flags`, `g_LockPlayerActions` is and-ed with `revert_locks_and`, the flag is cleared and the player's palette reloaded (`LoadPlayerPalette`). liblandstalker reads the routine by its code (the same in every release) and checks `InitPlayerForRoom` starts with its `bsr.w`; it writes the values back into its operands, the flag into both `TestFlag` and `ClearFlag`, and refuses a room count other than three (the table sits after the code, its count in the `moveq #2,d7`). The engine takes any number of rooms, and runs the rule as `LoadRoom_0` does, once the room's map is loaded and before the player is put in it (`GameRules::InitPlayerForRoomLook`; the map viewer's debug load runs it, as the game's room cheat; the menu's close doesn't).
- **`sword_charge_full`:** the sword charge meter's full value (all three operands of `IncrementSwordCharge`).
- **`life_stock`:** what `GetItem` does with a Life Stock: `item`, an item id (0 to `inventory_items - 1`) that is never stored, but adds `max_health_gain` to the maximum health and `health_gain` to the health (256 a heart), and sets the room's sold flag.
- **`hud_item`:** the item whose count the status bar shows beside the EkeEke symbol (0 to `inventory_items - 1`).
- **`debug_mode_enable`:** the ROM header's `DebugModeEnable` word (0 to `0xFFFF`), `0xFFFF` in every release. It isn't code: liblandstalker reads it from the header's two bytes at `$210` in a ROM, and from the `dc.w` that defines the `DebugModeEnable` label in the disassembly (in the file the release's entry point includes for it, `code/system/header_<release>.asm`), and writes it back to both. The game's debug paths each test it their own way (`tst.w (DebugModeEnable).w`), so the engine keeps the word, not a yes or no. The engine's use so far: a room the game loads (by a room change, or entered as the game loads one: a loaded game, the debug room warp) that places a Life Stock with no sold flag (no `lifestock_flag`), the maximum health below `spawn_rules.yaml`'s `life_stock_max_health`, sounds `spawn_rules.yaml`'s `life_stock_alarm` as it loads (30 times `SND_SwordHit` in every release, a frame each, the game stopped and the room's music after them) only while the word isn't negative (`bmi.s`, `loadroomsprites.asm:147-148`): never in a release, as in the game (the Life Stock stays either way). The debug menu (`PlayerTalk`, pad 2 Down, while the word is clear), the pad 2 cheats, the debug speed and the `? ERROR` scripts, among others, test it too, and will read it when the engine has them.

### new_game.yaml

liblandstalker's `RoomData::GetNewGameRulesYaml`: what a new game starts with (`LoadGame` and `ClearGameData`, `mapload.asm`), and the cutscenes the intro's end is read from (`CSA_0112` and `CSA_0113`). Everything else saved starts at 0: an empty save slot is erased (`EraseSaveslot`) and loaded (`LoadSavedGame`) as any other, and `LoadGame` takes `Player_X` 0 for a new game.

```yaml
location: {room: Room139, x: 0x3E, y: 0x18, sub_x: 0x08, sub_y: 0x08, z: 0x90, floor: 0x90, facing: NE}  # ClearGameData: where the new game starts (the intro); the sub-position InitLoadGameState's, the facing the blank save slot's
health: 0x3FF              # ClearGameData: the health ($100 a heart)
max_health: 0x3FF
controls_locked: true      # ClearGameData: the controller playback starts locked (move.w #$00FE,(g_ControllerPlayback).l), until the intro's cutscenes release it
flags_set: [0x13B]         # LoadGame sets these flags (INTRO_IN_PROGRESS)
flag_bytes: {0x3B: 0x03}   # LoadGame sets these flag bytes
intro_end: {cutscenes: [Cutscene274, Cutscene275]}  # the intro's end: what these cutscenes take, set and clear (cutscenes/)
```

- **`location`:** the room, the cell (`x`, `y`: `Player_X` and `Player_Y`, in the map space warps use, 0-255), the height `z` (16 a level) and `floor` (`Player_FloorHeight`, 0-255) that `ClearGameData` sets; the sub-position (`sub_x`, `sub_y`, 0-15) that `InitLoadGameState` sets before every slot loads (`move.b #$08,(Player_SubX).l` and `SubY`: a save keeps only `Player_X` and `Player_Y`); and the `facing`, which no code sets: the erased slot's 0, `NE`, always (liblandstalker refuses another). The engine places the player's floor height from the room, so it reads `floor` but doesn't keep it.
- **`health`, `max_health`:** 0-65535, 256 a heart. The defence `ClearGameData` also sets isn't part of the state: the game works it out again from the armour at every room load.
- **`controls_locked`:** `true` or `false`: whether `ClearGameData` starts the controller playback locked (`move.w #$00FE,(g_ControllerPlayback).l`: [`input_playback.yaml`](#input_playbackyaml)'s hold with no buttons, as `LockPlayerInput` plays it) or not (`#$0000`: no playback); liblandstalker refuses any other operand, and writes the one given back. Every release starts locked: the intro's cutscenes release it. The engine starts a game at the intro's end, so it reads the key but doesn't use it: the intro's end's own lock (`CSA_0112`'s) is the one the game proper starts with.
- **`flags_set`, `flag_bytes`:** the flags `LoadGame` sets, then the flag bytes (`0` to `flags / 8 - 1`) it sets to a value (0-255). The code has one of each, so liblandstalker refuses any other number (the engine reads any number). A flag byte is an address's offset, so it may be past `0xFF`.
- **`intro_end`:** `cutscenes`, the cutscenes the intro ends with, in order ([`cutscenes/`](#cutscenes)): the engine reads what the intro's end changes from their steps as the archive opens: the item a `take_item` takes (left carried with none), the room a `set: {room}` sets, the player's `cell`, `sub`, `facing` and `z` its `set: {player}` steps set (0 where none does; no floor height) and the flags a `clear_flag` clears; and what the game proper starts with besides: the room and place the `load_room` before the last one loaded (the room the start's load leaves: its floor under the player is the height the arrival keeps them above, `LoadRoom_0`'s mode 0), the last `set: {original_room}` (`g_OriginalRoom`), the last `friday:` step's states and the last `set: {playback: {word}}` (the lock held into the game). A `call`'s steps (a cutscene's or a helper's) are read in its place, as the caller's. The other steps (dialogue, fades, ...) aren't applied. A branch, a `set_flag`, or no `take_item`, room or cell is refused, as is a cutscene that can't be read: the new game can't be read then (`GetGameStateError` says why). An edit of `Cutscene275`'s room moves the start. liblandstalker writes `[Cutscene274, Cutscene275]`, the cutscenes the game's code runs, and refuses any other list. The engine doesn't play the intro, so it starts every new game at the intro's end, entered as `CSA_0113` enters it (`src/GameStart.h`): `LookupWarpDestination` on the room left's warps, `LoadRoom_0`, then `StartGame`'s `FadeFromBlack`, then the rest of the `GameLoop` frame `CSA_0113` ran in (its pops return after `UpdateEntities`: `:38` on, in the new room), before the first whole game frame (in every release `Room148` at `$2026`, arriving at Z `$F0` and dropping to its floor). The place the `load_room` before the last one sets is taken as where it left the player: its own `LookupWarpDestination`, on the warps of the room its caller ran in (`Room142`), is taken to find none (none has any in any release).

### debug_menu.yaml

The game's debug menu (`misc/debugmenu.asm`, which `PlayerTalk` opens in the game's debug mode): read-only, the code's operands and tables, which liblandstalker reads from a ROM by the shape of the menu's code (`DebugMenuOpen`, `JmpToDebugActionTableEntry`, `_pollInput`, the four menus' routines) and from a disassembly's labels, and writes for the engine only. `title`, the top menu's string; `buttons`, the action of each pad bit, Up first (`none`, `previous`, `next`, `exit` or `enter`: `_buttonActions`; the highest new bit wins); `menus`, the top menu's entries in order, each a `kind` (`map`, `flag`, `sound` or `music`), its `name` and `title` strings, and: a map menu's `option_names` (the first option's string) and `options` (`MapList`: room, cell `x` and `y`); a flag menu's `option_names`, `clear_bytes` (the flag bytes cleared first), `options` (`FlagMenuOpts`: the last flag set, `0xffff` none) and `to_set` (`FlagsToSet`: set from the first up to and including the option's); a sound or music menu's `number` (the numeric string), `fade_out` (the command sent as it opens: `SND_FadeOut`) and `options` (the ids, bytes). The US release's maps shortened:

```yaml
title: 0x1d
buttons: [none, none, previous, next, exit, enter, enter, enter]  # by the pad's bit: Up, Down, Left, Right, B, C, A, Start
menus:
  - kind: map
    name: 0x21
    title: 0x21
    option_names: 0x22
    options:
      - {room: 592, x: 33, y: 48}
      - {room: 180, x: 38, y: 29}
  - kind: flag
    name: 0x3c
    title: 0x3c
    option_names: 0x3d
    clear_bytes: 0x20
    options: [0xffff, 0x14, 0x22, 0x23, 0x1d, 0x93, 0xa0, 0xb3, 0xa6, 0xbf, 0x105, 0x131, 0x140, 0x150, 0x155, 0x156]
    to_set: [0x7, 0x10, 0x11, 0x0, 0x14, 0x6, 0x15, 0x16, 0x22, 0x17, 0x20, 0x21, 0x23, 0x2c, ...]
  - kind: sound
    name: 0x1f
    title: 0x1f
    number: 0x20
    fade_out: 0xfd
    options: [0x41, 0x42, 0x43, ...]
  - kind: music
    name: 0x1e
    title: 0x1e
    number: 0x20
    fade_out: 0xfd
    options: [0x1, 0x2, 0x3, ...]
```

Every release has 26 maps, 47 sounds and 40 tracks; 16 flag options, 17 in the German and French releases (a `0x21` option fourth). Every key is required and no other allowed. It is read when the archive opens, on its own: without it, or with one that doesn't read, the engine has no debug menu and logs why (F1 says so). The engine opens it with F1 (or the touch pad's **Debug**) where a talk could start (not climbing, carrying, mid-swing, in the air, with the action latch set, the controller playback running or the player's actions locked; refusals are logged), as the game's menu runs: Left and Right move the cursor round, A, C or Start enter, B leaves, and leaving any menu closes them all; a map warps (the original room the map's, the room its story variant, the player on the map's cell, keeping the sub-position; no door sound, no shop welcome), a flag option clears the first `clear_bytes` and sets its flags, then the room loads again; a sound or a track plays (the menu stays). The ROM header's `debug_mode_enable` isn't consulted.

### flag_names.yaml

The story flags' names, for showing them: liblandstalker's `flags` labels, whose defaults are the disassembly's `code/include/constants/flags.inc` (each `FLAG_<NAME>: equ $NNN`, without its prefix; 411 of the 512, the counters' bits among them). A map of flag to name, `{}` if there are none:

```yaml
0x000: PROSPERO_CONSULTED
0x002: SWAMP_SHRINE_UPPER_PATH_OPEN
0x13B: INTRO_IN_PROGRESS
```

Each flag is named at most once, below `state.yaml`'s `flags`, and each name is capital letters, digits and underscores. A flag without a name is shown as its number.

## lua/

The archive's Lua scripts, for what its data can't say: engine only, never written to a ROM or the disassembly. [docs/lua_api.md](lua_api.md) is the reference: the language, the API, the limits and the errors. `lua/lua.yaml` is required: the exporter writes it with `api` and the default limits, and no modules or variables. Only `api` is required, and no key other than these is allowed:

- `api`: the API level the scripts need (1 to the engine's, 16): an engine with a lower one refuses them (the exporter writes the engine's level);
- `id`: the mod's name, which names its storage area ([lua_api.md, Storage](lua_api.md#storage)): 1 to 64 of `a-z 0-9 _ -`, not starting with `-` and not a Windows device's name (`con`, `nul`, `com1`...);
- `limits` ([lua_api.md, The budget](lua_api.md#the-budget)), each optional, a positive integer or `unlimited`, each at most the player's ceiling ([lua_api.md, The player's ceiling](lua_api.md#the-players-ceiling): the engine's settings, not the archive's):
  - `instructions`: the VM instructions one call (a Lua condition, a hook) may run, its work in C charged as instructions (default 10000000);
  - `dispatch`: the same, for all of one frame's calls together, its Lua conditions and its `frame` hook's functions, and for each dispatch of another hook (a room load's `lua:` room actions and `room_spawn` functions together: one) ([lua_api.md, The frame's total](lua_api.md#the-frames-total); default 20000000);
  - `load`: the same, for each module's top level (default 100000000);
  - `memory`: the bytes the session's Lua heap and the engine's copies for it may hold (default `0x10000000`, 256 MiB; at least 1 MiB);
  - `log`: `{bytes, messages, per_second}`, a message's length, the messages one call may log, and those all calls may log a second (defaults 4096, 200, 1000);
  - `storage`: the storage area's bytes, or `{bytes, files}` (defaults `0x1000000`, 16 MiB, and 4096 files);
  - `conditions`: by Lua condition id, that condition's calls' instructions;
  - `hooks`: by hook name (`session_start`, `room_spawn`, `room_load`, `room_leave`, `frame`), that hook's calls' instructions (`room_spawn`'s also the room actions' `lua:` entries');
- `modules`: the modules loaded as the session starts, in this order: names of `[A-Za-z_][A-Za-z0-9_-]*` parts joined by `.` (`lib.cells` is `lua/lib/cells.lua`), each one's file there;
- `variables`: by name, `{type: bool|u8|u16|u32|i8|i16|i32|f64, lifetime: saved|session|room, initial: n}`, the values the scripts keep in the game state.

Numbers are decimal or `0x` hex, to 2^63 - 1. The scripts may read any file of the archive (`require`, `archive.read`), the other files of `lua/` included. When the scripts can't be loaded (a missing manifest, a module that doesn't compile, a variable's bad name) the engine logs why and runs without them: an archive with a Lua condition then has no behaviours (see `behaviours/conditions/`).

## First version

The first exporter and loader cover only what the engine uses so far:

| Asset | Path |
|---|---|
| Main and menu fonts | `graphics/fonts/MainFont.png`, `graphics/fonts/MenuFont.png` |
| Status bar and textbox graphics | `graphics/tilesets/StatusBarGfx.png` |
| Continue arrow | `graphics/tilesets/DownArrowGfx.png` |
| Status bar palette | `graphics/palettes/StatusBarPal.yaml` |
| Equip inventory | `entities/equip_inventory.bin`, item sprites and names, sword and armour palette swaps, `entities/equipment.yaml` |
| Use inventory | `entities/inventory.bin`, [inventory graphics](#inventory-graphics), item names, entity types and item sprite |
| Textbox layouts | `graphics/tilemaps/TextBoxTilemap.csv`, `graphics/tilemaps/InventoryTextBoxTilemap.csv` |
| Player sprite | `graphics/sprites/sprites.yaml`, `graphics/sprites/<Name>/sheet.*` (every sprite is exported), `graphics/palettes/DefaultPlayerPal.yaml`, `ArmourPalSwaps_<N>.yaml`, `SwordPalSwaps_<N>.yaml`, `entities/equipment.yaml` (read when the archive opens), and each room's `warps` and `heightmap.csv` to place it |
| Room maps | `rooms/rooms.yaml`, `rooms/<RoomName>.yaml`, `rooms/maps/<MapName>/*.csv`, `graphics/tilesets/Tileset<NN>.*`, `graphics/blocksets/<Name>.csv`, `graphics/palettes/RoomPal<NN>.yaml` |
| Animated room tiles | Each room tileset's `animations`, and `graphics/tilesets/<Name>.*` for each animation |
| Room effects: lava colours, the docked ship's animations | `rooms/room_effects.yaml`, `graphics/palettes/LavaPaletteRotation.yaml` |
| Blocks a wider view leaves out | `rooms/view_masks.yaml` |
| The Nole warp's colours | `graphics/palettes/KazaltWarpPalette.yaml` |
| Room music, and the warp pads' effects | `sound/room_music.yaml`, each room's `bgm`, `rooms/room_effects.yaml`'s `warp_pad` |
| Moving between rooms | Each room's `warps`, `doors`, `room_z_begin`, `room_z_end`, `fall_destination` and `climb_destination`, and `heightmap.csv` for the stairs, pits and ladders; every room's `flags.room_transitions` (read when the archive opens), for the story's variant of the room gone to |
| Text | Everything in `strings/` |
| Character voices | `strings/talk_sfx.yaml` (the special characters'; `entities/entities.yaml`'s `talk_sfx` has the others', which the engine doesn't use yet) |
| Entities | `entities/entities.yaml`, `entities/spawn_rules.yaml`, `graphics/palettes/LowSpritePal<NNN>.yaml`, `HiSpritePal<NNN>.yaml`, each room's `entities` and the entity tables in its `flags`, and each sprite's `hitbox` and `animation_flags` |
| Collision and gravity rules | `entities/physics.yaml` (read when the archive opens) |
| Scripted pad input | `entities/input_playback.yaml` (read when the archive opens; the doors' walks, the behaviours' `PlaybackInput`, `ResetPlayback` and `LockPlayerInput`, the room actions' `playback` and Lua play it) |
| Entity behaviour scripts | `entities/behaviours/`, `entities/spawn_rules.yaml`'s `behaviours`, `entities/enemy_ai.yaml` (read when the archive opens) |
| Combat values | `entities/combat.yaml` (read with the entities: the enemies' stats decode by it), `entities/physics.yaml`'s `floors.damage`, `entities/enemy_ai.yaml`'s `routines`, `graphics/effects/` (written; not used yet) |
| Friday's animation (logic; not drawn yet) | `entities/friday.yaml` (read when the archive opens) |
| Lua scripts (engine only) | `lua/lua.yaml` and the modules it lists (read when the archive opens) |
| Shops and the debug menu | Each room's `is_shop`, `dialogue/shops.yaml`, `entities/player_actions.yaml`'s `shop` and `item`, `state/debug_menu.yaml` (read when the archive opens) |
| Game state | `state/state.yaml` (its `debug_mode_enable` the ROM header's word), `state/new_game.yaml`, `state/flag_names.yaml` (read when the archive opens), `sound/room_music.yaml`'s `silent_while_flag` and `swaps`, `entities/spawn_rules.yaml`'s `life_stock_item`, `life_stock_max_health`, `item_limit_exempt_room` and `life_stock_alarm`, and each room's `room_visit_flag` and `lifestock_flag` |

The rest of the layout is filled in as the engine starts using it.
