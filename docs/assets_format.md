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
graphics/
    palettes/<Name>.yaml
    tilesets/<Name>.png + <Name>.yaml
    fonts/<Name>.png + <Name>.yaml
    tilemaps/<Name>.csv
    blocksets/<Name>.csv
    sprites/sprites.yaml
    sprites/<Name>/sheet.png + sheet.yaml
entities/
    entities.yaml
    inventory.bin
    equip_inventory.bin
    spawn_rules.yaml
    physics.yaml
    equipment.yaml
    enemy_ai.yaml
    behaviours/behaviours.yaml
    behaviours/Behaviour<NNN>.yaml
rooms/
    rooms.yaml
    room_effects.yaml
    <RoomName>.yaml
    maps/<MapName>/foreground.csv, background.csv, heightmap.csv
script/
    script.yaml
    tables/<Name>.yaml
    flags.yaml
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
    flag_names.yaml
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

### Animated tiles

A room tileset can have animations (water, lava, machinery...), which the engine plays as the game does (`LoadAnimTiles`, `UpdateAnimTiles`: `animtilesets.asm`). The tileset's YAML lists them, in the game's order. The game has two animation slots, so only the first two listed are played; no release has more:

```yaml
animations: [Tileset01Anim01]
```

Each is a bitmap of its own, `tilesets/<Name>.png` + `.yaml` (8x8 tiles, 4bpp), one frame to a row, whose YAML also says how it plays:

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
  - `sheet.png` is an indexed PNG (the palette is only a preview): a grid of equal-sized cells, one frame per cell, left to right then top to bottom, pixel values 0-15 with 0 transparent. Each frame is drawn so the sprite's position (its anchor: the point on the floor it stands on) is at the same `origin` in every cell.
  - `sheet.yaml` holds the sprite's metadata (`GetSpriteMetadataYaml`: `sprite_id`, `frame_count`, `animations`, `hitbox`, `animation_flags`...) and a `spritesheet:` block (`image`, `columns`, `rows`, `cell_width`, `cell_height`, `origin: [x, y]`). `animations` maps each animation's name to its frames (cell numbers, counting from 0), in the game's animation order.
  - `hitbox: {base, height}` is the size of whatever is drawn with the sprite, as the game keeps it for each sprite (`SpriteDimensionsLookup`, looked up by sprite, not by entity type; a sprite missing from it gets 8 and 16): `base` is its hitbox half-size in eighths, so `base * 8` is the game's size (`RotationAndSize & 0x3E`: in sixteenths of a cell along x and y, 8 for one cell), and `height * 16` its height (16 to a level). Both must be whole numbers of the game's units (0-255). The engine uses the size to centre wide sprites, to judge their priority against the map's tiles and to order them; the player's is 8.
  - `animation_flags` (`SpriteAnimFlags`, looked up by `LookupSpriteAnimFlags`), all seven keys required: `idle_frame_count` (1 or 2), `dedicated_idle_frames`, `dedicated_jump_frames`, `walk_frame_count` (2 or 4), `no_rotate` (never mirrored), `dedicated_damage_frames` and `full_animations`. The engine packs them as the game does, a bit each in that order from bit 0 (bit 0 set for one idle frame, bit 3 for two walk frames): with no behaviour running, a sprite whose `idle_frame_count` is 2 steps between two frames (`_idleCycle`), and the spawn rules' `animation_flags_offset` compares the packed value.
  - What draws with a sprite (entity types, their palettes) is in [`entities/`](#entities): several entity types can share a sprite.

### Player palettes

The player is drawn with palette line 2, which the game builds from three palettes (`LoadPlayerPalette`, then `UpdateEquipPal`):

- `palettes/DefaultPlayerPal.yaml`: the whole line, slots 0-15 (11-14 are black until equipment fills them).
- `palettes/ArmourPalSwaps_<N>.yaml` (slots 11-12) and `palettes/SwordPalSwaps_<N>.yaml` (slots 13-14): the colour pairs of the armours and swords, `N` counting from 0. Which pair an item selects is in [`entities/equipment.yaml`](#equipmentyaml): the `N`th entry of its lists. liblandstalker names them `ArmourPalSwaps:<N>` and `SwordPalSwaps:<N>`; `:` can't be used in a file name.

### Sprite palettes

The entity types' palettes (`SpritePaletteLo` and `SpritePaletteHi`, which `entities.yaml` names), each a file of its own named as liblandstalker names it (`LowSpritePal001` up and `HiSpritePal001` up, counting from 1, or the disassembly's labels): 80 low and 17 high in every release.

- `palettes/LowSpritePal<NNN>.yaml`: a low palette, 6 colours for slots 2-7 of the palette line it is loaded into.
- `palettes/HiSpritePal<NNN>.yaml`: a high palette, 7 colours for slots 8-14.

`slots` may be left out; if given it must list exactly those slots (`InitSpritePalettes`, `spritepaletteload.asm`, writes them there). As in every palette file the engine reads with fixed slots (room, player and status bar palettes too), `colours` and `slots` are the only keys allowed.

An entity is drawn in the palette line its room gives it (`palette`, 0-3). Line 0 is the room's palette and line 2 the player's, so those entities change colour with them (the lava's colours, the fades). On lines 1 and 3 the game loads the palettes of the line's entities' types; the engine gives each such entity its own copy of the line, with its type's low palette in slots 2-7 and, on line 1 only, its high palette in slots 8-14 (the game never loads a high palette into line 3, whose slots 10-14 hold the status bar's colours, `StatusBarPal`). Slot 0 is transparent, 1 is `0x0CCC`, 15 is black, and the rest are black. A fade leaves line 3's slots 10-15 as they are until the screen is black, as the game does. `StatusBarPal`'s `slots` must be 10 to 14.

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

The menu palette combines `InvPalette1` (8 colours, slots 0–7) with `StatusBarPal` slots 10–14 and black at 15. Slot 0 is transparent. `InvItemPal` (16 colours) colours the items, and `InvPalette2_GreyedOut` (16 colours) the depleted ones. The menu requires every file of this section: without one, or with a palette of another size, a tile of another size or depth, or a tilemap smaller than 5 × 3 tiles, there is no menu, and the engine logs why, naming the file.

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
```

`behaviours` belongs to the [behaviour scripts](#behaviours): the engine reads it with them, and without it, or with it malformed, there are no behaviours, and so no entities. `item` tests only the low byte of an item's 10-bit `behaviour` (`move.b 1(a2),d2`): an item whose behaviour is 256 runs script 2 too. An `item` of 0 is the game's "none" (it then tests `tst.w BehaviourLUTIndex` and loads the entity's own `behaviour`): such an item runs its own script, 256 for 256. The stagger is 0 as a room starts loading (`clr.b (g_BehavPhaseStagger).l`) and goes over the room's entities in order, all of them, whatever their type: so entities on the same looping script start at different points of it. Next to these, liblandstalker checks the rest of the code around the script's loading is the game's: an entity of speed 0 that can't be lifted has no gravity (`_chkStatic`; the `BehavParam` it also tests is always 0 there, before the script loads), a rule the engine keeps as its own.

The last three are `InitialiseSprites`' item limits (`cmpi.b #ITM_LIFESTOCK,d0`, `cmpi.w #$62FF,(Player_MaxHealth).l`, `cmpi.w #ROOM_PALACE_STAIRCASE,(g_CurrentRoom).l`): `life_stock_item` is an item id (0-255; not necessarily [`state.yaml`](#stateyaml)'s `life_stock.item`, which is another operand, of `GetItem`), `life_stock_max_health` a health (0-65535, 256 a heart). It counts the room's items already placed by their item id and the item sprite (`item`'s `sprite`), which liblandstalker checks is the one this code tests. `item_limit_exempt_room` must name a room, so an archive without rooms has no spawn rules.

Every release has the same rules. liblandstalker can't read them from a game whose `InitialiseSprites` isn't the original's (a hack that changed it): `extract_assets` then stops with an error, and the engine reading such a ROM has no entities.

### physics.yaml

How the game's collision and gravity code works, which it keeps as its code's operands, a table inside its code, and build-time variants of its code: liblandstalker's `SpriteData::GetPhysicsRulesYaml`, read from the code of each release and of the disassembly. Every key is required and no other is allowed. Sizes, heights and steps are in sixteenths of a cell (a level is 16). A sprite is a name in `graphics/sprites/sprites.yaml`.

```yaml
player:                     # The player's hitbox (InitPlayerForRoom, mapload.asm):
  size: 8                   #   x and y from centre - size + 1 to centre + size - 1: even, 2-62
  height: 31                #   z to z + height - 1: 1-255
gravity:                    # How far a falling sprite drops on each frame of its fall (1-255 each), the last repeating
  fall_steps: [1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 6, 7, 8]  # (FallAcceleration, ProcessGravity, gravity.asm)
hitbox:
  flat_top_sprite: SpriteGfx028                # A sprite drawn with it has a flat top at its base, to stand on (CalcSpriteHitbox)
collision:
  non_hostile_test_blocks_permanent: true      # The non-hostile test still blocks on a permanent hostile (FIX_COLL_1)
  overlapping_player_moves: test_non_hostile   # A player overlapping a sprite moves tested with the non-hostile test,
                                               # or untested (FIX_COLL_2): test_non_hostile or untested
```

`collision` holds the two build options of the disassembly's `build.yaml` that change the collision code. A permanent hostile is one whose item drop chance (`spawn_rules.yaml`'s `item_drop_chances`, by its `item_drop_probability`) is 1 and whose `gold_drop` is 0: trees, spiked balls. The releases differ only there:

| Release | `non_hostile_test_blocks_permanent` | `overlapping_player_moves` |
|---|---|---|
| Japanese | `false` | `untested` |
| US beta | `true` | `untested` |
| US, European, French, German | `true` | `test_non_hostile` |

liblandstalker reads the code's shape for `flat_top_sprite` and `collision`, which a game's data can't change: it refuses to write other values back into a ROM or the disassembly. From the disassembly it takes the build options from `build.yaml`'s build whose `Source` is the entry point, or else from the entry point's `;; BUILDOPTS = ... /e NAME=value;...` header. It can't read the rules from a game whose code there isn't the original's, or from a disassembly that gives neither: `extract_assets` then stops with an error saying which, and the engine reading such a ROM has no physics rules (`AssetSource::GetPhysicsError` says why) and shows its rooms without the player or their entities: the entity data still loads, but the entities spawn and move with the player.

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
- refuses a script over 255 bytes, which the game's length byte can't hold, and the five commands only the game's code puts an entity on, for an object thrown, put down or dropped (`ThrownObject` `$10`, `PutDownObject` `$16`, `Loot` `$2D`, `ThrownShopItem` `$2F`, `PutDownShopItem` `$32`): no release's scripts hold them.

Anything refused leaves the archive without behaviours, saying which file and command; it never runs part of them. The exporter refuses the same, rather than write an archive the engine refuses. Every release has 1024 scripts; the Japanese release's program is 13054 bytes, the others' 13062.

### enemy_ai.yaml

The entity types with enemy AI, in the order of the game's `EnemyTable` (`DispatchEnemyAI`, `enemyaidispatch.asm`), which it keeps inside its code: liblandstalker's `SpriteData::GetEnemyAiTypesYaml`, read from the code of each release and of the disassembly.

```yaml
types:
  - 4  # Orc 1
  - 5  # Orc King
  # ...
```

An entity that starts hostile and whose type (0-255) is the `N`th listed runs the `N`th pair of the game's AI routines in place of its script; one whose type isn't listed runs its script. Every release has the same 70 types, among them 0 (`SPR_NIGEL`, paired with Miro's routines). `types` is required, and no other key is allowed; a type may be listed once (the game's search would never reach a second). The engine reads any number of types; liblandstalker checks the code around the table is the game's (the type is `Dialogue & $3FF`, the table ends in `$FFFF`, and `EnemyAIHandlers`, right after it, has a pair of `bra.w` for each type), and writes back as many types as the table holds.

## rooms/

- **`rooms.yaml`:** the room names in room-index order, so a room can be found by its index (a room's name is usually `Room<NNN>`, but needn't be):

  ```yaml
  rooms:
    - Room000
    - Room001
    - Room002
  ```

  An archive whose rooms can't be read (no `rooms.yaml`, or one that can't be read, or a missing or malformed `room_effects.yaml`, `sound/room_music.yaml` or `graphics/palettes/KazaltWarpPalette.yaml`) loads without rooms, and the engine logs why: its text and graphics still work.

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
      chest_contents: 50             # Chests only (type 18): what's in it, from the room's chest list
    ```

    - `position`: `x` and `y` in cells, in half-cell steps from 0.5 to 64, in the game's map space (the heightmap's cell + 12, as warps give them); `z` in levels, in half-level steps from 0 to 15.5. The game holds `x` as a cell and a sixteenth within it (`SubX`) with `x * 16 = cell * 16 + SubX`: so 28.5 is cell 28 at its centre (`SubX` 8) and 26 is the corner of cell 26 (`SubX` 0); likewise `y`, and `z * 16` is its height (`_chkHalfX`, `_readZ`). Wide sprites are then moved by `spawn_rules.yaml`'s `wide_sprite_centring`.
    - `flags` each say what is true of the entity (liblandstalker's `RoomToYaml.h`): `hostile` (an enemy), `no_rotate` (keeps one orientation; so, in the game, does an entity that can be picked up and has speed 0), `no_pickup` (can't be lifted), `has_dialogue` (can be talked to), `no_friction` (not carried along by a platform), `invisible` (hidden: not drawn), `not_solid`, `no_gravity`, `reserved` (byte 3 bit 5) and `tile_copy`.
  - The entity tables in `flags`, each entry naming an entity by its position in `entities` (counting from 0; 0-31, and one naming no entity does nothing) and a flag of the game's story flags (byte * 8 + bit). `flags` is a map, and each of these six lists is required, but in a room whose `entities` may be left out (above). `flags` holds no keys but these and `room_transitions`, `tileswaps`, `locked_door_tileswaps` and `tree_warps`. In each entry every key is required and no other is allowed:
    - `entity_visibility`, each `{flag, entity, hide_on_flag_set}` (`SpriteVisibilityFlags`, `CheckSpriteVisibleFlags`): the entity is hidden when the flag (0-1023) is set, or, with `hide_on_flag_set: false`, when it is clear.
    - `one_time_events`, each `{on_flag, on_flag_set, off_flag, off_flag_set, entity}` (`OneTimeEventFlags`, `CheckOneTimeEventFlags`): the entity is hidden when both conditions hold, a condition holding when its flag (0-1023) is set, or, if its `*_flag_set` is false, clear.
    - `multiple_entity_hides` `{flag, min_entity}`, `locked_doors` `{flag, door_entity}` and `permanent_switches` `{flag, switch_entity}` (flags 0-2047): with the flag set the game removes the entity (the cleared room's entities from `min_entity`, or the unlocked door) and with it every later one, or shows the switch pressed. The US, European, German and French releases move each of those entities offscreen (`FIX_SPRITE_HIDE`, `roomspriteflags.asm`); the Japanese release and the beta move only the named one, whose cleared slot then ends the room's entity list for the routines that stop at its end. The game looks only at the room's first entry of each of the first two. `sacred_trees`, each `{flag}`: with the flag set, the room's nth sacred tree has been cut down.
    - The engine reads all of these, and refuses a room whose tables don't read.
  - `room_visit_flag` and `lifestock_flag`, both required: the room's bit of the rooms visited (`SetRoomVisited`, `RoomVisitedFlagLookup`), and the flag that says the Life Stock sold in it has been bought (`LifestockSoldFlags`), or `-1` for none. With the [game state](#state) read, the engine refuses a room whose `room_visit_flag` is at or past `state.yaml`'s `rooms_visited`, or whose `lifestock_flag` or entity tables' flags are at or past its `flags` (no release has one).
  - `flags.room_transitions`: the room a room stands in for as the story goes on (its "original") is the `destination` of its last entry with `on_flag_set: false`. As the game does, the engine adds that room's `warps` after the room's own, and takes `fall_destination` and `climb_destination` from that room's YAML alone: the game looks them up for the original room, so a variant room's own values are never used (in the released games several variants say `none` where their original has one, e.g. `Room186`, `Room193`, `Room208` and `Room220`).
- **`maps/<MapName>/`:** a room map as three CSV layers, `foreground.csv`, `background.csv` and `heightmap.csv`, in `Tilemap3D::ToCsv` / `FromCsv` format (several rooms can share a map):
  - `foreground.csv`, `background.csv`: one row per map row, each cell a block index (bare hex; a `0x` prefix is also accepted) into the room's primary blockset followed by its secondary blockset. Every index must be a block those blocksets have, and every tile those blocks use must be in the room's tileset: the engine refuses to draw a room that breaks this (no release does).
  - `heightmap.csv`: a first row holding the map's `left,top` position, then one row per heightmap row, each cell bare hex: the properties nibble, the height nibble and the cell type byte.

- **`room_effects.yaml`:** what the game does in particular rooms, which it keeps in its code rather than in a table: liblandstalker's `RoomData::GetRoomEffectsYaml` format, read from the code's operands (`CheckAndDoLavaPaletteFx`, `lavapalette.asm`; `LoadAnimTiles`, `animtilesets.asm`; `HandleFloorWarpPad`, `floortypes.asm`) for each release and the disassembly. See [Room effects](#room-effects).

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
    slots: [8, 9]                 # The colours it writes: palette line * 16 + colour (0-63)
    frame_delay: 16               # Game frames between steps
```

- **Read from the code:** liblandstalker reads the effects from the routines that hold them (`CheckAndDoLavaPaletteFx`, `LoadAnimTiles`, `HandleFloorWarpPad`), from a ROM or the disassembly; in the disassembly, an operand may be a `rooms.inc` constant, a number, or any value the disassembly's defines give. If one of the routines isn't the code liblandstalker knows, the exporter writes no archive and says which: nothing would say which rooms have that effect.
- **Warp pads:** a warp pad takes the player to the next room with an effect chosen in the room being left (`HandleFloorWarpPad`): the Nole warp out and in, in a room whose `warp_pad` is `nole_warp` (the only value); else the tree warp out and in, while `sound/room_music.yaml`'s `tree_warp_track` plays; else the pad's sweep of darkness out and the fade in.
- **Palette animation:** on each game frame whose count is a multiple of `frame_delay`, step `(count / frame_delay) mod steps` is written, its first colour to the first slot and so on. The count is the game's frame counter, which runs on whatever the player does (so the lava can be on any step when the room is entered); until the first step, and again from the first frame of a fade or a warp pad's sweep, the room's own colours show. While a room change stops the game, it doesn't step. The engine draws the room with palette line 0 alone, so slots 16-63 don't show yet.
- **`graphics/palettes/<palette>.yaml`:** a palette animation's steps, each a list of colours, one for each slot (`"#RRGGBB"`, rounded to the Mega Drive's colours): the lava's is `LavaPaletteRotation`, liblandstalker's `RoomData::GetMiscPalette(LAVA)`, the game's 8-step table.

  ```yaml
  steps:
    - ["#B40000", "#FC9000"]
    - ["#900000", "#FC6C00"]
  ```

