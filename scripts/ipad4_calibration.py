"""Read existing device references. Synthetic samples do not replay these races."""
import math
import re
from statistics import median

if __package__:
    from .ipad4_pipeline import frames
else:
    from ipad4_pipeline import frames


def box_reference(log):
    rows = [dict(re.findall(r'(\w+)=(\S+)', line))
            for line in log.splitlines() if '[BOX4]' in line]
    if len(rows) != 48:
        raise ValueError('Expected 12 complete BOX4 groups')
    values = [[], []]
    hits = []
    for i, row in enumerate(rows):
        frame = (i//4+1)*40
        packed = (0,1,1,0)[i%4]
        us = float(row['us'])
        if (int(row['frame']) != frame or int(row['count']) != 771 or
                int(row['total']) != frame*771 or int(row['mismatch']) or
                int(row['packed']) != packed or not math.isfinite(us) or us <= 0 or
                not 0 <= int(row['hits']) <= 771 or row['hits'] != rows[i-i%4]['hits']):
            raise ValueError('Inconsistent BOX4 sample')
        hits.append(int(row['hits']))
        values[packed].append(us)
    return dict(unit='us/batch', scalar=median(values[0]), neon=median(values[1]),
                visible_range=[min(hits),max(hits)])


def driver_reference(log):
    pairs = frames(log)
    if len(pairs) != 960 or '[SKIN CHECK] verified=128' not in log:
        raise ValueError('Missing driver verification')
    times = [0,0]
    vertices = [0,0]
    for g, _ in pairs:
        mode = int(g['id']%4 in (1,2))
        if g['neon'] != mode or not 0 <= g['skin'] <= g['drivers'] or g['posed'] < 0:
            raise ValueError('Invalid driver sample')
        times[mode] += g['skin']
        vertices[mode] += g['posed']
    if min(*times,*vertices) <= 0:
        raise ValueError('Missing driver samples')
    return dict(unit='ns/vertex', scalar=times[0]*1000/vertices[0], neon=times[1]*1000/vertices[1])


def references(root):
    for session, reader in [('1797942128-15609', box_reference), ('1797942322-15841', box_reference),
                            ('1797968484-25016', driver_reference)]:
        path = root/session/'session.log'
        if path.is_file():
            data = reader(path.read_text(errors='replace'))
            yield dict(session=session, ratio=data['scalar']/data['neon'], **data)
