"""Measure scene preparation and unchanged resident mesh reads on Forest 1."""
import argparse
from pathlib import Path
import re
from statistics import mean, median
from math import dist

if __package__:
    from .ipad4_gles_profile import blocks, summary
    from .ipad4_pipeline import frames, SCENE, DETAIL
else:
    from ipad4_gles_profile import blocks, summary
    from ipad4_pipeline import frames, SCENE, DETAIL

FIELDS = {
    'G': 'hits hidden reads terrain eligible same landSame duplicate builds packets items groups overflow material track'.split(),
    'R': 'contexts switches batches direct stream context'.split(),
}


def join(log, pairs):
    profiles = {}
    for match in re.finditer(r'\[REPEAT ([GR])\] (.*)', log):
        side = match[1]
        row = {k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',match[2])}
        key = side,row.get('id')
        if key in profiles or any(row.get(k,-1)<0 for k in FIELDS[side]):
            raise ValueError(f'Bad profile {key}')
        if side=='G':
            if (row['overflow'] or row['hidden']>row['hits'] or row['terrain']>row['reads'] or
                    row['landSame']>row['terrain'] or row['duplicate']>row['eligible'] or
                    not row['landSame']<=row['same']<=row['eligible']<=row['reads']):
                raise ValueError(f'Invalid mesh totals {key}')
        elif row['switches']>row['contexts']:
            raise ValueError(f'Invalid context totals {key}')
        profiles[key]=row
    result=[]
    for g,r in pairs:
        if ('G',g['id']) not in profiles or ('R',r['id']) not in profiles:
            raise ValueError(f'Missing repeat counters for frame {g["id"]}')
        result.append((g,r,profiles['G',g['id']],profiles['R',r['id']]))
    return result


def motion(log):
    window=log.split('[CPU RACE] begin race=120 uncapped')[-1].partition('[CPU RACE] end=complete')[0]
    points=[tuple(map(float,xyz.split(','))) for xyz in
            re.findall(r'\[FO2 PILOT\] local=1 calls=\d+ xyz=([-0-9.,]+)',window)]
    if len(points)<2:
        return None
    return sum(dist(a,b) for a,b in zip(points,points[1:]))


def report(log,control=False):
    pairs=frames(log)
    if control and '[REPEAT ' in log:
        raise ValueError('Expected control without repeat counters')
    game,render=zip(*pairs)
    run=summary(blocks(log))
    print(f"{run['fps']:.2f} FPS, {run['ms']:.2f} ms/frame")
    def show(rows,keys,scale=1):
        for k in keys:
            vals=sorted(row[k]/scale for row in rows)
            print(f'{k:16} {mean(vals):9.3f} {median(vals):8.3f} {vals[95*len(vals)//100-1]:8.3f}')
    travel=motion(log)
    if travel is not None:
        print(f'Sampled path length during profile: {travel:.1f} world units')
        if travel<50:
            print('WARNING: little movement, do not treat as a moving lap')
    print(f'{len(pairs)} frames      mean   median      p95')
    print('Game ms (observe includes all scene stages below it)')
    show(game,['cpu','wall','observe',*SCENE,*DETAIL],1000)
    print('Render ms')
    show(render,['cpu','wall','geometry','mesh','front','idle'],1000)
    print('Fastest half vs slowest tenth by render frame interval, game stages in ms')
    ordered=sorted(pairs,key=lambda pair:pair[1]['wall'])
    for band in [ordered[:len(pairs)//2],ordered[-len(pairs)//10:]]:
        print(len(band),*(f'{k}={mean(g[k] for g,r in band)/1000:.2f}'
                          for k in ('observe','drivers','meshes','update','physics','collision')))
    print('Game events and vertices per frame')
    show(game,['headers','repeated','saved','posed','steps'])
    print('Skinning within drivers, ms')
    show(game,['skin'],1000)
    if control:
        return
    _,_,counts,gl=zip(*join(log,pairs))
    print('Nested game timers, ms')
    timers=['material','track']
    if any('landTime' in c for c in counts):
        timers.append('landTime')
    show(counts,timers,1000)
    print('Events per frame')
    show(counts,FIELDS['G'][:-2])
    show(gl,FIELDS['R'][:-1])
    print('Context ms within render stages')
    show(gl,['context'],1000)
    for num,den in [('same','eligible'),('same','reads'),('landSame','terrain')]:
        total=sum(c[den] for c in counts)
        print(num+'/'+den, f'{100*sum(c[num] for c in counts)/total:.2f}%' if total else 'n/a')
    print('Frames with Track rebuild',sum(c['builds']>0 for c in counts))


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    parser.add_argument('--control',action='store_true',help='Read a regular --pipeline session')
    args=parser.parse_args()
    try:
        report(args.log.read_text(errors='replace'),args.control)
    except (ValueError,KeyError) as error:
        parser.error(str(error))
