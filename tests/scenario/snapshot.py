#!/usr/bin/env python3
# snapshot.py: writes a room's snapshot for model_trace (ModelDriver.h): its sprites as
# InitialiseSprites leaves them (loadroomsprites.asm) and its heightmap, from the user's asset
# archive and the disassembly's behaviour tables. Derived from the asm, not from engine code (the
# reconcile's snap.py, with paths as arguments). The archive is the user's: snapshots are written
# where asked and belong outside the repository.
#
#   snapshot.py ARCHIVE.zip SPRITEDATA_DIR OUT_DIR ROOM [ROOM...]
#
# SPRITEDATA_DIR: the disassembly's assets_packed/spritedata (behaviouroffsets.bin, behaviourtable.bin).
# Writes OUT_DIR/<ROOM>.txt in the format ModelDriver.h's comment gives.
import csv
import io
import os
import sys
import zipfile

import yaml

FACING = {'NE': 0, 'SE': 0x40, 'SW': 0x80, 'NW': 0xC0}
BHVS_SHOP_ITEM = 2  # behaviours.inc


def main(argv):
    if len(argv) < 5:
        sys.stderr.write(__doc__ if __doc__ else 'usage: snapshot.py ARCHIVE.zip SPRITEDATA_DIR OUT_DIR ROOM...\n')
        return 2
    archive = zipfile.ZipFile(argv[1])
    spritedata, out_dir, rooms = argv[2], argv[3], argv[4:]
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

    offsets = open(os.path.join(spritedata, 'behaviouroffsets.bin'), 'rb').read()
    table = open(os.path.join(spritedata, 'behaviourtable.bin'), 'rb').read()

    def behaviour(index):  # LoadSpriteBehaviour: (BehavCmd, BehavParam)
        at = sum(offsets[:index])
        return table[at], table[at + 1]

    speeds = rules['speeds']
    chest = sprite_id(rules['chest']['sprite'])
    item = sprite_id(rules['item']['sprite'])
    first_item = rules['first_item_type']
    drop_chances = rules['item_drop_chances']
    os.makedirs(out_dir, exist_ok=True)
    for name in rooms:
        room = yaml.safe_load(read('rooms/%s.yaml' % name))[name]
        cells = list(csv.reader(io.StringIO(read('rooms/maps/%s/heightmap.csv' % room['map']))))
        out = ['R %d %d %d %d' % (room['room_z_begin'] * 16, room['room_z_end'] * 16,
                                  0 if room['fall_destination'] == 'none' else 1,
                                  0 if room['climb_destination'] == 'none' else 1)]
        for hy, row in enumerate(cells[1:]):
            for hx, cell in enumerate(row):
                word = int(cell, 16)
                out.append('H %d %d %d %d' % (hx + 12, hy + 12, word >> 8, word & 0xFF))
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
            if graphic == chest:
                interact = 0x01
                gold = chests[next_chest] if next_chest < len(chests) else 0
                next_chest += 1
            if size >= 12:
                x16 += 8
                y16 += 8
            fall = 0x80 if f['no_gravity'] else 0
            if speed == 0 and not liftable:
                fall |= 0x80  # _chkStatic (BehavParam still 0)
            state = (1 if f['invisible'] else 0) | (0x10 if f['not_solid'] else 0)
            cmd, param = behaviour(behav)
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
            if ((facing + 0x40) & 0x80) and not (interact & 1):
                anim = 4
            if anim_flags == 3:
                anim += 8
            frame = 0
            hflip = 0 if (anim_flags & 0x10) else (1 if facing & 0x40 else 0)
            if graphic == 27:
                anim, frame = 0x18, 0
            if graphic == 28:
                anim, frame = 0x18, 0xC
            if t >= first_item:
                anim = frame = hflip = 0
            out.append('S %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d' % (
                i + 1, x16 >> 4, y16 >> 4, x16 & 15, y16 & 15, facing | size, height, z, state, speed, graphic, interact,
                fall, cmd, param, attack, drop, gold, e['dialogue'] << 2, combat, t, anim_flags, anim, frame, hflip))
        with open(os.path.join(out_dir, name + '.txt'), 'w') as file:
            file.write('\n'.join(out) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
