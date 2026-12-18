#!/usr/bin/env python3
# snapshot.py: writes a room's snapshot for model_trace (ModelDriver.h): its sprites as
# InitialiseSprites leaves them (loadroomsprites.asm), its heightmap, and what the model's behaviour
# scripts need: the release's behaviour tables (SpriteBehaviourOffsets ++ SpriteBehaviourTable), its
# EnemyTable and its EnemyStats (for MakeHostile's GetEnemyStats), read from the release's ROM at the addresses its listing gives. Derived from the
# asm, not from engine code (the reconcile's snap.py, with paths as arguments), and independent of
# liblandstalker. The archive and the ROMs are the user's: snapshots are written where asked and
# belong outside the repository.
#
#   snapshot.py ARCHIVE.zip DISASM_DIR RELEASE OUT_DIR ROOM|SCENARIO.yaml [...]
#
# DISASM_DIR: the disassembly, with each release's ROM and listing (landstalker_us.bin and
# landstalker_us.lst for US; EUR, DE, FR, JP and BETA alike). RELEASE: US, EUR, DE, FR, JP or BETA.
# Writes OUT_DIR/<ROOM>.txt in the format ModelDriver.h's comment gives. For a scenario (scenarios/,
# the format Scenario.h's comment gives), its room with the scenario's entity and heightmap changes,
# and its scripts (scripts:) in place of the release's, as OUT_DIR/<id>.txt; a scenario the model
# doesn't run (model: false), that runs another's snapshot (model_snapshot), or that isn't for
# RELEASE is skipped.
import copy
import csv
import io
import os
import re
import sys
import zipfile

import yaml

FLAG_NAMES = ('hostile', 'no_rotate', 'no_pickup', 'has_dialogue', 'invisible', 'not_solid', 'no_gravity',
              'no_friction', 'reserved', 'tile_copy')


def patch_entity(entity, patch):
    """A scenario's entity fields (x, y, z in sixteenths) applied to a room YAML entity"""
    position = entity['position']
    for axis in ('x', 'y', 'z'):
        if axis in patch:
            position[axis] = patch[axis] / 16
    if 'facing' in patch:
        entity['orientation'] = patch['facing']
    for key in ('type', 'speed', 'behaviour', 'dialogue', 'palette'):
        if key in patch:
            entity[key] = patch[key]
    entity['flags'].update(patch.get('flags') or {})


def scenario_room(scenario, room):
    """The room as the scenario changes it, and its heightmap changes {(x, y): word}"""
    room = copy.deepcopy(room)
    entities = room.get('entities') or []
    for change in scenario.get('entities') or []:
        if 'inject' in change:
            entity = {'type': 0, 'position': {'x': 0, 'y': 0, 'z': 0}, 'orientation': 'NE', 'palette': 0,
                      'speed': 0, 'behaviour': 0, 'dialogue': 0, 'flags': {name: False for name in FLAG_NAMES}}
            patch_entity(entity, change['inject'])
            entities.append(entity)
        else:
            patch_entity(entities[change['slot'] - 1], change)
    room['entities'] = entities
    cells = {(c['x'], c['y']): c['word'] for c in scenario.get('cells') or []}
    return room, cells

FACING = {'NE': 0, 'SE': 0x40, 'SW': 0x80, 'NW': 0xC0}
BHVS_SHOP_ITEM = 2  # behaviours.inc
# g_BehavPhaseStagger (loadroomsprites.asm:432-441): each entity loading behaviour 1 has the stagger
# taken off its BehavParam, which then steps on by 3, masked by $0F; cleared per room (:51)
STAGGER_BEHAVIOUR, STAGGER_STEP, STAGGER_MASK = 1, 3, 0x0F

