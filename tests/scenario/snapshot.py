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

# libyaml's parser under safe_load's resolver and constructors: the same data
_Loader = getattr(yaml, 'CSafeLoader', yaml.SafeLoader)


def _load(text):
    return yaml.load(text, Loader=_Loader)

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
BHVS_ITEM = 2  # behaviours.inc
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
    'SetFlag': (0x41, ['Flag']), 'WaitForFlagSet': (0x42, ['Flag']), 'ClearFlag': (0x43, ['Flag']),
    'WaitForFlagClear': (0x46, ['Flag']), 'ActivateSwitch': (0x49, []), 'ResetSwitch': (0x4A, []),
    'TriggerTileSwap': (0x57, ['Trigger']), 'WaitForCondition': (0x36, ['Condition']),
    'PlaybackInput': (0x34, ['InputScript']), 'ResetPlayback': (0x35, []), 'LockPlayerInput': (0x37, []),
    'RotatePlayer': (0x50, ['Direction']),
    'StartHiCutscene': (0x64, ['Cutscene']),
    # (CB10) the projectiles'
    'ProjectileMove': (0x63, ['Ticks']), 'ProjectileDiagRight': (0x65, ['Ticks']), 'ProjectileDiagLeft': (0x66, ['Ticks']),
    'ProjectileLevel': (0x67, []),
    # (CB12A) the bosses' (EB_RunSpecialAI: the entity's routine of the AI bank, its B routine, each tick)
    'RunSpecialAI': (0x2B, []),
}
# Parameters the archive writes in levels (liblandstalker's COORDINATE): the byte is 16 times the
# value (MoveUp/DownAbsolute and MoveToZPosImmediate's Z, compared with or stored in the Z word)
COORDINATES = {'Z'}
# Parameters written as a big-endian word of 16 times the value (liblandstalker's LONG_COORDINATE:
# SetTargetPosition's X and Y, a centre in sixteenths, EB_SetTargetPosition :866-875)
LONG_COORDINATES = {('SetTargetPosition', 'X'), ('SetTargetPosition', 'Y')}
# A flag (liblandstalker's FLAG): its byte, then its bit (LoadFlagCmdArgs, spritebehaviours.asm:1764-1770)
FLAGS = {'Flag'}
# A tile swap's trigger (liblandstalker's TILE_SWAP): the byte is the trigger + 1 (EB_TriggerTileSwap's
# lsl.b #3 less LoadTileSwap's 8, mapflagchanges.asm)
TILE_SWAPS = {'Trigger'}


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
        parsed.append((byte, [params[k] for k in names], [(name, k) in LONG_COORDINATES or k in FLAGS for k in names],
                       names))
    starts, size = [], 0
    for byte, values, longs, names in parsed:
        starts.append(size)
        size += 1 + len(values) + sum(longs)
    out = []
    for n, (byte, values, longs, names) in enumerate(parsed):
        out.append(byte)
        for name, value, long in zip(names, values, longs):
            if name in FLAGS:
                if not 0 <= value <= 0x7FF:
                    raise ValueError('%s: command %d: flag %d is not a byte and a bit' % (where, n + 1, value))
                out.extend([value >> 3, value & 7])
                continue
            if name in TILE_SWAPS:
                if not 0 <= value <= 31:
                    raise ValueError('%s: command %d: trigger %d is not 0-31' % (where, n + 1, value))
                out.append(value + 1)
                continue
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
            elif byte == 0x64 and name == 'Cutscene':
                # liblandstalker's HIGH_CUTSCENE: the cutscene's index, $100 + the byte
                value -= 0x100
            if not 0 <= value <= 0xFF:
                raise ValueError('%s: command %d: %s %d is not a byte' % (where, n + 1, name, value))
            out.append(value)
    return out


def btst_flag(code, at, where):
    """TestFlag's btst #bit,(g_Flags+byte).l at code[at]: (the g_Flags byte, the bit)"""
    if code[at:at + 2] != b'\x08\x39' or code[at + 4:at + 6] != b'\x00\xff':
        raise ValueError(where + ': no btst #n,(g_Flags+n).l at +%d' % at)
    return (code[at + 6] << 8 | code[at + 7]) - 0x1000, code[at + 3]


