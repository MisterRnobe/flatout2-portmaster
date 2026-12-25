"""Measure unchanged stream validation and sampled writes in a Forest 1 log."""
import argparse
from collections import Counter
import math
from pathlib import Path
import re
from statistics import mean, median


def parse(log):
    costs, watches, armed = {}, [], None
    game = None
    for line in log.split('[CPU RACE] end=complete')[0].splitlines():
        if '[PIPE G]' in line:
            game = {k:int(v) for k,v in re.findall(r'(\w+)=(\d+)',line)}
        m = re.search(r'\[STREAM (COST|WATCH|ARM|SKIP)\] (.*)',line)
        if not m:
            continue
        row = {k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',m[2])}
        f = row['frame']
        if m[1]=='COST':
            path = re.search(r'path=([MR])\b',m[2])[1]
            if (not game or not 160<=f<640 or not 0<=row['equal']<=row['comparisons']<=row['calls']
                    or not 0<=row['compare']<=row['total'] or min(row['empty'],row['bytes'])<0):
                raise ValueError(f'bad comparison counters at {f}')
            item = costs.setdefault(f,{'game':game})
            if path in item or item['game'] is not game:
                raise ValueError(f'bad pair at {f}')
            item[path] = row
        elif m[1]=='ARM':
            if armed or not row['size'] or row['size']%4096 or row['size']>65536:
                raise ValueError('bad watch range')
            armed = row
        elif m[1]=='WATCH':
            if (not armed or f!=armed['frame']+1 or row['size']!=armed['size']
                    or row['slot']!=armed['slot'] or row['write'] not in (0,1)
                    or row['changed'] not in (0,1)):
                raise ValueError(f'unpaired watch at {f}')
            watches.append(dict(row,arm=armed['ns']))
            armed = None
        else:
            raise ValueError('failed watch')
    if armed:
        raise ValueError('unterminated watch')
    if any(set(c)!={'M','R','game'} for c in costs.values()):
        raise ValueError('incomplete timing')
    return costs,watches


def coverage(blob):
    # Older observe.bin stores the complete guest reads made inside each mesh.
    if __package__:
        from .ipad4_observe_ab import events
    else:
        from ipad4_observe_ab import events
    import struct
    pages = {}
    ranges = size = interior = 0
    pending = None
    for tag,key,data in events(blob):
        if tag==1:
            if key!=160+len(pages):
                raise ValueError('bad trace sequence')
            frame = pages[key] = {}
        elif tag==12:
            pending = []
        elif tag==4 and pending is not None and len(data)>52:
            pending.append((key,data))
        elif tag==14 and pending is not None:
            vertices,_,stride = struct.unpack_from('<3I',data)
            if pending:
                if len(pending)!=1 or len(pending[0][1])!=vertices*stride:
                    raise ValueError('bad vertex stream')
                addr,raw = pending[0]
                ranges += 1
                size += len(raw)
                for page in range((addr+4095)//4096,(addr+len(raw))//4096):
                    offset = page*4096-addr
                    frame[page] = raw[offset:offset+4096]
                    interior += 4096
            pending = None
    if len(pages)!=64 or not size:
        raise ValueError('incomplete capture')
    current = list(pages.values())
    same = sum(prev.get(i)==v for prev,cur in zip(current,current[1:]) for i,v in cur.items())
    print('Earlier capture: streams, bytes, full-page bytes, percent',ranges,size,interior,100*interior/size)
    print('Identical page samples against previous frame',same,'/',sum(map(len,current[1:])))
    print('Contiguous interior ranges per frame',mean(sum(i-1 not in row for i in row) for row in current))


def report(log):
    costs,watches = parse(log)
    if set(costs)!=set(range(160,640)) or len({v['game']['id'] for v in costs.values()})!=480:
        raise ValueError('missing or duplicate timing frame')
    if [v['frame'] for v in watches]!=list(range(641,1041)):
        raise ValueError('missing watch')
    print('Timing in ms/frame, mean median p95')
    def show(label,values):
        v=sorted(values)
        print(f'{label:20} {mean(v):8.4f} {median(v):8.4f} {v[math.ceil(.95*len(v))-1]:8.4f}')
    for path in ('M','R'):
        rows=[item[path] for item in costs.values()]
        total=sum((Counter(r) for r in rows),Counter())
        print(path, {k:total[k] for k in ('calls','comparisons','equal','bytes')})
        for k in ('total','compare','empty'):
            show(k,[r[k]/1e6 for r in rows])
    delta=[sum(c[p]['compare']-c[p]['empty'] for p in 'MR')/1e6 for c in costs.values()]
    show('net compare',delta)
    print('Negative timer-adjusted samples',sum(v<0 for v in delta))
    per_call = median(c['M']['empty']/c['M']['comparisons'] for c in costs.values() if c['M']['comparisons'])
    show('fixed overhead',[sum(c[p]['compare']-per_call*c[p]['comparisons'] for p in 'MR')/1e6
                           for c in costs.values()])
    for k in ('meshes','observe','wall'):
        times=[v['game'][k]/1000 for v in costs.values()]
        show(k,times)
        print(f'  net compare share {100*sum(delta)/sum(times):.2f}%')
    print('Watches by slot, write, changed:', Counter((v['slot'],v['write'],v['changed']) for v in watches))
    print('Watched bytes',sum(v['size'] for v in watches))
    show('arm per range',[v['arm']/1e6 for v in watches])
    show('restore per range',[v['restore']/1e6 for v in watches])


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log',type=Path)
    parser.add_argument('--trace',type=Path,help='Optional 64-frame observe.bin for page coverage')
    args=parser.parse_args()
    report(args.log.read_text(errors='replace'))
    if args.trace:
        coverage(args.trace.read_bytes())
