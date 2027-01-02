# Save files

**Status: the format is done, but the game doesn't write these files yet.** Until the engine's first release it may still change, and it stays at version 1.

Each save is one small text file, YAML, of about 0.5 to 8 KB. It can be read, backed up, sent to somebody else and edited. It works in all six releases of the game, with the same chests opened.

The engine writes and reads it in `src/saves/SaveFile.cpp`, saves to a slot in `src/saves/Saver.cpp`, and keeps the slots in `src/saves/SaveStore.cpp`.

## Where the files are

`slot001.yaml` to `slot256.yaml`, in `saves/<id>/` in the engine's folder:

| System | The engine's folder |
|---|---|
| Linux | `~/.local/share/landstalker_engine/data/` (or `$XDG_DATA_HOME/landstalker_engine/data/`) |
| Windows | `%APPDATA%\landstalker_engine\data\` |
| Web | no files: the browser keeps one record a slot |

`<id>` is the mod's `id` in its `lua/lua.yaml`, or `landstalker.original` without one. All six releases share one list. (The folder was called `dds520` until 2027. The engine renames it, with the ROM and the mods' files in it. If a `data` with something in it is there already, both stay as they are, only `data` is used, and the log says so. If the renaming fails, the engine uses `dds520` for that run and tries again at the next start. If `data` is a file or a link of yours, it isn't touched, and `dds520` is used. An engine from before the change looks only in `dds520`: once the folder is renamed it doesn't find the ROM, and what it keeps in a new `dds520` isn't used here.)

## An example

```yaml
# A Landstalker save (docs/save_format.md)
version: 1
location: {room: Room597, x: 0x1B, y: 0x1B, facing: NE}  # Massan/597 Church
original_room: Room597
health: 0x02C0  # 3 of 4 hearts
max_health: 0x03FF
gold: 57
status: 0x00
play_frames: 82915  # 0:23:01
attack_strength: 0x0100
equipped:
  sword: 1  # Magic Sword
inventory:
  0: 3  # EkeEke
  1: 1  # Magic Sword
  29: 0  # Statue of Jypta
flags: 0x010-0x012, 0x1D8, 0x1D9
chests:
  Room594: 0
  Room599: 0
rooms_visited: 118-127, 488-495
values:
  lua.speed: 3.0
  lua.visits: 12
...
```

What follows a `#` is for people. It is written from the archive being played, and never read.

## The keys

All are required but `chests_other`. Numbers are decimal or `0x` hex.

| Key | What | Range |
|---|---|---|
| `version` | the format's version | 1 |
| `location.room` | the room as loaded, its story variant included | one of the archive's rooms |
| `location.x`, `location.y` | the cell. A load puts the player in its middle, on the highest floor | 0 to 255 |
| `location.facing` | | `NE`, `SE`, `SW`, `NW` |
| `original_room` | the room before its variant: it gives the place's name, the speakers and the shop | one of the archive's rooms |
| `health`, `max_health` | 0x100 a heart | 0 to 0xFFFF |
| `gold` | | 0 to 65535 |
| `status` | the sum of: 1 poison, 2 confusion, 4 paralysis, 8 curse, 16 no healing | 0 to 0x1F |
| `play_frames` | the time played, in frames: 216,000 an hour | 0 to 0xFFFFFFFF |
| `attack_strength` | the strength of the last hit on the player. It does nothing by itself, but the original saves it | 0 to 0xFFFF |
| `equipped` | `sword`, `armour`, `boots`, `ring`: the item worn. Left out: nothing | items of that row of the equip menu (`strings/` has their names) |
| `inventory` | item: how many. 0: had once, none left. Left out: never had | the archive's items. More than the item's maximum is lowered to it |
| `flags` | the story flags set (`state/flag_names.yaml` names them) | a set, below `flags` in `state/state.yaml` |
| `chests` | room: which of its chests are opened, counted from 0 in the room's `chests` list | a set for each room |
| `chests_other` | opened marks that are no chest's, which only Lua sets. Left out without any | a set, below `chests` in `state/state.yaml` |
| `rooms_visited` | the rooms' `room_visit_flag` numbers | a set, below `rooms_visited` in `state/state.yaml` |
| `values` | the Lua variables with `lifetime: saved`, as `lua.<name>` | numbers |
| `...` | the end mark, always the last line | |