def rom_tables(disasm, release):
    """The release's SpriteBehaviourOffsets ++ SpriteBehaviourTable, their address, its EnemyTable, its
    EnemyStats (6-byte records to the $FF that ends them), InputPlayback (playbackinput.asm: the whole
    table), RoomMusicLUT (mapload.asm:307, one track a music index, to the listing's next line with
    no data), the code operands of the room music and the warp pad (music_code), and the tables
    the room changes read (room_tables: RoomTransitionLookup, RoomFallDestination,
    RoomClimbDestination, RoomExits, each to the entry whose first word is negative), and the spawn
    poses the code gives some graphics (spawn_poses: spawn_poses_code's)"""
    stem = os.path.join(disasm, 'landstalker_' + release.lower())
    labels, ends, open_label = {}, {}, None
    with open(stem + '.lst', errors='replace') as listing:
        for line in listing:
            # A table's end: the first line after its label's with no data bytes of its own
            if open_label and re.match(r'[0-9A-F]{8} ', line) and not re.match(r'[0-9A-F]{8} [0-9A-F]{2}', line) and \
                    int(line[:8], 16) > labels[open_label]:
                ends[open_label] = int(line[:8], 16)
                open_label = None
            match = re.match(r'([0-9A-F]{8}) .*?\b(SpriteBehaviourOffsets|SpriteBehaviourTable|EnemyTable|EnemyStats|'
                             r'InputPlayback|RoomMusicLUT|TileSwaps|RoomGfxSwapFlags|LockedDoorGfxSwapFlags|'
                             r'TreeWarpGfxSwapFlags|CheckTreeWarpFlags|LoadRoomMusic|HandleFloorWarpPad|_warpGo|'
                             r'_padWarp|RoomTransitionLookup|RoomFallDestination|RoomClimbDestination|RoomExits|'
                             r'InitialiseSprites|_clrActions|SetSpriteRotationAnimFlags|_chkMimic|_initAmbush|'
                             r'_chkMushroom|RoomChestOffsets):',
                             line)
            if not match or match.group(2) in labels:
                continue
            # _warpGo and _padWarp are local labels: HandleFloorWarpPad's (floortypes.asm:230, :255);
            # likewise _clrActions, InitialiseSprites' (loadroomsprites.asm:411), and _chkMimic,
            # _initAmbush and _chkMushroom, SetSpriteRotationAnimFlags' (:298, :303, :309)
            parents = {'_warpGo': 'HandleFloorWarpPad', '_padWarp': 'HandleFloorWarpPad', '_clrActions': 'InitialiseSprites',
                       '_chkMimic': 'SetSpriteRotationAnimFlags', '_initAmbush': 'SetSpriteRotationAnimFlags',
                       '_chkMushroom': 'SetSpriteRotationAnimFlags'}
            if match.group(2) in parents and parents[match.group(2)] not in labels:
                continue
            labels[match.group(2)] = int(match.group(1), 16)
            if match.group(2) in ('InputPlayback', 'RoomMusicLUT'):
                open_label = match.group(2)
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
    playback = rom[labels['InputPlayback']:ends['InputPlayback']]
    music = rom[labels['RoomMusicLUT']:ends['RoomMusicLUT']]
    # LoadRoomMusic (mapload.asm:302-322): TestFlag FLAG_INTRO_IN_PROGRESS (:303), then the two swaps'
    # cmpi.b #track,d0 (:308, :315), TestFlag (:310, :317) and move.b #plays,d0 (:312, :319); _warpGo's
    # cmpi.w #ROOM_NOLE_WARP,(g_CurrentRoom).l and _padWarp's cmpi.b #SND_MusicTreeWarp,(g_BGM).l
    # (floortypes.asm:231, :256)
    where = stem + ': LoadRoomMusic'
    at = labels['LoadRoomMusic']
    code = rom[at:at + 0x44]
    if code[0x16:0x18] != b'\x0c\x00' or code[0x26:0x28] != b'\x10\x3c' or code[0x2A:0x2C] != b'\x0c\x00' or \
            code[0x3A:0x3C] != b'\x10\x3c':
        raise ValueError(where + ' is not btst, ..., cmpi.b, btst, move.b, cmpi.b, btst, move.b')
    music_code = [*btst_flag(code, 0, where), code[0x19], *btst_flag(code, 0x1C, where), code[0x29], code[0x2D],
                  *btst_flag(code, 0x30, where), code[0x3D]]
    warp_go, pad_warp = rom[labels['_warpGo']:labels['_warpGo'] + 8], rom[labels['_padWarp']:labels['_padWarp'] + 8]
    if warp_go[0:2] != b'\x0c\x79' or pad_warp[0:2] != b'\x0c\x39':
        raise ValueError(stem + ': _warpGo or _padWarp is not cmpi.w or cmpi.b')
    music_code += [warp_go[2] << 8 | warp_go[3], pad_warp[3]]
    # TileSwaps' 16-byte entries to the one whose room word ($C) is negative (LoadTileSwap,
    # mapflagchanges.asm), and the room-load tables' 4-byte entries to the one whose room word is
    # (CheckForGraphicSwapFlags, CheckTreeWarpFlags)
    swaps, at = [], labels['TileSwaps']
    while not rom[at + 0xC] & 0x80:
        swaps.append(rom[at:at + 16])
        at += 16
    swap_flags = []
    for label in ('RoomGfxSwapFlags', 'LockedDoorGfxSwapFlags', 'TreeWarpGfxSwapFlags'):
        entries, at = [], labels[label]
        while not rom[at] & 0x80:
            entries.append(rom[at:at + 4])
            at += 4
        swap_flags.append(entries)
    # CheckTreeWarpFlags' TestFlag (lea TreeWarpGfxSwapFlags(pc),a0 first): btst #bit,(g_Flags+byte).l
    at = labels['CheckTreeWarpFlags']
    code = rom[at:at + 12]
    if code[0:2] != b'\x41\xfa' or code[4:6] != b'\x08\x39':
        raise ValueError(stem + ': CheckTreeWarpFlags does not start with lea, btst #n,(abs).l')
    gate = ((code[8] << 24 | code[9] << 16 | code[10] << 8 | code[11]) - 0xFF1000, code[6] << 8 | code[7])
    # The room changes' tables (roomwarps.asm): CheckForRoomTransition and GetOriginalRoomNum's
    # 6-byte entries, FindRoomDest's 4-byte ones, LoadWarps' 8-byte ones, each to the entry whose
    # first word is negative (:293 and :324's bmi read the room words; :269; :36)
    room_tables = []
    for label, size in (('RoomTransitionLookup', 6), ('RoomFallDestination', 4), ('RoomClimbDestination', 4),
                        ('RoomExits', 8)):
        start = at = labels[label]
        while not rom[at] & 0x80:
            at += size
        room_tables.append(rom[start:at])
    # RoomChestOffsets (chestlookup.asm): a byte a room, LookupChestContents' first ChestIndex for it
    chest_offsets = rom[labels['RoomChestOffsets']:labels['RoomChestOffsets'] + 0x400]
    return offsets_at, offsets, table, enemies, stats, bytes(playback), music, swaps, swap_flags, gate, music_code, \
        room_tables, spawn_poses_code(rom, labels, stem), chest_offsets