# A scenario's scripts (scripts:), written as the archive writes them (entities/behaviours/), as bytes:
# each command's byte (its _cmdTable index, spritebehaviourjumptable.asm) and its parameters' bytes in
# record order (the handlers' reads and LoadNextCmd sizes, spritebehaviours.asm). Only the commands
# scenarios use; GoToInstruction's Command is the 1-based command it goes to, its byte the offset from
# the goto's own byte (EB_GoToInstruction, :796-801).
COMMANDS = {
    'Pause': (0x00, ['Ticks']), 'MoveTimed': (0x01, ['Ticks']),
    'TurnCW': (0x02, []), 'TurnCCW': (0x03, []), 'TurnNE': (0x04, []), 'TurnSE': (0x05, []),
    'TurnSW': (0x06, []), 'TurnNW': (0x07, []),
    'SetDirCW': (0x08, []), 'SetDirCCW': (0x09, []), 'SetDirNE': (0x0A, []), 'SetDirSE': (0x0B, []),
    'SetDirSW': (0x0C, []), 'SetDirNW': (0x0D, []),
    'MoveRelative': (0x11, ['Steps']), 'GoToInstruction': (0x12, ['Command']), 'MoveUntilCollision': (0x13, []),
    'TurnRandom': (0x14, []), 'SetDirRandom': (0x15, []), 'TurnRandomImmediate': (0x17, []),
    'TurnCWImmediate': (0x18, []), 'TurnCCWImmediate': (0x19, []), 'TurnNEImmediate': (0x1A, []),
    'TurnSEImmediate': (0x1B, []), 'TurnSWImmediate': (0x1C, []), 'TurnNWImmediate': (0x1D, []),
    'Freeze': (0x1E, []), 'SetSpeed1': (0x1F, []), 'SetSpeed2': (0x20, []), 'SetSpeed4': (0x21, []),
    'SetSpeed8': (0x22, []), 'Turn180': (0x23, []), 'SetDir180': (0x24, []), 'Turn180Immediate': (0x25, []),
    'Jump': (0x27, []), 'EnableRotation': (0x28, []), 'DisableRotation': (0x29, []),
    'MoveRandomTime': (0x2A, ['Range', 'BaseTicks']), 'MoveNoClip': (0x4F, ['Steps']),
    'UpdateSpriteFacing': (0x58, []),
    'MoveUpRelative': (0x30, ['Steps']), 'MoveDownRelative': (0x31, ['Steps']),
    'EnableGravity': (0x38, []), 'DisableGravity': (0x39, []),
    'MoveUpTimed': (0x3A, ['Ticks']), 'MoveDownTimed': (0x3B, ['Ticks']),
    'MoveUpAbsolute': (0x3C, ['Z']), 'MoveDownAbsolute': (0x3D, ['Z']),
    'MoveUpUntilCollision': (0x3F, []), 'MoveDownUntilCollision': (0x40, []),
    'MoveToXYPosImmediate': (0x4B, ['X', 'Y']), 'MoveToZPosImmediate': (0x4C, ['Z']),
    'ResetToInitParams': (0x4D, []), 'StartLoCutscene': (0x4E, ['Cutscene']), 'MoveUpToInitPos': (0x56, []),
    'MakeVisible': (0x0E, []), 'MakeInvisible': (0x0F, []), 'FollowPlayerWithJump': (0x26, ['Ticks']),
    'FollowPlayerNoJump': (0x2C, ['Ticks']), 'FleePlayer': (0x33, ['Ticks']), 'DespawnEntity': (0x3E, []),
    'Hide': (0x44, []), 'ShowWhenCollisionClear': (0x45, []), 'WaitSpriteNotHostile': (0x47, ['Slot']),
    'SetEntitySpeed': (0x48, ['Slot', 'Speed']), 'MakeHostile': (0x51, []), 'MakeNonHostile': (0x52, []),
    'DisableWalkBackwards': (0x53, []), 'EnableWalkBackwards': (0x54, []),
    'SetTargetPosition': (0x5B, ['X', 'Y']), 'MoveToTargetPosition': (0x5C, []),
    'RepeatBegin': (0x5D, ['Repetitions']), 'RepeatEnd': (0x5E, []), 'DecayFlash': (0x5F, ['Counter']),
    'FlashSpinAppear': (0x60, ['Counter']), 'FlashSpinDisappear': (0x61, ['Counter']),
    'PlaySound': (0x62, ['Sound']),
}
# Parameters the archive writes in levels (liblandstalker's COORDINATE): the byte is 16 times the
# value (MoveUp/DownAbsolute and MoveToZPosImmediate's Z, compared with or stored in the Z word)
COORDINATES = {'Z'}
# Parameters written as a big-endian word of 16 times the value (liblandstalker's LONG_COORDINATE:
# SetTargetPosition's X and Y, a centre in sixteenths, EB_SetTargetPosition :866-875)
LONG_COORDINATES = {('SetTargetPosition', 'X'), ('SetTargetPosition', 'Y')}


