# Lua scripting (API level 3)

**Status: draft.** The engine runs Lua for what the archive's data can't say. It runs a WaitForCondition condition that the conditions' vocabulary lacks (`Lua:` in `entities/behaviours/conditions/Condition<NNN>.yaml`), a room action's body (`lua:` in `rooms/room_actions.yaml`), and a mod's own logic, through hooks into the game's frame and its room loads. Lua is engine-only: it is never written to a ROM or the disassembly, and the game's own behaviour scripts stay ROM data (`entities/behaviours/`). The original game runs no Lua: an archive the exporter writes has no modules, no Lua condition and no `lua:` room action, and a session over it never even makes a Lua VM.

The engine fetches Lua 5.4.9 when it builds and compiles it as C++, so a Lua error unwinds the engine's code like any C++ exception. Its licence (MIT) is installed beside the engine as `licenses/lua.txt`.

The scripting side is meant to be as open as is reasonably safe. Scripts get the whole Lua language (floats, coroutines, metatables, finalizers, `load`, most of `debug`) and every file of the archive. Their limits protect the player's machine and the engine's own state, not the scripts from themselves. Each limit is the archive's to ask for (`lua.yaml`'s `limits`), up to the player's ceiling (The player's ceiling, below), which only the player can lift, up to `unlimited`.

## Files

`lua/lua.yaml` is required in every archive. The exporter writes it with no modules:

```yaml
api: 3                    # the API level the scripts need: an engine with a lower one refuses them (1 to 3)
id: my-mod                # optional: the mod's name, which names its storage area
limits:                   # optional, as is each key: a positive integer (decimal or 0x hex) or unlimited
  instructions: 10000000  # each call (a Lua condition, a hook, a room action): VM instructions plus its work in C
  load: 100000000         # each module's top level (at the session's start, or when first required)
  dispatch: 20000000      # all of one frame's calls together: its Lua conditions and its hooks' functions (a room load's Lua: one total)
  memory: 0x10000000      # 256 MiB: the session's Lua heap, plus the engine's copies made for it
  log: {bytes: 4096, messages: 200, per_second: 1000}
  storage: {bytes: 0x1000000, files: 4096}   # or storage: 0x1000000 (the bytes alone)
  conditions: {200: unlimited}               # per Lua condition id: its calls' instructions
  hooks: {frame: 1000000}                    # per hook name: its calls' instructions (room_spawn: the lua: room actions' too)
modules: [lib.cells, crates]   # loaded as the session starts, in this order (others load on require)
variables:                     # the values the scripts keep in the game state
  digest: {type: u32, lifetime: session, initial: 0}
  speed: {type: f64, lifetime: saved, initial: 1.5}
```

Only `api` is required, and no other key is allowed. The refusals each name the key's line:

- **Numbers.** A number is decimal or `0x` hex. One past 2^63 - 1 is refused as out of range, and text that isn't a number is refused as not an integer.
- **The id.** An `id` is 1 to 64 of `a-z 0-9 _ -`, not starting with `-`. It may not be a Windows device's name (`con`, `prn`, `aux`, `nul`, `com0`-`com9`, `lpt0`-`lpt9`), because that would make its storage folder a device.
- **Memory.** `limits.memory` is at least `0x100000` (1 MiB).
- **Hook limits.** A key of `limits.hooks` must be a hook's name (Hooks, below).
- **Module names.** A module name is `[A-Za-z_][A-Za-z0-9_-]*` parts joined by `.`, and its file (`lua/a/b.lua` for `a.b`) must be there.

The other files in `lua/` (and anywhere else in the archive) are the scripts' to read, with `require` or `archive.read`. archive_check warns about a `.lua` file in `lua/` that doesn't compile, since only a `require` of it would fail. It also warns about a module that sets a reserved global (Reserved names, below).

The archive's other files still load when its scripts can't. A listed module that doesn't compile refuses the scripts, naming its file and line. Then only the Lua conditions fail: each stops its entity, and the failure is logged once.

## The language

Scripts get stock Lua 5.4, with integers and floats, strings, tables, metatables, closures, coroutines, `goto`, to-be-closed variables (`<close>`), finalizers (`__gc`) and the libraries below. Globals are ordinary: a mod may set its own, and may replace any of the engine's for its own scripts. The engine never looks a global up: its own objects are in its registry, so a script that sets `player = nil` breaks only itself.

The things that differ from stock Lua:

- **The text is fixed.**
  - Strings hash with a fixed seed.
  - `table.sort`'s pivot is fixed.
  - Strings compare bytewise (`<` doesn't follow the locale).
  - The same script gives the same results on every platform and in the browser, as far as Lua's own arithmetic does (floats are IEEE doubles everywhere).
  - `pairs` goes in Lua's own order, which depends on a table's history but not on the platform: tables keyed by tables or functions use addresses, so their order differs between runs.
- **`load` takes text only.** A binary chunk is refused, because Lua doesn't check bytecode, so a crafted one could take over the engine.
- **No files.** There is no `loadfile`, `dofile` or `io`, and no `os.execute`, `exit`, `getenv`, `remove`, `rename` or `tmpname`. `os.setlocale` only reads the locale (`os.setlocale()`): the locale is the whole engine's.
- **`require`** reads the archive only (Modules, below).
- **`debug`** has the functions that can't reach the engine (debug, below).
- **`print`, `warn` and `log`** write to the engine's log (Logging, below).

### Globals

| Name | What |
|---|---|
| `_G`, `_VERSION`, `assert`, `error`, `getmetatable`, `setmetatable`, `ipairs`, `pairs`, `next`, `select`, `type`, `tostring`, `tonumber`, `rawget`, `rawset`, `rawlen`, `rawequal`, `pcall`, `xpcall`, `load`, `collectgarbage` | stock: see the notes above and in The budget |
| `string`, `table`, `math`, `utf8`, `coroutine` | stock, each whole (the loops in C charged) |
| `os` | `time`, `clock`, `date`, `difftime`, and `setlocale` to read the locale |
| `debug` | below |
| `package`, `require` | below |
| `print`, `warn`, `log` | to the engine's log |
| `archive`, `storage`, `json`, `yaml` | the archive's files, the mod's storage, data formats |
| `player`, `entity`, `entity_count`, `entities`, `flag`, `set_flag`, `clear_flag`, `item_count`, `item_carried`, `give_item`, `take_item`, `equipped`, `chest`, `set_chest`, `room_visited`, `set_room_visited`, `game`, `vars`, `sound`, `random`, `events`, `engine` | the API (API 2 and 3, below) |

A misspelt global reads nil, as in stock Lua. If it is then called or indexed, the error names the global and suggests a close one: `attempt to call a nil value (global 'flg') (did you mean 'flag'?)`.

### debug

| Function | As stock, except |
|---|---|
| `traceback` | – |
| `getinfo` | `'f'` gives nil for a C function (the engine's own functions trust their arguments, so no script may hold one). `'L'` works. |
| `getlocal`, `setlocal` | A level that is a C function's is refused: `level 1 is a C function's: its locals are the engine's`. A level or index given as a string or a float is taken as its integer first. Named locals and varargs (`(vararg)`, a negative index) are as stock. Lua's own slots, whose names start with `(` (a `for`'s `(for state)`, `(temporary)`, `(C temporary)`), are the VM's: `getlocal` gives their names with `nil` for their values (a `(temporary)` slot past a frame's live values still holds what earlier calls left there, the engine's values among them), and `setlocal` refuses them: `local 2 at level 1 is Lua's own (for state): only named locals can be set`. |
| `getupvalue`, `setupvalue`, `upvalueid`, `upvaluejoin` | Lua functions only: `a C function's upvalues are the engine's`. |
| `getmetatable`, `setmetatable` | Not on a userdata (`a userdata's metatable is the engine's`). Every other type is allowed: `debug.setmetatable(0, {__index = math})` makes `(4):sqrt()` work. |

There is no `sethook` or `gethook` (the budget is a hook), no `getregistry` (the engine's references), no `getuservalue` or `setuservalue`, no `debug.debug` (it would wait on the console), and no `setcstacklimit`.

### Modules

- **Search.** `require(name)` looks in `package.loaded`, then `package.preload`, then the archive. For `a.b`, `package.path`'s templates give `lua/a/b.lua`, then `lua/a/b/init.lua`. A name is `[A-Za-z_][A-Za-z0-9_-]*` parts joined by `.`.
- **The package table.** It is the scripts' own: `package.loaded`, `package.preload`, `package.path` (archive paths only, never the user's disk), `package.searchers`, `package.searchpath`, and `package.config`. There are no C modules: no `cpath` or `loadlib`.
- **Templates.** A template's candidate (its `?`s replaced by the name, with `searchpath`'s separator replaced in the name first) is an archive path or names no file (The archive, Paths): one longer than an archive path can be is never built (`no file '...' (longer than an archive path can be)`), and a NUL is a byte of the path, so it names no file. What a search reports it tried stops past 4096 bytes.
- **Loading.** A module's top level runs under `limits.load`, whether it runs as the session starts (a listed module) or at a `require` in a call. A `require` in a call (or in another module's top level) also runs it on what is left of that budget, whichever is less, and charges what it ran to it. So no loop of `require`s (with `package.loaded` cleared, `package.preload` or a searcher of the script's own) runs past the call's budget. A module stopped by its caller's budget isn't marked failed: a later call can load it.
- **Failures.** A module that fails stays failed: `require` raises its first error again rather than run it again. Modules that require each other are refused: `modules require each other: a -> b -> a`.
- **What a module returns.** A module returns what `require` gives (nil becomes `true`), as stock.

## The session

One Lua VM, the host, lives for a game session, from the first room load or frame that needs it to the session's end. It is made as the session's first room's entities spawn if the archive has modules (before that room's `lua:` room actions and `room_spawn`), or else at the first `lua:` room action or Lua condition that runs. A new game or a loaded game is a new session, with a host of its own, made the same way. If it can't be made (memory), the session runs without scripts.

As it is made, it loads the listed modules in order, then runs the `session_start` hooks, so `session_start` comes before every room hook. Made as the first room spawns, `session_start` sees that room as `room_spawn` does (Room spawn, below): its records, not placed bodies, so a placed body's fields (`floor`, `speed`, `hostile`, ...) are read and written at `room_load`. A host made later runs its `session_start` as soon as it can: after the room actions if a `lua:` entry made it, else at the next frame (or room load). Make the spawn-time writes in `room_spawn`, which runs at every load, not in `session_start`. Lua's state (globals, module tables, coroutines, metatables) lives through the whole session, across rooms. A room's entity handles are only valid in their room (API 2, Bodies).

Two hosts never live at once. A new session's host is made only after the old one is closed, so its finalizers have run, and their storage writes are done: opening another archive closes the old session's Lua before the new session's first room loads.

## Hooks

`events.on(name, fn)` registers `fn` for a hook, after the functions registered earlier. `events.off(name, fn)` removes it, and gives whether it was there.

| Hook | When | Arguments |
|---|---|---|
| `session_start` | once, as the session's host is made, after the modules load | – |
| `room_spawn` (API 3) | each room load, as its entities spawn: after the room actions (and their `lua:` entries), before the flag tables, their placing and their behaviours' reset (Room spawn, below) | the room's index, the original room |
| `room_load` | at each room's first frame, after its entities spawn, before their behaviours run | the room's index |
| `room_leave` | as a room is left (a door, a warp, a fall) | the room's index |
| `frame` | each game frame, after the entities' behaviours | the frame's count |

Each function is its own call, with its own budget (`limits.hooks.<name>`, else `limits.instructions`). Its writes are all or nothing (Errors, below). A function that fails has its writes undone, is logged once, and is unregistered: `Lua: the frame hook lua/mod.lua line 3: ... (unregistered)`. A hook's sounds play after the entities' sounds of the frame.

The `frame` hook's functions share `limits.dispatch`, the frame's total, with the frame's other calls (The frame's total, below). `session_start`, `room_spawn`, `room_load` and `room_leave` come once for their event, so each of their dispatches has a whole `limits.dispatch` of its own, which the frame's conditions can't spend first; what it ran then counts to the frame's total. A room load's `lua:` room actions and its `room_spawn` functions are one dispatch: they share one total. A function stopped by the total, not by its own budget, has its writes undone but stays registered (`... ran past its N instructions (lua.yaml limits.dispatch) (undone; called again next time)`). Once the total is spent, the dispatch's other functions aren't called. So a mod that registers thousands of functions can't hold up a frame for thousands of budgets.