- **`graphics/palettes/KazaltWarpPalette.yaml`:** the Nole (Kazalt) warp's colours, in the same format, two colours a step: liblandstalker's `RoomData::GetMiscPalette(WARP)` (9 steps in every release). On each frame of the warp out's strobe and of the whole warp in, the effect writes step `(timer >> 2) & 7` to the room's colours 13 and 14 (`NoleWarpKazaltFlash`, `nolewarpfx.asm`), whatever else it does to the palette; its stars are drawn in those two colours. The engine reads it with the rooms and requires it, with at least 8 steps: without it, or with fewer, the archive loads without rooms, and the engine logs why.
- **Limits:** the game's routines test one room each, and liblandstalker refuses values they can't hold when it writes them back into a ROM (one room per effect, the lava's table, `frame_delay` 8, 16 or 32, two slots). The engine reads any: any rooms, any number of slots (1 or more, different), `frame_delay` 1-65535, 1-256 steps, frame counts 1-255. It refuses an unknown room or key, a room or a key given twice (then it loads without rooms, saying why), and a room whose palette animation's steps don't have a colour for each slot.

## script/

| File | Contents |
|---|---|
| `script.yaml` | The main script (`Script::ToYaml`) |
| `tables/<Name>.yaml` | Script tables: actions, shops, items (`ScriptTable`) |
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

The engine requires every file above (both keys of `bank_mapping.yaml`, each file it names, the samples and both banks): without one, it plays no sound at all, and logs why, rather than leave a slot silent.

### room_music.yaml

What the rooms play, which the game keeps as a table and operands in its code: liblandstalker's `RoomData::GetRoomMusicYaml`, read from the code of each release and of the disassembly (`LoadRoomMusic` and `RoomMusicLUT`, `mapload.asm`; `HandleFloorWarpPad`, `floortypes.asm`). Every key is required and no other is allowed.

```yaml
tracks: [0x25, 0x03, 0x13, 0x01, 0x02, 0x21, 0x23, 0x1D, 0x13, 0x26, 0x27, 0x0A, 0x14, 0x2B, 0x2A, 0x22, 0x15, 0x29, 0xFD, 0xFF]  # the sound command for each room music index
tree_warp_track: 0x1D  # warp pads play the tree warp while this plays
silent_while_flag: 0x13B  # nothing plays while this flag is set
swaps:
  - {track: 0x23, flag: 0x015, plays: 0x24}  # then: this track plays that once the flag is set (SWAMP_SHRINE_BOSS_DEAD)
  - {track: 0x13, flag: 0x144, plays: 0x12}  # then: this track plays that once the flag is set (SAILED_TO_VERLA)
```

- **`tracks`:** for each room music index (a room's `bgm`, counting from 0), the sound command the room plays as it loads: a music track (`0x01`-`0x40`, the music slots of `bank_mapping.yaml`) or one of the sound driver's commands (`0xFD` fade out, `0xFE` stop, `0xFF` mute). The game's table has 20; the engine takes any number (1 or more), and refuses a room whose `bgm` has no entry. A room whose track is already playing keeps it playing.
- **`tree_warp_track`:** while this track plays, warp pads take the tree warp, out and in (see [Room effects](#room-effects)). Any of the commands `tracks` may hold.
- **`silent_while_flag`:** while this story flag is set (`TestFlag FLAG_INTRO_IN_PROGRESS; bne _musicDone`), a room's load starts nothing, and the track that was playing goes on (so the tree warp test compares with it).
- **`swaps`:** then, in order, each applied to the track the one before left: a track equal to `track` becomes `plays` if `flag` is set (`cmpi.b #track,d0; bne; TestFlag flag; beq; move.b #plays,d0`). The game's are the village theme once the Swamp Shrine's boss is dead, and the overworld once Nigel has sailed to Verla. The code has exactly two, so the list has exactly two entries, each `{track, flag, plays}`, every key required: `track` any byte (a track no room plays is never swapped), `plays` one of the commands `tracks` may hold. Each flag is a story flag (byte * 8 + bit), which the engine refuses at or past [`state.yaml`](#stateyaml)'s `flags` (the game state is then unavailable).

Every release has the same table, track and flag tests. Without the file, or with one that is malformed, the archive loads without rooms, and the engine logs why. The exporter refuses, saying why, a game whose table or tree warp track holds anything else than the commands above, or a room whose `bgm` is past the table (the game would read the bytes after it), rather than write an archive the engine refuses.

## state/

The game state: the player's progress, as the game saves it (`SaveGameRamPtrs`, `savegame.asm`), and how a new game starts. The game keeps all of it in its code's operands: liblandstalker reads it from the code of each release and of the disassembly, checking that each routine is the one it knows (all of its bytes but the operands), and can write it back within the instructions' widths. Every release has the same values. The three files are read together when the archive opens: if any of them is missing or malformed, or names a flag, item or room the state doesn't have, the engine runs without a game state and logs why (the rest of the archive still works). The exporter stops, saying why, with a game whose code liblandstalker can't read (a hack that changed one of these routines, or a disassembly built with `DISABLE_INTRO`, whose `LoadGame` and `ClearGameData` differ).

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
gold_limit: 0xFFFF         # AddGold saturates here
sword_charge_full: 0x3200  # IncrementSwordCharge fills the charge to this
life_stock:
  item: 62                 # GetItem: this item is a Life Stock, not stored
  max_health_gain: 0x100   # added to the maximum health
  health_gain: 0x100       # added to the health
hud_item: 0                # UpdateEkeEkeHUD: the HUD shows this item's count
```

- **`flags`, `chests`, `rooms_visited`:** how many there are, in bits, from the sizes of the RAM blocks `SaveGameRamPtrs` saves that the code uses for them (the flags are two blocks of `0x20` bytes, `g_Flags` and `g_AdditionalFlags`, which `g_Flags+(flag >> 3)` addresses as one). Each is a multiple of 8. `inventory_items` is the item id mask of `GetItemInventoryQty` and `UpdateItemQtyInInventory` plus one (`andi.w #$003F`), each item a nibble of `g_Inventory`. These four are the RAM's layout: liblandstalker can't change them. Nor can it change `gold_limit`, which is the 16-bit word's carry (`add.w`; `bcc`; `move.w #$FFFF`), or `hud_item`, as the item routines refresh the HUD for their own items. Every item the archive has (the item entity types, so the menus' tables too, and `spawn_rules.yaml`'s `life_stock_item`) must be below `inventory_items`: the game masks an item id with it, so one past it would share another's count, and the engine refuses such an archive's game state rather than model that.
- **`room_load`:** what every room load does to the flags: `scratch_flags`, a flag byte (0 to `flags / 8 - 1`, the operand an address, so past `0xFF` too) it clears; `duel_flag`, a flag it clears, restoring the health saved in `Player_TempHealth` if it was set (Fahl's duel).
- **`sword_charge_full`:** the sword charge meter's full value (all three operands of `IncrementSwordCharge`).
- **`life_stock`:** what `GetItem` does with a Life Stock: `item`, an item id (0 to `inventory_items - 1`) that is never stored, but adds `max_health_gain` to the maximum health and `health_gain` to the health (256 a heart), and sets the room's sold flag.
- **`hud_item`:** the item whose count the status bar shows beside the EkeEke symbol (0 to `inventory_items - 1`).

### new_game.yaml

liblandstalker's `RoomData::GetNewGameRulesYaml`: what a new game starts with (`LoadGame` and `ClearGameData`, `mapload.asm`), and what the intro's end changes (`CSA_0112` and `CSA_0113`, `dialogueactions.asm`). Everything else saved starts at 0: an empty save slot is erased (`EraseSaveslot`) and loaded (`LoadSavedGame`) as any other, and `LoadGame` takes `Player_X` 0 for a new game.

```yaml
location: {room: Room139, x: 0x3E, y: 0x18, sub_x: 0x08, sub_y: 0x08, z: 0x90, floor: 0x90, facing: NE}  # ClearGameData: where the new game starts (the intro); the sub-position InitLoadGameState's, the facing the blank save slot's
health: 0x3FF              # ClearGameData: the health ($100 a heart)
max_health: 0x3FF
flags_set: [0x13B]         # LoadGame sets these flags (INTRO_IN_PROGRESS)
flag_bytes: {0x3B: 0x03}   # LoadGame sets these flag bytes
intro_end:
  consume_item: 29         # CSA_0112 consumes this item
  location: {room: Room148, x: 0x20, y: 0x26, sub_x: 0x08, sub_y: 0x08, z: 0x90, facing: SW}  # CSA_0113: where the game proper starts
  flags_cleared: [0x13B]   # CSA_0113 clears these flags (INTRO_IN_PROGRESS)
```

- **`location`:** the room, the cell (`x`, `y`: `Player_X` and `Player_Y`, in the map space warps use, 0-255), the height `z` (16 a level) and `floor` (`Player_FloorHeight`, 0-255) that `ClearGameData` sets; the sub-position (`sub_x`, `sub_y`, 0-15) that `InitLoadGameState` sets before every slot loads (`move.b #$08,(Player_SubX).l` and `SubY`: a save keeps only `Player_X` and `Player_Y`); and the `facing`, which no code sets: the erased slot's 0, `NE`, always (liblandstalker refuses another). The engine places the player's floor height from the room, so it reads `floor` but doesn't keep it.
- **`health`, `max_health`:** 0-65535, 256 a heart. The defence `ClearGameData` also sets isn't part of the state: the game works it out again from the armour at every room load.
- **`flags_set`, `flag_bytes`:** the flags `LoadGame` sets, then the flag bytes (`0` to `flags / 8 - 1`) it sets to a value (0-255). The code has one of each, so liblandstalker refuses any other number (the engine reads any number). A flag byte is an address's offset, so it may be past `0xFF`.
- **`intro_end`:** `consume_item`, the item `CSA_0112` consumes (`CheckAndConsumeItem`: left carried with none; 0 to `inventory_items - 1`); `location`, where `CSA_0113` puts the player: room, cell, sub-position (`sub_x`, `sub_y`, 0-15, 8 a cell's centre), height and `facing` (`NE`, `SE`, `SW` or `NW`, the game's `DIR_` order), with no floor height; `flags_cleared`, the flags it clears. The engine doesn't play the intro, so it starts a game at the intro's end.

### flag_names.yaml

The story flags' names, for showing them: liblandstalker's `flags` labels, whose defaults are the disassembly's `code/include/constants/flags.inc` (each `FLAG_<NAME>: equ $NNN`, without its prefix; 368 of the 512). A map of flag to name, `{}` if there are none:

```yaml
0x000: INTRO_DONE
0x002: ROOM_012_A
0x13B: INTRO_IN_PROGRESS
```

Each flag is named at most once, below `state.yaml`'s `flags`, and each name is capital letters, digits and underscores. A flag without a name is shown as its number.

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
| The Nole warp's colours | `graphics/palettes/KazaltWarpPalette.yaml` |
| Room music, and the warp pads' effects | `sound/room_music.yaml`, each room's `bgm`, `rooms/room_effects.yaml`'s `warp_pad` |
| Moving between rooms | Each room's `warps`, `doors`, `flags.room_transitions`, `room_z_begin`, `room_z_end`, `fall_destination` and `climb_destination`, and `heightmap.csv` for the stairs, pits and ladders |
| Text | Everything in `strings/` |
| Character voices | `strings/talk_sfx.yaml` (the special characters'; `entities/entities.yaml`'s `talk_sfx` has the others', which the engine doesn't use yet) |
| Entities | `entities/entities.yaml`, `entities/spawn_rules.yaml`, `graphics/palettes/LowSpritePal<NNN>.yaml`, `HiSpritePal<NNN>.yaml`, each room's `entities` and the entity tables in its `flags`, and each sprite's `hitbox` and `animation_flags` |
| Collision and gravity rules | `entities/physics.yaml` (read when the archive opens) |
| Entity behaviour scripts | `entities/behaviours/`, `entities/spawn_rules.yaml`'s `behaviours`, `entities/enemy_ai.yaml` (read when the archive opens) |
| Game state | `state/state.yaml`, `state/new_game.yaml`, `state/flag_names.yaml` (read when the archive opens), `sound/room_music.yaml`'s `silent_while_flag` and `swaps`, `entities/spawn_rules.yaml`'s `life_stock_item`, `life_stock_max_health` and `item_limit_exempt_room`, and each room's `room_visit_flag` and `lifestock_flag` |

The rest of the layout is filled in as the engine starts using it.
