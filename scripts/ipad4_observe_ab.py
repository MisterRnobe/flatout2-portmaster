"""Validate the Forest 1 input stream and pair complete adjacent A/B/B/A quartets."""
import argparse
from collections import Counter
from pathlib import Path
import re
from statistics import mean, median
import struct

HEADER = struct.Struct('<III')
ROW = re.compile(r'\[OBS AB\] frame=(\d+) mode=(\d) material=(\d+)/(\d+) mesh=(\d+)/(\d+) pose=(\d+)/(\d+) errors=(\d+)')


def events(blob):
    offset = 0
    while offset < len(blob):
        if len(blob)-offset < HEADER.size:
            raise ValueError('truncated event')
        tag, key, size = HEADER.unpack_from(blob, offset)
        offset += HEADER.size
        if size > len(blob)-offset:
            raise ValueError('truncated payload')
        yield tag, key, blob[offset:offset+size]
        offset += size


def trace(blob):
    stack, frames = [], []
    counts, totals, hits = Counter(), Counter(), Counter()
    current, previous = {}, {}
    palette = mesh = None
    def compare(kind, key, value):
        totals[kind] += 1
        hits[kind] += previous.get((kind, key)) == value
        current[kind, key] = value

    for tag, key, data in events(blob):
        counts[tag] += 1
        if tag == 1:
            if stack or key != 160+len(frames):
                raise ValueError('broken frame sequence')
            previous, current = current, {}
            frames.append(Counter())
        elif not frames:
            raise ValueError('missing boundary')
        elif tag == 2:
            if len(data) != 36:
                raise ValueError('bad registers')
            stack.append(key)
        elif not stack:
            raise ValueError('event outside observeScene')
        elif tag == 3:
            stack.pop()
            mesh = None
        elif tag == 4:
            if mesh and len(data)>52:
                mesh[2].append((key,data))
        elif tag == 6:
            obj, transform, depth, flags = struct.unpack('<4I',data)
            # Ignore sort depth only for membership, never for output ordering.
            compare('membership', (key,obj,transform), flags)
        elif tag == 12:
            _, transform, material, slot = struct.unpack('<4I',data)
            mesh = [(slot,key,transform,material), None, []]
        elif tag == 13:
            mesh[1] = data
        elif tag == 17:
            palette = key, data
        elif tag == 14:
            fields = struct.unpack('<13I',data)
            if mesh:
                identity, world, streams = mesh
                if identity[1] != key or world is None:
                    raise ValueError('mesh record mismatch')
                descriptor = fields[:8]+fields[9:]
                compare('layout+versions', identity, descriptor)
                compare('world', identity, world)
                if streams:
                    if len(streams)!=1 or len(streams[0][1])!=fields[0]*fields[2]:
                        raise ValueError('unexpected vertex stream')
                    compare('stream bytes', identity, streams[0][1])
                    compare('stream + world', identity, (descriptor,world,streams))
                elif fields[6]:
                    compare('resident', identity, (descriptor,world))
                mesh = None
        elif tag == 18:
            if not palette:
                raise ValueError('missing bones')
            compare('skin', (key,palette[0]), (data,palette[1]))
            palette = None
        elif tag not in (5,7,8,10,11,15,16):
            raise ValueError(f'unknown event {tag}')
        frames[-1][tag] += 1
    if stack or palette or len(frames)!=64 or any(f[10]!=1 or f[11]!=1 or not f[6] or
            f[12]!=f[13] or f[17]!=f[18] or f[14]!=f[12]+f[17] for f in frames):
        raise ValueError('incomplete trace')
    print(f'{len(frames)} frames, {counts[2]} calls, {counts[4]} reads, {counts[6]} queue entries')
    for kind, n in totals.items():
        print(f'{kind:18} previous frame {hits[kind]}/{n} ({100*hits[kind]/n:.2f}%)')
    return counts


def samples(log):
    # The boundary closing frame N reports its counters after PIPE G for N.
    game = None
    rows = {}
    for line in log.splitlines():
        if '[PIPE G]' in line:
            game = {k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)', line)}
        match = ROW.search(line)
        if not match:
            continue
        frame, mode, *stats, errors = map(int, match.groups())
        if (errors or game is None or frame in rows or not game['observe'] or
                mode != (2 if frame < 224 else int(frame%4 in (1,2))) or
                any(a>b for a,b in zip(stats[::2],stats[1::2]))):
            raise ValueError(f'invalid sample {frame}')
        rows[frame] = (game,stats)
        game = None
    return rows


def report(log, size):
    if f'[OBS TRACE] bytes={size} ok=1' not in log:
        raise ValueError('capture length mismatch')
    if '[CPU RACE] end=complete' not in log:
        raise ValueError('incomplete race')
    rows = samples(log.split('[CPU RACE] end=complete')[0])
    checked = [rows[f][1] for f in range(160,224)]
    print('verification hits/attempts', *map(sum,zip(*checked)))
    # Discard the first quartet (file close), stop at the end of the race window.
    quartets = []
    for frame in range(228,1208,4):
        if not all(i in rows for i in range(frame,frame+4)):
            continue
        q = [rows[i][0] for i in range(frame,frame+4)]
        if all(g['id']==q[0]['id']+i for i,g in enumerate(q)):
            quartets.append(q)
    if not quartets:
        raise ValueError('no timed quartets')
    print(len(quartets),'ABBA quartets, mean / median in ms, paired median delta, wins')
    for k in ('observe','meshes','packets','drivers','skin','trees','sorting','steps','cpu','wall'):
        scale = 1 if k=='steps' else 1000
        a,b = [[q[i][k]/scale for q in quartets for i in ix] for ix in ((0,3),(1,2))]
        diff = [(q[1][k]+q[2][k]-q[0][k]-q[3][k])/(2*scale) for q in quartets]
        print(f'{k:12} {mean(a):7.3f} {mean(b):7.3f} / {median(a):7.3f} {median(b):7.3f} '
              f'{median(diff):+7.3f} {sum(v<0 for v in diff)}/{len(diff)}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('session',type=Path)
    folder = parser.parse_args().session
    data = (folder/'observe.bin').read_bytes()
    trace(data)
    report((folder/'session.log').read_text(errors='replace'),len(data))
