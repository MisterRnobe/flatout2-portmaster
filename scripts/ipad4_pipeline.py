"""Pair exclusive game/render wall times from an iPad --pipeline race."""
import argparse
import math
from pathlib import Path
import re
from statistics import mean

if __package__:
    from .ipad4_gles_profile import blocks
    from .ipad4_profile import gpu_samples
else:
    from ipad4_gles_profile import blocks
    from ipad4_profile import gpu_samples

GAME = 'other update physics collision frame world observe effects quads hud fence sync pace'.split()
SCENE = ('sceneOther instances foliage vehicles surfaces selection assembly publish '
         'sorting groups packets trees setup').split()
DETAIL = 'drivers enqueue meshes nativeGroup'.split()
RENDER = 'other idle geometry mesh front buffer texture present swap'.split()


def frames(log):
    runs = blocks(log)
    begin = log.index('[CPU RACE] begin race=120 uncapped')
    rows = {}
    start = None
    for m in re.finditer(r'\[PIPE ([GR])\] (.*)', log):
        side = m[1]
        row = {k: int(v) for k, v in re.findall(r'(\w+)=(-?\d+)', m[2])}
        key = side, row['id']
        if key in rows:
            raise ValueError(f'Duplicate {key}')
        rows[key] = row
        if start is None and side == 'R' and m.start() > begin:
            start = row['id']
    if start is None:
        raise ValueError('Missing render timeline')
    result = []
    for block in runs:
        last = start + int(block['race']) - 120
        for i in range(last - int(block['frames']) + 1, last + 1):
            for side, stages in [('G', GAME), ('R', RENDER)]:
                row = rows.get((side, i))
                if not row or row['wall'] <= 0 or row['cpu'] < 0:
                    raise ValueError(f'Missing or invalid {side} frame {i}')
                if not 0 <= row['wall'] - sum(row[k] for k in stages) <= len(stages):
                    raise ValueError(f'Inconsistent {side} frame {i}')
            g, r = rows['G', i], rows['R', i]
            parts = SCENE + DETAIL if any(k in g for k in DETAIL) else SCENE
            if any(k in g for k in parts):
                if not all(k in g and g[k] >= 0 for k in parts) or not (
                        0 <= g['observe'] - sum(g[k] for k in parts) < len(parts)):
                    raise ValueError(f'Inconsistent scene frame {i}')
            if not 0 < g['queued'] <= min(g['end'], r['end']):
                raise ValueError(f'Invalid enqueue time {i}')
            result.append((g, r))
    return result


def step_costs(game):
    """Exclusive wall ms per physics step. Include step-free frames only in frame totals."""
    rows = [g for g in game if g['steps'] > 0]
    steps = sum(g['steps'] for g in rows)
    if not steps:
        return {}
    return {k: sum(g[k] for g in rows)/(steps*1000) for k in ('physics', 'collision')}


