#!/usr/bin/env python3
# The lock sites of an extracted archive's behaviour scripts, and what follows each: the golden file
# lock_guard_test compares the engine's static walk (EntityBehaviours::WalkLock, LOCK mode) with,
# and the counts the softlock guard's design took (README, the controller playback).
#
#   python3 -I locks.py ARCHIVE_DIR TABLE_BIN [--golden] [--bind=NAME,...]
#
# ARCHIVE_DIR: an archive extracted (its entities/behaviours/ and rooms/); TABLE_BIN: the release's
# InputPlayback table (612 bytes: entities/input_playback.yaml's, as the ROM has it at $1086A in the
# US release). A lock site is a LockPlayerInput, or a PlaybackInput of a sequence that ends in a hold.
# From the command after it the walk goes on (into the next script past a script's end, as the game
# does), following gotos, until a release (ResetPlayback, a PlaybackInput of a sequence that ends
# live), a loop without one, or a command that stops the script in the engine: one it doesn't run
# (BOUND below: the engine's bindings, src/Behaviour*.cpp), DespawnEntity, Pause 0 (which halts the
# script: nothing after it runs), or a WaitForCondition on
# a condition it can't answer (UNSUPPORTED: conditions/ needing what the engine doesn't keep). A
# PlaybackInput of another hold, or another lock, goes on (still locked).
#
# --golden: one line per lock site, "B<script> #<command> <lock>: <result>" (RELEASE, LOOP or STOP
# <command>[ <condition>]), the form lock_guard_test reads. Regenerate it deliberately when the
# engine binds new commands or answers new conditions (the test says which sites differ).
import sys, os, re, glob, collections
import yaml

arch, table_path = sys.argv[1], sys.argv[2]
tbl = open(table_path, 'rb').read()


def seq_start(k):
    if k >= 0x80:  # ext.w: an index of $80 or more plays 0
        return 0
    a = 0
    for _ in range(k):
        while tbl[a] != 0x80:
            a += 1
        a += 1
    return a


def decode(k):
    a = seq_start(k)
    pairs = [(tbl[a], tbl[a + 1])]
    a += 2
    if pairs[0][1] == 0xFE:
        return pairs
    while not tbl[a] & 0x80:
        pairs.append((tbl[a], tbl[a + 1]))
        a += 2
        if pairs[-1][1] == 0xFE:
            break
    return pairs


nseq = tbl.count(0x80)
HOLD = {k for k in range(nseq) if decode(k)[-1][1] == 0xFE}

# The engine's bindings (BehaviourCommands.cpp, BehaviourStateCommands.cpp, BehaviourPlayback.cpp...)
BOUND = set("""ActivateSwitch ClearFlag DecayFlash DespawnEntity DisableGravity DisableRotation
DisableWalkBackwards EnableGravity EnableRotation EnableWalkBackwards FlashSpinAppear FlashSpinDisappear
FleePlayer FollowPlayerNoJump FollowPlayerWithJump Freeze GoToInstruction Hide Jump MakeHostile
MakeInvisible MakeNonHostile MakeVisible MoveDownAbsolute MoveDownRelative MoveDownTimed
MoveDownUntilCollision MoveNoClip MoveRandomTime MoveRelative MoveTimed MoveToTargetPosition
MoveToXYPosImmediate MoveToZPosImmediate MoveUntilCollision MoveUpAbsolute MoveUpRelative MoveUpTimed
MoveUpToInitPos MoveUpUntilCollision Pause PlaySound RepeatBegin RepeatEnd ResetSwitch ResetToInitParams
SetDir180 SetDirCCW SetDirCW SetDirNE SetDirNW SetDirRandom SetDirSE SetDirSW SetEntitySpeed SetFlag
SetSpeed1 SetSpeed2 SetSpeed4 SetSpeed8 SetTargetPosition ShowWhenCollisionClear TriggerTileSwap Turn180
Turn180Immediate TurnCCW TurnCCWImmediate TurnCW TurnCWImmediate TurnNE TurnNEImmediate TurnNW
TurnNWImmediate TurnRandom TurnRandomImmediate TurnSE TurnSEImmediate TurnSW TurnSWImmediate
UpdateSpriteFacing WaitForCondition WaitForFlagClear WaitForFlagSet WaitSpriteNotHostile
PlaybackInput ResetPlayback LockPlayerInput RotatePlayer""".split())
for a in sys.argv:
    if a.startswith('--bind='):
        BOUND |= set(a[7:].split(','))
