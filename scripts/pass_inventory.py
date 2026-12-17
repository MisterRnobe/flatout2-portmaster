"""Inspect a Metal pass trace without rescheduling any game commands."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
from dataclasses import dataclass, field
import json
from pathlib import Path
import re


@dataclass
class Pass:
    name: str
    samples: set
    loads: set
    writes: set
    tags: list
    buffers: set = field(default_factory=set)
    pages: dict = field(default_factory=dict)


def frames(lines):
    pattern = re.compile(r'\[FO2 PASS INVENTORY\] frame=(\d+) race=([01]) count=(\d+) (.*)')
    for line in lines:
        if '[FO2 PASS INVENTORY]' not in line:
            continue
        match = pattern.search(line)
        if not match:
            raise ValueError('Malformed pass inventory header')
        frame, race, count, data = match.groups()
        events = []
        for record in data.split(';') if data else ():
            name, samples, loads, writes, tags, *extra = record.split('|')
            if len(extra) > 2:
                raise ValueError('Malformed pass buffer list')
            buffers = set(map(int, filter(None, extra[0].split(',')))) if extra else set()
            resources = [set(map(int, filter(None, field.split(',')))) for field in (samples, loads, writes)]
            pages = {}
            if len(extra) == 2:
                for item in filter(None, extra[1].split(',')):
                    page, *ids = map(int, item[1:].split(':'))
                    if (item[0] not in 'RW' or page <= 0 or page in pages or not ids or
                            len(set(ids)) != len(ids) or not buffers.issuperset(ids)):
                        raise ValueError(f'Invalid upload page at frame {frame}')
                    pages[page] = (item[0] == 'W', ids)
            events.append(Pass(name, *resources, list(filter(None, tags.split(','))), buffers, pages))
        if len(events) != int(count):
            raise ValueError(f'Incomplete pass inventory at frame {frame}')
        # Buffers and images occupy the same ID space, but each ID has
        # exactly one kind for the entire frame.
        images, storage = set(), set()
        owners = {}
        for index, event in enumerate(events):
            for page, (_, ids) in event.pages.items():
                for resource in ids:
                    published = index and events[index-1].name == 'cpu-upload' and resource in events[index-1].writes
                    if (resource not in owners) != bool(published) or owners.setdefault(resource, page) != page:
                        raise ValueError(f'Invalid range publication at frame {frame}')
            images.update(event.samples, event.loads)
            storage.update(event.buffers)
            if event.name == 'cpu-upload':
                if (not event.writes or event.samples or event.loads or event.buffers or
                        index + 1 == len(events) or not event.writes <= events[index + 1].buffers):
                    raise ValueError(f'Unconsumed CPU upload at frame {frame}')
                storage.update(event.writes)
            else:
                images.update(event.writes)
        if images & storage:
            raise ValueError(f'Conflicting buffer and image IDs at frame {frame}')
        yield int(frame), 'race' if race == '1' else 'frontend', events


def dependencies(events):
    """Emit (hazard, source pass, destination pass, resource) for one frame.

    An attachment load reads the prior version before the same pass writes.
    Readers since the last write must finish before an overwrite. -1 denotes
    external data, including previous-frame outputs and uploaded assets.
    """
    writers = {}
    readers = defaultdict(set)
    for index, event in enumerate(events):
        for key in sorted(event.samples | event.loads | event.buffers):
            yield 'RAW', writers.get(key, -1), index, key
            if key not in event.writes:
                readers[key].add(index)
        for key in sorted(event.writes):
            if key in writers:
                yield 'WAW', writers[key], index, key
            for reader in sorted(readers.pop(key, ())):
                yield 'WAR', reader, index, key
            writers[key] = index


def capture_lines(text, stopped=False):
    """The scenario runner may stop the process during its last fprintf."""
    lines = text.splitlines()
    if not stopped or not lines:
        return lines, False
    if text.endswith('\n'):
        # The device audit and live summary use two separate writes. A
        # deliberate stop can land between them. Validate the complete
        # pair first and only trim a final record in a three-line trace.
        if (len(lines) >= 3 and lines[-1].startswith('[FO2 FRAME PLAN]') and
                lines[-2].startswith('[FO2 PASS INVENTORY]') and
                any(line.startswith('[FO2 LIVE GRAPH]') for line in lines[:-2])):
            verify_plans(lines[-2:], require_schedule=True)
            return lines[:-2], True
        return lines, False
    # Admit only an unfinished final record on a deliberate stop. Keep
    # malformed complete lines and all interior gaps for strict verification.
    last = lines[-1]
    if (last.startswith('[FO2 LIVE GRAPH]') and len(lines) >= 3 and
            lines[-2].startswith('[FO2 FRAME PLAN]') and lines[-3].startswith('[FO2 PASS INVENTORY]')):
        return lines[:-3], True
    if last.startswith('[FO2 PASS INVENTORY]'):
        return lines[:-1], True
    if (last.startswith('[FO2 FRAME PLAN]') and len(lines) >= 2 and
            lines[-2].startswith('[FO2 PASS INVENTORY]')):
        return lines[:-2], True
    return lines, False


def expected_edges(events):
    """Use the original inventory oracle and count writes *before* each destination."""
    writes = defaultdict(list)
    for index, event in enumerate(events):
        for key in event.writes:
            writes[key].append(index)
    codes = {'RAW': 'R', 'WAW': 'W', 'WAR': 'A'}
    for kind, src, dst, key in dependencies(events):
        version = bisect_left(writes[key], dst)
        yield f"{codes[kind]}{src if src >= 0 else '-'},{dst},{key},{version};"


def expected_waves(events):
    """Longest predecessor path in recording order, independent of the C++ ready queue."""
    fences = {'present', 'wait', 'submit', 'readback', 'HDR exposure', 'taa', 'cube-face'}
    parents = [[] for _ in events]
    for _, src, dst, _ in dependencies(events):
        if src >= 0:
            parents[dst].append(src)
    levels = []
    waves = []
    floor = 0
    for i, event in enumerate(events):
        if event.name in fences:
            level = len(waves)
            floor = level + 1
        else:
            level = max(floor, max((levels[src] + 1 for src in parents[i]), default=0))
        levels.append(level)
        if level == len(waves):
            waves.append([])
        waves[level].append(i)
    return waves


def verify_plans(lines, require_schedule=False):
    """Compare every C++ edge, including imports and overwritten versions."""
    pattern = re.compile(r'\[FO2 FRAME PLAN\] frame=(\d+) count=(\d+)(?: waves=([0-9,/]*))? edges=(.*)')
    verified = edges = scheduled = changed = width = passes = groups = 0
    pending = None
    for line in lines:
        if '[FO2 PASS INVENTORY]' in line:
            if pending is not None:
                raise ValueError(f'Missing frame plan for frame {pending[0]}')
            pending = next(frames([line]))
        elif '[FO2 FRAME PLAN]' in line:
            match = pattern.search(line)
            if not match or pending is None:
                raise ValueError('Malformed or unexpected frame plan')
            number, _, events = pending
            frame, count, order, actual = match.groups()
            if int(frame) != number or int(count) != len(events):
                raise ValueError(f'Frame plan identity mismatch at frame {number}')
            expected = ''.join(expected_edges(events))
            if expected != actual:
                raise ValueError(f'Frame plan dependency mismatch at frame {number}')
            if order is not None:
                waves = expected_waves(events)
                if order != '/'.join(','.join(map(str, wave)) for wave in waves):
                    raise ValueError(f'Frame schedule mismatch at frame {number}')
                scheduled += 1
                groups += len(waves)
                passes += len(events)
                width = max(width, max(map(len, waves), default=0))
                changed += [i for wave in waves for i in wave] != list(range(len(events)))
            elif require_schedule:
                raise ValueError(f'Missing frame schedule at frame {number}')
            verified += 1
            edges += expected.count(';')
            pending = None
    if pending is not None or not verified:
        raise ValueError('Missing frame plan')
    result = {'frames': verified, 'edges': edges}
    if scheduled:
        if scheduled != verified:
            raise ValueError('Mixed scheduled and unscheduled frame plans')
        result.update(passes=passes, waves=groups, max_width=width, reordered_frames=changed)
    return result


def page_comparison(events):
    """Replay the 17.5 dirty bit on the same binds, including delayed consumption."""
    readers = Counter()
    baseline, ranges = Counter(), Counter()
    owners = set()
    for event in events:
        for page, (copied, ids) in event.pages.items():
            if copied:
                if page in readers:
                    baseline['WAW'] += 1
                    baseline['WAR'] += readers[page]
                readers[page] = 0
            baseline['RAW' if page in readers else 'import'] += 1
            readers[page] += 1
            owners.update(ids)
    for kind, src, _, key in dependencies(events):
        if key in owners:
            ranges['import' if src == -1 else kind] += 1
    return baseline, ranges


POST_PASSES = {'camera-motion', 'object-motion', 'Motion vector preview',
               'HDR exposure', 'HDR highlights', 'HDR bloom X', 'HDR bloom Y', 'resolve',
               'SMAA edge detection', 'SMAA area weights', 'SMAA neighbourhood blend',
               'taa', 'fx-scale', 'fx-restore'}


def verify_presentation(events):
    """Match logical presentation steps against recorded encoder accesses."""
    selected = None
    reflection = None
    drawable = None
    captured = presented = False
    for event in events:
        tags = event.tags
        if (event.name == 'cube-face') != ('graph-cube' in tags):
            raise ValueError('Unexpected cube graph coverage')
        if event.name == 'cube-face' and (drawable or len(event.writes) != 2):
            raise ValueError('Unexpected cube targets or order')
        if 'graph-trace' in tags:
            if 'ssr' not in tags or reflection or selected or captured or drawable:
                raise ValueError('Unexpected reflection trace')
            reflection = event.writes
        if 'graph-composite' in tags:
            if 'composite' not in tags or not reflection or not reflection & event.samples:
                raise ValueError('Composite did not consume the reflection trace')
            selected = event.writes
        if 'graph-debug' in tags:
            if reflection or selected or captured or drawable:
                raise ValueError('Unexpected debug view')
            selected = event.writes
        if 'graph-overlay' in tags:
            if 'overlay' not in tags or captured or drawable or (selected and not selected & event.writes):
                raise ValueError('Overlay target or order mismatch')
            selected = event.writes
        if 'graph-capture' in tags:
            if event.name != 'readback' or captured or drawable or (selected and not selected & event.samples):
                raise ValueError('Screenshot target or order mismatch')
            captured = True
            selected = event.samples
        if 'graph-display' in tags or 'graph-curtain' in tags:
            if 'blit' not in tags or drawable or ('graph-display' in tags and selected and not selected & event.samples):
                raise ValueError('Display source or order mismatch')
            drawable = event.writes
        if event.name == 'present':
            if presented or not drawable or not drawable & event.samples:
                raise ValueError('Unexpected presentation target')
            presented = True
    if bool(drawable) != presented or (reflection and not any('graph-composite' in e.tags for e in events)):
        raise ValueError('Incomplete presentation')


def verify_opaque_order(lines, enabled):
    pattern = re.compile(r'\[FO2 OPAQUE ORDER\] enabled=([01]) eligible=(\d+) moves=(\d+) before=(\d+) '
                         r'after=(\d+) pipelines=(\d+) textures=(\d+) constants=(\d+)')
    totals = Counter()
    pending = None
    for line in lines:
        if '[FO2 OPAQUE ORDER]' in line:
            match = pattern.search(line)
            if not match or pending is not None:
                raise ValueError('Malformed or duplicate opaque order')
            pending = tuple(map(int, match.groups()))
        elif '[FO2 LIVE GRAPH]' in line:
            if pending is None:
                raise ValueError('Missing opaque order')
            active, eligible, moves, before, after, pipelines, textures, constants = pending
            pending = None
            if (active != enabled or moves > eligible or before - after != pipelines + textures + constants or
                    moves > before - after or bool(moves) != (before != after)):
                raise ValueError('Inconsistent opaque order')
            totals.update(frames=1, eligible=eligible, moves=moves, before=before, after=after,
                          pipelines=pipelines, textures=textures, constants=constants)
    return dict(totals, enabled=bool(enabled))


def verify_object_graph(lines):
    """A completed frame must consume every object and group upload exactly once."""
    fields = ('groups', 'singles', 'objects', 'uploads', 'prepared', 'issued',
              'applied', 'published', 'segments', 'batched')
    pattern = re.compile(' '.join(key + r'=(\d+)' for key in fields))
    pending = None
    totals = Counter()
    for line in lines:
        if '[FO2 OBJECT GRAPH]' in line:
            match = pattern.search(line)
            if pending is not None or not match:
                raise ValueError('Malformed or duplicate object graph report')
            pending = tuple(map(int, match.groups()))
        elif '[FO2 LIVE GRAPH]' in line:
            if pending is None:
                raise ValueError('Missing object graph report')
            groups, singles, objects, uploads, prepared, issued, applied, published, segments, batched = pending
            if (not objects == prepared == issued or uploads != applied or published != groups or
                    segments < groups + singles or objects > 16 * segments or
                    objects < singles + batched or batched == 1):
                raise ValueError('Inconsistent object graph counts')
            totals.update(dict(zip(fields, pending)))
            totals['frames'] += 1
            pending = None
    return dict(totals)


def verify_geometry_windows(lines):
    """Match the render consumer's per-Present counts to completed frames."""
    pattern = re.compile(r'\[FO2 GEOMETRY WINDOW\] windows=(\d+) packets=(\d+) grouped=(\d+) max=(\d+) issued=(\d+)')
    pending = None
    totals = Counter()
    for line in lines:
        if '[FO2 GEOMETRY WINDOW]' in line:
            match = pattern.search(line)
            if not match or pending is not None:
                raise ValueError('Malformed or duplicate geometry window report')
            pending = tuple(map(int, match.groups()))
        elif '[FO2 LIVE GRAPH]' in line:
            if pending is None:
                raise ValueError('Missing geometry window report')
            windows, packets, grouped, maximum, issued = pending
            pending = None
            singles = packets - grouped
            multi = windows - singles
            if (packets != issued or not 0 <= singles <= windows or
                    not 2 * multi <= grouped <= maximum * multi or
                    not 0 <= maximum <= min(32, packets) or
                    (not multi and maximum != int(bool(singles))) or
                    (multi and maximum > grouped - 2 * (multi - 1))):
                raise ValueError('Inconsistent geometry window counts')
            totals.update(frames=1, windows=windows, packets=packets, grouped=grouped, issued=issued)
            totals['maximum'] = max(totals['maximum'], maximum)
    # A scenario may terminate between the final dispatch and display.
    return dict(totals)