def cpu_bands(pairs):
    """Rank by game thread CPU, independently within each step count."""
    game = [g for g, _ in pairs]
    for steps in [None, *sorted({g['steps'] for g in game})]:
        rows = sorted((g for g in game if steps is None or g['steps'] == steps),
                      key=lambda g: (g['cpu'], g['id']))
        n = len(rows)
        if n < 10:
            continue
        yield steps, rows[4*n//10:6*n//10], rows[n-n//10:]


def cpu_tail(pairs):
    print('Game CPU ms and exclusive wall ms by game CPU rank')
    for steps, middle, high in cpu_bands(pairs):
        for label, rows in [('p40-60', middle), ('top10%', high)]:
            print('all' if steps is None else f'steps={steps}', label, f'n={len(rows)}',
                  f"avgSteps={mean(g['steps'] for g in rows):.2f}",
                  *(f'{k}={mean(g[k] for g in rows)/1000:.2f}' for k in ['cpu', *GAME]),
                  *(f'{k}/step={v:.3f}' for k,v in step_costs(rows).items()))


def report(label, pairs):
    if not pairs:
        return
    game, render = zip(*pairs)
    times = sorted(r['wall']/1000 for r in render)
    print(f'{label} n={len(times)} fps={1000/mean(times):.2f}',
          *(f'p{p}={times[math.ceil(p*len(times)/100)-1]:.2f}' for p in (50, 95, 99)),
          f'queueToPresent={mean(r["end"]-g["queued"] for g,r in pairs)/1000:.2f}')
    for side, rows, stages, counts in [('G', game, GAME, ['steps']),
                                        ('R', render, RENDER, ['draws', 'uploads'])]:
        print(side, *(f'{k}={mean(x[k] for x in rows)/1000:.2f}' for k in ['wall', 'cpu']+stages),
              *(f'{k}={mean(x[k] for x in rows):.1f}' for k in counts))

    costs = step_costs(game)
    if costs:
        print('Wall ms/step', *(f'{k}={v:.3f}' for k,v in costs.items()))

    if all('sceneOther' in g for g in game):
        parts = SCENE + DETAIL if 'drivers' in game[0] else SCENE
        print('Scene', *(f'{k}={mean(g[k] for g in game)/1000:.2f}' for k in parts))


def surface_ab(pairs):
    """Report producer stages only. Present time overlaps the preceding frame."""
    for g, _ in pairs:
        if g.get('sparse') != int(g['id'] % 4 in (1, 2)):
            raise ValueError(f'Unexpected surface mode at {g["id"]}')
    for sparse in (0, 1):
        rows = [g for g, _ in pairs if g['sparse'] == sparse]
        if len(rows) * 2 != len(pairs):
            raise ValueError('Unbalanced surface modes')
        print('Visited' if sparse else 'Full', f'n={len(rows)}',
              *(f'{k}={mean(g[k] for g in rows)/1000:.3f}'
                for k in ('surfaces', 'selection', 'assembly', 'observe', 'cpu')))


def mesh_ab(pairs):
    """Compare wall phases and thread CPU. Present overlaps adjacent frames."""
    for game, render in pairs:
        mode = int(game['id'] % 4 in (1, 2))
        if game.get('reuse') != mode or render.get('reuse') != mode:
            raise ValueError(f'Unexpected mesh mode at {game["id"]}')
    for reuse in (0, 1):
        rows = [p for p in pairs if p[0]['reuse'] == reuse]
        if len(rows)*2 != len(pairs) or not rows:
            raise ValueError('Unbalanced mesh modes')
        game, render = zip(*rows)
        print('Cached' if reuse else 'Original', f'n={len(rows)}')
        for side, entries, stages, counts in [
                ('G', game, ['meshes', 'drivers', 'observe', 'cpu'], ['headers', 'indexHits', 'saved']),
                ('R', render, ['mesh', 'cpu'], ['indexHits', 'saved'])]:
            if side == 'G' and 'repeated' in game[0]:
                counts.append('repeated')
            print(side, *(f'{k}={mean(x[k] for x in entries)/1000:.3f}' for k in stages),
                  *(f'{k}={mean(x[k] for x in entries):.1f}' for k in counts))

    for side, key in [(0, 'meshes'), (0, 'observe'), (0, 'cpu'), (1, 'mesh'), (1, 'cpu')]:
        wins = 0
        for start in range(0, len(pairs), 60):
            window = pairs[start:start+60]
            baseline, cached = (mean(p[side][key] for p in window if p[0]['reuse'] == mode)
                                for mode in (0, 1))
            wins += cached < baseline
        print('GR'[side], key, f'faster blocks={wins}/{len(pairs)//60}')


def driver_ab(pairs):
    """skin is nested in drivers. Weight per-vertex cost by actual vertex counts."""
    if not pairs or len(pairs) % 60:
        raise ValueError('Expected complete driver windows')
    for g, _ in pairs:
        if (g.get('neon') != int(g['id'] % 4 in (1, 2)) or
                not 0 <= g['skin'] <= g['drivers'] or g['posed'] < 0):
            raise ValueError(f'Invalid driver frame {g["id"]}')
    wins = dict.fromkeys(('nsPerVertex', 'skin', 'drivers', 'observe', 'cpu'), 0)

    def stats(rows, mode):
        sample = [g for g, _ in rows if g['neon'] == mode]
        vertices = sum(g['posed'] for g in sample)
        if len(sample)*2 != len(rows) or not vertices:
            raise ValueError('Missing or unbalanced driver samples')
        return dict(vertices=vertices/len(sample),
                    nsPerVertex=1000*sum(g['skin'] for g in sample)/vertices,
                    **{k: mean(g[k] for g in sample)/1000 for k in ('skin', 'drivers', 'observe', 'cpu')})

    for i in range(0, len(pairs), 60):
        a,b = (stats(pairs[i:i+60], mode) for mode in (0, 1))
        for key in wins:
            wins[key] += b[key] < a[key]
    for mode, name in enumerate(('Scalar', 'NEON')):
        print(name, f'n={len(pairs)//2}', *(f'{k}={v:.3f}' for k,v in stats(pairs, mode).items()))
    print('Faster blocks', *(f'{key}={n}/{len(pairs)//60}' for key,n in wins.items()))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--cpu-tail', action='store_true', help='Compare middle and highest game CPU frames by step count')
    parser.add_argument('--blocks', action='store_true', help='Show each 60-frame window')
    parser.add_argument('--sgx', type=Path, help='Race-only timestamped ioreg samples')
    args = parser.parse_args()
    pairs = frames(args.log.read_text(errors='replace'))
    if args.cpu_tail:
        cpu_tail(pairs)
    report('All ms', pairs)
    report('<=50ms', [p for p in pairs if p[1]['wall'] <= 50000])
    report('>=70ms', [p for p in pairs if p[1]['wall'] >= 70000])
    report('<100ms', [p for p in pairs if p[1]['wall'] < 100000])
    report('>=100ms', [p for p in pairs if p[1]['wall'] >= 100000])
    if {g.get('sparse') for g, _ in pairs} == {0, 1}:
        surface_ab(pairs)
    if {g.get('reuse') for g, _ in pairs} == {0, 1}:
        mesh_ab(pairs)
    if {g.get('neon') for g, _ in pairs} == {0, 1}:
        driver_ab(pairs)
    if args.blocks:
        for i in range(0, len(pairs), 60):
            report(f'Block {i//60+1}', pairs[i:i+60])
    if args.sgx:
        samples = list(gpu_samples(args.sgx.read_text(), 0, 2**40))
        if samples:
            print('SGX', len(samples), *(f'{k}={mean(s[k] for s in samples):.1f}%' for k in samples[0]))
