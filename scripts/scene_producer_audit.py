"""Find candidate queue writers in lifted x86 and report independent race counters."""
import argparse
import json
from pathlib import Path
import re

from scene_loop_audit import summarize

FUNCTION = re.compile(rb'^void sub_([0-9A-F]{8})\(void\) \{', re.M)
INSTRUCTION = re.compile(rb'/\* 0x([0-9A-F]{8}): (.*?) \*/')
CAPACITY = re.compile(rb'cmp (\w+), dword ptr \[(\w+) \+ 8\]')
SORT = re.compile(r'\[FO2 SORT\] mode=native queues=(\d+) records=(\d+) declined=(\d+) direct=(\d+) fallback=(\d+)')
VIEWS = re.compile(r'\[FO2 VIEWS\] primary=(\d+) secondary=(\d+) multi=(\d+) invalid=(\d+)')


def producer_samples(text):
    return [{key: int(value) for key, value in re.findall(r'(\w+)=(\d+)', line)}
            for line in text.splitlines() if '[FO2 PRODUCER]' in line]


def check_visibility(text, samples, native):
    camera_checks = ('matrices', 'frusta', 'scales', 'drawChecks')
    fields = {'sectors', 'sectorChecks', 'sectorNative', 'missing', 'reused', 'changes', 'decoded',
              'auxiliary', 'indexPlans', 'indexWrites', 'indexChecks', 'dirtyViews', 'refitted', 'vacant', 'spheres',
              'cameras', *camera_checks, 'drawDiffs', 'packetChecks', 'views', 'native', 'compared', 'invalid', 'mismatches', 'static', 'moving', 'visited', 'masked',
              'dispatched', 'flagged', 'queries', 'completed', 'hits', 'checked', 'formats'}
    rows = [{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', line)}
            for line in text.splitlines() if '[FO2 VISIBILITY]' in line]
    aux = [{k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', line)}
           for line in text.splitlines() if '[FO2 AUX]' in line]
    if not rows or len(rows) != len(samples) or len(aux) != len(rows):
        return False
    previous = {}
    last_aux = {}
    for row, queue, camera in zip(rows, samples, aux):
        if not {'mixed', 'partitions', 'empty', 'checks', 'writes', 'pairs', 'depths'} <= camera.keys():
            return False
        visits = camera['mixed'] + camera['partitions']
        if (camera['mixed'] != row.get('auxiliary') or
                visits + row.get('views', 0) != row.get('sectors') or
                camera['checks'] != (0 if native else visits) or
                camera['writes'] != (visits if native else 0) or
                camera['depths'] - last_aux.get('depths', 0) > camera['pairs'] - last_aux.get('pairs', 0) or
                any(camera[k] < last_aux.get(k, 0) for k in camera)):
            return False
        last_aux = camera
        if (not fields <= row.keys() or row['invalid'] or row['mismatches'] or
                row['views'] != queue['views'] or row['views'] != previous.get('views', 0) + 120 or
                row['sectors'] - previous.get('sectors', 0) < row['indexPlans'] - previous.get('indexPlans', 0) or
                row['sectorNative'] != (row['sectors'] if native else 0) or
                row['sectorChecks'] != (0 if native else row['sectors']) or
                row['missing'] + row['reused'] + row['changes'] != row['sectors'] or
                row['decoded'] - previous.get('decoded', 0) >
                sum(row[k] - previous.get(k, 0) for k in (('changes',) if native else ('changes', 'reused'))) or
                row['indexPlans'] != row['views'] + row['auxiliary'] or
                row['indexWrites'] != (row['indexPlans'] if native else 0) or
                row['indexChecks'] != (0 if native else row['indexPlans']) or
                row['dirtyViews'] > row['indexPlans'] or
                row['spheres'] - previous.get('spheres', 0) < row['refitted'] - previous.get('refitted', 0) or
                row['cameras'] != row['views'] or row['drawDiffs'] or
                any(row[k] != row['compared'] for k in camera_checks) or
                (native and row['packetChecks']) or
                row['completed'] != row['native'] or row['dispatched'] != row['static'] + row['moving'] or
                row['checked'] != (0 if native else row['queries']) or
                row['formats'] > 63 or previous.get('formats', 0) & ~row['formats'] or
                row['hits'] - previous.get('hits', 0) > row['queries'] - previous.get('queries', 0) or
                not row['queries'] <= row['flagged'] <= row['dispatched'] or
                (native and row['dispatched'] != sum(queue.get(k, 0) for k in ('nodes', 'surfaces', 'instances', 'trees'))) or
                row['native'] != (row['views'] if native else 0) or
                row['compared'] != (0 if native else row['views']) or
                any(row[k] < previous.get(k, 0) for k in fields)):
            return False
        previous = row
    return (native or previous['packetChecks'] > 0) and all(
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


def node_samples(text):
    rows = []
    for line in text.splitlines():
        if '[FO2 NODES]' not in line:
            continue
        fields = dict(re.findall(r'(\w+)=(\d+)', line.split(' lod=')[0]))
        lod = re.search(r' lod=(\d+),(\d+),(\d+)\b', line)
        required = 'visits regular hidden local other invalid empty filtered full predicted actual mismatches meshes bounded views covered unmatched draws'
        if not lod or not set(required.split()).issubset(fields):
            raise ValueError('Incomplete node mirror report')
        row = {key: int(value) for key, value in fields.items()}
        row['lod'] = tuple(map(int, lod.groups()))
        rows.append(row)
    return rows


def selection_samples(text):
    rows = []
    pending = None
    for line in text.splitlines():
        if '[FO2 SELECTION]' in line:
            if pending is not None:
                raise ValueError('Missing end of track report')
            pending = {key: int(v) for key, v in re.findall(r'(\w+)=(\d+)', line)}
            if not {'views', 'invalid', 'mismatches', 'wrongKeys', 'skipped'} <= pending.keys():
                raise ValueError('Incomplete selection counters')
            pending['other'] = {}
        elif pending is not None:
            if '[FO2 INSTANCES]' in line:
                fields = dict(re.findall(r'(\w+)=(\d+)', line.split(' lod=')[0]))
                lod = re.search(r' lod=(\d+),(\d+),(\d+)\b', line)
                required = {'views', 'instances', 'empty', 'invalid', 'predicted', 'matched'}
                if 'instances' in pending or not lod or not required <= fields.keys():
                    raise ValueError('Incomplete instance report')
                pending['instances'] = {key: int(v) for key, v in fields.items()}
                pending['instances']['lod'] = tuple(map(int, lod.groups()))
                pending['instances']['slots'] = {}
            elif '[FO2 PRIMARY]' in line:
                data = {key: int(v) for key, v in re.findall(r'(\w+)=(\d+)', line)}
                if 'primary' in pending or not {'views', 'invalid', 'predicted', 'matched', 'sorted', 'declined'} <= data.keys():
                    raise ValueError('Invalid primary queue report')
                pending['primary'] = data
            elif '[FO2 VEHICLES]' in line:
                data = {key: int(v) for key, v in re.findall(r'(\w+)=(\d+)', line)}
                fields = 'views invalid sources emptyA emptyB projections actual4 matched4 drivers actual17 matched17 bones'
                if 'vehicles' in pending or not set(fields.split()) <= data.keys():
                    raise ValueError('Invalid vehicle report')
                pending['vehicles'] = data
            elif '[FO2 TREE LOD]' in line:
                data = {key: int(v) for key, v in re.findall(r'(\w+)=(\d+)', line)}
                if 'foliage' in pending or not {'views', 'invalid', 'near', 'blended', 'far', 'rejected'} <= data.keys():
                    raise ValueError('Invalid tree LOD report')
                pending['foliage'] = dict(data, slots={})
            elif '[FO2 TREE INPUT]' in line:
                match = re.search(r'slot=(\d+) records=(\d+)', line)
                if not match:
                    raise ValueError('Malformed tree input')
                slot, count = map(int, match.groups())
                inputs = pending.setdefault('tree_inputs', {})
                if not 10 <= slot <= 16 or slot in inputs:
                    raise ValueError('Invalid tree input slot')
                inputs[slot] = count
            elif '[FO2 TREE SLOT]' in line:
                match = re.search(r'slot=(\d+) predicted=(\d+) actual=(\d+) matched=(\d+)', line)
                if not match or 'foliage' not in pending:
                    raise ValueError('Incomplete tree slot report')
                slot, predicted, actual, matched = map(int, match.groups())
                slots = pending['foliage']['slots']
                if not 10 <= slot <= 16 or slot in slots:
                    raise ValueError('Invalid tree slot')
                slots[slot] = dict(predicted=predicted, actual=actual, matched=matched)
            elif '[FO2 TRACK VIEW]' in line:
                kind = re.search(r'kind=(track|trees)\b', line)
                if not kind or kind[1] in pending:
                    raise ValueError('Invalid track group')
                pending[kind[1]] = {key: int(v) for key, v in re.findall(r'(\w+)=(\d+)', line)}
            elif '[FO2 OTHER]' in line or '[FO2 INSTANCE SLOT]' in line:
                target = pending['other'] if '[FO2 OTHER]' in line else pending.get('instances', {}).get('slots')
                match = re.search(r'slot=(\d+) records=(\d+)', line)
                if not match:
                    raise ValueError('Malformed track slot')
                slot, count = map(int, match.groups())
                if target is None or slot >= 20 or slot in target:
                    raise ValueError('Invalid track slot')
                target[slot] = count
            elif '[FO2 NODES]' in line:
                rows.append(pending)
                pending = None
    if pending is not None:
        raise ValueError('Incomplete track report')
    return rows


def check_instances(sample, case):
    # The race suite must exercise this producer and leave no unexplained
    # entries in the two target slots, even if a visible node is skipped.
    data = sample.get('instances')
    if not data or data['empty'] > data['instances'] or not data['slots'].get(1):
        return False
    if case == 'stunt' and not data['slots'].get(6):
        return False
    return not any(sample['other'].get(i) for i in (1, 6))


def check_selection(sample, nodes):
    if (sample['views'] != nodes['views'] or sample['invalid'] or sample['mismatches'] or sample['wrongKeys']):
        return False
    total = sum(sample['other'].values())
    if 'primary' in sample:
        data = sample['primary']
        if 'consumed' in data or 'shadowViews' in data:
            if (data.get('consumed') != data['sorted'] or not 0 <= data.get('shadowViews', -1) <= data['views']
                    or (data['shadowViews'] and not data['consumed'])):
                return False
        if (data['views'] != sample['views'] or data['invalid'] or data['declined'] or
                not data['predicted'] == data['matched'] == nodes['draws'] or data['sorted'] > data['matched']):
            return False
    if 'vehicles' in sample:
        data = sample['vehicles']
        if (data['views'] != sample['views'] or data['invalid'] or
                not data['projections'] == data['actual4'] == data['matched4'] or
                not data['drivers'] == data['actual17'] == data['matched17'] or
                not data['drivers'] <= data['bones'] <= 54 * data['drivers'] or
                max(data['emptyA'], data['emptyB']) > data['sources'] or
                data['projections'] > 2 * data['sources'] - data['emptyA'] - data['emptyB']):
            return False
        # The writer hook already accounts for drivers in nodes.covered.
        total += data['matched4']
    if 'instances' in sample:
        data = sample['instances']
        if (data['views'] != sample['views'] or data['invalid'] or data['instances'] != sum(data['lod']) or
                data['predicted'] != data['matched'] or data['matched'] != sum(data['slots'].values())):
            return False
        total += data['matched']
    if 'foliage' in sample:
        data = sample['foliage']
        slots = data['slots']
        if (data['views'] != sample['views'] or data['invalid'] or set(slots) != set(range(10, 17)) or
                any(not row['predicted'] == row['actual'] == row['matched'] for row in slots.values())):
            return False
        primary = sample.get('primary')
        if 'tree_inputs' in sample:
            if not primary or sample['tree_inputs'] != {
                    i: row['matched'] if primary['sorted'] else 0 for i, row in slots.items()}:
                return False
        if primary and primary['sorted'] and primary['sorted'] + sum(
                row['matched'] for row in slots.values()) != primary['matched']:
            return False
        if data['far'] + data['blended'] != slots[15]['matched'] + slots[16]['matched']:
            return False
        # The resident surface audit already owns trunks and leaves.
        if not {'queued', 'duplicates'} <= sample.get('trees', {}).keys():
            return False
        if (sum(slots[i]['matched'] for i in range(10, 13)) !=
                sample['trees']['queued'] + sample['trees']['duplicates']):
            return False
        total += sum(slots[i]['matched'] for i in range(13, 17))
    for name in ('track', 'trees'):
        group = sample.get(name)
        if not group or not {'surfaces', 'queued', 'visible', 'shared', 'duplicates'} <= group.keys():
            return False
        if not (group['shared'] <= min(group['queued'], group['visible']) and
                max(group['queued'], group['visible']) <= group['surfaces']):
            return False
        total += group['queued'] + group['duplicates']
    return total == nodes['unmatched'] and sample['track']['shared'] > 0


def race(text):
    report = summarize(text)
    samples = SORT.findall(text)
    views = VIEWS.findall(text)
    if not report['frames'] or not samples or not views or '[FO2 SORT] mode=verify' in text:
        raise ValueError('Expected native race with loop, sort and view diagnostics')
    nodes = node_samples(text)
    selection = selection_samples(text)
    return dict(last_selection=selection[-1] if selection else None,
                last_nodes=nodes[-1] if nodes else None, frames=report['frames'], entries=report['entries'], guest=sum(report['guest'].values()),
                ranges=report['ranges'], declined_ranges=report['declined'],
                outside=report['accepted_scopes'][21],
                last_sort=dict(zip(('queues', 'records', 'declined', 'direct', 'fallback'), map(int, samples[-1]))),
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