def verify_live_graph(lines):
    """Match issued graph summaries with the independent encoder trace."""
    pattern = re.compile(r'\[FO2 LIVE GRAPH\] frame=(\d+) race=([01]) nodes=(\d+) edges=(\d+) '
                         r'scene=(\d+) overlay=(\d+) shadows=(\d+)(?: transfers=(\d+))?'
                         r'(?: buffers=(\d+) textures=(\d+) copies=(\d+) reads=(\d+) replay=(\d+))?'
                         r'(?: waves=(\d+) encoded=(\d+) width=(\d+) moved=(\d+) deferred=(\d+))?'
                         r'(?: streams=(\d+) direct=(\d+) segments=(\d+))?\s*$')
    expected = {}
    totals = Counter()
    for line in lines:
        if '[FO2 PASS INVENTORY]' in line:
            frame, phase, events = next(frames([line]))
            links = {(events[src].name, events[dst].name) for kind, src, dst, _ in dependencies(events)
                     if src >= 0 and kind == 'RAW'}
            if frame in expected:
                raise ValueError(f'Duplicate inventory at frame {frame}')
            overlay_load = any('graph-overlay' in e.tags and e.loads for e in events)
            expected[frame] = (phase == 'race', any((name, 'resolve') in links for name in ('hdr', 'water-depth')),
                               any(('sun', name) in links for name in ('hdr', 'water-depth')), overlay_load,
                               sum('graph-copy' in e.tags for e in events),
                               sum('graph-readback' in e.tags for e in events),
                               sum(len(ids) for e in events if e.name in ('hdr', 'water-depth', 'sun')
                                   for _, ids in e.pages.values()),
                               sum('graph-stream' in e.tags for e in events),
                               all(('graph-stream' in e.tags or e.name not in ('sun', 'hdr', 'water-depth'))
                                   and (('graph-snapshot' in e.tags) == (e.name == 'snapshot')) for e in events))
        if '[FO2 LIVE GRAPH]' not in line:
            continue
        match = pattern.search(line)
        if not match:
            raise ValueError('Malformed live frame graph')
        (frame, race, nodes, edges, scene, overlay, shadows, transfers,
         buffers, textures, copies, reads, replay, waves, encoded, width, moved, deferred,
         streams, direct, segments) = map(int, match.groups("0"))
        if match.group(19) is not None:
            if not segments or streams + direct + segments + deferred != nodes:
                raise ValueError(f'Unaccounted frame pass at frame {frame}')
            totals.update(dispatched_frames=1, streams=streams, direct=direct, segments=segments)
        if match.group(14) is not None:
            if not (1 <= waves <= encoded <= nodes and 1 <= width <= nodes and
                    waves * width >= nodes and moved <= nodes and moved != 1 and deferred <= nodes):
                raise ValueError(f'Invalid whole-frame schedule at frame {frame}')
            totals.update(planned_frames=1, waves=waves, encoded_waves=encoded,
                          merged_frames=waves < encoded, moved=moved, deferred=deferred)
            totals['max_width'] = max(totals['max_width'], width)
        required = expected.pop(frame, None)
        if not required or race != required[0] or nodes < 2 or not edges:
            raise ValueError(f'Unexpected live graph at frame {frame}')
        if match.group(19) is not None and (streams != required[7] or not required[8]):
            raise ValueError(f'Encoder dispatch mismatch at frame {frame}')
        if (required[1] and not scene) or (required[2] and not shadows) or (required[3] and not overlay):
            raise ValueError(f'Missing scene dependencies at frame {frame}')
        # Older captures lack transfer counters. New captures must represent
        # at least the page reads seen by the independent Metal inventory.
        if (copies, reads) != required[4:6] or (match.group(9) is not None and buffers < required[6]):
            raise ValueError(f'Missing transfer dependencies at frame {frame}')
        totals.update(buffer_edges=buffers, texture_edges=textures, copies=copies, readbacks=reads, replay_edges=replay)
        totals.update(frames=1, nodes=nodes, edges=edges, scene_frames=bool(scene),
                      overlay_frames=bool(overlay), shadow_frames=bool(shadows),
                      storage_transfers=transfers, shared_frames=bool(transfers))
    if expected:
        raise ValueError('Missing live frame graph')
    return dict(totals)


