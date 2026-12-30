"""Extract repeatable Moss wall bands and directed joins from original rooms."""
from collections import Counter
from pathlib import Path
import json
from wall_study import role, runs
from study_tiles import study

# Curated blue wall families. The two outer rows include the sloping
# boundaries. Keep the lip and foot separate from the inner masonry.
LEFT = ('BF C0 CD CE','A0 A1 B0 B1','C0H 7A 6A 7A','C2 C3 D0 D1','7A 79H B1H 6A')
RIGHT = ('A3 77 B2 B3','B2 B3 77 87','A3 77 77 87')


def eligible(side, band, w):
    if band in ('Top','Single') and w[:2] != (('C8','C9') if side else ('C4','C5')):
        return False
    if band in ('Bottom','Single'):
        return w[-2:] == (('89H','96') if side else ('BD','89'))
    return ' '.join(w[2:]) in (RIGHT if side else LEFT)


def extract(data):
    # Require all six visible tiles to have native equivalents. Canonicalise
    # duplicate images and flips exactly as in the whole-tile study.
    reverse = {v:k.lstrip('0') or '0' for k,v in reversed(data['words'].items())}
    groups = {}
    for t in data['bands']:
        words = tuple(reverse.get(p,'') for p in t['tiles'])
        label = role(t)
        if '' in words or t['pixels'].count('0')>16 or not eligible(t['side'],label,words):
            continue
        key = ('right' if t['side'] else 'left') + label
        groups.setdefault(key,[]).append(dict(t,pattern=' '.join(words)))
    rules = {}
    for key,items in sorted(groups.items()):
        counts = Counter(t['pattern'] for t in items)
        joins = Counter((a['pattern'],b['pattern']) for line in runs(items)
                        for a,b in zip(line,line[1:]))
        # Self joins guarantee a solution can extend across any run length.
        names = [w for w,n in counts.most_common() if joins[w,w]>=2]
        rules[key] = [dict(words=w.split(),count=counts[w],
                           maps=len({t['room'] for t in items if t['pattern']==w}),
                           next=[joins[w,v] for v in names]) for w in names]
    return rules


if __name__ == '__main__':
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive',type=Path)
    args = parser.parse_args()
    rules = extract(study(args.archive))
    print("{")
    print(",\n".join(f'  "{key}": [\n    ' + ",\n    ".join(map(json.dumps, rows)) + "\n  ]"
                     for key,rows in rules.items()))
    print("}")