- **An empty map** is `{}`.
- **A set** is numbers and runs (`3-5`) in rising order, split by commas, or `none`. It may go over several lines; a comment may only stand after the last.
- **A room's name** is in double quotes unless it is `Room` and digits, since YAML would read some names (`null`) as something else.
- **A value** of an `f64` has a point or an exponent, or is `.inf`, `-.inf` or `.nan`. It comes back to the bit, but any NaN comes back as the same one. Other types are whole numbers, a bool 0 or 1.

## Editing a file

The keys may be in any order. Comments, blank lines, Windows line ends, a byte order mark, and spaces or blank lines after the end mark change nothing. More health than the maximum is accepted, as in the original.

The reader is strict otherwise, so that a damaged file isn't taken for a good one. The whole file is refused, and never changed or removed, for:

- a missing end mark (the file was cut off), or a second document after a `...` or `---` in the middle;
- a key that is missing, unknown or there twice;
- a number out of its range, or with anything after it; a set that isn't in rising order;
- a room, item or flag the archive doesn't have (but for rooms in `chests`), or an item worn in the wrong place;
- a name in `values` that isn't `lua.` and a variable's name, or a value that isn't a number;
- a newer version, more than 1 MB, or a control character 0x00 or 0x04.

There is no checksum, because it would refuse every edited file. So a change that still makes sense (56 golds for 57) isn't noticed.

## What isn't saved

- **As in the original:** the player's height and place within the cell, what they carry, the sword's charge, the counters of poison and paralysis, the music, the random numbers, and everything in the room. A load enters the room afresh.
- **Poison** is saved without its counters, as in the original. After a load it no longer wears off by itself, and the first step costs a heart. Cure it before saving.
- **Worked out again:** the defence (from the armour worn) and the equip menu's picks.
- **Lua:** `session` and `room` variables, globals, running coroutines, and `storage.*` files, which belong to the mod and not to a save.

## For mods

- **Give `lua/lua.yaml` an `id`.** Without one, a mod shares the original game's slots.
- **Add a new chest after a room's old ones**, at the end of its `chests` list. Saves name chests by room and place, so chests added there, or in any other room, don't disturb old saves.

What happens to an old save when the mod changes:

| The change | The save |
|---|---|
| more flags, rooms, items, or chests after a room's old ones | loads; the new ones are unset |
| a chest is gone, or a room that only `chests` names | loads. The entry is kept and written back at the next save |
| a new `saved` variable | starts at its `initial` |
| a variable's `initial` changed | so does its value in old saves that don't hold it |
| a variable is gone, or no longer `saved` | its value is kept and written back at the next save |
| a variable's type changed | the value stays if it fits (`3.0` fits a whole number's type), else it starts at its `initial` and the old value is lost |
| an item's maximum is lower | the count is lowered |
| a number in `chests_other` is now a chest's | left out, or that chest would be open |
| a room or item the save uses is gone or renamed, or a set is shorter and a saved number lies past it | refused |

Whatever was kept, lowered or left out is logged.

A save doesn't say which mod wrote it: one moved into another mod's folder is only refused if something in it is missing there.

## Versions

- From the first release on, any change of the keys or their meaning raises `version`. The engine then turns an older file into the next version, step by step, before it reads it, so every old save loads. It is written in the new form when the player saves next.
- A file of a newer version is refused and left alone.
- A sample of each version stays in the tests (`tests/saves/data/`).
- A field added to the game's state must be saved or left out on purpose: `tests/saves/SaveArchives.h` names them all and doesn't compile until the new one is there.