def spawn_looks(disasm, release, types):
    """(CB10) What InitSpawnedSprite (spritebehaviours.asm:2535-2562) gives a spawned sprite of each
    type: {type: (graphic, size, height, anim_flags)}, from the release's own tables (the listing's
    labels): LookupSpriteGfxIndex's SpriteGfxIdxLookup ({graphic, type} pairs), GetSpriteDims'
    SpriteDimensionsLookup ({graphic, size, height}, $FF-ended; 8 and $10 otherwise) and
    LookupSpriteAnimFlags' SpriteAnimFlags ({graphic, flags}, a negative flags byte ends it; $01
    otherwise: AnimCtrl is 1)"""
    stem = os.path.join(disasm, 'landstalker_' + release.lower())
    labels = {}
    with open(stem + '.lst', errors='replace') as listing:
        for line in listing:
            match = re.match(r'([0-9A-F]{8}) +(SpriteGfxIdxLookup|SpriteDimensionsLookup|SpriteAnimFlags):', line)
            if match:
                labels[match.group(2)] = int(match.group(1), 16)
    rom = open(stem + '.bin', 'rb').read()
    looks = {}
    for t in types:
        at = labels['SpriteGfxIdxLookup']
        while rom[at + 1] != t:
            at += 2
        graphic = rom[at]
        size, height, at = 8, 0x10, labels['SpriteDimensionsLookup']
        while rom[at] != 0xFF:
            if rom[at] == graphic:
                size, height = rom[at + 1], rom[at + 2]
                break
            at += 3
        flags, at = 1, labels['SpriteAnimFlags']
        while rom[at + 1] < 0x80:
            if rom[at] == graphic:
                flags = rom[at + 1]
                break
            at += 2
        looks[t] = (graphic, size, height, flags)
    return looks