def encode_script(commands, where):
    """A script (a list of commands as the archive writes them) as its bytes"""
    parsed = []
    for n, item in enumerate(commands or [], 1):
        at = '%s: command %d' % (where, n)
        if isinstance(item, str):
            name, params = item, {}
        elif isinstance(item, dict) and len(item) == 1:
            (name, params), = item.items()
            params = params or {}
        else:
            raise ValueError(at + ': a command is a name or a one-key map')
        if name not in COMMANDS:
            raise ValueError(at + ': unknown command ' + str(name))
        byte, names = COMMANDS[name]
        if sorted(params) != sorted(names):
            raise ValueError(at + ': %s takes %s' % (name, names))
        parsed.append((byte, [params[k] for k in names], [(name, k) in LONG_COORDINATES for k in names], names))
    starts, size = [], 0
    for byte, values, longs, names in parsed:
        starts.append(size)
        size += 1 + len(values) + sum(longs)
    out = []
    for n, (byte, values, longs, names) in enumerate(parsed):
        out.append(byte)
        for name, value, long in zip(names, values, longs):
            if long:
                value = round(value * 16)
                if not 0 <= value <= 0xFFFF:
                    raise ValueError('%s: command %d: %s %d is not a word' % (where, n + 1, name, value))
                out.extend([value >> 8, value & 0xFF])
                continue
            if name == 'Command':
                if not 1 <= value <= len(parsed):
                    raise ValueError('%s: command %d: no command %d' % (where, n + 1, value))
                value = (starts[value - 1] - starts[n]) & 0xFF
            elif name in COORDINATES:
                value = round(value * 16)
            if not 0 <= value <= 0xFF:
                raise ValueError('%s: command %d: %s %d is not a byte' % (where, n + 1, name, value))
            out.append(value)
    return out


def rom_tables(disasm, release):
    """The release's SpriteBehaviourOffsets ++ SpriteBehaviourTable, their address, its EnemyTable and its
    EnemyStats (6-byte records to the $FF that ends them)"""
    stem = os.path.join(disasm, 'landstalker_' + release.lower())
    labels = {}
    with open(stem + '.lst', errors='replace') as listing:
        for line in listing:
            match = re.match(r'([0-9A-F]{8}) .*?\b(SpriteBehaviourOffsets|SpriteBehaviourTable|EnemyTable|EnemyStats):', line)
            if match and match.group(2) not in labels:
                labels[match.group(2)] = int(match.group(1), 16)
    rom = open(stem + '.bin', 'rb').read()
    offsets_at, table_at = labels['SpriteBehaviourOffsets'], labels['SpriteBehaviourTable']
    if table_at != offsets_at + 0x400:
        raise ValueError(stem + '.lst: SpriteBehaviourTable does not follow SpriteBehaviourOffsets')
    offsets = list(rom[offsets_at:table_at])
    table = list(rom[table_at:table_at + sum(offsets)])
    enemies, at = [], labels['EnemyTable']
    while (rom[at] << 8 | rom[at + 1]) != 0xFFFF:
        enemies.append(rom[at] << 8 | rom[at + 1])
        at += 2
    stats, at = [], labels['EnemyStats']
    while rom[at] != 0xFF:
        stats.extend(rom[at:at + 6])
        at += 6
    return offsets_at, offsets, table, enemies, stats


