#!/usr/bin/env python3
# Writes a copy of an archive for the *-long scenarios (scenarios/*-long.yaml): its Room022, Room001
# and Room005 with 20 entities each, to show there is no 15-entity cap. The entity under test
# (Room022's crate, slot 5; Room001's hostile, slot 2; Room005's first grey ball, slot 1, with its
# behaviour script) goes to slot 20; a filler (a Square Switch, type 84: not solid, no gravity, no
# script, in the map's corner, where nothing reaches it) takes its place and slots 11-19 (Room022,
# Room005) or 8-19 (Room001). Everything else is copied as it is. The archives are the user's: write
# the copy to a scratch directory, never into the repository.
#
#   make_long_archive.py ARCHIVE.zip OUT.zip
import copy
import sys
import zipfile

import yaml

MOVED = {'Room022': 5, 'Room001': 2, 'Room005': 1}  # the 1-based slot that goes to slot 20
FILLER_TYPE = 84
ENTITIES = 20


def main(argv):
    if len(argv) != 3:
        print(__doc__ or 'usage: make_long_archive.py ARCHIVE.zip OUT.zip', file=sys.stderr)
        return 2
    with zipfile.ZipFile(argv[1]) as source, zipfile.ZipFile(argv[2], 'w', zipfile.ZIP_DEFLATED) as out:
        for info in source.infolist():
            data = source.read(info.filename)
            parts = info.filename.split('/')
            name = parts[-1][:-len('.yaml')] if parts[-1].endswith('.yaml') else None
            if len(parts) == 2 and parts[0] == 'rooms' and name in MOVED:
                doc = yaml.safe_load(data)
                entities = doc[name]['entities']
                filler = copy.deepcopy(entities[0])
                filler.update({'type': FILLER_TYPE, 'position': {'x': 1.5, 'y': 1.5, 'z': 0}, 'orientation': 'NE',
                               'speed': 0, 'behaviour': 0, 'dialogue': 0})
                filler['flags'] = {flag: flag in ('not_solid', 'no_gravity', 'no_pickup') for flag in filler['flags']}
                filler.pop('chest_contents', None)
                moved = entities[MOVED[name] - 1]
                entities[MOVED[name] - 1] = copy.deepcopy(filler)
                while len(entities) < ENTITIES - 1:
                    entities.append(copy.deepcopy(filler))
                entities.append(moved)
                data = yaml.safe_dump(doc, sort_keys=False, allow_unicode=True).encode()
            out.writestr(info, data)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