# The conditions the engine can't answer in play: health (2: hostiles' health; 98, 12, 21), the
# player's previous action (17), and the ones whose parts it doesn't keep at all
UNSUPPORTED = {2, 12, 17, 21, 51, 53, 55, 67, 68, 98, 107, 110, 125, 127, 135, 137, 138}

scripts = {}
for f in glob.glob(os.path.join(arch, 'entities/behaviours/Behaviour*.yaml')):
    d = yaml.safe_load(open(f))
    cmds = []
    for c in d.get('Script') or []:
        if isinstance(c, str):
            cmds.append((c, {}))
        else:
            (k, v), = c.items()
            cmds.append((k, v or {}))
    scripts[d['Index']] = cmds
maxid = max(scripts)
users = collections.defaultdict(set)
for f in glob.glob(os.path.join(arch, 'rooms/Room*.yaml')):
    room = int(re.search(r'Room(\d+)', f).group(1))
    for m in re.finditer(r'behaviour:\s*(\d+)', open(f).read()):
        users[int(m.group(1))].add(room)


def sequence(p):
    k = p.get('InputScript', 0)
    return k if k < 0x80 else 0


def is_lock(name, p):
    return name == 'LockPlayerInput' or (name == 'PlaybackInput' and sequence(p) in HOLD)


def stops(name, p):
    if name not in BOUND:
        return name
    if name == 'DespawnEntity':
        return name
    if name == 'Pause' and p.get('Ticks') == 0:  # a command word of 0: halted there for good
        return 'Pause 0'
    if name == 'WaitForCondition' and p.get('Condition') in UNSUPPORTED:
        return 'WaitForCondition %d' % p['Condition']
    return None


def walk(sid, idx):
    """What follows the lock at (sid, idx): RELEASE, LOOP or STOP <command>"""
    seen = set()
    s, i = sid, idx + 1
    while True:
        cmds = scripts.get(s)
        if cmds is None:
            return 'STOP end'
        if i >= len(cmds):
            s, i = s + 1, 0
            if s > maxid:
                return 'STOP end'
            continue
        if (s, i) in seen:
            return 'LOOP'
        seen.add((s, i))
        name, p = cmds[i]
        stop = stops(name, p)
        if stop:
            return 'STOP ' + stop
        if name == 'ResetPlayback' or (name == 'PlaybackInput' and sequence(p) not in HOLD):
            return 'RELEASE'
        if name == 'GoToInstruction':
            i = p['Command'] - 1
            continue
        i += 1


def reach(sid):
    """The commands an entity with script sid runs from its start before it stops"""
    seen = []
    s, i = sid, 0
    while True:
        cmds = scripts.get(s)
        if cmds is None:
            return seen
        if i >= len(cmds):
            s, i = s + 1, 0
            if s > maxid:
                return seen
            continue
        if (s, i) in seen:
            return seen
        seen.append((s, i))
        name, p = cmds[i]
        if stops(name, p):
            return seen
        if name == 'GoToInstruction':
            i = p['Command'] - 1
            continue
        i += 1


sites = []
for sid in sorted(scripts):
    for i, (name, p) in enumerate(scripts[sid]):
        if is_lock(name, p):
            sites.append(dict(script=sid, cmd=i + 1, lock=name + ('' if name == 'LockPlayerInput' else ' %d' % p['InputScript']),
                              result=walk(sid, i), rooms=sorted(users.get(sid, ())), reached=(sid, i) in reach(sid)))

if '--golden' in sys.argv:
    for s in sites:
        print('B%03d #%d %s: %s' % (s['script'], s['cmd'], s['lock'], s['result']))
    sys.exit()
print('lock sites', len(sites), ' LockPlayerInput', sum(s['lock'] == 'LockPlayerInput' for s in sites),
      ' PlaybackInput (a hold)', sum(s['lock'] != 'LockPlayerInput' for s in sites))
used = [s for s in sites if s['rooms']]
print('used by a room entity', len(used), ' reached from its script start', sum(s['reached'] for s in used))
for title, group in (('every site', sites), ('used and reached', [s for s in used if s['reached']])):
    print('-- %s:' % title)
    for k, v in collections.Counter(s['result'] for s in group).most_common():
        print('  %-40s %d' % (k, v))
reached = [s for s in used if s['reached'] and s['result'] != 'RELEASE']
print('unreleased, reached: %d sites in %d rooms' % (len(reached), len({r for s in reached for r in s['rooms']})))
