"""Join asynchronous Metal submissions with guest and render thread frames."""
import math
import re
from collections import defaultdict
from statistics import median, fmean


def summarize_frames(text, ready, resolution, warmup=120):
    games, renders, gpu = {}, {}, defaultdict(dict)
    for kind, fields in re.findall(r'\[FO2 (GAME|RENDER|GPU) TIME\] ([^\n]+)', text):
        data = {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', fields)}
        frame = data['frame']
        if frame <= ready + warmup:
            continue
        if kind == 'GPU':
            table, key = gpu[frame], data['submission']
        else:
            table, key = (games if kind == 'GAME' else renders), frame
        if key in table:
            raise ValueError(f'duplicate {kind} timing for frame {frame}')
        table[key] = data
    rows = []
    eligible = 0
    for frame, render in sorted(renders.items()):
        if not render['racing']:
            continue
        eligible += 1
        if (render['width'], render['height']) != resolution:
            raise ValueError(f'unexpected render resolution at frame {frame}')
        parts = gpu[frame]
        if (frame not in games or not parts or
                set(parts) != set(range(1, render['submissions'] + 1))):
            continue
        game = games[frame]
        rows.append(dict(frame=frame, wall=game['wall']/1000, game=game['cpu']/1000,
                         pace=game['pace']/1000, render=render['cpu']/1000,
                         drawable=render['drawable']/1000, slot=render['slot']/1000,
                         gpu=sum(p['ns'] for p in parts.values())/1e6))
    report = dict(eligible=eligible, samples=len(rows), warmup=warmup, resolution=resolution)
    # The first present initializes the interval clock. The unnumbered
    # physics log starts at present two, so keep its totals separate.
    ticks = re.findall(r'\[FF\] (\d+\.\d+) (\d+)', text)[max(0, ready + warmup - 1):]
    if ticks:
        elapsed = sum(float(ms) for ms, _ in ticks)
        if elapsed > 0:
            report['physics'] = dict(intervals=len(ticks),
                                     hz=1000 * sum(int(n) for _, n in ticks) / elapsed,
                                     single=sum(n == '1' for _, n in ticks))
    if rows:
        report['fps'] = 1000 / fmean(r['wall'] for r in rows)
        report['slowest'] = max(rows, key=lambda row: row['wall'])
        report['over25ms'] = sum(row['wall'] > 25 for row in rows)
        for key in ('wall', 'game', 'render', 'gpu', 'pace', 'drawable', 'slot'):
            values = sorted(r[key] for r in rows)
            report[key] = dict(median=median(values), p95=values[math.ceil(.95*len(rows))-1],
                               mean=fmean(values))
    return report
