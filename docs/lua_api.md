# Lua scripting (API level 16)

**Status: draft.** The engine runs Lua for what the archive's data can't say. It runs a WaitForCondition condition that the conditions' vocabulary lacks (`Lua:` in `entities/behaviours/conditions/Condition<NNN>.yaml`), a room action's body (`lua:` in `rooms/room_actions.yaml`), an item's pass (`Lua:` in `items/use/`), a cutscene (`Lua:` in `cutscenes/`, API 12: Lua cutscenes, below), and a mod's own logic, through hooks into the game's frame and its room loads. Lua is engine-only: it is never written to a ROM or the disassembly, and the game's own behaviour scripts stay ROM data (`entities/behaviours/`). The original game's enemy AI runs as Lua too (API 10: Enemy AI, below): liblandstalker's canonical bodies of the routines of the game's AI bank, their values read from each ROM, in the same VM and sandbox as a mod's Lua but on the engine's own budget. Otherwise the original game runs no Lua: an archive the exporter writes has no modules, no Lua condition and no `lua:` room action, and a session over it makes its Lua VM only at the first enemy AI tick, for the stock bodies.

The engine fetches Lua 5.4.9 when it builds and compiles it as C++, so a Lua error unwinds the engine's code like any C++ exception. Its licence (MIT) is installed beside the engine as `licenses/lua.txt`.

The scripting side is meant to be as open as is reasonably safe. Scripts get the whole Lua language (floats, coroutines, metatables, finalizers, `load`, most of `debug`) and every file of the archive. Their limits protect the player's machine and the engine's own state, not the scripts from themselves. Each limit is the archive's to ask for (`lua.yaml`'s `limits`), up to the player's ceiling (The player's ceiling, below), which only the player can lift, up to `unlimited`.

## Files

`lua/lua.yaml` is required in every archive. The exporter writes it with no modules:

```yaml
api: 3                    # the API level the scripts need: an engine with a lower one refuses them (1 to 16)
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
  items: {52: 200000}                        # per item id (0 to 63): its Lua passes' instructions, each call
  ai: 100000                                 # (API 10) each call of a mod's enemy AI routine (unset: instructions)
  cutscenes: {274: 500000}                   # (API 12) per cutscene id (0 to 511): each part of its Lua body between two waits
  cutscene_frames: 36000                     # (API 12) the frames a Lua cutscene may wait in all (cutscene.wait, wait_until)
  item_frames: 36000                         # (API 12) the same, an item's Lua pass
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
- **Item limits.** A key of `limits.items` is an item id, 0 to 63.
- **Cutscene limits.** A key of `limits.cutscenes` is a cutscene id, 0 to 511.
- **Module names.** A module name is `[A-Za-z_][A-Za-z0-9_-]*` parts joined by `.`, and its file (`lua/a/b.lua` for `a.b`) must be there.

The other files in `lua/` (and anywhere else in the archive) are the scripts' to read, with `require` or `archive.read`. archive_check warns about a `.lua` file in `lua/` that doesn't compile, since only a `require` of it would fail. It also warns about a module that sets a reserved global (Reserved names, below).

The archive's other files still load when its scripts can't. A listed module that doesn't compile refuses the scripts, naming its file and line. Then only the Lua conditions fail: each stops its entity, and the failure is logged once.

## The language

Scripts get stock Lua 5.4, with integers and floats, strings, tables, metatables, closures, coroutines, `goto`, to-be-closed variables (`<close>`), finalizers (`__gc`) and the libraries below. Globals are ordinary: a mod may set its own, and may replace any of the engine's for its own scripts. The engine never looks a global up: its own objects are in its registry, so a script that sets `player = nil` breaks only itself. The stock enemy AI's bodies have globals of their own (Enemy AI, The stock environment, below): no script's global reaches them.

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
| `cutscene` | (API 12) the Lua cutscenes' calls (Lua cutscenes, below) |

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
| `item_use` (API 5) | as an item's menu part ends: its `Pre` pass done (or the item without a handler, refused, or its extra text skipped with B) | the item's id, the result (`item.SUCCESS`, `POST`, `FAILURE`, `NO_HANDLER`, `SKIPPED`, `UNSUPPORTED` or `FAULT`) |
| `item_post_use` (API 5) | as an item's `Post` pass ends, after the menu closed | the item's id |
| `player_hit` (API 7) | as the player takes a hit, after the frame's `frame` hooks: ProcessPlayerDamage (:42) took one (the damage, the recoil, the hurt timer; or the death) | the damage (CalculateEnemyDamageOutput's, taken or not: see the "no player damage" setting), the strength, the hit's code (`0x80` a contact or a damage floor, `0x40` + the direction a hostile mover's), the entity it came from (`k`, or -1: a floor, a Lua hit, or none known), and 1 if it killed the player (else 0) |
| `player_death` (API 8) | at the end of the frame the collapse starts in (PlayerDeath's g_PlayerAnimation 1, counted on by :45), after `player_hit` | the cause: 0 a hit at :42 (a floor, an entity, `player.queue_hit`), 1 anything else (a script's PlayerDeath, `player.faint()`), 2 the engine's debug key, 3 (API 9) a poison hit at :48 (UpdatePlayerStatusEffects' `beq.w PlayerDeath`) |
| `faint_end` (API 8) | the frame the collapse ends (LoadPlayerSpecialAnimation's count at its end), after `player_death`; the stall's each frame it holds | the branch: 0 Fahl's duel (CSA_0033, which the engine runs from CB13), 1 the Massan rescue, 2 the stall (FLAG_EKEEKE_REVIVE_BLOCKED), 3 the EkeEke revive, 4 game over |
| `revive` (API 8) | as the EkeEke revive ends: Friday perched, the idle pose, the heal, the hurt timer $10 | the item used (the EkeEke, 0), the health it gave |
| `enemy_tick` (API 10) | after each enemy AI tick (an entity whose type has a routine, in its place in UpdateEntities), observe only: its writes are undone, its random numbers drawn back | the entity's `k` |
| `game_over` (API 8) | as GameOver's wait ends (its sound, FadeToBlack and Sleep(180) done): the engine starts a new game after it (no save system yet) | – |
| `cutscene` (API 12) | as a cutscene starts (steps or Lua: a behaviour record's, a talk's, `cutscene.start`'s), before its first step; `cutscene.running` is its id | the cutscene's id, the caller's slot (`k`; -1 a talk's or `cutscene.start`'s) |
| `cutscene_end` (API 12) | as a cutscene ends (its return, an abandon, a stop) | the cutscene's id, 1 if it was abandoned or stopped (else 0) |
| `dialogue` (API 12) | as a dialogue script's entry starts (the action button's talk or sign, a shop's event or special record, GainItem), before its first frame | the kind (0 a talk, 1 a sign, 2 a shop, 3 GainItem, 4 (API 15) a cutscene dialogue, a cutscene's or an item's post-use's), the character (a talk's, a sign's), the room (a shop's: g_OriginalRoom), the item (GainItem's) or the cutscene dialogue's id (with a third value: the item whose post-use runs it, 54 for the Short Cake, else -1) |
| `talk` (API 12) | with `dialogue`, for a talk | the character, its speaker slot, the entity's `k` (-1 none) |
| `sign` (API 12) | with `dialogue`, for a sign | the character, its slot |
| `shop` (API 12) | with `dialogue`, for a shop's | the event (0 OnEnter, 1 OnLeave, 2 OnPickUp, 3 OnPutDown, 4 OnSteal), the item (g_ShopItemId; -1 for OnEnter and OnLeave), the room |

Each function is its own call, with its own budget (`limits.hooks.<name>`, else `limits.instructions`). Its writes are all or nothing (Errors, below). A function that fails has its writes undone, is logged once, and is unregistered: `Lua: the frame hook lua/mod.lua line 3: ... (unregistered)`. A hook's sounds play after the entities' sounds of the frame.

The `frame` hook's functions share `limits.dispatch`, the frame's total, with the frame's other calls (The frame's total, below). `session_start`, `room_spawn`, `room_load` and `room_leave` come once for their event, so each of their dispatches has a whole `limits.dispatch` of its own, which the frame's conditions can't spend first; what it ran then counts to the frame's total. A room load's `lua:` room actions and its `room_spawn` functions are one dispatch: they share one total. A function stopped by the total, not by its own budget, has its writes undone but stays registered (`... ran past its N instructions (lua.yaml limits.dispatch) (undone; called again next time)`). Once the total is spent, the dispatch's other functions aren't called. So a mod that registers thousands of functions can't hold up a frame for thousands of budgets.

`events.on` and the API's reads and writes need a world: at a module's top level they raise `... isn't available while lua/mod.lua loads: use it inside a function (or a hook: events.on)`, except `events.on` itself, which a module calls to register.