def verify_geometry(event):
    tags = set(event.tags)
    native = bool(tags & {'mesh', 'body', 'puddle'})
    if native != ('graph-geometry' in tags):
        raise ValueError('Unexpected geometry graph coverage')
    if not native:
        return
    if not event.writes or event.name not in ('draw', 'hdr', 'water-depth'):
        raise ValueError('Unexpected geometry target')
    water = 'puddle' in tags
    if water != ('graph-water' in tags) or water != (event.name == 'water-depth'):
        raise ValueError('Unexpected water depth mode')
    if water and not event.samples - event.buffers - event.writes:
        raise ValueError('Missing sampled water depth')
    if ('graph-material' in tags) != ('graph-vehicle' in tags):
        raise ValueError('Incomplete geometry masks')
    if 'graph-probe' in tags and 'body' not in tags:
        raise ValueError('Unexpected probe reader')


def verify_hud(events):
    atmosphere = snapshot = None
    hud_targets = set()
    for event in events:
        tags = event.tags
        if ('hud' in tags) != ('graph-hud' in tags) or ('hud' in tags and 'graph-screen' not in tags):
            raise ValueError('Unexpected HUD graph coverage')
        if ('atmosphere' in tags) != ('graph-atmosphere' in tags):
            raise ValueError('Unexpected atmosphere coverage')
        for name in ('atmosphere-copy', 'pre-hud'):
            if (event.name == name) != (f'graph-{name}' in tags):
                raise ValueError(f'Unexpected {name} coverage')
        if event.name in ('atmosphere-copy', 'pre-hud'):
            images = event.samples - event.buffers
            if len(images) != 1 or len(event.writes) != 1 or images & (event.writes | hud_targets):
                raise ValueError('Invalid scene copy before HUD')
            if event.name == 'atmosphere-copy':
                atmosphere = (images, event.writes)
            else:
                snapshot = (images, event.writes)
        if 'graph-atmosphere' in tags:
            if not atmosphere or not atmosphere[0] <= event.writes or not atmosphere[1] <= event.samples or not (
                    event.samples - event.buffers - atmosphere[1]):
                raise ValueError('Missing atmosphere color or depth')
            atmosphere = None
        if 'hud' in tags:
            if atmosphere or (snapshot and not snapshot[0] <= event.loads):
                raise ValueError('HUD did not load the completed scene')
            hud_targets.update(event.writes)
        if snapshot and ('graph-trace' in tags or 'graph-composite' in tags):
            if not snapshot[0] <= hud_targets or not snapshot[1] <= event.samples:
                raise ValueError('Reflection did not sample the pre-HUD scene')
    if atmosphere or (snapshot and not snapshot[0] <= hud_targets):
        raise ValueError('Unfinished HUD boundary')