def replace_scripts(offsets, table, scripts, where):
    """The tables with each of scripts ({index: commands}) in place of the release's"""
    offsets, table = list(offsets), list(table)
    for index, commands in sorted((scripts or {}).items()):
        code = encode_script(commands, '%s: script %d' % (where, index))
        if not 0 <= index < len(offsets) or len(code) > 0xFF:
            raise ValueError('%s: script %d is out of the table or too long' % (where, index))
        at = sum(offsets[:index])
        table[at:at + offsets[index]] = code
        offsets[index] = len(code)
    return offsets, table


def main(argv):
    if len(argv) < 6:
        sys.stderr.write('usage: snapshot.py ARCHIVE.zip DISASM_DIR RELEASE OUT_DIR ROOM|SCENARIO.yaml...\n')
        return 2
    archive = zipfile.ZipFile(argv[1])
    disasm, release, out_dir, rooms = argv[2], argv[3], argv[4], argv[5:]
    read = lambda path: archive.read(path).decode()
    types = {}
    for entry in yaml.safe_load(read('entities/entities.yaml'))['entities']:
        (_, value), = entry.items()
        types[value['entity_id']] = value
    rules = yaml.safe_load(read('entities/spawn_rules.yaml'))
    sprite_id = lambda name: int(name.replace('SpriteGfx', ''))
    sheets = {}

    def sheet(sid):
        if sid not in sheets:
            data = yaml.safe_load(read('graphics/sprites/SpriteGfx%03d/sheet.yaml' % sid))
            (_, value), = [(k, v) for k, v in data.items() if k.startswith('SpriteGfx')]
            hitbox, af = value['hitbox'], value['animation_flags']
            flags = ((1 if af['idle_frame_count'] == 1 else 0) | (2 if af['dedicated_idle_frames'] else 0) |
                     (4 if af['dedicated_jump_frames'] else 0) | (8 if af['walk_frame_count'] == 2 else 0) |
                     (16 if af['no_rotate'] else 0) | (32 if af['dedicated_damage_frames'] else 0) |
                     (64 if af['full_animations'] else 0))
            sheets[sid] = (round(hitbox['base'] * 8), round(hitbox['height'] * 16), flags)
        return sheets[sid]

    base, rom_offsets, rom_table, enemies, enemy_stats = rom_tables(disasm, release)

    speeds = rules['speeds']
    chest = sprite_id(rules['chest']['sprite'])
    item = sprite_id(rules['item']['sprite'])
    first_item = rules['first_item_type']
    drop_chances = rules['item_drop_chances']
    os.makedirs(out_dir, exist_ok=True)
    for name in rooms:
        patches = {}
        out_name = name
        offsets, table = rom_offsets, rom_table
        if name.endswith('.yaml'):
            with open(name) as file:
                scenario = yaml.safe_load(file)
            if scenario.get('model', True) is False or 'model_snapshot' in scenario or \
                    release not in scenario['releases']:
                continue
            offsets, table = replace_scripts(offsets, table, scenario.get('scripts'), name)
            room_name = 'Room%03d' % scenario['room']
            room, patches = scenario_room(scenario, yaml.safe_load(read('rooms/%s.yaml' % room_name))[room_name])
            out_name = scenario['id']
        else:
            room = yaml.safe_load(read('rooms/%s.yaml' % name))[name]
        cells = list(csv.reader(io.StringIO(read('rooms/maps/%s/heightmap.csv' % room['map']))))
        out = ['R %d %d %d %d' % (room['room_z_begin'] * 16, room['room_z_end'] * 16,
                                  0 if room['fall_destination'] == 'none' else 1,
                                  0 if room['climb_destination'] == 'none' else 1)]
        for hy, row in enumerate(cells[1:]):
            for hx, cell in enumerate(row):
                if not cell:
                    continue
                word = patches.get((hx + 12, hy + 12), int(cell, 16))
                out.append('H %d %d %d %d' % (hx + 12, hy + 12, word >> 8, word & 0xFF))
        # The tables (P: their address; B: their bytes, 32 a line) and EnemyTable's sprite ids (E)
        out.append('P %d' % base)
        blob = offsets + table
        for at in range(0, len(blob), 32):
            out.append('B ' + bytes(blob[at:at + 32]).hex())
        out.append('E ' + ' '.join('%d' % enemy for enemy in enemies))
        # EnemyStats' records (T), without the $FF that ends them
        out.append('T ' + bytes(enemy_stats).hex())

        def behaviour(index):  # LoadSpriteBehaviour: (BehavCmd, BehavParam)
            at = sum(offsets[:index])
            return table[at], table[at + 1]

        stagger = 0
        chests = list(room.get('chests') or [])
        next_chest = 0
        for i, e in enumerate(room.get('entities') or []):
            f, t = e['flags'], e['type']
            graphic = item if t >= first_item else sprite_id(types[t]['sprite'])
            size, height, anim_flags = sheet(graphic)
            p = e['position']
            x16, y16, z = round(p['x'] * 16), round(p['y'] * 16), round(p['z'] * 16)
            liftable = not f['no_pickup']
            speed_index = e['speed']
            speed = speeds[speed_index]
            interact = ((0x80 if f['hostile'] else 0) | (0x20 if liftable else 0) | (0x10 if f['has_dialogue'] else 0) |
                        (0x04 if f['no_friction'] else 0))
            if f['no_rotate'] or (liftable and speed_index == 0):
                interact |= 1
            gold = 0
            behav = e['behaviour']
            if t >= first_item:
                gold = t - first_item
                if (behav & 0xFF) == 0:
                    behav = BHVS_SHOP_ITEM
            # SetSpriteRotationAnimFlags (_npcSprite) sees the room's flags: _chkChest overrides a
            # chest's InteractFlags only after it (loadroomsprites.asm:248, :258)
            pose_interact = interact
            if graphic == chest:
                interact = 0x01
                gold = chests[next_chest] if next_chest < len(chests) else 0
                next_chest += 1
            if size >= 12:
                x16 += 8
                y16 += 8
            fall = 0x80 if f['no_gravity'] else 0
            if speed == 0 and not interact & 0x20:
                fall |= 0x80  # _chkStatic (BehavParam still 0; a chest's InteractFlags are $01 by then)
            state = (1 if f['invisible'] else 0) | (0x10 if f['not_solid'] else 0)
            cmd, param = behaviour(behav)
            if behav == STAGGER_BEHAVIOUR:
                param = (param - stagger) & 0xFF
                stagger = (stagger + STAGGER_STEP) & STAGGER_MASK
            attack = drop = 0
            if interact & 0x80 and 'enemy_stats' in types.get(t, {}):
                stats = types[t]['enemy_stats']
                attack = (stats['attack'] & 0x7F) << 8
                drop = drop_chances[stats['item_drop_probability']]
                gold = stats['gold_drop']
            combat = 0x40 if graphic in (27, 28) else 0
            facing = FACING[e['orientation']]
            # the spawn pose (SetSpriteRotationAnimFlags), AnimationIndex in bytes
            anim = 0
            if ((facing + 0x40) & 0x80) and not (pose_interact & 1):
                anim = 4
            if anim_flags == 3:
                anim += 8
            frame = 0
            hflip = 0 if (anim_flags & 0x10) else (1 if facing & 0x40 else 0)
            # The mimic's and the mushroom's ambush pose (_initAmbush) leaves TileSource as :79 set it:
            # the palette alone, so no flip
            if graphic == 27:
                anim, frame, hflip = 0x18, 0, 0
            if graphic == 28:
                anim, frame, hflip = 0x18, 0xC, 0
            # An item's own frame of the item sprite, flipped by its facing (_setItemAnim)
            if t >= first_item:
                item_id = t - first_item
                anim, frame, hflip = (item_id & 0x38) >> 1, (item_id & 7) << 2, 1 if facing & 0x40 else 0
            out.append('S %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d' % (
                i + 1, x16 >> 4, y16 >> 4, x16 & 15, y16 & 15, facing | size, height, z, state, speed, graphic, interact,
                fall, cmd, param, attack, drop, gold, e['dialogue'] << 2, combat, t, anim_flags, anim, frame, hflip,
                behav))
        with open(os.path.join(out_dir, out_name + '.txt'), 'w') as file:
            file.write('\n'.join(out) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