def spawn_poses_code(rom, labels, stem):
    """The spawn poses the code gives graphics of its own, as each ROM has them: {graphic: (AnimationIndex,
    AnimationFrame, CombatFlags or None to leave it, AIState or None)} for the mimic's and the mushroom's ambush pose
    (SetSpriteRotationAnimFlags, loadroomsprites.asm:298-313: cmpi.b #SpriteB_Mimic,SpriteGraphic(a1);
    clr.w AnimationFrame(a1); _initAmbush: move.w #anim,AnimationIndex(a1), move.b #$10,AIState(a1),
    move.b #combat,CombatFlags(a1); _chkMushroom: cmpi.b #SpriteB_Mushroom,SpriteGraphic(a1); move.w
    #frame,AnimationFrame(a1)), and the ghost's animation (InitialiseSprites' _clrActions, :411-417: after
    clr.w, clr.w, move.b, cmpi.b #SpriteB_Ghost,SpriteGraphic(a1); bne.s; move.w #anim,AnimationIndex(a1);
    its frame and combat flags left as they were: None). The ambush's AIState ($10, :305) is kept:
    _chkEnemyType clears AIState but for the chest, the mimic and the mushroom (:443-450)"""
    def code(label, size, shape):
        at = labels[label]
        found = rom[at:at + size]
        for offset, expected in shape:
            if found[offset:offset + len(expected)] != expected:
                raise ValueError('%s: %s is not the code the snapshot knows' % (stem, label))
        return found
    graphic_test = b'\x0c\x29\x00'   # cmpi.b #imm,d16(a1)
    sprite_graphic = b'\x00\x0b'     # SpriteGraphic
    mimic = code('_chkMimic', 12, [(0, graphic_test), (4, sprite_graphic), (8, b'\x42\x69\x00\x26')])
    ambush = code('_initAmbush', 18, [(0, b'\x33\x7c'), (4, b'\x00\x24'), (6, b'\x13\x7c\x00'), (10, b'\x00\x37'),
                                      (12, b'\x13\x7c\x00'), (16, b'\x00\x38')])
    mushroom = code('_chkMushroom', 14, [(0, graphic_test), (4, sprite_graphic), (8, b'\x33\x7c'), (12, b'\x00\x26')])
    ghost = code('_clrActions', 28, [(0, b'\x42\x69'), (4, b'\x42\x69'), (8, b'\x13\x7c\x00\xff'), (14, graphic_test),
                                      (18, sprite_graphic), (22, b'\x33\x7c'), (26, b'\x00\x24')])
    word = lambda data, at: data[at] << 8 | data[at + 1]
    anim, ai_state, combat = word(ambush, 2), ambush[9], ambush[15]
    return {mimic[3]: (anim, 0, combat, ai_state), mushroom[3]: (anim, word(mushroom, 10), combat, ai_state),
            ghost[17]: (word(ghost, 24), None, None, None)}