def verify_effects(events):
    layers = {}
    pending = None
    for event in events:
        tags = set(event.tags)
        for tag, required in (('graph-sprite', {'sprites'}), ('graph-additive', {'graph-sprite', 'blend'}),
                              ('graph-transparent', {'blend'}), ('graph-pool', {'water'})):
            if tag in tags and not required <= tags:
                raise ValueError(f'Incomplete effect coverage for {tag}')
        copy = event.name in ('water-z', 'water-color')
        if copy != ('graph-water-copy' in tags):
            raise ValueError('Unexpected water copy coverage')
        if copy:
            if len(event.samples - event.buffers) != 1 or len(event.writes) != 1 or event.samples & event.writes:
                raise ValueError('Invalid water copy')
            target, = event.writes
            if event.name == 'water-z':
                layers[target] = (set(), None)
            else:
                if pending is None:
                    raise ValueError('Water snapshot without surface')
                depth, normals = pending
                layers[depth] = (normals, target)
                pending = None
        if 'graph-water-surface' in tags:
            attachments = event.loads & event.writes
            depths = attachments.intersection(layers)
            if pending is not None or len(depths) != 1 or not attachments - depths:
                raise ValueError('Invalid water surface attachments')
            pending = (next(iter(depths)), attachments - depths)
        for stage in ('trace', 'composite'):
            if f'graph-water-{stage}' in tags:
                # Replacement also writes a legacy target. Only normals are needed for tracing.
                if f'graph-{stage}' not in tags or not any(
                        depth in event.samples and normals & event.samples and color is not None and
                        (stage == 'trace' or color in event.samples)
                        for depth, (normals, color) in layers.items()):
                    raise ValueError(f'Incomplete water inputs for {stage}')
    if pending is not None:
        raise ValueError('Missing water snapshot')