## API 2

### Bodies

- **Handles.** `player` is the player. `entity(k)` is the room's entity `k`, counting from 0 in room order (the game's sprite `k + 1`; there is no cap of 15). `entity_count()` says how many there are up to the list's end (API 3, Room spawn: The world), and `entities()` iterates over them (`for e in entities() do ... end`).
- **A condition's `self`** is the waiting entity.
- **Comparing and keeping.** A room's handles are the same object on each call in the room, so they compare with `==` and work as table keys. Kept past the room, a handle raises: `entity(3) is a handle from a room since left: a room's entity handles are its own`.
- **Entity extras.** `e.slot` is an entity's `k`, `e.type_name` its type's name, and `e:hide()` hides it as the game's HideSprite does. As the room's entities spawn (API 3: Room spawn), `e.behaviour_word`, `e:end_list()` and `e:retype{...}` too.
- **Player faint (API 8).** `player.faint()` is PlayerDeath (combat.asm:846-855), as the game's scripts call it: the hurt timer and the pending hit cleared, g_PlayerAnimation 1, the death's controller playback, its sound, the status cured. The health isn't touched. The collapse runs from the frame's :45 and ends as a hit's death does (the rescue, the stall, the revive or game over). Taken back with a failed call's other writes (features `player_status`, `lua_state`).
- **Player extras (API 7).** `player.queue_hit(strength, direction)` queues a hit on the player as the game's sources write it (g_PlayerPendingHit and Player_AttackStrength): with no direction (nil) a contact (`0x80`: the recoil away from the way they face), with `"NE"`, `"SE"`, `"SW"` or `"NW"` the way the hit moves (`0x40` + it: they turn to face where it came from, then recoil). The frame's ProcessPlayerDamage takes it at :42 (a frame hook's, the same frame), unless the hurt timer runs (dropped) or the player's special animation (kept until it ends). Strength 0-65535 (features `player_status`, `lua_state`). The hit is the game's to take: Lua neither applies the damage nor kills (`game.health = 0` is only a number: the death is ProcessPlayerDamage's).

The fields have the same names, bodies and encodings as the YAML conditions' (`world_fields_test` keeps the two the same). The Lua-only ones are marked.

| Field | Bodies | Value | Write | Needs |
|---|---|---|---|---|
| `x`, `y` | both | the cell bytes | an entity's, at spawn only (Room spawn) | |
| `sub_x`, `sub_y` | both | 0-15 within the cell | | |
| `fine_x`, `fine_y` | both | `x * 16 + sub_x` | | |
| `z`, `z_low` | both | the Z word, its low byte | an entity's `z`, at spawn only | |
| `floor`, `on_floor` | both | FloorHeight; whether `z_low` is it | | |
| `facing` | both | `"NE"`, `"SE"`, `"SW"`, `"NW"` | the same strings | |
| `action` | both | the QueuedAction word (the player's Player_Action) | an entity's, 0-65535 (API 10) | writes: `enemy_ai` |
| `previous_action` | both | PrevAction | an entity's, 0-65535 (API 11: a stance's forced frame, a bubble's $FFFF) | `previous_action`; writes: `enemy_ai` |
| `fall_jump_rate` | player | the FallRate:JumpRate word | | |
| `hurt_timer`, `special_animation` | player | g_PlayerHurtTimer, g_PlayerAnimation | | `player_status` |
| `walk_backwards` | both (entities: API 11) | CombatFlags bit 1 (CF_WALK_BACKWARDS: the walk and attack poses turned round) | boolean | |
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
| `size`, `height` (Lua only) | both | the body's | | |
| `graphic` (Lua only) | both | SpriteGraphic (the player's: 0 Nigel, `0x41` Pockets, `0x4D` the dog) | the player's, 0-255 (API 16: Transformations) | |
| `sprite_type` (Lua only, API 16) | player | SpriteType (an entity's is its `type`'s low byte) | 0-255 | |
| `anim_ctrl` (Lua only; the player's API 16, an entity's API 14) | both | AnimCtrl: the low 7 bits 0 Nigel's own poses (an entity: its pose held), 1 a sprite's; bit 7 (`0x80`) AC_FRAME_DIRTY, the tiles to be loaded again | 0-255 | an entity's: `enemy_ai` |
| `anim_flags` (Lua only, API 16) | both | AnimFlags (`$6F`: bit 0 one idle frame, bit 2 jump frames of its own, ...) | 0-255, an entity's not at spawn | |
| `hidden`, `carried` (Lua only) | entities | StateFlags | `hidden`: boolean, at spawn only | |
| `liftable`, `no_rotate`, `frictionless`, `no_draw` (Lua only) | entities | InteractFlags | boolean | |
| `ai_state`, `ai_counter`, `anim_phase` (Lua only, API 10) | entities | AIState, AICounter, AnimPhase | 0-255 | `enemy_ai` |
| `hurt` (Lua only, API 10) | entities | InteractFlags bit 1 (IF_HURT) | boolean | `enemy_ai` |
| `centre_x`, `centre_y` (Lua only, API 10) | entities | CentreX, CentreY (the words the AI's box tests read) | | `enemy_ai` |
| `behaviour_param` (Lua only, API 11) | entities | BehavParam, the BehavParam word's high byte: the byte after its script's command, which a walk counts down (the rushes' "fewer than n ticks left": `cmpi.b #8,BehavParam(a5)`) | | `enemy_ai` |
| `invulnerable` (Lua only, API 11) | entities | CombatFlags bit 0 (CF_INVINCIBLE: the sword's and thrown objects' hits clink, no damage), which the guards and blocks set and clear; not `invincible` (the health byte $FF the conditions read) | boolean | `enemy_ai` |
| `behaviour_command` (Lua only, API 11) | entities | BehavCmd, the BehavParam word's low byte: its behaviour script's current command, 0 once the script has stopped (a hopper rolls only then: `tst.w BehavParam`) | | `enemy_ai` |

- **Transformations (API 16).** The player's `graphic`, `sprite_type`, `anim_flags` and `anim_ctrl` are what the transformation scenes write. The dog, and back:

  ```lua
  player.graphic = 0x4D  player.sprite_type = 0x4D  player.anim_flags = 1  player.anim_ctrl = 0x81
  player.graphic = 0     player.sprite_type = 0     player.anim_flags = 0  player.anim_ctrl = 0x80
  ```

  The new sprite is drawn once its tiles are loaded, which `anim_ctrl`'s `0x80` asks for: in play that frame, in a cutscene at the next `cutscene.redraw()`; the mark is then clear. Without it the old one stays until something else marks the player (a step, a turn). A room's load clears `sprite_type`, and the rest stays, unless the archive's `pockets` rule writes it ([assets_format.md](assets_format.md)). The player can't be written as a room's entities spawn (write at `room_load`). The locks a form goes with in the game (no sword, no lifting, no menu) aren't part of it. An entity takes another's sprite with `cutscene.swap_appearance`, below; `entity.graphic` isn't written.
