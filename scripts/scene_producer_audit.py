"""Find candidate queue writers in lifted x86 and report independent race counters."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

from scene_loop_audit import summarize

FUNCTION = re.compile(rb'^void sub_([0-9A-F]{8})\(void\) \{', re.M)
INSTRUCTION = re.compile(rb'/\* 0x([0-9A-F]{8}): (.*?) \*/')
CAPACITY = re.compile(rb'cmp (\w+), dword ptr \[(\w+) \+ 8\]')
SORT = re.compile(r'\[FO2 SORT\] mode=native queues=(\d+) records=(\d+) groups=(\d+) direct=(\d+)\b')


def native_sorts(text):
    rows = [tuple(map(int, row)) for row in SORT.findall(text)]
    if not rows or len(rows) != text.count('[FO2 SORT]') or not rows[-1][0]:
        return []
    if any(not (queues <= groups == direct <= records) for queues, records, groups, direct in rows):
        return []
    return rows


OLD_SORT = re.compile(r'\[FO2 SORT\] mode=native queues=(\d+) records=(\d+) declined=(\d+) direct=(\d+) fallback=(\d+)')
VIEWS = re.compile(r'\[FO2 VIEWS\] primary=(\d+) secondary=(\d+) multi=(\d+) invalid=(\d+)')


def producer_samples(text):
    return [{key: int(value) for key, value in re.findall(r'(\w+)=(\d+)', line)}
            for line in text.splitlines() if '[FO2 PRODUCER]' in line]


def check_visibility(text, samples):
    fields = {'sectors', 'sectorNative', 'missing', 'reused', 'changes', 'decoded',
              'auxiliary', 'indexPlans', 'indexWrites', 'dirtyViews', 'refitted', 'vacant', 'spheres',
              'cameras', 'views', 'native', 'static', 'moving', 'visited', 'masked',
              'dispatched', 'flagged', 'queries', 'completed', 'hits', 'formats'}
    rows = [{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', line)}
            for line in text.splitlines() if '[FO2 VISIBILITY]' in line]
    aux = [{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', line)}
           for line in text.splitlines() if '[FO2 AUX]' in line]
    if not rows or len(rows) != len(samples) or len(aux) != len(rows):
        return False
    previous = {}
    last_aux = {}
    for row, queue, camera in zip(rows, samples, aux):
        if not {'mixed', 'partitions', 'empty', 'completed', 'pairs', 'depths', 'objects', 'records'} <= camera.keys():
            return False
        if 'attempted' in camera or 'dropped' in camera:
            if (not {'attempted', 'dropped'} <= camera.keys() or
                    camera['attempted'] != camera['records'] + camera['dropped']):
                return False
        visits = camera['mixed'] + camera['partitions']
        if (camera['mixed'] != row.get('auxiliary') or
                visits + row.get('views', 0) != row.get('sectors') or
                camera['completed'] != visits + camera['empty'] or
                camera['objects'] != camera['pairs'] - camera['depths'] or
                camera['depths'] - last_aux.get('depths', 0) > camera['pairs'] - last_aux.get('pairs', 0) or
                any(camera[k] < last_aux.get(k, 0) for k in camera)):
            return False
        last_aux = camera
        if (not fields <= row.keys() or
                row['views'] != queue['views'] or row['views'] != previous.get('views', 0) + 120 or
                row['sectors'] - previous.get('sectors', 0) < row['indexPlans'] - previous.get('indexPlans', 0) or
                row['sectorNative'] != row['sectors'] or
                row['missing'] + row['reused'] + row['changes'] != row['sectors'] or
                row['decoded'] - previous.get('decoded', 0) >
                row['changes'] - previous.get('changes', 0) or
                row['indexPlans'] != row['views'] + row['auxiliary'] or
                row['indexWrites'] != row['indexPlans'] or
                row['dirtyViews'] > row['indexPlans'] or
                row['spheres'] - previous.get('spheres', 0) < row['refitted'] - previous.get('refitted', 0) or
                row['cameras'] != row['views'] or
                row['completed'] != row['native'] or row['dispatched'] != row['static'] + row['moving'] or
                row['formats'] > 63 or previous.get('formats', 0) & ~row['formats'] or
                row['hits'] - previous.get('hits', 0) > row['queries'] - previous.get('queries', 0) or
                not row['queries'] <= row['flagged'] <= row['dispatched'] or
                (row['dispatched'] != sum(queue.get(k, 0) for k in ('nodes', 'surfaces', 'instances', 'trees'))) or
                row['native'] != row['views'] or
                any(row[k] < previous.get(k, 0) for k in fields)):
            return False
        previous = row
    return all(
        previous[k] for k in ('static', 'moving', 'visited', 'hits', 'formats'))


def check_producer(samples, case):
    writers = ('nodes', 'surfaces', 'instances', 'trees', 'projectors')
    trees = tuple(f'slot{i}' for i in range(10, 17))
    required = {'views', 'invalid', 'declined', 'sorted', 'produced', 'consumed', 'shadowViews', *writers, *trees}
    previous = {}
    for row in samples:
        if (not required <= row.keys() or row['invalid'] or row['declined'] or
                row['views'] != previous.get('views', 0) + 120 or
                any(row[k] < previous.get(k, 0) for k in required) or
                not 0 < row['shadowViews'] <= row['views'] or
                not row['sorted'] == row['consumed'] > 0 or
                row['consumed'] + sum(row[k] for k in trees) != row['produced']):
            return False
        previous = row
    return bool(samples) and all(previous[k] for k in writers) and (
        case != 'rocket' or all(previous[k] for k in trees))


def writers(source):
    """Match end/capacity checks followed by a 16-byte advance and end store."""
    parts = FUNCTION.split(source)
    for name, body in zip(parts[1::2], parts[2::2]):
        if b', 0x10 */' not in body or b' + 8] */' not in body:
            continue
        # The lifter may emit several operations with the same x86 comment.
        ops = list(dict(INSTRUCTION.findall(body)).items())
        for i, (pc, op) in enumerate(ops):
            match = CAPACITY.fullmatch(op)
            if not match:
                continue
            end, base = match.groups()
            field = b'dword ptr [' + base + b' + 4]'
            if not any(ins == b'mov ' + end + b', ' + field for _, ins in ops[max(0, i-6):i]):
                continue
            for j in range(i+1, min(i+22, len(ops))):
                addr, store = ops[j]
                if store.startswith(b'mov ' + field + b', '):
                    reg = store.split(b', ')[1]
                    if any(ins == b'add ' + reg + b', 0x10' for _, ins in ops[i+1:j]):
                        yield dict(function=name.decode(), capacity=pc.decode(), publish=addr.decode())
                    break


def frame_memory(text):
    """Match producer high-water marks with the consumer's frame IDs."""
    def rows(label):
        for line in re.findall(r'\[FO2 ' + label + r'\] ([^\n]+)\n', text):
            yield {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', line)}

    sizes = list(rows('PASS SIZES'))
    frames = list(rows('FRAME MEMORY'))
    if len(sizes) != 1 or not frames:
        raise ValueError('Missing frame memory audit')
    racing = {int(f) for f in re.findall(r'\[FO2 D3D9\] frame=(\d+) race\b', text)}
    for number, row in enumerate(frames, 1):
        if (row['frame'] != number or not row['arena'] <= row['pair'] <= row['reserved']
                or row['passes'] > row['meshes'] or row['packets'] > row['objects']
                or row['payload'] < sizes[0]['group']*row['packets'] + sizes[0]['object']*row['objects']):
            raise ValueError(f'Inconsistent memory sample at {number}')

    def summarize(samples):
        peaks = {key: max(row[key] for row in samples)
                 for key in ('arena', 'pair', 'reserved', 'payload', 'objects', 'passes', 'meshes')}
        return dict(frames=len(samples), peak=peaks, rollovers=sum(r['rollovers'] for r in samples))

    race = [row for row in frames if row['frame'] in racing]
    return dict(sizes=sizes[0], all=summarize(frames), race=summarize(race) if race else None)


def check_hdr_handoff(text):
    """Impact must keep the native pass throughout the race, including partial windows."""
    frames = {}
    pattern = re.compile(
        r'\[FO2 HDR FRAME\] frame=(\d+) race=([01]) scheduled=([01]) bypassed=([01]) seeded=([01]) '
        r'candidate=(\d+) seed=(\d+) lit=([01]) target=0x[0-9a-f]+ size=(\d+)x(\d+) camera=')
    for line in text.splitlines():
        if '[FO2 HDR FRAME]' not in line:
            continue
        row = pattern.search(line)
        if not row:
            return False
        frame, race, scheduled, bypassed, seeded, candidate, seed, lit, width, height = map(int, row.groups())
        if (frame in frames or scheduled != bool(candidate) or seeded != bool(seed)
                or bypassed != (race and scheduled) or seeded != bypassed
                or (seeded and (not lit or seed < candidate or not width or not height))):
            return False
        frames[frame] = (scheduled, bypassed, seeded)
    windows = re.findall(r'\[FO2 HDR WINDOW\] frame=(\d+) scheduled=(\d+) claims=(\d+) seeds=(\d+) misses=(\d+)', text)
    for row in windows:
        end, scheduled, claims, seeds, misses = map(int, row)
        actual = [frames.get(i, (0, 0, 0)) for i in range(end-119, end+1)]
        if misses or tuple(map(sum, zip(*actual))) != (scheduled, claims, seeds):
            return False
    return (bool(windows) and any(seed for _, _, seed in frames.values())
            and not re.search(r'\[FO2 POST\] calls=.*retained=[1-9]', text)
            and '[FO2 HDR MISS]' not in text and 'restoring guest postprocessing' not in text)


def pass_inputs(text):
    """Match producer windows to the prior arena after its Present fence."""
    def rows(label):
        return [dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', line))
                for line in re.findall(r'\[FO2 ' + label + r'\] [^\n]*', text)]

    hdr = rows('HDR WINDOW')
    entries = rows('PASS ENTRY')
    checks = rows('MESH PASS')
    sync = rows('MESH SYNC')
    projected = rows('PROJECTION ENTRY')
    compared = rows('PROJECTION PASS')
    traversals = rows('TWO PASS ENTRY')
    resolved = rows('TWO PASS CHECK')
    drivers = rows('DRIVER ENTRY')
    skin = rows('DRIVER CHECK')
    groups = rows('GROUP CHECK')
    packets = rows('GROUP FIFO')
    singles = rows('SINGLE CHECK')
    screens = rows('SCREEN CHECK')
    sprite_entries = rows('SPRITE ENTRY')
    sprite_checks = rows('SPRITE CHECK')
    water_entries = rows('WATER ENTRY')
    water_checks = rows('WATER CHECK')
    fifo = rows('SCENE FIFO')
    inputs = rows('PASS INPUTS')
    routes = re.findall(r'\[FO2 PASS INPUTS\] frame=\d+ route=(\w+)', text)
    if not hdr or not len(hdr) <= len(entries) <= len(hdr)+1:
        raise ValueError('Missing pass or HDR window')
    result = dict(windows=0, meshes=0, group=Counter(), single=Counter(), claims=0, seeds=0, misses=0)
    for i, gate in enumerate(hdr):
        frame = 120*(i+1)
        if (gate.get('frame') != frame or entries[i].get('frame') != frame or i >= len(fifo)
                or 'meshes' not in entries[i] or entries[i]['meshes'] != fifo[i].get('meshes')
                or routes[2*i:2*i+2] != ['group', 'single']
                or not {'claims', 'seeds', 'scheduled', 'misses'} <= gate.keys()
                or not gate['misses'] <= gate['claims'] <= gate['scheduled'] <= 120
                or not gate['claims'] - gate['misses'] <= gate['seeds'] <= 120):
            raise ValueError(f'Inconsistent pass window at {frame}')
        # Older archived traces predate the MeshScene switch.
        if checks or sync:
            if (i >= len(checks) or i >= len(sync) or checks[i].get('frame') != frame
                    or checks[i].get('checked') != entries[i]['meshes']
                    or sync[i].get('frame') != frame or 'queries' not in sync[i]):
                raise ValueError(f'Inconsistent MeshScene coverage at {frame}')
            result['checked'] = result.get('checked', 0) + checks[i]['checked']
            result['queries'] = result.get('queries', 0) + sync[i]['queries']
        if projected or compared:
            if (i >= len(projected) or i >= len(compared) or projected[i].get('frame') != frame
                    or projected[i] != compared[i] or not {'shadow', 'modulate'} <= projected[i].keys()
                    or projected[i]['shadow'] + projected[i]['modulate'] > fifo[i].get('objects', 0)):
                raise ValueError(f'Inconsistent projection coverage at {frame}')
            for key in ('shadow', 'modulate'):
                result[key] = result.get(key, 0) + projected[i][key]
        if traversals or resolved:
            if (i >= len(traversals) or i >= len(resolved) or traversals[i].get('frame') != frame
                    or traversals[i] != resolved[i] or 'reverse' not in traversals[i]
                    or traversals[i]['reverse'] != traversals[i].get('forward')
                    or 2 * traversals[i]['reverse'] > fifo[i].get('objects', 0)):
                raise ValueError(f'Inconsistent two-pass coverage at {frame}')
            result['pairs'] = result.get('pairs', 0) + resolved[i]['reverse']
        if drivers or skin:
            keys = ('drivers', 'masks', 'poses', 'bones')
            if (i >= len(drivers) or i >= len(skin) or drivers[i].get('frame') != frame
                    or drivers[i] != skin[i] or not set(keys) <= skin[i].keys()
                    or not skin[i]['poses'] <= skin[i]['bones'] <= 54 * skin[i]['poses']
                    or not skin[i]['poses'] <= skin[i]['drivers'] + skin[i]['masks']
                    <= fifo[i].get('objects', 0) + fifo[i].get('singles', 0)):
                raise ValueError(f'Inconsistent driver coverage at {frame}')
            for key in keys:
                result[key] = result.get(key, 0) + skin[i][key]
        if groups:
            if (i >= len(groups) or i >= len(packets) or groups[i].get('frame') != frame
                    or groups[i].get('checked') != fifo[i].get('objects')
                    or not 0 <= groups[i].get('fallback', -1) <= groups[i]['checked']
                    or 'published' not in groups[i] or groups[i]['published'] != packets[i].get('groupPackets')
                    or not {'rasterKeys', 'samplerKeys'} <= groups[i].keys()):
                raise ValueError(f'Inconsistent group coverage at {frame}')
            for field, key in (('checked', 'groupChecks'), ('fallback', 'groupFallbacks'),
                               ('published', 'publications'), ('rasterKeys', 'rasterKeys'),
                               ('samplerKeys', 'samplerKeys')):
                result[key] = result.get(key, 0) + groups[i][field]
        if singles:
            if (i >= len(singles) or singles[i].get('frame') != frame
                    or 'checked' not in singles[i] or singles[i]['checked'] != fifo[i].get('singles')
                    or not 0 <= singles[i].get('fallback', -1) <= singles[i]['checked']):
                raise ValueError(f'Inconsistent single coverage at {frame}')
            for field, key in (('checked', 'singleChecks'), ('fallback', 'singleFallbacks')):
                result[key] = result.get(key, 0) + singles[i][field]
            if gate['claims'] == 120:
                result['raceSingleFallbacks'] = result.get('raceSingleFallbacks', 0) + singles[i]['fallback']
        if screens:
            keys = ('frontend', 'hud', 'overlays', 'visibility')
            if (i >= len(screens) or i >= len(singles) or screens[i].get('frame') != frame
                    or not set(keys) <= screens[i].keys()
                    or sum(screens[i][k] for k in keys) + singles[i]['fallback'] > singles[i]['checked']):
                raise ValueError(f'Inconsistent screen coverage at {frame}')
            for key in keys:
                result[key] = result.get(key, 0) + screens[i][key]
        if sprite_entries or sprite_checks:
            keys = ('candidates', 'sprites', 'additive', 'alpha', 'strips')
            if i >= len(sprite_entries) or i >= len(sprite_checks):
                raise ValueError(f'Missing sprite coverage at {frame}')
            entry, seen = sprite_entries[i], sprite_checks[i]
            total = fifo[i].get('objects', 0) + fifo[i].get('singles', 0)
            if (entry.get('frame') != frame or seen.get('frame') != frame
                    or not set(keys) <= seen.keys() or seen['candidates'] != entry.get('candidates')
                    or max(seen['candidates'], seen['sprites']) > total
                    or max(seen['additive'] + seen['alpha'], seen['strips']) > seen['sprites']):
                raise ValueError(f'Inconsistent sprite coverage at {frame}')
            for key in keys:
                result[key] = result.get(key, 0) + seen[key]
        if water_entries or water_checks:
            if i >= len(water_entries) or i >= len(water_checks):
                raise ValueError(f'Missing water coverage at {frame}')
            entry, seen = water_entries[i], water_checks[i]
            if (entry.get('frame') != frame or seen.get('frame') != frame
                    or not {'checked', 'pools', 'bases'} <= seen.keys()
                    or seen['checked'] != entry.get('requested')
                    or seen['pools'] != seen['checked'] or seen['bases'] > seen['pools']
                    or seen['checked'] > fifo[i].get('objects', 0) + fifo[i].get('singles', 0)):
                raise ValueError(f'Inconsistent water coverage at {frame}')
            for key in ('pools', 'bases'):
                result[key] = result.get(key, 0) + seen[key]
        # A window can straddle the menu and the race. Keep only full HDR
        # windows for the inheritance census, but check every handoff.
        for key in ('claims', 'seeds', 'misses'):
            result[key] += gate[key]
        for j, (route, field) in enumerate((('group', 'objects'), ('single', 'singles'))):
            row = inputs[2*i+j]
            if (row.pop('frame', None) != frame or 'draws' not in row or row['draws'] != fifo[i].get(field)
                    or not {'textures', 'clears', 'programs', 'layout', 'geometry', 'raster',
                            'sampling', 'noSlices', 'unbinds'} <= row.keys()
                    or row['textures'] + row['clears'] > row['draws']*16):
                raise ValueError(f'Inconsistent {route} inputs at {frame}')
            if gate['claims'] == 120:
                result[route].update(row)
        if gate['claims'] == 120:
            result['windows'] += 1
            result['meshes'] += entries[i]['meshes']
    return result


def race(text):
    report = summarize(text)
    samples = SORT.findall(text) or OLD_SORT.findall(text)
    views = VIEWS.findall(text)
    if not report['frames'] or not samples or not views or '[FO2 SORT] mode=verify' in text:
        raise ValueError('Expected native race with loop, sort and view diagnostics')
    producers = producer_samples(text)
    aux = [dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', line))
           for line in text.splitlines() if '[FO2 AUX]' in line]
    fields = ('queues', 'records', 'groups', 'direct') if len(samples[-1]) == 4 else (
        'queues', 'records', 'declined', 'direct', 'fallback')
    return dict(memory=frame_memory(text) if '[FO2 FRAME MEMORY]' in text else None,
                pass_inputs=pass_inputs(text) if '[FO2 HDR WINDOW]' in text and '[FO2 SCENE FIFO]' in text else None,
                dependencies=report['dependencies'], last_aux=aux[-1] if aux else None,
                last_producer=producers[-1] if producers else None,
                frames=report['frames'], entries=report['entries'], guest=sum(report['guest'].values()),
                ranges=report['ranges'], declined_ranges=report['declined'],
                outside=sum(report['accepted_scopes'][slot] for slot in (21, 22, 23)),
                other=report['accepted_scopes'][21], overlays=report['accepted_scopes'][22],
                standalone_meshes=report['accepted_scopes'][23],
                last_sort=dict(zip(fields, map(int, samples[-1]))),
                last_views=dict(zip(('primary', 'secondary', 'multi', 'invalid'), map(int, views[-1]))))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--generated', type=Path)
    parser.add_argument('logs', type=Path, nargs='*')
    args = parser.parse_args()
    result = {}
    if args.generated:
        files = sorted(args.generated.glob('recomp_????.c'))
        if not files:
            parser.error('No lifted recomp_????.c files found')
        result['candidate_writers'] = [row for path in files for row in writers(path.read_bytes())]
    if args.logs:
        result['races'] = {str(path): race(path.read_text(errors='replace')) for path in args.logs}
    if not result:
        parser.error('Supply --generated or race logs')
    print(json.dumps(result, indent=2))