`events.on` and the API's reads and writes need a world: at a module's top level they raise `... isn't available while lua/mod.lua loads: use it inside a function (or a hook: events.on)`, except `events.on` itself, which a module calls to register.

## API 2

### Bodies

- **Handles.** `player` is the player. `entity(k)` is the room's entity `k`, counting from 0 in room order (the game's sprite `k + 1`; there is no cap of 15). `entity_count()` says how many there are, and `entities()` iterates over them (`for e in entities() do ... end`).
- **A condition's `self`** is the waiting entity.
- **Comparing and keeping.** A room's handles are the same object on each call in the room, so they compare with `==` and work as table keys. Kept past the room, a handle raises: `entity(3) is a handle from a room since left: a room's entity handles are its own`.
- **Entity extras.** `e.slot` is an entity's `k`, `e.type_name` its type's name, and `e:hide()` hides it as the game's HideSprite does. As the room's entities spawn (API 3: Room spawn), `e.behaviour_word`, `e:end_list()` and `e:retype{...}` too.

The fields have the same names, bodies and encodings as the YAML conditions' (`world_fields_test` keeps the two the same). The Lua-only ones are marked.

| Field | Bodies | Value | Write | Needs |
|---|---|---|---|---|
| `x`, `y` | both | the cell bytes | an entity's, at spawn only (Room spawn) | |
| `sub_x`, `sub_y` | both | 0-15 within the cell | | |
| `fine_x`, `fine_y` | both | `x * 16 + sub_x` | | |
| `z`, `z_low` | both | the Z word, its low byte | an entity's `z`, at spawn only | |
| `floor`, `on_floor` | both | FloorHeight; whether `z_low` is it | | |
| `facing` | both | `"NE"`, `"SE"`, `"SW"`, `"NW"` | the same strings | |
| `action` | both | the QueuedAction word (the player's Player_Action) | | |
| `previous_action` | both | PrevAction | | `previous_action` |
| `fall_jump_rate` | player | the FallRate:JumpRate word | | |
| `hurt_timer`, `special_animation` | player | g_PlayerHurtTimer, g_PlayerAnimation | | `player_status` |
| `walk_backwards` | player | CombatFlags bit 1 | boolean | |
| `standing_on` | both | the body underneath: `player`, an entity, or nil | | |
| `hostile` | entities | InteractFlags bit 7 | boolean, as MakeHostile / MakeNonHostile (the spawn's flags too) | |
| `invincible`, `health` | entities | CombatFlags, CurrentHealth | | `health` |
| `parked` | entities | `false`, `"x"` (X byte $7F), `"xy"` (X/Y word $7F7F) | `"x"`, at spawn only | |
| `gravity` | entities | FallRate bit 7 clear | boolean | |
| `ground_type` | entities | GroundType & $3F | | |
| `hitbox_z_end_low` | entities | HitBoxZEnd's low byte | | |
| `chest_opened` | entities | its chest's flag | | `chest_index` |
| `not_solid` | entities | StateFlags bit 4 | boolean | |
| `type` (Lua only) | entities | the entity type | | |
| `speed` (Lua only) | both | the body's speed | 0-255 | |
| `size`, `height`, `graphic` (Lua only) | both | the body's | | |
| `hidden`, `carried` (Lua only) | entities | StateFlags | `hidden`: boolean, at spawn only | |
| `liftable`, `no_rotate`, `frictionless`, `no_draw` (Lua only) | entities | InteractFlags | boolean | |

- **A field the body hasn't** is an error: `'walk_backwards' is the player's field, not an entity's`.
- **A field the engine doesn't keep yet** stops the call as UNSUPPORTED, naming the feature (below). `engine.has("health")` says whether it is kept.
- **Writes.** A write to a field with no write is refused: `entity.floor can't be set (docs/lua_api.md lists the fields scripts set)`. (`x`, `y`, `z`, `hidden` and `parked` are written only as the room's entities spawn: Room spawn, API 3.) The Lua-only fields and the writes of `facing`, `hostile` and `speed` need the `lua_state` feature, which the engine has and the reference model doesn't.

### Story