def summarize(lines, require_post=False, require_presentation=False, require_geometry=False):
    phases = {name: dict(frames=0, passes=Counter(), tags=Counter(), hazards=Counter(),
                         imports=Counter(), edges=Counter(), orders=Counter(), buffer_hazards=Counter(),
                         whole_pages=Counter(), page_ranges=Counter())
              for name in ('frontend', 'race')}
    for _, phase, events in frames(lines):
        report = phases[phase]
        if require_geometry:
            verify_effects(events)
            verify_hud(events)
        if require_presentation:
            verify_presentation(events)
        report['frames'] += 1
        baseline, ranges = page_comparison(events)
        report['whole_pages'].update(baseline)
        report['page_ranges'].update(ranges)
        report['orders'][' > '.join(p.name for p in events)] += 1
        for event in events:
            if require_geometry:
                verify_geometry(event)
            if require_post and (event.name == 'sun') != ('graph-sun' in event.tags):
                raise ValueError('Unexpected shadow graph coverage')
            if require_post and (event.name in POST_PASSES) != ('post-graph' in event.tags):
                raise ValueError(f'Unexpected post graph coverage for {event.name}')
            report['passes'][event.name] += 1
            report['tags'].update(event.tags)
        for kind, src, dst, resource in dependencies(events):
            if resource in events[dst].buffers or events[dst].name == 'cpu-upload':
                report['buffer_hazards']['import' if src == -1 else kind] += 1
            if src == -1:
                report['imports'][events[dst].name] += 1
                continue
            report['hazards'][kind] += 1
            report['edges'][f'{events[src].name} -> {events[dst].name} ({kind})'] += 1
    for report in phases.values():
        report['orders'] = report['orders'].most_common(5)
    return phases