def original_room(room, read):
    """The room GetOriginalRoomNum maps this one to (roomwarps.asm:316-337: the last
    RoomTransitionLookup entry naming it as the variant, whatever its flag), as the archive writes
    those entries (flags.room_transitions with on_flag_set false, its destination the original):
    the room's own YAML if it is no variant"""
    original = None
    for entry in ((room.get('flags') or {}).get('room_transitions') or []):
        if entry['on_flag_set'] is False:
            original = entry['destination']
    if original is None:
        return room
    return _load(read('rooms/%s.yaml' % original))[original]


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
    for entry in _load(read('entities/entities.yaml'))['entities']:
        (_, value), = entry.items()
        types[value['entity_id']] = value
    rules = _load(read('entities/spawn_rules.yaml'))
    sprite_id = lambda name: int(name.replace('SpriteGfx', ''))
    sheets = {}

    def sheet(sid):
        if sid not in sheets:
            data = _load(read('graphics/sprites/SpriteGfx%03d/sheet.yaml' % sid))
            (_, value), = [(k, v) for k, v in data.items() if k.startswith('SpriteGfx')]
            hitbox, af = value['hitbox'], value['animation_flags']
            flags = ((1 if af['idle_frame_count'] == 1 else 0) | (2 if af['dedicated_idle_frames'] else 0) |
                     (4 if af['dedicated_jump_frames'] else 0) | (8 if af['walk_frame_count'] == 2 else 0) |
                     (16 if af['no_rotate'] else 0) | (32 if af['dedicated_damage_frames'] else 0) |
                     (64 if af['full_animations'] else 0))
            sheets[sid] = (round(hitbox['base'] * 8), round(hitbox['height'] * 16), flags)
        return sheets[sid]

    def compressed_graphics():
        # The graphics whose frames the game keeps compressed (_roomLoadSprite gives their sprites
        # IF_NO_ROTATE as the room loads: ModelDriver.h). Every one is all so, in every release
        found = []
        for path in archive.namelist():
            name = re.fullmatch(r'graphics/sprites/SpriteGfx(\d+)/sheet\.yaml', path)
            if name:
                (value,) = [v for k, v in _load(read(path)).items() if k.startswith('SpriteGfx')]
                if value['compressed_frames']:
                    if value['compressed_frames'] != list(range(value['frame_count'])):
                        raise ValueError(path + ': some frames compressed, some not')
                    found.append(int(name[1]))
        return sorted(found)

    base, rom_offsets, rom_table, enemies, enemy_stats, playback, music, swaps, swap_flags, gate, music_code, \
        room_tables, spawn_poses, chest_offsets = rom_tables(disasm, release)

    # (CB12B) and the types the bosses' AI spawns itself (Ifrit's and Gola's _spawnFireball: their
    # bodies' spawn.type, entities/enemy_ai/<routine>.yaml), InitSpawnedSprite's too
    spawn_types = list(_load(read('entities/combat.yaml'))['spawn']['projectile_types'])
    for routine in ('Ifrit', 'Gola'):
        try:
            params = _load(read('entities/enemy_ai/' + routine + '.yaml'))
        except KeyError:
            continue
        spawn = params.get('spawn') if isinstance(params, dict) else None
        if isinstance(spawn, dict) and isinstance(spawn.get('type'), int) and spawn['type'] not in spawn_types:
            spawn_types.append(spawn['type'])
    projectile_looks = spawn_looks(disasm, release, spawn_types)
    speeds = rules['speeds']
    chest = sprite_id(rules['chest']['sprite'])
    chest_actions = _load(read('entities/player_actions.yaml'))['chest']
    item = sprite_id(rules['item']['sprite'])
    first_item = rules['first_item_type']
    drop_chances = rules['item_drop_chances']
    compressed = compressed_graphics()
    os.makedirs(out_dir, exist_ok=True)
    for name in rooms:
        patches = {}
        out_name = name
        offsets, table = rom_offsets, rom_table
        if name.endswith('.yaml'):
            with open(name) as file:
                scenario = _load(file)
            if scenario.get('model', True) is False or 'model_snapshot' in scenario or \
                    release not in scenario['releases']:
                continue
            offsets, table = replace_scripts(offsets, table, scenario.get('scripts'), name)
            room_name = 'Room%03d' % scenario['room']
            room, patches = scenario_room(scenario, _load(read('rooms/%s.yaml' % room_name))[room_name])
            out_name = scenario['id']
        else:
            room = _load(read('rooms/%s.yaml' % name))[name]
            scenario = {}
        cells = list(csv.reader(io.StringIO(read('rooms/maps/%s/heightmap.csv' % room['map']))))
        # Where its pits and ladders lead are its original room's: LoadFallClimbDests looks them up
        # with FindRoomDest, which keys on GetOriginalRoomNum(g_CurrentRoom) (roomwarps.asm:249-279,
        # :316-337), so a variant's own are never read
        dests = original_room(room, read)
        out = ['R %d %d %d %d' % (room['room_z_begin'] * 16, room['room_z_end'] * 16,
                                  0 if dests['fall_destination'] == 'none' else 1,
                                  0 if dests['climb_destination'] == 'none' else 1)]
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
        # (CB10) The projectiles' looks (J: type, graphic, size, height, AnimFlags), for the model's
        # InitSpawnedSprite: the types SpawnSmallProjectile makes (combat.yaml's spawn.projectile_types)
        for t, look in sorted(projectile_looks.items()):
            out.append('J %d %d %d %d %d' % ((t,) + look))
        # The graphics with compressed frames (N)
        out.append('N ' + ' '.join('%d' % graphic for graphic in compressed))
        # EnemyStats' records (T), without the $FF that ends them
        out.append('T ' + bytes(enemy_stats).hex())
        # InputPlayback (I), the room's DoorTable entries (D), its index and the track its music index
        # plays (M), and the code's operands that choose g_BGM and the warp pad's effect (G)
        out.append('I ' + playback.hex())
        for door in room.get('doors') or []:
            # The archive's in heightmap cells, as the heightmap's (H): DoorTable's are map space
            # and its size, liblandstalker's Door::Size: ((byte 1 & $40) >> 4) | (byte 2 >> 6), the
            # DoorSizes pair _doorFound indexes (doors.asm:103-107)
            out.append('D %d %d %d' % (door['x'] + 12, door['y'] + 12, door['size']))
        if not 0 <= room['bgm'] < len(music):
            raise ValueError('%s: bgm %d is past RoomMusicLUT' % (name, room['bgm']))
        out.append('M %d %d' % (room['index'], music[room['bgm']]))
        out.append('G ' + ' '.join('%d' % value for value in music_code))
        # The map's layers (L), map space: the heightmap's first row is the layers' left and top
        left, top = int(cells[0][0], 16), int(cells[0][1], 16)
        layers = [list(csv.reader(io.StringIO(read('rooms/maps/%s/%s.csv' % (room['map'], layer)))))
                  for layer in ('foreground', 'background')]
        for ly, (fg_row, bg_row) in enumerate(zip(*layers)):
            for lx, (fg, bg) in enumerate(zip(fg_row, bg_row)):
                if int(fg, 16) or int(bg, 16):
                    out.append('L %d %d %d %d' % (left + lx, top + ly, int(fg, 16), int(bg, 16)))
        # The ROM's TileSwaps (W), the room-load tables (Q) and CheckTreeWarpFlags' gate flag (K)
        for entry in swaps:
            out.append('W ' + bytes(entry).hex())
        for kind, entries in enumerate(swap_flags):
            for entry in entries:
                out.append('Q %d %s' % (kind, bytes(entry).hex()))
        out.append('K %d %d' % gate)
        # The room changes' ROM tables (U: which, then up to 32 bytes a line): 0 RoomTransitionLookup,
        # 1 RoomFallDestination, 2 RoomClimbDestination, 3 RoomExits
        for which, blob in enumerate(room_tables):
            for at in range(0, len(blob), 32):
                out.append('U %d %s' % (which, blob[at:at + 32].hex()))

        def behaviour(index):  # LoadSpriteBehaviour: (BehavCmd, BehavParam)
            at = sum(offsets[:index])
            return table[at], table[at + 1]

        stagger = 0
        chests = list(room.get('chests') or [])
        next_chest = 0
        # The chests opened in the new game (the scenario's chests: none, a list or all), as
        # _chkChest reads them (CheckIfChestOpened); the refill room's are closed again (its bclr)
        opened = scenario.get('chests') or []
        opened = (lambda index: True) if opened == 'all' else (lambda index, opened=set(opened): index in opened)
        refill = room['index'] == chest_actions['refill_room']
        chest_base = chest_offsets[dests['index']]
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
                    behav = BHVS_ITEM
            # SetSpriteRotationAnimFlags (_npcSprite) sees the room's flags: _chkChest overrides a
            # chest's InteractFlags only after it (loadroomsprites.asm:248, :258)
            pose_interact = interact
            chest_index = 0
            chest_opened = False
            if graphic == chest:
                interact = 0x01
                gold = chests[next_chest] if next_chest < len(chests) else 0
                # LookupChestContents: ChestIndex (AIState) RoomChestOffsets' byte for the original
                # room plus g_chestCount, as a byte
                chest_index = (chest_base + next_chest) & 0xFF
                next_chest += 1
                chest_opened = opened(chest_index) and not refill
            elif spawn_poses.get(graphic) and spawn_poses[graphic][3] is not None:
                # The ambush's AIState (_initAmbush, :305), which _chkEnemyType keeps: the record's
                # ChestIndex value is AIState's
                chest_index = spawn_poses[graphic][3]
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
            # CombatFlags: cleared (_clrCombat, loadroomsprites.asm:453) but for the ambush poses'
            # (spawn_poses_code); then a hostile one's stats (GetEnemyStats, :468-508), CF_INVINCIBLE
            # (bit 0) with health $FF (:478-480), which the room actions' tree-warp clearing reads
            pose = spawn_poses.get(graphic)
            combat = pose[2] if pose and pose[2] is not None else 0
            attack = drop = 0
            if interact & 0x80 and 'enemy_stats' in types.get(t, {}):
                stats = types[t]['enemy_stats']
                attack = (stats['attack'] & 0x7F) << 8
                drop = drop_chances[stats['item_drop_probability']]
                gold = stats['gold_drop']
                if stats['health'] == 0xFF:
                    combat |= 1
            facing = FACING[e['orientation']]
            # the spawn pose (SetSpriteRotationAnimFlags), AnimationIndex in bytes
            anim = 0
            if ((facing + 0x40) & 0x80) and not (pose_interact & 1):
                anim = 4
            if anim_flags == 3:
                anim += 8
            frame = 0
            hflip = 0 if (anim_flags & 0x10) else (1 if facing & 0x40 else 0)
            # The code's own poses (spawn_poses_code). The mimic's and the mushroom's ambush pose
            # (_initAmbush) leaves TileSource as :79 set it: the palette alone, so no flip. The ghost's
            # (_clrActions) comes after its rotation pose (:248), whose frame and flip it keeps.
            if pose:
                anim = pose[0]
                if pose[1] is not None:
                    frame, hflip = pose[1], 0
            # An item's own frame of the item sprite, flipped by its facing (_setItemAnim)
            if t >= first_item:
                item_id = t - first_item
                anim, frame, hflip = (item_id & 0x38) >> 1, (item_id & 7) << 2, 1 if facing & 0x40 else 0
            # An opened chest (_initChest, loadroomsprites.asm:266-273): contents $FF, the opened
            # frame, its size or'd in and its height
            if chest_opened:
                gold = chest_actions['opened']
                frame = rules['chest']['opened_frame'] << 2
                size |= rules['chest']['opened_size']
                height = rules['chest']['opened_height']
            out.append('S %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %d' % (
                i + 1, x16 >> 4, y16 >> 4, x16 & 15, y16 & 15, facing | size, height, z, state, speed, graphic, interact,
                fall, cmd, param, attack, drop, gold, e['dialogue'] << 2, combat, t, anim_flags, anim, frame, hflip,
                behav, chest_index))
        with open(os.path.join(out_dir, out_name + '.txt'), 'w') as file:
            file.write('\n'.join(out) + '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