| Name | What |
|---|---|
| `flag(id)`, `set_flag(id)`, `clear_flag(id)` | a story flag, by number (`0x13B`) or by `state/flag_names.yaml`'s name (`"MASSAN_RESCUE_DONE"`) |
| `item_count(id)`, `item_carried(id)` | how many of an item are carried; whether it ever was |
| `give_item(id)`, `take_item(id)` | as the game's item rules (a take gives whether there was one) |
| `equipped(slot)` | the item in `"sword"`, `"armour"`, `"boots"` or `"ring"`, or nil |
| `chest(id)`, `set_chest(id, opened)` | a chest's opened flag |
| `room_visited(id)`, `set_room_visited(id, visited)` | whether a room was visited (the map) |
| `game.gold`, `game.health`, `game.max_health` | read and write (0-65535) |
| `game.status` | the status bits, read and write (0-255) |
| `game.room`, `game.frames`, `game.sword_charge`, `game.room_serial` | read only: the room, the frames played, the sword's charge, the room's serial (one more each room loaded) |
| `game.original_room`, `game.music` (API 3) | read only: `g_OriginalRoom` (the room asked for at the last room change that wrote it, before the story chose a variant), and `g_BGM`, the track playing (0 before any; as a room's entities spawn, still the previous room's: the room's own starts after) |
| `game.playback` (API 3) | `g_ControllerPlayback`'s word (feature `playback`); written (0-65535) only as a room's entities spawn |
| `vars.<name>` | a `lua.yaml` variable: its type's range is checked on every write; `pairs(vars)` gives them in `lua.yaml`'s order |

### Media and the engine

| Name | What |
|---|---|
| `sound(id)` | queues a sound effect (0-255), after the earlier ones of the frame |
| `random(n)` | 0 to n - 1 (1-65535), from the game's own random numbers (g_RNG: GenerateRandomNumber). `math.random` is Lua's own, seeded afresh each session. |
| `engine.api` | the engine's API level (3) |
| `engine.has(feature)` | whether a feature is kept |
| `engine.release` | the archive's release, as its `manifest.yaml` names it (`"USA"`, `"UK"`, `"German"`, `"French"`, `"Japanese"`, `"USA Beta"`), or `""` |
| `engine.platform` | `"native"` or `"web"` |
| `engine.version` | the engine's version (`"dev"`) |

Features: `game_state` (flags, items, gold, health: a game state), `health` (per-entity health), `chest_index`, `previous_action`, `player_status`, `playback` (the controller playback word: kept as a room's entities spawn, not yet in a frame), `attack_bits`, `memory` (`vars`), `lua_state` (the API 2 and 3 writes and Lua-only fields).

## Room spawn (API 3)

As a room loads, the game spawns its entities' records, then changes them (`CheckFlags`: the room actions, then the flag tables), then places them (positions, hitboxes, the arrival lift) and resets their behaviours. A mod changes the records at the room actions' point, before the tables and the placing, so the game's own load does the rest: the lift, the parking of overlaps and a respawn's position follow what it wrote. `room_load` comes at the room's first frame, after all that: a move there isn't placed again.

The order of a load:

1. The room's bookkeeping (the scratch flags, the room visited), its tile swaps, the player's arrival.
2. The records spawn, their scripts loaded and their `Init*` saved.
3. `rooms/room_actions.yaml`'s entries in order (the stock ones, or the mod's edited file); a `lua:` entry's body runs in its place.
4. The `room_spawn` functions, in registration order (after the `session_start` of a host a `lua:` entry made).
5. The flag tables (they see the flags the Lua wrote).
6. The positions and the lift; the behaviours' reset.
7. The music.
8. At the room's first frame, `room_load`.

(With modules, the session's host is made, and `session_start` runs, before 3 of the session's first room.)

**What a mod can do.** It replaces or removes a stock room action by editing its archive's `rooms/room_actions.yaml` (there is no call to cancel one). It adds one keyed and ordered among them with a `lua:` entry ([assets_format.md, Room actions](assets_format.md#room-actions)), a function of `room` and `original_room` whose key and `continue` are the chain's, or one for every room with `events.on("room_spawn", fn)`. It overrides what the stock entries wrote in `room_spawn`, or after the tables in `room_load`.

**The world.** Both run over the room's records as the game has them then, not over bodies:

- `entity(k)` is any record of the room, past the end of the list too (`entity_count()` counts them all), and the handles are the room's: the same objects at `room_load` and after. From `room_load` on, `entity_count()` counts the placed entities only (up to the end of the list): a handle to a record past it then reads as a cleared slot, and its writes and hides do nothing.
- Reads give the record's bytes: `x`, `y` (`0x7F` parked, an X with bit 7 the end of the list), `z`, `facing`, `hidden`, `parked`, `hostile`, `invincible`, `type`, `graphic`... `standing_on` is nil and `action` 0, as the game clears them. `floor`, `on_floor`, `ground_type`, `hitbox_z_end_low` and `speed` aren't set until the entities are placed: reading one raises `entity.floor isn't set until the room's entities are placed (read it at room_load)`.
- The player is as they arrived (their fields final), and read only: `player.x can't be set`.
- The flags, the story, `vars`, items, chests and rooms visited are the session's, read and written as in a frame; `sound` queues a sound effect with the room load's; `random` draws the game's numbers.

**The spawn-time writes.** Only here (at `room_spawn` and in `lua:` entries) may Lua write these, each as the room actions write the record. Anywhere else they raise `entity.x is set only as the room's entities spawn (room_spawn, or a room action's lua:)`, since mid-frame they would need the body's position, hitbox and lift worked out again.

| Write | What |
|---|---|
| `e.x`, `e.y` | the cell bytes (0-255), the sub-cell and `Init*` kept; the other byte as the record has it. An X of `0x7F` parks it by X; an X with bit 7 ends the list there. A Y keeps a record parked by X, or ending the list, so. `0x7F` in both (written in either order) reads as parked `"xy"` and is placed parked by X and Y (the game's tests read the bytes), its other fields kept (`hide()` moves it offscreen too). A cell brings back a record parked or ending the list, as in the game. A Y of `0x7F` under an X that isn't (the game's parked by Y alone, which the engine doesn't keep) is placed as a cell, and logged. |
| `e.z` | the Z word (0-65535) |
| `e.hidden` | `true` or `false`: StateFlags' hidden bit alone (`bset`/`bclr #SF_HIDDEN`) |
| `e.parked = "x"` | its X byte `0x7F` (`move.b #$7F`), Y kept |
| `e.behaviour_word` | the BehavParam:BehavCmd word (0-65535) its script starts with (`clr.w BehavParam` writes 0); written, not read |
| `e.facing` | as anywhere, and posed for it (SetSpriteFacing); an ambush sprite's combat flags as `_initAmbush` leaves them |
| `e:end_list()` | `$FFFF` over its X:Y: the room's list ends at it, the later entities out of the room (a cell, a park or a hide of it brings them back) |
| `e:retype{type =, graphic =, palette =, height =, rotation_and_size =}` | as the room actions' `retype`: the type's low byte (SpriteType), the sprite, the palette line (0-3, default 3: the game's), Height and RotationAndSize raw (no pose); its stats, script and flags as spawned |
| `game.playback = w` | the controller playback word |

`gravity` and `not_solid` are written as anywhere (the record's bits). The other writes (`hostile`, `speed`, `liftable`, ...) are a placed body's: at spawn they raise `entity.hostile can't be written as the room's entities spawn (write it at room_load)`, and the player's `player.facing isn't written as the room's entities spawn (write it at room_load)`.

**Failures.** A `lua:` entry and each `room_spawn` function is its own call, all or nothing: one that fails has every write undone (the records, the flags, the story, the playback word, `vars`), and is logged once. A failed function is unregistered (`Lua: the room_spawn hook ... (unregistered)`); a failed `lua:` entry is passed over at the room's later loads this session (`Lua: room_actions.yaml: entry 36 (room Room044) (Lua) line 1: ... (its writes undone) (not run again this session)`, then the traceback), the chain going on past it as its key and `continue` say. An entry is logged the same way, once, if its body doesn't compile (`... (Lua) line 2: ...`) or the archive's Lua didn't load (`Lua: room_actions.yaml: entry 36 (room Room044): the archive's Lua didn't load ...`). (A name too long for Lua's chunk names is cut short: `... (room Room0...) (Lua) line 1: ...`.)

**Budgets.** A `lua:` entry runs on `limits.hooks.room_spawn`, else `limits.instructions`, as `room_spawn`'s functions do. A room load's `lua:` entries and `room_spawn` functions share one whole `limits.dispatch` (The frame's total): one stopped by that total, not its own budget, is undone and runs again at the next load (`(undone; called again next time)`, `(undone; run again at the next load)`), and an entry the total left nothing for isn't run (`... wasn't run: its dispatch's limits.dispatch was spent (run at the next load)`). An entry is logged so once a session. One whose own budget is above `limits.dispatch` and runs past the total is stopped at every load, logged once, then passed over without a word: keep `limits.hooks.room_spawn` within `limits.dispatch`.

**Debug loads.** A debug load (the debug keys' Page Up and Down, or a flag toggled) logs the flags each room action changes, a `lua:` entry's too (`Room044: room action ... sets flag 0x13B`), and those the `room_spawn` hook changes (`Room044: the room_spawn hook sets flag 0x13B`).

**Determinism.** The stock room actions are integers over the state at the load (the second controller, which the engine hasn't, never held), so they give the same records every time. A mod's Lua here need not be deterministic. The scenario and oracle tests run without mods.

## Variables and lifetimes

A variable is declared in `lua.yaml` with its type (`bool u8 u16 u32 i8 i16 i32 f64`), its lifetime and its initial value. It reads its initial value until it is written.

The values are the game state's (keys `lua.<name>`):

- `saved` ones are saved with the game;
- `session` ones last from the game's start (or a load) to its end;
- `room` ones go back to their initial values as each room loads.

An integer type takes a float with an exact integer value (`vars.n = 2.0`). A value outside its type's range is an error, never wrapped. An `f64` takes any number. A variable's name must be a Lua identifier that isn't a keyword: variables are in `vars`, their own namespace.

## The archive

| Function | Result |
|---|---|
| `archive.read(path)` | the file's bytes, as a string, or nil if there is none |
| `archive.exists(path)` | boolean |
| `archive.size(path)` | its bytes, or nil |
| `archive.list(folder)` | a sorted array of the names in `folder` (`"lua/data"`, `""` the top), folders ending in `/`; an empty table if there is none. A folder archive's list leaves out what no path can read (links, dot files, and the names below that paths can't have). |

- **Paths.** A path is relative to the archive's top and `/`-separated, at most 1024 bytes and 32 parts (the archive's own are under 64 bytes and 5 parts; a folder archive checks each part on the disk). Empty, `.` and `..` segments are refused, and so are `\`, `:`, NUL and a leading `/` (on Windows, `C:/x` and `C:x` would name a drive). `package.path`'s templates are held to the same rule.
- **What can be read.** Any file can be read: rooms, YAML, strings, PNGs, other `lua/` files. The archive is read-only, and it is the archive as the engine opened it, a ZIP or a folder.
- **A folder archive** reads nothing through a symbolic link (even to a file inside it), and nothing by a Windows device's name (spaces before the extension included: `con .txt`) or a name Windows would change (a trailing `.` or space). Each of its calls touches the disk, so each costs 2000 instructions (a read 4000), besides its bytes.
- **Memory.** A file's size is checked against `limits.memory` before it is read.

## Storage

A mod's storage is its own files, kept across sessions and games. It needs `lua.yaml`'s `id`: without one, each `storage` call raises. Two archives with the same id share the area, so a mod's new versions keep their data.

| Function | Result |
|---|---|
| `storage.read(name)` | the file's bytes, or nil |
| `storage.write(name, data)` | writes the whole file, atomically |
| `storage.append(name, data)` | appends |
| `storage.remove(name)` | whether the file was there |
| `storage.exists(name)` | boolean |
| `storage.list([folder])` | a sorted array; folders end in `/` |
| `storage.used()` | the bytes in use, and the files |
| `storage.limit()` | `limits.storage`'s bytes and files, each nil if unlimited |

- **Names.** A name is 1 to 8 `/`-separated segments of 1 to 64 bytes of `A-Z a-z 0-9 _ . -`, at most 256 bytes in all.
- **Refused names.** No segment may be `.` or `..`, start with `.` (the area's own `.tmp/`), end with `.`, or be a Windows device's name with any extension (`con`, `CON.txt`, `nul.dat`, `com1`, `lpt9.log`). The same names are refused on every platform, so a mod that works on one works on all.
- **Folders** are made as needed, and removed when a removal empties them (an empty folder isn't counted in `limits.storage`, so none is kept).
- **Full.** A write past `limits.storage` (bytes or files) raises `storage is full ...`, which `pcall` can catch, and leaves the area unchanged.
- **Where it lives.** Natively, it is in the engine's preferences folder (SDL's pref path), under `mods/<id>/`. Nothing is followed through a symbolic link, and no message tells a script the native path. On the web, it is in the browser's IndexedDB (`/persist/mods/<id>/`), synced after each change. Data written less than a moment before the tab closes may be lost. A web build with the ROM bundled has no `/persist`, so its storage calls raise.
- **Not game state.** Storage isn't tied to a save slot, isn't journaled and isn't rolled back. Per-save data belongs in `vars`.
- **I/O takes time.** Reads and writes are synchronous: a large one stalls the frame. Each call is charged a fixed cost for the disk (a read, `exists` or `list` 1000; a write, `append` or `remove` 5000; `used` and `limit` 1) besides its bytes, but disk time isn't instructions.

## Data formats

| Function | Result |
|---|---|
| `json.decode(text)` | Lua values. RFC 8259 strictly: no comments or trailing commas. A number is an integer if it has no fraction or exponent and fits, else a float. `\u` escapes, surrogate pairs included, become UTF-8. A JSON null is `json.null`. |
| `json.encode(value [, {sorted = false}])` | Text. An array is a table whose keys are exactly 1..n, or an empty table. An object has string keys only, in byte order unless `sorted = false`. |
| `yaml.decode(text)` | Lua values, by the YAML core schema: null, booleans, integers (decimal, `0x`, `0o`), floats (`.inf`, `.nan`). A null is `yaml.null` (the same value as `json.null`). Anchors and aliases are refused (an alias can make a small file huge). |

Both nest at most 200 deep: one level more is an error (`nested too deep`). A decoding error gives its line and column. `json.encode` writes a float as the shortest of 15 to 17 digits that reads back the same, with `.0` added to a whole number (`100.0`), whatever the locale.

## Logging

`log(...)` joins its arguments with spaces, and `print(...)` with tabs. Each writes a message to the engine's log (`Lua: ...`). `warn` writes `Lua warning: ...` and takes Lua's `@on` and `@off`; Lua's own warnings, such as a finalizer's error, go there too.

The limits:

- A message keeps its first `limits.log.bytes` (`... (N more bytes)`).
- A call logs at most `limits.log.messages`; the rest are counted (`N more messages of the call dropped`).
- All calls together log at most `limits.log.per_second` a second (60 frames), and the rest are counted the same way.

The engine's own messages about the scripts (a fault, a failed module, an unregistered hook) are logged once each, whatever `warn` says.

## Errors

A call (a condition, a hook function) is all or nothing. If it fails, every write it made through the API is undone: bodies, flags, items, gold and the story, chests, rooms visited, variables, sounds and random numbers. Then:

- **FAULT**: an error (`error(...)`, a nil index, a bad argument), the budget (`ran past its 10000000 instructions (lua.yaml limits.instructions)`), the memory cap (`ran out of the scripts' memory (lua.yaml limits.memory, N bytes)`), or a condition's result that isn't a boolean (`returned 1: a condition returns true or false`).
  - A condition's entity stops there for good, standing (its trace stop is `fault`). A condition stopped by the frame's total, not its own budget, isn't a fault: it is undone and not met (The frame's total).
  - A hook's function is unregistered.
- **UNSUPPORTED**: state the engine doesn't keep yet. The entity stops there for good, as at a command the engine doesn't run.

Each is logged once per condition and message: `Behaviour300 command 1, WaitForCondition 200 PlayerBesideMe: Condition200.yaml (Lua) line 2: attempt to compare nil with number (first: Room001's entity 7)`.

`pcall` and `xpcall` catch errors. They don't catch the budget, the memory cap or UNSUPPORTED, and neither does anything else that catches: `coroutine.resume`, `coroutine.wrap`, `coroutine.close`, `load`'s reader or `require`. These end the call however deeply they happen. No message handler runs for them either: `xpcall`'s handler sees a script's errors only.

**Not rolled back:**

- Lua's own state (globals, upvalues, module tables, coroutines' positions, metatables, `math.random`'s state);
- storage files;
- the log;
- `require`'s cache.

A call that faults keeps whatever Lua state it changed before the fault. A behaviour tick that goes round a loop the game would never leave is undone with everything its Lua wrote through the API, but not with its Lua state. So:

- A condition that counts its calls in a global counts every iteration of a tick that is later undone, while a `vars` counter goes back.
- A mod that mirrors game state in Lua tables can drift after an undo or a fault. The game state is the truth: read it again.

## The frame's total

`limits.dispatch` bounds all of one game frame's Lua together: its Lua conditions (every waiting entity's) and its `frame` hook's functions. Each call runs on its own budget or what is left of the total, whichever is less. The hooks of events that don't come again (`session_start`, `room_spawn`, `room_load`, `room_leave`) each dispatch on a whole total of their own (a room load's `lua:` room actions share `room_spawn`'s), so the frame's conditions can't starve them, and what they ran counts to the frame's afterwards: a frame with a room change may run up to a total for each such hook besides its own. Once the total is spent:

- a Lua condition counts as not met, without running: its entity waits, and tries again next frame. One stopped by the total partway, not by its own budget, has its writes undone and is not met either. Neither is a fault: the entity isn't stopped.
- a `frame` hook's function isn't called (one stopped partway is undone and stays registered: Hooks).

The next frame starts with the whole total again. Waiting entities run their conditions in room order, so a frame that keeps running out may never reach the later ones: a condition that needs more than its share should do less a call. The first frame of such an overrun is logged: `Lua: a frame's Lua calls ran past their N instructions together (lua.yaml limits.dispatch): ...`. It is logged again only after a second (60 frames) in a row keeps within the total. So 40 entities each waiting on a condition that loops cost one total a frame, not 40 budgets.

## The player's ceiling

A mod's `lua.yaml` asks for its limits; the player sets the most any mod gets. Each limit asked for above its ceiling, or `unlimited` under one, is the ceiling, and that is logged as the archive loads, once for each limit: `Lua: limits.instructions is unlimited (lua.yaml's, or its default), above the player's ceiling of 100000000 (instructions): it is 100000000` (a limit lua.yaml leaves out is its default, which a ceiling below it clamps too). `limits.conditions` and `limits.hooks` are each under the `instructions` ceiling. The ceiling is the engine's settings, never the archive's.

| Ceiling | Default | lua.yaml's default |
|---|---|---|
| `instructions` (and each of `limits.conditions`, `limits.hooks`) | 100000000 | 10000000 |
| `dispatch` | 200000000 | 20000000 |
| `load` | 1000000000 | 100000000 |
| `memory` | 0x40000000 (1 GiB) | 0x10000000 (256 MiB) |
| `log.bytes`, `log.messages`, `log.per_second` | 65536, 2000, 10000 | 4096, 200, 1000 |
| `storage.bytes`, `storage.files` | 0x10000000 (256 MiB), 65536 | 0x1000000 (16 MiB), 4096 |

So a mod may raise its limits ten times or so on its own. Past that, the player decides:

- **The command line.** `--lua-limit KEY=VALUE`, as often as needed (`--lua-limit instructions=unlimited --lua-limit memory=0x80000000`). VALUE is a positive integer (decimal or `0x` hex) or `unlimited`; `--lua-limit all=unlimited` lifts every ceiling. An option with a problem is logged and skipped.
- **A settings file.** `--settings PATH`, or else `settings.yaml` in the engine's preferences folder (beside the mods' storage, `mods/`), if it is there. Its ceilings are lua.yaml's keys, read as lua.yaml reads them (`memory` at least 1 MiB). The command line's options come after it. A file with a problem is logged and skipped whole.

  ```yaml
  lua:
    ceiling:
      instructions: 200000000
      memory: unlimited
      log: {per_second: 20000}
      storage: {bytes: 0x40000000}
  ```
- **On the web.** The page's address gives the options: `index.html?lua-limit=instructions=unlimited&lua-limit=memory=0x80000000`. The web build reads no settings file. So a link chooses the ceiling for whoever follows it: open the page by its plain address to have the defaults.

Each ceiling raised above its default (or lifted) is logged where a mod's limits are ceiled, so a raise a link made shows in the log (the browser's console on the web): `Lua: the player's settings raise the ceiling of memory (lua.yaml's limits.memory) from 1073741824 to unlimited`.

As the archive opens, before the player's settings are read, its modules and Lua conditions are compiled within `limits.memory` under the default ceiling (1 GiB): a mod asking for `unlimited` memory doesn't compile without a cap.

The original game runs no Lua, so the ceiling changes nothing for it.

## The budget

`limits.instructions` (or a condition's or hook's own limit) counts a call's VM instructions, and the work it has Lua do in C, charged as instructions, so that no call can run long on a few instructions. The same count stops the call on every platform. `limits.load` counts each module's top level the same way.

| Work | Costs |
|---|---|
| a string compared, converted to a number, or used as a table key past its first 40 bytes (`t[k]`; and `rawget`, `rawset`, `next` when it meets a key of the same length) | 1 per 16 bytes read |
| memory made: a string past 40 bytes, any other new block of 256 bytes or more (a table's hash part, made anew each time the table rehashes), and what a block of 256 bytes or more grows by (a table's array part, a buffer, a stack) | 1 per 16 bytes |
| an error raised (`error`, a runtime error, a failed `resume`), caught or not | 1000 (each is a C++ throw: microseconds) |
| a table's slots walked (`next`, `pairs`), objects walked by the collector to mark one for finalization (`setmetatable` with `__gc`) | 1 per 16 |
| a hop through a `__index` or `__newindex` table (up to Lua's 2000) | 2 |
| a call through a `__call` metamethod (each hop of a chain of them) | 1, and 1 per 16 values it moves |
| a stack walked: `debug.traceback`, `getinfo`, `getlocal`, `setlocal`, `error`'s level | 1 per 16 frames walked (a traceback, more per frame it writes) |
| `...` in full (`{...}`, `f(...)`) | 1 per value |
| a pattern match (`find`, `match`, `gmatch`, `gsub`), `%b` and backtracking included | 1 per step, stopping inside the match |
| `string.rep` | 1 per copy |
| `string.byte`, `string.unpack`, `table.unpack`, `select`, `utf8.codepoint` | 1 per value returned |
| `string.char`, `utf8.char`, `math.max`, `math.min`, `table.pack`, `log`, `print` | 1 per argument |
| `string.reverse`, `lower`, `upper`, `format`, `pack`, `unpack`, `tonumber`, `utf8.len`, `utf8.offset`, `utf8.codes` (each step), an API name looked up | 1 per 16 bytes read |
| `string.format`'s `%f`, `%e`, `%g` (upper case too) of a number | 4 per digit a conversion writes past its first 32 (a `%f`'s integer part's and precision's: `%.99f` of `1e308` writes 408) |
| `os.date` | 1 per 16 bytes of its format, and 10 per conversion (`%`) |
| `load`'s text (a `require`d module's too), `yaml.decode`'s text | 1 per byte |
| `table.move`, `insert`, `remove`, `unpack` | 1 per element moved, charged in the loop (however the count was given: a float, a string, a `__len`) |
| `table.concat` | 1 per element, and 1 per 16 bytes it copies, the separator included |
| `table.sort` | 1 per comparison (and the comparison's own) |
| `collectgarbage("collect")`, `"step"`, and switching mode (`"incremental"`, `"generational"`) | the heap's bytes / 64 |
| `archive.*`, `storage.*`, `json`, `yaml` | 1 per 16 bytes, and 1 per file or value; a table or array opened, 20; a float written as JSON, 8; and the disk's fixed costs (The archive, Storage) |

Where a function stops partway (an error, or a call that runs out), what it did is paid for.

**Coroutines.** A coroutine's instructions count against the call that resumes it.

**Finalizers.** The collector runs only during calls. A finalizer (`__gc`) runs inside whichever call collects, counts against its budget, and can't escape it. A finalizer that loops ends that call at its budget, like any loop. Once a call is stopped (its budget, the memory cap), no further finalizer runs in it: those pending wait for a later call's collection. As the session's host closes, its pending finalizers run under one call's budget (the larger of `limits.instructions` and `limits.load`); past it, the rest aren't called. The same goes for `__close` methods once a call is stopped.

**The collector's settings.** `collectgarbage`'s tuning is clamped to values that keep each allocation's share of collecting bounded: `"incremental"`'s pause 150 to 1000, step multiplier 1 to 1000 and step size 1 to 16 (0 keeps the current value), `"setpause"` 150 to 1000, `"setstepmul"` 1 to 1000, `"generational"`'s minor 10 to 100 and major 50 to 1000. A value out of range is taken as the nearest bound, and the previous value is still returned.

## Memory

`limits.memory` caps the session's Lua heap, plus the engine's own copies made for the scripts (a file read; a log message, and the log's copy of it). A block that grows counts its growth (a table's array part doubling is checked against what is left, not let through whenever the heap is under the cap). The undo journal of a call's writes keeps one entry per value written, however often a loop writes it, so it doesn't grow with a call's writes. Past it, the call faults with `ran out of the scripts' memory`, and nothing catches that. The call's garbage is collected as it ends (its finalizers run in a later call's collection), so the next call starts with the room back. If the heap is full of what the scripts still hold, so that the engine can't even list a hook's functions, that hook isn't called that frame, and this is logged once: `Lua: the frame hook's functions weren't called: ran out of the scripts' memory ...`.

Lua's own limits come first for deep recursions:

- **Lua calls** stop when Lua's stack reaches 1,000,000 slots (LUAI_MAXSTACK: `stack overflow`).
- **C calls** stop at 200 nested C calls, the parser's nesting included (LUAI_MAXCCALLS: `C stack overflow`). That covers a `gsub` callback that calls `gsub`, a `__tostring` that calls `tostring`, a sort comparator that sorts, `load`'s reader that loads, `coroutine.wrap` inside `coroutine.wrap`, and nested `pcall`s.

These limits fit in the engine's stacks: 8 MiB natively (the main thread's on Linux and macOS, and set for Windows' linker, which gives 1 MiB otherwise), and 1 MiB on the web (`-sSTACK_SIZE`).

## What the limits don't cover

- **An `unlimited` budget.** Only the player can give one (The player's ceiling). A runaway call then freezes the game. With `unlimited` memory, a runaway mod can use all the machine's memory.
- **Crafted hash collisions.** Strings hash with a fixed seed, so a mod could build many strings with the same hash, which makes each table access slow. Each access is still charged, but the per-instruction cost then grows with the table. Only a mod's own data can do it.
- **Finalizers.** They are charged to whichever call collects, which may not be the call that made the garbage.
- **The listed modules' top levels.** They run as the session's host is made, each under `limits.load`, outside any frame's total: a mod with many slow modules delays its session's first frame by up to `limits.load` each.
- **Weak tables whose values chain through their keys** (ephemerons). Lua resolves such a chain a few links per pass over the table, inside one step of the collector that no budget can stop. The engine stops after 16 passes and keeps the rest of every such table's entries for that cycle: a long chain is then collected a cycle later, or (while its head lives) not at all, as if its table's keys were strong.
- **Time.** Storage and archive reads take real time in proportion to their size: they are charged, but disk time isn't instructions.

## Conditions in Lua

A condition's `Lua:` is the body of a function of `self`, returning true when the condition is met:

```yaml
# entities/behaviours/conditions/Condition200.yaml
Index: 200
Name: PlayerBesideCrate
Lua: |
  local cells = require("lib.cells")
  return cells.distance(player, self) <= 1 and not flag("CRATE_MOVED")
```

- **Met:** the entity's script moves on past the WaitForCondition at once, in the same tick.
- **Not met:** it waits, and the condition runs again next tick. Past the frame's total (The frame's total), a condition counts as not met without running.
- **Order:** each waiting entity runs its condition in room order, seeing what earlier ones wrote.
- **Checks as the archive opens:** every Lua condition is compiled (a syntax error refuses the behaviours, naming its file and line), and so is every module. No script runs then.

## API levels

| Level | Changes |
|---|---|
| 1 | The first: bodies, story, variables, sounds, random numbers. |
| 2 | The whole language and its libraries (floats, `load`, coroutines, metatables, finalizers, `debug`, `os`'s clock), `package` and `require` over the archive, `archive`, `storage`, `json`, `yaml`, hooks (`events`), the story's writes (`give_item`, `take_item`, `equipped`, chests, rooms visited, `game.*`), the Lua-only fields and writes, `f64` variables, and `engine.release`, `platform` and `version`. |
| 3 | Room spawn: the `room_spawn` hook and the room actions' `lua:` entries, the spawn-time writes (`x`, `y`, `z`, `hidden`, `parked`, `behaviour_word`, `end_list`, `retype`, `game.playback`), `game.original_room`, `game.music` and `game.playback`, and the host made as the first room spawns. A write of `x`, `y`, `z`, `hidden` or `parked` outside spawn now says so (it couldn't be set at level 2 either). With modules, `session_start` now runs as the first room's entities spawn, over their records (The session), not at its first frame: a level 2 mod's `session_start` that reads a placed body's fields (`floor`, `speed`, ...) or writes `hostile`, `speed`, ... should move that to `room_load`. |

An archive asking for an earlier level still loads on a level 3 engine, and its scripts run with level 3's language and API.

## Reserved names

Later levels extend level 3 without breaking it, each raising the level: new globals or namespaces, new handle methods, new `lua.yaml` keys and new hooks. These names are planned as globals:

`room tiles palette spawn warp dialogue textbox talk sign shop church item inventory equipment sword combat enemy ai cutscene wait effect fade screen camera music input pad menu debug_menu save ui hud sprite`

Nothing refuses them. A mod's own global of one of these names shadows the API's for its own scripts, and the engine never looks a global up, so a clash doesn't break the engine. archive_check warns about a module that sets one.
