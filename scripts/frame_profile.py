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
    # A drawable stall at a scene transition can delay the next game interval.
    # Retain those presents even when the race or GPU join excludes them.
    captures = {int(frame): int(us)/1000 for frame, us in
                re.findall(r'\[FO2 CAPTURE TIME\] frame=(\d+) us=(\d+)', text)}
    measured = {f: ms for f, ms in captures.items() if f > ready + warmup}
    report['capture'] = dict(total=len(captures), measured_ms=measured,
                             next_wall_ms={f: games[f+1]['wall']/1000 if f+1 in games else None
                                           for f in measured})
    attempts = [(f, r) for f, r in renders.items() if r.get('layer', 1)]
    if attempts:
        def event(frame, render):
            return dict(frame=frame, racing=bool(render['racing']), wait_ms=render['drawable']/1000,
                        acquired=render.get('acquired'), capture_ms=captures.get(frame),
                        next_wall_ms=games[frame+1]['wall']/1000 if frame+1 in games else None)

        waits = sorted(r['drawable'] for _, r in attempts)
        report['presentation'] = dict(
            attempts=len(attempts), missed=sum(r.get('acquired') == 0 for _, r in attempts),
            unknown=sum('acquired' not in r for _, r in attempts),
            p95_ms=waits[math.ceil(.95*len(waits))-1]/1000,
            longest=event(*max(attempts, key=lambda pair: pair[1]['drawable'])),
            stalls=[event(f, r) for f, r in sorted(attempts)
                    if r['drawable'] >= 25000 or r.get('acquired') == 0])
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
    if '[FO2 PASS TIME]' in text:
        report['passes'] = summarize_passes(text, {row['frame'] for row in rows})
    return report


def summarize_passes(text, frames):
    # Repeated encoders of one kind can span multiple submissions. Keep stages
    # separate because vertex and fragment execution can overlap.
    totals = defaultdict(lambda: defaultdict(lambda: [0, 0, 0]))
    pattern = (r'\[FO2 PASS TIME\] frame=(\d+) submission=\d+ '
               r'vertex=(\d+) fragment=(\d+) name=([^\n]+)')
    for frame, vertex, fragment, name in re.findall(pattern, text):
        frame = int(frame)
        if frame not in frames:
            continue
        # Keep the original HDR series comparable. Aggregate per frame
        # before computing percentiles, including mixed attachment layouts.
        labels = (name, 'hdr') if name in ('hdr-color', 'hdr-material', 'hdr-masks') else (name,)
        for label in labels:
            row = totals[label][frame]
            row[0] += int(vertex)
            row[1] += int(fragment)
            row[2] += 1
    result = {}
    for name, samples in totals.items():
        stats = dict(frames=len(samples))
        for stage, values in zip(('vertex', 'fragment', 'encoders'), zip(*samples.values())):
            scale = 1 if stage == 'encoders' else 1e6
            stats[stage] = dict(median=median(values)/scale,
                                p95=sorted(values)[math.ceil(.95*len(values))-1]/scale)
        result[name] = stats
    return result