def check_buffers(report, mode, frontend=False):
    tags = report['tags']
    if not report['buffer_hazards'].get('RAW') or not report['edges'].get('cpu-upload -> draw (RAW)'):
        return False
    if frontend:
        return True
    if not all(tags.get(role) for role in ('vertex', 'index', 'constant', 'inline')):
        return False
    if not report['edges'].get('cpu-upload -> hdr (RAW)'):
        return False
    return mode != 'taa' or bool(tags.get('previous') and report['edges'].get('cpu-upload -> object-motion (RAW)'))


def check_phase(report, mode, frontend=False):
    """Require the requested route, including actual inter-pass data flow."""
    passes, edges = report['passes'], report['edges']
    if not passes.get('present') or not edges.get('draw -> present (RAW)'):
        return False
    if frontend:
        return True
    if not edges.get('hdr -> resolve (RAW)') or not report['tags'].get('hud'):
        return False
    if mode == 'direct':
        return not any(passes.get(name) for name in POST_PASSES - {'resolve'})
    if mode == 'fx':
        return bool(edges.get('resolve -> fx-scale (RAW)') and edges.get('fx-scale -> fx-restore (RAW)'))
    if mode == 'taa':
        return bool(edges.get('resolve -> taa (RAW)') and passes.get('camera-motion'))
    if mode == 'ssr':
        return bool(report['tags'].get('ssr') and report['tags'].get('composite') and
                    edges.get('snapshot -> draw (RAW)'))
    return bool(edges.get('resolve -> SMAA edge detection (RAW)'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--verify-plans', action='store_true', help='Compare C++ plans with the inventory')
    parser.add_argument('--verify-schedules', action='store_true', help='Require and check every wave and dependency')
    parser.add_argument('--frame', type=int, help='Show texture accesses, edges and expected waves for one frame')
    args = parser.parse_args()
    with args.log.open(errors='replace') as lines:
        if args.verify_plans or args.verify_schedules:
            print(json.dumps(verify_plans(lines, require_schedule=args.verify_schedules)))
            return
        if args.frame is None:
            print(json.dumps(summarize(lines), indent=2))
            return
        for number, phase, events in frames(lines):
            if number != args.frame:
                continue
            for i, event in enumerate(events):
                print(i, event.name, *event.tags, 'samples', sorted(event.samples),
                      'loads', sorted(event.loads), 'writes', sorted(event.writes), 'buffers', sorted(event.buffers))
            for kind, src, dst, key in dependencies(events):
                if src != -1:
                    print(f'{src} -> {dst} {kind} resource {key}')
            for index, wave in enumerate(expected_waves(events)):
                print('expected wave', index, ', '.join(f'{i} {events[i].name}' for i in wave))
            return
    parser.error(f'No trace for frame {args.frame}')


if __name__ == '__main__':
    main()