- **A field the body hasn't** is an error: `'walk_backwards' is the player's field, not an entity's`.
- **A field the engine doesn't keep yet** stops the call as UNSUPPORTED, naming the feature (below). `engine.has("health")` says whether it is kept.
- **Writes.** A write to a field with no write is refused: `entity.floor can't be set (docs/lua_api.md lists the fields scripts set)`. (`x`, `y`, `z`, `hidden` and `parked` are written only as the room's entities spawn: Room spawn, API 3.) The Lua-only fields and the writes of `facing`, `hostile` and `speed` need the `lua_state` feature, which the engine has and the reference model doesn't.

### Story

| Name | What |
|---|---|
| `flag(id)`, `set_flag(id)`, `clear_flag(id)` | a story flag, by number (`0x13B`) or by `state/flag_names.yaml`'s name (`"MASSAN_RESCUE_DONE"`). A dark room's `lantern_flag` set lights the room at its next load |
| `item_count(id)`, `item_carried(id)` | how many of an item are carried; whether it ever was |
| `give_item(id)`, `take_item(id)` | as the game's item rules (a take gives whether there was one) |
| `set_item_count(id, n)` (API 5) | `SetItemQuantity`: n from -1 (never carried) to 15, clamped to the item's maximum |
| `equipped(slot)` | the item in `"sword"`, `"armour"`, `"boots"` or `"ring"`, or nil |
| `chest(id)`, `set_chest(id, opened)` | a chest's opened flag |
| `room_visited(id)`, `set_room_visited(id, visited)` | whether a room was visited (the map) |
| `game.gold`, `game.health`, `game.max_health` | read and write (0-65535) |
| `game.status` | the status bits, read and write (0-255) |
| `game.add_health(n)` (API 5) | `AddHealth`: n (0-65535) added, at most the maximum |
| `game.cure(name)` (API 5) | `ClearPlayerStatus`: `"poison"`, `"confusion"`, `"paralysis"`, `"curse"` or `"no_heal"` cleared |
| `game.inflict(name)` (API 9) | `AddStatusEffect` (playerstats.asm:9-44): `"poison"`, `"confusion"`, `"paralysis"`, `"curse"` or `"no_heal"`; false, and nothing done, if the ring worn wards it off (the Mars Stone poison and paralysis, the Moon Stone the rest: `entities/combat.yaml`'s `status`), else true: its sound, the bit, and poison's counts (`poison_hits`, the steps 0) or paralysis' (`paralysis_time`, the roll's count 0) started (features `game_state`, `lua_state`, `player_status`). :48 runs the ailment from the same frame on; taken back with a failed call's other writes |
| `game.paralysis_timer`, `game.poison_hits_left` (API 9) | read only (features `game_state`, `player_status`): g_ParalysisTimer (the ticks left), g_PoisonHitsLeft |
| `game.room`, `game.frames`, `game.sword_charge`, `game.room_serial` | read only: the room, the frames played, the sword's charge, the room's serial (one more each room loaded) |
| `game.defence` (API 7) | read only (feature `player_status`): Player_Defence, the damage multiplier / 256 for the armour worn (`entities/equipment.yaml`'s `armour_defence`) |
| `game.original_room`, `game.music` (API 3) | read only: `g_OriginalRoom` (the room asked for at the last room change that wrote it, before the story chose a variant), and `g_BGM`, the track playing (0 before any; as a room's entities spawn, still the previous room's: the room's own starts after) |
| `game.playback` (API 3) | `g_ControllerPlayback`'s word (feature `playback`): the buttons in the high byte, the frames left in the low one (0: no playback; `0x00FE`, a hold with no buttons, the lock the behaviours' LockPlayerInput takes). Written (0-65535) as a room's entities spawn (API 3: feature `playback` alone) and, from API 4, any time (feature `lua_state` too): the cutscenes' raw write (`move.w #$FE`, `clr.w`), the offset kept, so `0x00FE` locks the player's input and `0` frees it |
| `game.playback_offset`, `game.playback_sequence`, `game.playback_step`, `game.playback_owner` (API 4) | read only (feature `playback`): the offset in the playback table the next step is read from, the sequence it is in (nil if none) and the step's index in it, and who last started, locked, wrote or stopped the playback (kept once a sequence ends on its own): `"none"` (nothing yet: a new game, a loaded one, a debug room load), `"door"`, `"ice"`, `"behaviour:k"` (room slot k), `"cutscene"`, `"recoil"`, `"death"`, `"stun"`, `"room"` (a room action's write as the room's entities spawn: room 751's clear of the lock), `"lua"`, `"scenario"`, `"debug"` (F2, F3) or `"guard"` (the softlock guard's release) |
| `game.playback_sequences` (API 4) | read only (feature `playback`): the archive's sequences (`input_playback.yaml`), a new table each read: `[k + 1]` is sequence k's steps, each `{buttons = b, timer = t}` (a timer of `0xFE` holds the step's buttons until something else writes the word) |
| `game.play_input(k)` (API 4) | the behaviours' PlaybackInput: plays sequence k (0 up to the sequences' count, or it raises: no ext.w as the behaviours' byte has) (features `playback`, `lua_state`) |
| `game.lock_player_input()` (API 4) | the behaviours' LockPlayerInput: plays the lock's sequence (`input_playback.yaml`'s `uses.lock`: its hold with no buttons, `0x00FE`, the offset just past its step), and clears the player's action (features `playback`, `lua_state`) |
| `game.friday` (API 6) | read only (features `game_state`, `lua_state`): Friday's overlay animation, a new table each read: `state` (`"OFF"`, `"FLY_UP"`, `"HOVER"`, `"PERCH"`, `"FLAP"`, `"FROZEN"`, `"SHAKE"`, `"FLY_DOWN"`, `"SPELL"`, `"PATH_1"` ... `"PATH_15"`), `current` and `next` (`g_FridayAnimation1` and `2`, fridayanim.inc's values: 0 off, 1 fly up, `0x11` hover, ... `0x51` + 2(N - 1) path N, each state's running value one more than its start), `framecount` (her count), and her sprite's `x` and `y` (`y` 0: not shown). It moves at each frame's end, after the hooks (`entities/friday.yaml`), so a `frame` hook sees the last frame's |
| `vars.<name>` | a `lua.yaml` variable: its type's range is checked on every write; `pairs(vars)` gives them in `lua.yaml`'s order |

### Media and the engine

| Name | What |
|---|---|
| `sound(id)` | queues a sound command, as `trap #0` (an effect, music or a driver command, 0-255: the [sound queue](assets_format.md#music-sound-effects-and-instruments) sorts them), after the earlier ones of the frame |
| `random(n)` | 0 to n - 1 (1-65535), from the game's own random numbers (g_RNG: GenerateRandomNumber). `math.random` is Lua's own, seeded afresh each session. |
| `engine.api` | the engine's API level (16) |
| `engine.has(feature)` | whether a feature is kept |
| `engine.release` | the archive's release, as its `manifest.yaml` names it (`"USA"`, `"UK"`, `"German"`, `"French"`, `"Japanese"`, `"USA Beta"`), or `""` |
| `engine.platform` | `"native"` or `"web"` |
| `engine.version` | the engine's version (`"dev"`) |

Features: `game_state` (flags, items, gold, health: a game state), `health` (per-entity health: kept where the enemies' damage runs, a game state and an archive with `entities/combat.yaml` and `player_actions.yaml`), `chest_index` (an entity's chest index against the chests opened: kept with a game state), `previous_action` (PrevAction: kept), `player_status`, `playback` (the controller playback: its word, and from API 4 where it stands, the sequences and its commands), `attack_bits` (the action word's $0700, the sword's swing: kept), `memory` (`vars`), `lua_state` (the API 2, 3 and 4 writes and Lua-only fields), `damage_bit` (the action word's $2000, take damage). `player_status` and `damage_bit` are kept where the player's damage runs (a game state, and an archive with `entities/combat.yaml`, `equipment.yaml` and the playback's uses); a session without them (a test's hand-made room) answers `unsupported` for them.

**The playback from Lua (API 4).** The game plays its input from `g_ControllerPlayback` at the start of each frame (ProcessControlScript, before the player moves), so a write from a `frame` hook or a Lua condition, which run after the frame's entities, takes effect at the next frame, as a behaviour's or a cutscene's does; so does a `room_load` hook's, which runs in the room's first frame after its playback was read: from the room's second frame (it sees the word after the room actions' clear of the lock: room 751's `set: {playback: {word: 0}}`). A write as the room's entities spawn (`room_spawn`, a `lua:` room action) plays from the room's first frame. Every Lua write's owner is `"lua"`, a spawn-time one's too (a room action's `set` is `"room"`: the last write of the spawn owns it): the softlock guard, which releases a lock a behaviour took and can no longer release, leaves Lua's alone, so a mod that locks the input frees it (`game.playback = 0`). A Lua call that fails has its playback writes undone with the rest. The room's debug loads (Page Up/Page Down) clear the playback, as they always have.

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

- `entity(k)` is any record of the room, past the end of the list too (`entity_count()` counts them all), and the handles are the room's: the same objects at `room_load` and after. From `room_load` on, `entity_count()` counts the placed entities only (up to the end of the list): a handle to a record past it then reads as a cleared slot, and its writes and hides do nothing. The Japanese release and the beta (`flag_hides_clear_later_slots: false`, [assets_format.md](assets_format.md#spawn_rulesyaml)) keep the entities after an end that a cleared room's or an opened sprite door's flag made: `entity_count()` and `entities()` stop at that end all the same, but `entity(k)` and handles reach the bodies after it, never placed (their own `x`, `y` and `z`, their centre and box 0). A door the Key opens, or a cutscene's X write with bit 7, ends the list mid-room: from then on `entity_count()` and `entities()` stop there, as the game's walks do, while `entity(k)` and handles still reach the bodies after it, which keep their bytes (the end's own `x` and `y` read `0xFF`) and come back if a spawn into the end's slot, or a hide of it (its X:Y `0x7F7F`), reopens the list.
- Reads give the record's bytes: `x`, `y` (`0x7F` parked, an X with bit 7 the end of the list), `z`, `facing`, `hidden`, `parked`, `hostile`, `invincible`, `type`, `graphic`... `standing_on` is nil and `action` 0, as the game clears them. `floor`, `on_floor`, `ground_type`, `hitbox_z_end_low` and `speed` aren't set until the entities are placed: reading one raises `entity.floor isn't set until the room's entities are placed (read it at room_load)`.
- The player is as they arrived (their fields final), and read only: `player.x can't be set`.
- The flags, the story, `vars`, items, chests and rooms visited are the session's, read and written as in a frame; `sound` queues a sound command with the room load's; `random` draws the game's numbers.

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

## Item use (API 5)

An item's pass may be a mod's Lua (`items/use/ItemNNN.yaml`'s `Pre:` or `Post:` `Lua: |`, [assets_format.md, items/](assets_format.md#items)): the body of a function of `item`, run as the pass starts, in one call (all or nothing, on `limits.instructions`, sharing the frame's `limits.dispatch`), with the hooks' API. `item.id` is the item's. What its `item.*` calls ask for comes after the call, in order: each `item.consume()` takes one at once and then waits `ConsumeItem`'s 2 frames, each `item.message(id)` (a main string) and `item.say(text)` is shown in the menu's text box until it is answered. Its exit is the last of `item.succeed()`, `item.succeed{post = true}` (the item's `Post` runs after the menu closes) and `item.fail()` (`Nothing happened` is shown, after its texts) it calls; a body that calls none succeeds. `item.*` other than the result codes raise outside an item's pass, and outside a `Pre` (a `Post` runs after the menu, with no text box). A pass that fails (an error, its budget) has its writes undone, is logged, and is disabled for the session: the item's later uses show `Item N (Name) can't be used: its Lua pass failed`. The archive's Lua not loading fails its passes the same way.

```yaml
Index: 52
Pre:
  Lua: |
    if game.health >= game.max_health then return item.fail() end
    game.add_health(0x200)
    item.consume()
    item.message(0x5A)
    item.succeed{post = true}
Post:
  Lua: |
    set_flag("ELIXIR_USED")
```

The `item_use` and `item_post_use` hooks observe: they run after the game's pass, whose result they're given, and change nothing of the use (their writes to the story are a hook's). The result codes are `item.SUCCESS` (0), `POST` (1), `FAILURE` (2), `NO_HANDLER` (3), `SKIPPED` (4), `UNSUPPORTED` (5) and `FAULT` (6).

An item pass runs on the item's own budget (`limits.items.<id>`, else `limits.instructions`); past it, the pass is stopped and undone as a failure is (`ran past its 200000 instructions (lua.yaml limits.items.52)`). From API 12 it runs as a coroutine and may wait (`cutscene.wait`, `cutscene.wait_until`: Lua cutscenes, below): each part between two waits is a call of its own on that budget, the effects of its `item.*` calls played before the wait, and `limits.item_frames` bounds its waits in all. A pass that doesn't wait runs as before, in one call.

## Enemy AI (API 10)

The enemies' AI (the game's AI bank, `code/gamelogic/ai/`: RunEnemyAI each frame, and the behaviour command `$2B` RunSpecialAI) runs as Lua. Each routine of the bank the engine runs has a body, `entities/enemy_ai/<Routine>.lua`, and its values, `entities/enemy_ai/<Routine>.yaml` ([assets_format.md, entities/enemy_ai/](assets_format.md#entitiesenemy_ai)); `ai_common` is the routines' shared code (StartEnemyChase, RunChaseBehaviour). The bodies are liblandstalker's: canonical text kept with its templates of the bank's code, which the exporter copies into the archive. Their values (ranges, odds, behaviours, counts) are read from each ROM by the code's shape (or from the disassembly), and written back to it; the state codes, bits, masks and the code's comparisons are its structure. The routines run so far: `Orc1`-`Orc3`, `Lizard1`-`Lizard3`, `Skeleton1`-`Skeleton3`, `Giant1`-`Giant3`, `Knight1`-`Knight3`, `Golem1` and `Golem2` (Golem 3's too); `Unicorn1`-`Unicorn3`, `Ninja1`, `Bubble1`-`Bubble3` (Bubble4-6's too) and the unused `Harpy1`-`Harpy3`; (API 13) the ambushers and drainers `Mushroom1`-`Mushroom3`, `Worm1`-`Worm3`, `Mimic1`-`Mimic3`, `Ghost1`-`Ghost3` with `GhostGen` (a parked ghost's respawn, CheckRespawnGhost, is the engine's: below), `Mummy1`-`Mummy3` (a Mummy 3's revive, _MummyRevive, runs its B routine), and the casters' and projectiles' routines (CB10's); (API 14) the bosses `Miro` (Nigel's too), `Mir`, `Duke`, `Zak` and `Spinner` (Spinner 1's and 2's) (CB12A's), and `Ifrit`, `Gola`, `Nole` and `StoneWarrior` (the Gold Warrior's too) (CB12B's). An entity whose type's routine has no body (an archive without its file) stands (logged once per routine: `Entities of Mir (type 124) run enemy AI routine Mir in the game, which the engine has no body for yet: until it has, they stand, but hurt they run their knockback script (the A routines' shared start), and its RunSpecialAI clears IF_HURT`).

**When it runs.** A hostile entity whose current type (Dialogue's low 10 bits) is in the AI's table (`enemy_ai.yaml`'s routines) runs its routine's `tick` each frame in its place in UpdateEntities, instead of its behaviour script, which runs only when the routine calls `e:on_tick()`. A behaviour script's `$2B` (RunSpecialAI) runs the routine's `reset` (the bank's B routine), then `e:on_tick()`; `$2B` doesn't move the script on: the reset loads another script. A type without a routine runs its script twice there, as the game's dispatch does. A routine with no body (not ported yet) stands: hurt, its entity runs its behaviour script (the knockback the hit loaded), whose `$2B` clears IF_HURT and stands it again, logged once (the interim until the routine is ported).

**A body** is a chunk run once as the session's host is made, before the modules, with its values as `...` (P: nested read-only tables, `P.detect.ahead`; a missing value raises `P (Orc1.yaml) has no value 'x'`). It returns `ai.define(name, {tick = fn, reset = fn})`, its own routine's name. `ai_common.lua` returns its module table, which the bodies read as `ai.common`. The bodies keep no state between calls: everything they read and write is the entity's and the game's (fields, the kit, `ai.random`).

```lua
local P = ...
local common = ai.common
return ai.define("Orc1", {
    tick = function(e)
        if e.hurt then return e:on_tick() end
        if e.ai_state == 0 then
            e:on_tick()
            if e:player_in_range(e.centre_x, e.centre_y, P.detect.ahead, P.detect.behind, P.detect.side) then
                common.start_chase(e)
            end
        end
        -- ...
    end,
    reset = function(e) common.start_chase(e) end,
})
```

**The kit**, an entity's methods and the `ai` table (features `enemy_ai`, which the engine always keeps):

| Call | What |
|---|---|
| `e:on_tick()` | the entity's behaviour script ticks now (j_j_OnTick), inside the AI's call (its writes, a cutscene or a text it starts, a `$2B` it reaches). It returns once that tick is over, the frames of a cutscene or a text in it included: A held tick, below |
| `e:load_behaviour(n)` | LoadSpriteBehaviour: script `n` from its start (a number past the program stops the script) |
| `e:player_in_range(x, y, ahead, behind, side)` | CheckPlayerInRange: whether the player's centre is in the box around `(x, y)` along the entity's facing, edges included, the words wrapping |
| `e:try_hit_player(reach, behind, side)` | TryHitPlayer: the attack box (and the entity's Z span) against the player's hitbox; a hit queues the player's pending hit (`0x40` + the facing, its AttackStrength, from the entity: what ProcessPlayerDamage takes, and the `player_hit` hook's entity) and gives true |
| `ai.random(range)` | GenerateRandomNumber: the game's random numbers (`range` 0-65535; 0 gives 0) |
| `ai.define(name, {tick, reset})` | a routine (a body's own; a module's, any other name: see Mods) |
| `ai.stock(name)` | liblandstalker's canonical routine's table (`{tick, reset}`; `ai_common`'s module), whatever the archive's body is |
| `ai.common` | the archive's `ai_common` module (a stock body's: its own read-only copy of the stock one) |
| `e:position_valid()` | (API 13) ValidateSpritePosition (`jsr j_ValidateSpritePosition`) for the entity as it stands: true when the carry comes back clear (no other sprite in its box, no floor above its Z): a burrower's or a mimic's test before it rises |
| `e:move_offscreen()` | (API 13) MoveSpriteOffscreen: X, Y and the centre's and the box's high bytes `$7F` (parked, not hidden: a dead ghost's, which RunEnemyAI's parked branch respawns) |
| `player:load_behaviour(n)` | (API 13) a drain's tail with the player's struct in a5 (`move.w #n,BehaviourLUTIndex(a5)`): the player has no script, so nothing changes; logged once |
| `ai.sound(id)` | (API 13) `trap #0` with `dc.w id` (0-255): the AI's own sounds (a drain's, a mimic's, a ghost's fade) |
| `ai.inflict(bit)` | (API 13) AddStatusEffect (`moveq #bit,d0`): g_PlayerStatus' bit 0-7 (0 poison, 1 confusion, 2 paralysis, 3 curse: a spore's, a worm's, a Mushroom 3's); whether it took (a ward refuses it). Features `enemy_ai` and `player_status` |
| `ai.remove_health(n)` | (API 13) RemoveHealth with the player's struct in a5: the player's health less `n` (0 at least), returned; a drain's (Ghosts', Mummies', Mimics'), which then runs `player.faint()` at 0. With the player's damage off (play's default) the health stays |
| `e:spawn_projectile(kind, strength)` | (API 13, CB10) SpawnSmallProjectile (`move.b #kind,d0; move.w #strength,d1; bsr SpawnSmallProjectile`): a new sprite of `combat.yaml`'s `spawn.projectile_types[kind - 1]` (1 the small fireball) in the first free one of the `spawn.slots` slots after the player (FindFreeSpriteSlot: a slot past the list's end, or a hidden `$7F7F` one), one cell ahead of the entity along its facing, its Z plus `spawn.z`, its strength `strength`, behaviour `spawn.behaviour`, speed `spawn.speed`, CF_INVINCIBLE and IF_HOSTILE, then InitSpawnedSprite (the type's graphic, dimensions and box). True when a slot took it (the carry clear); false with every slot taken (nothing changes). A sprite added past the list's end runs in UpdateEntities the same frame (its AI, its script). `kind` 1-255; one past the table fails the call (the entity stands, logged once) (API 14, CB12B) taken, its second value is the new sprite's handle (a1: Zak's and Nole's TileSource and Speed writes after it) |
| `e:teleport_beside_player(height)` | (API 13, CB10) TeleportBesidePlayer (`move.w #height,d1; bsr TeleportBesidePlayer`): the entity put `random(teleport.spread) + teleport.near` cells from the player (the other side when `random(teleport.side_odds)` isn't 0), along X when `random(teleport.axis_odds)` isn't 0, else along Y, at the player's Z, its box's top Z + `height`; true when ValidateSpritePosition took the place (the carry set), else its Z goes to `teleport.fail_z` (`$100`) and its box's top to `teleport.fail_z_end` and false (the X and Y written stay, as the game's do) |
| `e:set_position(fine_x, fine_y)` | (API 13, CB10) the `move.w`/`move.b` writes of X, SubX, Y and SubY at once (each `cell * 16 + sub`, as the fields `fine_x`/`fine_y` read): the teleports' own moves. The X byte then says what the slot is, as in the game: `0x80` and up end the sprite list there, `0x7F` parks the entity, a cell over an end reopens the list |
| `e:calc_hitbox()` | (API 13, CB10) `bsr j_j_CalcSpriteHitbox`: the box and centre words from the entity's position, size and Z, and its floor's height |
| `e:set_facing(way)` | (API 13, CB10) RotationAndSize's facing bits (`"NE"`, `"SE"`, `"SW"`, `"NW"`), as the teleports' `andi`/`or` and RotateFacingCW/CCW write them: no new pose |
| `ai.load_sword_effect(vram, item)` | (API 13, CB10) `jsr j_LoadMagicSwordEffect` with a2 `vram` and d0 a sword item: which sword's effect tiles (`combat.yaml`'s `sword_effect.magic_item`, `.thunder_item`, else the ice's) are at `$9880` (what the player's burn draws) or `$F180` (a sword hit's effect); another address is logged once and kept nowhere |
| `ai.load_projectile_palette(n)` | (API 13, CB10) LoadProjectilePalette (`moveq #n,d0`): entry `n` (1-based) of `entities/palettes/ProjectilePalette1_<n-1>.yaml`'s two colours into CRAM line 3's colours 8-9 and line 1's 13-14 (the fireball's, and the player's burn's); an entry past the table is logged once and nothing changes |
| `e:direction_to_player()` | (API 14, CB12A) GetDirToPlayer (mir.asm; Mir's, Zak's, Ifrit's and Gola's): the way from the entity to the player as a facing, `"NE"`, `"SE"`, `"SW"` or `"NW"` (d2 >> 6), from the centres' words: the entity's less the player's (dx, dy), `dx + dy` negative (the player on the far side of the isometric diagonal) SW, or SE when `dx - dy` is negative too; else NW, or NE when `dx - dy` is negative |
| `e:rotation_pose(way)` | (API 14, CB12A) SetSpriteRotationAnimFlags (`jsr j_SetSpriteRotationAnimFlags` with a1 the entity, d1 the way's facing bits): the pose for `way` (`"NE"` ...): animation 0, or 1 facing the camera (SE, SW) unless `no_rotate` as it is now, plus the second bank's offset for its sprite's animation flags 3, frame 0, mirrored for SE and NW unless its sprite keeps to one orientation; a mimic's or a mushroom's graphic its ambush pose instead (and AIState `$10`, CombatFlags `$40`). The facing itself isn't changed (Mir and Zak turn to the player this way); the frame's draw takes the pose |
| `e:spawn_sprite{type, fine_x, fine_y, facing, strength, z, tiles, behaviour, speed, gravity}` | (API 14, CB12B) Ifrit's and Gola's own `_spawnFireball`: FindFreeSpriteSlot, then the writes (sprite type `type`, X/SubX and Y/SubY from the fine words, the facing `"NE"`..`"NW"`, AttackStrength `strength`, Z `z`, TileSource `tiles` (its palette line bits 13-14, TS_HFLIP bit 11), BehaviourLUTIndex `behaviour`, Speed `speed`, FallRate `$80` unless `gravity` is true), InitSpawnedSprite of the type, CF_INVINCIBLE and IF_HOSTILE: the new sprite's handle, or false (the carry: every slot taken; nothing changes). Every key but `gravity` is required |
| `e:play_input(n)` | (API 14, CB12B) `move.b #n,d0; jsr j_PlaybackInput` from the entity's AI: the controller playback's sequence `n` (the Warriors' and Gola's stun, sequence 8), its owner the entity. Features `enemy_ai` and `playback` |
| `ai.screen_shake()` | (API 14, CB12B) `bsr ScreenShake` (screenshake.asm): `combat.yaml`'s `screen_shake` (8 passes of 8 steps, each 2 VBlanks: the planes nudged by the amplitude, 9 less 1 a pass, then back) run inside the call. The game's code waits on those 128 VBlanks: the engine shows them as frozen frames after the AI's tick (the shake's offset; g_RNG's VBlank steps taken now), then runs the rest of the frame. No coroutine: the call returns at once |
| `ai.tile_swap(n)` | (API 14, CB12B) `move.b #n,d0; jsr j_DoTileSwap`: `n` is DoTileSwap's d0, (trigger + 1) * 8 (Gola's 8 and `$10`: the room's tile swaps 0 and 1), as a script's tile swap (the map's blocks and heightmap; shown at the frame's end, or with a shake's first frame). A `n` naming no swap of the room refuses the call (the game hangs in LoadTileSwap) |
| `ai.write_cram(entry, colour)` | (API 14, CB12B) a VDP write (`move.l #$C0000000 \| entry * 2 << 16,(VDP_CTRL_REG); move.w #colour,(VDP_DATA_REG)`): CRAM entry `entry` (0-63: line * 16 + colour) alone; the palettes in RAM keep theirs (Gola's breath pulse, colours 0 and 15 deep red, until the next palette upload). It writes the game's words alone: a line's own colours (64-254, `assets_format.md`'s Palettes) aren't CRAM entries and can't be addressed |
| `ai.load_pal3_low()` | (API 14, CB12B) `bsr LoadPal3Low` (projectilepal2.asm): `graphics/palettes/ProjectilePalette2.yaml`'s four colours into line 3's colours 2-5 (CRAM and the room's palette: Gola's flames); in an archive without the file the call is unsupported (the routine's call fails: the entity stands, logged once) |
| `ai.playback()` | (API 14, CB12B) g_ControllerPlayback's word (`tst.w`): nonzero while a sequence still plays (the Warriors wait for the stun to end). Features `enemy_ai` and `playback` |

The entity fields the kit adds at level 13 (features `enemy_ai`): `z_end` (HitBoxZEnd, a word: the box's top, written by the ambushers as they rise and sink; read for the player too), `alt_anim_bank` (CombatFlags' CF_ALT_ANIM_BANK, the second animation bank: an ambusher buried or a mimic disguised; read and written; the frame's pose takes it each frame) and `frame_dirty` (AnimCtrl's AC_FRAME_DIRTY, read only: a respawned ghost's, whose pose the next frame resets). `entity.z` is written inside an AI call (the ambushers' `move.w ...,Z(a5)`), not only as a room spawns. The drains write the player's (their code with `lea Player_X,a5`): `player.hurt_timer`, `player.hurt` and `player.no_draw` (IF_HURT, IF_NO_DRAW), `player.anim_phase` and `player.ai_state` (the body's byte, read by no player code).

The entity fields the kit adds at level 14 (CB12A; features `enemy_ai`, read and written in an AI call): `animation` and `animation_frame` (AnimationIndex and AnimationFrame, words in the game's units: 4 times the sheet's animation and frame; Mir's cast pose, read back after `e:rotation_pose`), `anim_ctrl` (AnimCtrl: its low 7 bits 0 hold the pose as it is, UpdateSpriteFrame passing it by, Mir's hover; 1 as every sprite spawns; bit 7 is `frame_dirty`, the pose reset at the frame's update), `fall_rate` (FallRate's byte: bits 0-4 the fall's count, bit 7 `gravity`'s; Zak's `bset #8` is bit 0), `repeat_word` (RepeatPtr's high word, where Zak's dive keeps its commit height: the engine keeps it apart from its script's repeat place, so a script's Repeat after it repeats as before, where the game's would jump to the bent pointer) and `layout_dirty` (RenderFlags' RF_LAYOUT_DIRTY: the frame's draw lists the sprite even off screen or hidden).

The entity fields CB12B adds at level 14 (features `enemy_ai`, read and written in an AI call): `tile_source` (TileSource's word: the graphic's tiles, its palette line bits 13-14 and TS_HFLIP bit 11; Ifrit's and Gola's fireballs' palette, Zak's and Nole's thrown weapons') and `hflip` (TileSource's TS_HFLIP bit 11 alone).

(CB10) The casters' and projectiles' routines: `Spectre1`-`Spectre3` (a fade out, a teleport beside the player, a cast: the burn's tiles and colours, then a small fireball), `Reaper1`-`Reaper3` (hidden while it waits, a teleport behind the player's facing, the same cast), `Ninja2` and `Ninja3` (a ninja's teleport beside the player and its strikes), and `SmallFireball` (the spawned fireball's: no code of its own in the bank, so its body only keeps CF_INVINCIBLE; its flight is its behaviour script's `$63` ProjectileMove). Their values (`<Routine>.yaml`) are read by the code's shape; a cast's `palette` and `projectile` are the tables' indexes, 1-3 (the templates' `min`/`max`). The player's fields `centre_x` and `centre_y` are readable at level 13 (the teleports' aim). A spawned sprite is the room's: it runs, collides and is drawn as the room's entities do, and goes when its script despawns it (the fireball's ProjectileMove, blocked by a sprite of another type or a wall, moves it to X `$7F`).

**A parked ghost** (X `$7F`, MoveSpriteOffscreen) doesn't run its routine: RunEnemyAI's parked branch, CheckRespawnGhost, is the engine's (C++, as the game's code is: no Lua decides it), with the values of `GhostGen.yaml` (the generator's graphic, the respawn's count and odds). It restores the ghost's script as the room loaded it (InitBehaviourLUTPtr), its facing (TileSource OR'ed with the spawn's flip), its health, position and flags, and FinishGhostRespawn's AC_FRAME_DIRTY resets its pose the next frame; a respawn blocked by another sprite waits.

Every number the kit takes is an integer 0-65535 (`e:player_in_range(1.5, ...)` raises `... is an integer 0-65535, not 1.5`), and each field's write is checked against its range (`entity.ai_state is set to an integer 0-255, not 256`): the bodies are the game's integer code.

**The stock environment.** A stock body (and `ai_common`'s, when it is stock) runs with globals of its own, made as the session starts: read-only copies of `ai` (`define`, `stock`, `random`, and `common`, the stock `ai_common`'s module), the engine's `player`, Lua's base functions (not `load`, `require`, `collectgarbage` or the log's) and `string`, `table`, `math` and `utf8`. A mod's global (`player = nil`, `ai = {}`), a write to `ai`, `ai.common`, `ai.stock`'s tables or a library table, and a hook doesn't reach it; nor does `debug`: a stock body's functions' upvalues and its frames' locals are refused (`the stock enemy AI's upvalues are the original game's`). So the original game's AI changes only through its files: its values, or its body edited (then a mod's: Mods, below), and mod code runs only on a mod's budgets. An edited body runs with the scripts' globals, as a mod's Lua does.

**Each call** (a `tick` or a `reset`) is all or nothing: one that fails has its writes undone (the entity's body, its script, the pending hit, the random numbers; a tile swap its `on_tick` triggered stays), and the entity stands from then on in that room, logged once: `Enemy AI Orc1 failed: ...: the entity stands (first: Room001's entity 3)`. A stock body's failure is an engine bug, and says so. A mod's routine's reset that the frame's total stops isn't run that frame, as a tick isn't: its `$2B` is reached again the next. Calls nest (an `e:on_tick()` reaching `$2B`, whose reset runs `e:on_tick()` again) up to 16 deep, whichever count gets there first: 16 AI calls (ticks and resets) inside each other, or 16 of the frame's levels of enemy AI (an AI tick, an `on_tick`, a `$2B`); deeper, where the game's stack would overflow, the script stops there (`FAULT`, logged).

**A held tick.** A script's StartLoCutscene, StartHiCutscene or PrintText that `e:on_tick()` reaches runs there, as the game's do (the Silver Knight's challenge as the player comes in beside him, Room226's Behaviour161): the frame stops inside the call, the cutscene or the text runs over its frames, then the rest of the script's tick, and only then does `on_tick` return and the AI go on, before the entities after it. The AI's locals are as they were; the game's state may not be (read the fields again). What the tick wrote before the hold stays (the player has seen it): a failure after it undoes only what came after it. Its budget is one for all its parts; for the frame's total, the part after a hold is a dispatch of its own. Nothing else can leave a tick half done: `coroutine.yield` raises in it (`attempt to yield from outside a coroutine`), a cutscene that abandons its caller (`abandon`, a room load) ends the tick there (in the game it crashes: no script of the original game does it), and so does leaving the room; both are logged. A tick dropped so never goes on, so its to-be-closed variables (`<close>`) aren't closed (one that fails, before a hold or after it, closes them as any call does). `ai.screen_shake()` before such an `on_tick` still shows its frames after the whole tick, so after the cutscene. Where the Lua can't wait, in an `on_tick` called from a coroutine of the script's own or from a C function's callback (`table.sort`'s), and in a `reset` and the `on_tick` of a `$2B`, such a command isn't run: the script stops on it, logged.

**Budgets.** A stock body's call runs on the engine's own budget (1000000 instructions, ample for every routine: the most any takes is about 130), outside the frame's total and the player's ceiling, so no mod's instruction limits can stop the original game's AI. Its memory is the session's (`limits.memory`, under the ceiling's): the stock calls allocate next to nothing, but a mod that keeps the scripts' memory full leaves them none. And the stock AI is part of the archive's Lua: an archive whose `lua/lua.yaml` (or a module it lists) can't be read has no Lua, so its enemies stand (logged). A mod's routine runs under `limits.ai` (unset: `limits.instructions`), within the frame's total: past the total it isn't called that frame (the entity stands), and past its own limit it fails as above.

**Mods.** A mod may change an enemy's AI two ways:

- **Edit a body** (`entities/enemy_ai/Orc1.lua` in the archive). An edited body runs as mod Lua under its routine's name (`limits.ai`), logged once as the session starts: `Lua: entities/enemy_ai/Orc1.lua isn't liblandstalker's canonical body: it runs as mod Lua (limits.ai), and writing the archive back to a ROM or the disassembly refuses it`. An edited `ai_common.lua` makes every body a mod's. Changing only the values (`Orc1.yaml`) keeps the body stock, and is written back. (liblandstalker's `SpriteData::ApplyEnemyAiFiles` writes a routine's pair of files back: it refuses a body that isn't the canonical one, naming the routine and its first line that differs.) A body's first line `-- ai_api: N` says the kit level it is written for: one past the engine's level is refused as the archive opens.
- **Define a routine** in a module: `ai.define("Brute", {tick = function(e) ... end})` at its top level as the session starts (only there: `ai.define runs as a module loads (its top level) as the session starts`; a module that a call requires later can't define one). A module can't take a stock routine's name (edit the body instead) or one defined already. A module's routine may build on the stock ones (`local orc = ai.stock("Orc1")`). There is no way yet to give a type a module's routine (`enemy_ai.yaml` names the bank's routines).

The `enemy_tick` hook observes each AI tick: its writes are undone, and the kit's calls that change more than the entities' own fields are refused there (what a script's tick does outside the writes, a tile swap or a cutscene, couldn't be undone): `on_tick`, `load_behaviour`, `try_hit_player` and `move_offscreen`; the spawns and the teleport (`spawn_projectile`, `spawn_sprite`, `teleport_beside_player`); and the room's own state (`ai.screen_shake`, `e:play_input`, `ai.tile_swap`, `ai.write_cram`, `ai.load_pal3_low`, and (EB fix-up) `ai.load_sword_effect` and `ai.load_projectile_palette`, the effect tiles and the colours). The calls that only write an entity's fields (`set_position`, `calc_hitbox`, `set_facing`, `rotation_pose`) are allowed there, undone with the rest. A refused call fails with `e:<call> isn't available in the enemy_tick hook: it observes only (...)`.

## Lua cutscenes (API 12)

A cutscene may be a mod's Lua instead of steps: `cutscenes/CutsceneNNN.yaml`'s `Lua: |` ([assets_format.md, cutscenes/](assets_format.md#cutscenes)) is the body of a function, run as a coroutine. It starts where the steps' would (a behaviour script's StartLoCutscene or StartHiCutscene record, a talk's queued action, another cutscene's `call` or `goto`, `cutscene.run`, `cutscene.start`), in the same frozen frames, and the runner treats it as a step list it can't look into: the capability check passes it, and what it asks for is checked as it asks.

```yaml
Index: 274
Lua: |
  set_flag("GATE_OPEN")
  cutscene.fade{out = "white"}
  if cutscene.dialogue(0x1B) then      -- the cutscene dialogue's entry; true for Yes
    game.add_health(0x100)
  end
  cutscene.wait(30)
  cutscene.wait_until(function() return entity(2).x > 20 end)
  cutscene.fade{["in"] = "white"}
  cutscene.run(12)                     -- another cutscene, steps or Lua, inline
```

**Segments.** The body runs up to its first blocking call, which yields: the engine does what it asked for over the frames that takes, then resumes it. Each segment, from one resume to the next yield (or the end), is one call: all or nothing, on its own budget (`limits.cutscenes.<id>`, else `limits.instructions`), a dispatch of its own (a whole `limits.dispatch`, counted to the frame's total after it, as a one-shot hook's). A segment that fails (an error, its budget, the memory cap, the frame's total) has its writes undone, but the segments before it stay: the player has seen them. The cutscene then stops there, as a step the runner can't do stops one, and its caller's behaviour script stops on its record as a Lua record's fault does (`Stop::FAULT`), logged with the body's line. Its locals, loops and `pcall`s carry across the waits.

**Blocking calls** (each must be called from the body itself, not from a coroutine of the script's own: it raises there):

| Call | What it does |
|---|---|
| `cutscene.wait(n)` | n frames (0-65535; 0 none) |
| `cutscene.wait_until(fn)` | a frame, then `fn()`; again until it gives a true value (the steps' `wait_until`: a frame before each test) |
| `cutscene.dialogue(id)` | cutscene dialogue `id` (`dialogue/cutscene_dialogue.yaml`'s entry, as the steps' `dialogue:` runs it: in the script textbox, its prompts answered with the pad); gives `g_YesNoPromptResult` as the entry left it, as a boolean. (API 15) An id past the table raises |
| `cutscene.say(text[, {keep = true}])` | `text` (the text format's `{CODES}`) in the script textbox, until it's answered; (API 15) then the box closes, unless `keep` (kept up for what comes next). It answers nothing and leaves `g_YesNoPromptResult` alone |
| `cutscene.fade{out = shade}`, `cutscene.fade{["in"] = shade}` | the steps' `fade`: shade `"dark"`, `"white"` or `"black"` |
| `cutscene.load_room{room = n, original_room = n, x = cx, y = cy, display = "fade_in" or "plain"}` | g_CurrentRoom (and g_OriginalRoom, and the player's cell) set, then the steps' `load_room` without a warp lookup: the caller's room is gone, so the cutscene ends there, abandoned. Not in a talk's cutscene (`cutscene.run` can run one of steps that loads a room and abandons there). |
| `cutscene.run(id)` | cutscene `id`, steps or Lua, inline; then the body goes on |
| `cutscene.abandon()` | the cutscene ends here, abandoned (the steps' `abandon`: the caller's record kept, `:38` on) |

**Other calls.** `cutscene.redraw()` (the steps' `redraw`: LoadSprites) and `cutscene.friday{current = a, next = b}` (g_FridayAnimation1 and 2) take effect as the segment ends, in order. `cutscene.swap_appearance(a, b)` (API 16) is the steps' `swap_appearance` (SwapSpriteAppearance): entities `a` and `b` exchange what they look like (sprite, size, height, facing, pose, palette line, tiles, `anim_ctrl`, `anim_flags`, the type's low byte) and keep their places, scripts and health. It is done at once, so what the segment writes next is the swapped entity's, and shows at the next `redraw()`. The player as either raises (the steps refuse them too), as does a handle from a room since left. An entity turned by `facing` in a cutscene shows its new pose once the game runs again (the steps' `refresh: {idle_frame}` has no call: `cutscene.run` a cutscene of steps for it). `cutscene.self` is the caller's handle (nil in a talk's cutscene, or one `cutscene.start` ran). `cutscene.running` is the id of the cutscene running, or nil (readable from any call). `cutscene.start(id)` (any call with a world: a hook, a condition, a room action, a body) asks for cutscene `id` to run at the next ACTION point (the player's `:31`, ProcessActionButton's, on a frame the action button starts nothing), as a talk's queued cutscene does: with no caller, in its room; several run one after the other. A call that fails has its `cutscene.start`s undone with it.

**Frames.** A cutscene's Lua may wait `limits.cutscene_frames` frames in all (its `wait` and `wait_until` frames, across its runs of other Lua cutscenes; a box waiting for the button isn't counted): one more stops it as a fault (`waited past limits.cutscene_frames (36000 frames)`). So a body that waits forever ends.

**Items.** An item's Lua pass (Item use, above) runs the same way and may call `cutscene.wait(n)` and `cutscene.wait_until(fn)` (the others raise there): its `item.*` effects so far play first, then the wait, then the next segment, all inside the menu. `limits.item_frames` bounds its waits.

The hooks `cutscene` (as one starts: its id, the caller's slot or -1) and `cutscene_end` (as it ends: its id, 1 if it was abandoned or stopped, else 0) observe every cutscene, steps or Lua. A cutscene's `limits.cutscenes.<id>` budgets its body only; `limits.hooks.cutscene` budgets the hook's functions only.

The cutscene dialogues are the game's (API 15): an entry runs on the talks' script runner in the one textbox, nothing set up before it, as the steps' `dialogue:` runs it; the `dialogue` hook observes it (kind 4), as it does an item's post-use dialogue.

## Variables and lifetimes

A variable is declared in `lua.yaml` with its type (`bool u8 u16 u32 i8 i16 i32 f64`), its lifetime and its initial value. It reads its initial value until it is written.

The values are the game state's (keys `lua.<name>`):

- `saved` ones are saved with the game, in its save file ([save_format.md](save_format.md));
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
- **Where it lives.** Natively, it is in the engine's preferences folder, under `mods/<id>/`: `~/.local/share/landstalker_engine/data/` (or `$XDG_DATA_HOME`'s) on Linux, `%APPDATA%\landstalker_engine\data\` on Windows. Until 2027 the folder was called `dds520`; the engine renames it, the mods' files included ([save_format.md](save_format.md#where-the-files-are) says what happens if it can't). Nothing is followed through a symbolic link, and no message tells a script the native path. On the web, it is in the browser's IndexedDB (`/persist/mods/<id>/`), synced after each change. Data written less than a moment before the tab closes may be lost. A web build with the ROM bundled has no `/persist`, so its storage calls raise.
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

A mod's `lua.yaml` asks for its limits; the player sets the most any mod gets. Each limit asked for above its ceiling, or `unlimited` under one, is the ceiling, and that is logged as the archive loads, once for each limit: `Lua: limits.instructions is unlimited (lua.yaml's, or its default), above the player's ceiling of 100000000 (instructions): it is 100000000` (a limit lua.yaml leaves out is its default, which a ceiling below it clamps too). `limits.conditions`, `limits.hooks`, `limits.items`, `limits.ai` and (API 12) `limits.cutscenes` are each under the `instructions` ceiling; `limits.cutscene_frames` and `limits.item_frames` are under the `frames` ceiling. The ceiling is the engine's settings, never the archive's.

| Ceiling | Default | lua.yaml's default |
|---|---|---|
| `instructions` (and each of `limits.conditions`, `limits.hooks`, `limits.items`, `limits.ai`, `limits.cutscenes`) | 100000000 | 10000000 |
| `dispatch` | 200000000 | 20000000 |
| `load` | 1000000000 | 100000000 |
| `memory` | 0x40000000 (1 GiB) | 0x10000000 (256 MiB) |
| `log.bytes`, `log.messages`, `log.per_second` | 65536, 2000, 10000 | 4096, 200, 1000 |
| `storage.bytes`, `storage.files` | 0x10000000 (256 MiB), 65536 | 0x1000000 (16 MiB), 4096 |
| `frames` (API 12: `limits.cutscene_frames`, `limits.item_frames`) | 216000 (an hour) | 36000 (10 minutes) |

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

The original game's Lua is its stock enemy AI, which runs on the engine's own instruction budget, so the ceiling's instructions change nothing for it (its memory is the session's: Enemy AI, Budgets).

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
| 4 | The controller playback: `game.playback` written any time (not only as a room's entities spawn), `game.playback_offset`, `playback_sequence`, `playback_step`, `playback_owner` and `playback_sequences`, and `game.play_input(k)` and `game.lock_player_input()`. Nothing of level 3 changes. |
| 5 | Item use: the items' Lua passes and the `item` table (Item use), the `item_use` and `item_post_use` hooks, `set_item_count`, `game.add_health` and `game.cure`. Nothing of level 4 changes; `item`, a reserved name, is now the API's global (a module that sets it is still warned of). |
| 6 | Friday: `game.friday`, read only. Nothing of level 5 changes. |
| 7 | The player's damage: `player.queue_hit`, `game.defence` and the `player_hit` hook (observe only). The `damage_bit` and `player_status` features are now kept (a condition that read them answered `unsupported` before). Nothing of level 6 changes. |
| 8 | The collapse: `player.faint()` (PlayerDeath) and the `player_death`, `faint_end`, `revive` and `game_over` hooks (observe only: `game.health = 0` still kills nobody). Nothing of level 7 changes. |
| 9 | The status effects: `game.inflict(name)` (AddStatusEffect), `game.paralysis_timer` and `game.poison_hits_left`, and `player_death`'s cause 3 (a poison hit). Nothing of level 8 changes (the hooks still observe only). |
| 10 | Enemy AI: the stock bodies (`entities/enemy_ai/`), the `ai` table (`define`, `stock`, `random`, `common`), the kit's methods (`on_tick`, `load_behaviour`, `player_in_range`, `try_hit_player`), the fields `ai_state`, `ai_counter`, `anim_phase`, `hurt`, `centre_x` and `centre_y`, an entity's `action` written, `limits.ai`, the `enemy_tick` hook (observe only) and the `enemy_ai` feature. A session's VM is now made for the stock AI too. `ai`, a reserved name, is now the API's global (a module that sets it shadows it for its own scripts, and can't define routines; the stock bodies keep their own copy). Nothing of level 9 changes. |
| 11 | Enemy AI, the second routines' kit (Orc2 and Orc3, the Lizards, the Skeletons, the Giants, the Knights, the Golems): the entity fields `behaviour_param` (BehavParam's byte, read only), `invulnerable` (CombatFlags' CF_INVINCIBLE, written by the guards and blocks) and `behaviour_command` (BehavCmd, read only); for the Unicorns, Ninja1, the Bubbles and the Harpies, an entity's `walk_backwards` (read and written) and its `previous_action` written (a ninja's stance frame, a bubble's $FFFF), which the frame's pick-up pose reads (QueuedAction's low byte $FF: UpdateSpriteFrame's `_pickupFrame`). A stock body says the level its kit came at (`-- ai_api: 10` or `11`). Nothing of level 10 changes. |
| 12 | Lua cutscenes: a cutscene's `Lua:` body run as a coroutine (Lua cutscenes), the `cutscene` table (`wait`, `wait_until`, `dialogue`, `say`, `fade`, `load_room`, `run`, `abandon`, `redraw`, `friday`, `start`, `self`, `running`), an item's Lua pass that waits (`cutscene.wait`), `limits.cutscenes`, `limits.cutscene_frames`, `limits.item_frames` and the ceiling's `frames`, and the hooks `cutscene`, `cutscene_end`, `dialogue`, `talk`, `sign` and `shop` (observe only). `cutscene`, a reserved name, is now the API's global (a module that sets it shadows it for its own scripts). Nothing of level 11 changes. |

| 13 | Enemy AI, the rest of the enemy side (CB9 and CB10, one level). CB9's, the ambushers and drainers (Mushrooms, Worms, Mimics, Ghosts with GhostGen, Mummies): `e:position_valid()`, `e:move_offscreen()`, `player:load_behaviour(n)`, `ai.sound`, `ai.inflict`, `ai.remove_health`, the fields `z_end`, `alt_anim_bank` and `frame_dirty`, `entity.z` written inside an AI call, the drains' player writes (`hurt_timer`, `hurt`, `no_draw`, `anim_phase`, `ai_state`), and a parked ghost's respawn. CB10's, the casters and projectiles (Spectres, Reapers, Ninja2 and Ninja3, SmallFireball): `e:spawn_projectile`, `e:teleport_beside_player`, `e:set_position`, `e:calc_hitbox`, `e:set_facing`, `ai.load_sword_effect`, `ai.load_projectile_palette`, the player's `centre_x`/`centre_y` read. A stock body of these says `-- ai_api: 13`. Nothing of level 12 changes. |
| 14 | Enemy AI, the bosses (CB12, one level). CB12A's, the duel bosses (Miro and Nigel-Miro, Mir, Duke, Zak, Spinner 1 and 2): `e:direction_to_player()`, `e:rotation_pose(way)`, the entity fields `animation`, `animation_frame`, `anim_ctrl`, `fall_rate`, `repeat_word` and `layout_dirty`, and the frame's pose an AI wrote (its animation and frame held while `anim_ctrl`'s low bits are 0). CB12B's, the arena bosses (Ifrit, Gola, Nole, the Stone and Gold Warriors): `e:spawn_sprite{...}`, `e:play_input(n)`, `ai.screen_shake()`, `ai.tile_swap(n)`, `ai.write_cram(entry, colour)`, `ai.load_pal3_low()`, `ai.playback()`, `e:spawn_projectile`'s second value (the new sprite) and the fields `tile_source` and `hflip`. A stock body of these says `-- ai_api: 14` (Miro's and Spinner's and Duke's, written for level 11 and 13, say so). Nothing of level 13 changes. |
| 15 | The real cutscene dialogue: `cutscene.dialogue(id)` runs the entry (its prompts answered with the pad) and raises for an id past `dialogue/cutscene_dialogue.yaml`'s table; `cutscene.say(text, {keep = true})`, the box closed after a say unless `keep`, a say giving no value; the `dialogue` hook's kind 4 (a cutscene dialogue: its id and the item whose post-use runs it, else -1). For a script of levels 12 to 14: `cutscene.dialogue` showed a stand-in text and gave a fixed answer, and a say left `g_YesNoPromptResult` as that answer; now the entry itself runs, with what it does (items, gold, flags), and a say leaves `g_YesNoPromptResult` alone. |
| 16 | The transformations: the player's `anim_ctrl`, `graphic`, `sprite_type` and `anim_flags` read and written, an entity's `anim_flags`, and `cutscene.swap_appearance(a, b)`, two entities' (never the player). Nothing of level 15 changes. |

An archive asking for an earlier level still loads on a level 16 engine, and its scripts run with level 16's language and API.

## Reserved names

Later levels extend level 12 without breaking it, each raising the level: new globals or namespaces, new handle methods, new `lua.yaml` keys and new hooks. These names are planned as globals:

`room tiles palette spawn warp dialogue textbox talk sign shop church item inventory equipment sword combat enemy cutscene wait effect fade screen camera music input pad menu debug_menu save ui hud sprite`

Nothing refuses them. A mod's own global of one of these names shadows the API's for its own scripts, and the engine never looks a global up, so a clash doesn't break the engine. archive_check warns about a module that sets one.
