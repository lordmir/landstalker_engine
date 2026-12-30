"""Compare native wall motifs, absolute phases and run-relative patterns."""
from argparse import ArgumentParser
from collections import Counter, defaultdict
from pathlib import Path
import json
from study_tiles import study


def role(t):
    if t['depth'] == 1:
        return 'Single'
    if not t['k']:
        return 'Top'
    return 'Bottom' if t['k'] == t['depth'] - 1 else 'Middle'


def runs(bands):
    groups = defaultdict(list)
    for t in bands:
        s = t['side']
        t['along'] = t['y'] if s else t['x']
        groups[t['room'], s, t['x'] if s else t['y'], t['z'], t['depth'], t['k']].append(t)
    for group in groups.values():
        run = []
        for t in sorted(group, key=lambda item: item['along']):
            if run and t['along'] != run[-1]['along'] + 1:
                yield run
                run = []
            t['start'] = len(run)
            run.append(t)
        yield run


def score(items, phase):
    # Subtract all observations from the test map, including repeated runs.
    global_counts, local = defaultdict(Counter), defaultdict(Counter)
    for t in items:
        key = phase(t)
        global_counts[key][t['pixels']] += 1
        local[t['room'], key][t['pixels']] += 1
    hits = 0
    for (room, key), counts in local.items():
        training = global_counts[key] - counts
        if training:
            prediction = min(training, key=lambda p: (-training[p], p))
            hits += counts[prediction]
    return hits


def lags(lines):
    result = []
    for lag in range(1, 7):
        total = hits = expected = 0
        for line in lines:
            if len(line) < max(4, lag+1):
                continue
            n = len(line)
            counts = Counter(t['pixels'] for t in line)
            total += n-lag
            hits += sum(a['pixels'] == b['pixels'] for a,b in zip(line, line[lag:]))
            expected += (n-lag)*sum(c*(c-1) for c in counts.values())/(n*(n-1))
        result.append([total, hits, expected])
    return result


def window(t,offset):
    return ''.join(t['tiles'][offset*2:offset*2+4])


def sample(t,mode):
    if mode=='face':
        return t['pixels']
    if mode in ('upper','lower'):
        return window(t,int(mode=='lower'))
    # u/2 and v have equal parity at a foreground block origin.
    plane = int(mode=='fg')
    offset = t['side'] ^ plane
    block = t['planes'][plane][2*offset:2*offset+4]
    if all(int(word[:4],16)==0 for word in block):
        return None
    return ','.join(w.rstrip('P') for w in block)


def analyse(data,mode='fg',room=None):
    groups = []
    pool = [t for t in data['bands'] if room is None or t['room']==room]
    kept = [dict(t,pixels=value) for t in pool if t['pixels'].count('0') <= 16
            and (value:=sample(t,mode))]
    lines = list(runs(kept))
    for side in (0,1):
        for label in ('Single','Top','Middle','Bottom'):
            selected = [line for line in lines if line[0]['side']==side and role(line[0])==label]
            items = [t for line in selected for t in line]
            phases = [lambda t: 0, lambda t: t['b']%2, lambda t: (t['a']%4,t['b']%4),
                      lambda t: (t['x']%2,t['y']%2,(t['z']-t['k'])%2),
                      lambda t: t['start']%2, lambda t: t['start']%4,
                      lambda t: t['k']%2, lambda t: t['style']]
            samples = defaultdict(list)
            for t in items:
                samples[t['pixels']].append(t)
            common = sorted(samples.items(), key=lambda pair:-len(pair[1]))[:12]
            examples = []
            for p,ts in common:
                t = ts[0]
                pixels = ''.join(data['words'][w] for w in p.split(',')) if ',' in p else p
                examples.append(dict(pixels=pixels,words=p if ',' in p else '',count=len(ts),maps=len(set(i['room'] for i in ts)),
                                     first=[t[f] for f in ('room','x','y','k')]))
            groups.append(dict(side=side,label=label, maps=len(set(t['room'] for t in items)),
                               scores=[] if room else [score(items,f) for f in phases],lags=lags(selected), total=len(items),distinct=len(samples),examples=examples))
    return dict(groups=groups,palette=data['palette'],maps=data['moss'],total=len(pool),kept=len(kept))


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('archive',type=Path)
    parser.add_argument('-o','--output',type=Path,required=True)
    args = parser.parse_args()
    template = Path(__file__).with_name('walls.html')
    if args.output.resolve() in (args.archive.resolve(),template.resolve()):
        parser.error('Choose a separate output file')
    data = study(args.archive)
    report = [analyse(data,core,room) for room in (None,356) for core in ('fg','bg','upper','lower','face')]
    args.output.write_text(template.read_text().replace('/*DATA*/',json.dumps(report)),encoding='utf-8')


if __name__ == '__main__':
    main()
