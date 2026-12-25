"""Validate a Forest 1 simulation-only interval. Rates count game loops, not screen frames."""
import argparse
from pathlib import Path
import math
import re
from statistics import median


def measure(log):
    begin='[SIM ONLY] begin '
    end='[SIM ONLY] end=complete'
    if log.count(begin)!=1 or log.count(end)!=1 or '[FO2 FOREST]' not in log:
        raise ValueError('Expected a complete Forest test')
    window=log.split(begin)[1].split(end)[0]
    if '[PIPE R]' in window or '[PIPE G]' in window:
        raise ValueError('Unexpected frame publication')
    rows=[{k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',line)}
          for line in re.findall(r'\[SIM ONLY\] block=.*',window)]
    if [r['block'] for r in rows]!=list(range(1,41)):
        raise ValueError('Missing simulation blocks')
    for r in rows:
        if any(r[k] for k in 'frame world hud effects quads observe present shown'.split()):
            raise ValueError(f'Graphics still active: {r}')
        if r['pilot']!=r['steps'] or r['ai']!=7*r['steps']:
            raise ValueError('Expected eight active controllers on Forest 1')
        if min(r[k] for k in 'loops steps ai pilot cpu update physics collision'.split())<=0 or (
                r['wall']<1000000 or not 0<=r['zero']<r['loops']):
            raise ValueError(f'Invalid update block: {r}')
    xyz=[tuple(map(float,v.split(','))) for v in re.findall(r'\[FO2 PILOT\] local=1 calls=\d+ xyz=([-0-9.,]+)',window)]
    travel=sum(math.dist(a,b) for a,b in zip(xyz,xyz[1:]))
    if travel<50:
        raise ValueError('No sustained pilot motion')
    return rows,travel


def report(log):
    rows,travel=measure(log)
    totals={k:sum(r[k] for r in rows) for k in rows[0] if k!="block"}
    seconds=totals['wall']/1e6
    print(totals)
    print(f'{seconds:.3f}s, {travel:.1f} sampled distance')
    for key in ('loops','steps','pilot','ai'):
        values=sorted(r[key]*1e6/r['wall'] for r in rows)
        print(f'{key}/s {totals[key]/seconds:.2f} min {values[0]:.2f} median {median(values):.2f} max {values[-1]:.2f}')
    for k in ('wall','cpu','update','physics','collision'):
        print(f"{k} {totals[k]/totals['loops']/1000:.3f} ms/loop, {totals[k]/totals['steps']/1000:.3f} ms/step")
    print(f"Loops with steps per s {(totals['loops']-totals['zero'])/seconds:.2f}")


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    report(parser.parse_args().log.read_text(errors='replace'))
