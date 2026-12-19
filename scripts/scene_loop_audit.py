"""Summarize complete primary-camera windows from check_native_races.py --audit-loops."""
import argparse
from bisect import bisect_right
import subprocess
from collections import Counter
import json
from pathlib import Path
import re

LOOPS = {'00557320': 'two_pass', '00557060': 'material', '00557140': 'driver',
         '00555a60': 'trunk', '00555b60': 'leaves'}
LOOP = re.compile(r'\[FO2 LOOP\] va=(\w+) slot=(\d+) shader=(\d+) family=(\d+) blend=(\d+) result=(\w+) count=(\d+)')
RANGE = re.compile(r'\[FO2 RANGE\] scope=(\d+) program=(\d+) accepted=([01]) count=(\d+)')
WINDOW = re.compile(r'\[FO2 LOOP WINDOW\] id=(\d+) frames=(\d+) calls=(\d+) ranges=(\d+)')


DEPENDENCIES = re.compile(
    r'\[FO2 DEPENDENCIES\] window=(\d+) detail=(?P<detail>\d+) billboard=(?P<billboard>\d+) '
    r'(?:treeWords=(?P<treeWords>\d+)|detailRecords=(?P<detailRecords>\d+) '
    r'detailQuads=(?P<detailQuads>\d+) detailBatches=(?P<detailBatches>\d+)) '
    r'(?:methods=(?P<methods>\d+)|guestGroups=(?P<guestGroups>\d+)) rtNodes=(?P<rtNodes>\d+)(?: quads=(?P<quads>\d+))?'
    r'(?: rtLists=(?P<rtLists>\d+) rtDraws=(?P<rtDraws>\d+))?'
    r'(?: overlayUploads=(?P<overlayUploads>\d+) overlayQuads=(?P<overlayQuads>\d+))?'
    r'(?: overlayInputs=(?P<overlayInputs>\d+) flareInputs=(?P<flareInputs>\d+))?'
    r'(?: overlayRaw=(?P<overlayRaw>\d+) overlayRects=(?P<overlayRects>\d+))?'
    r'(?: meshInputs=(?P<meshInputs>\d+) meshBegins=(?P<meshBegins>\d+) meshEnds=(?P<meshEnds>\d+) meshDraws=(?P<meshDraws>\d+))?'
    r'(?: plannedBegins=(?P<plannedBegins>\d+) plannedEnds=(?P<plannedEnds>\d+) plannedDraws=(?P<plannedDraws>\d+))?'
    r'(?: flareDepth=(?P<flareDepth>\d+) flareDisabled=(?P<flareDisabled>\d+) flareEmpty=(?P<flareEmpty>\d+)'
    r' flareDim=(?P<flareDim>\d+) flareVisible=(?P<flareVisible>\d+) flareMismatch=(?P<flareMismatch>\d+))?'
    r'(?: flareDimVerified=(?P<flareDimVerified>\d+))?'
    r'(?: mapPaused=(?P<mapPaused>\d+) mapRequests=(?P<mapRequests>\d+) mapMismatch=(?P<mapMismatch>\d+))?\s*$')
ROUTE = re.compile(r'\[FO2 GROUP ROUTE\] slot=(\d+) route=(\w+) count=(\d+)')
CALLER = re.compile(r'\[FO2 CALLER\] program=(\d+) target=(\d+) count=(\d+) stack=([0-9a-f,]+)')


def symbolizer(binary):
    output = subprocess.check_output(['nm', '-n', binary], text=True)
    symbols = sorted((int(address, 16), name) for address, name in
                     re.findall(r'^([0-9a-fA-F]+) [tT] _(\S+)', output, re.M))
    if not symbols:
        raise ValueError('Missing text symbols')
    addresses, names = zip(*symbols)

    def resolve(pc):
        index = bisect_right(addresses, pc) - 1
        return names[index] if index >= 0 else '?'
    return resolve


def summarize(text, resolve=None):
    if 'Capture disabled after read failure' in text:
        raise ValueError('Capture was disabled')
    loops, ranges = Counter(), Counter()
    pending, draws = Counter(), Counter()
    frames = windows = 0
    dependencies = Counter()
    pending_dependencies = None
    measured = '[FO2 DEPENDENCIES]' in text
    callers, chains = Counter(), Counter()
    routes, pending_routes = Counter(), Counter()
    for line in text.splitlines():
        if '[FO2 DEPENDENCIES]' in line:
            row = DEPENDENCIES.search(line)
            if not row or pending_dependencies is not None or int(row[1]) != windows + 1:
                raise ValueError('Malformed or duplicate dependency window')
            pending_dependencies = {k: int(v) for k, v in row.groupdict().items() if v is not None}
            continue
        if '[FO2 GROUP ROUTE]' in line:
            row = ROUTE.search(line)
            if not row:
                raise ValueError('Malformed group route')
            slot, route, count = row.groups()
            pending_routes[f'{slot}/{route}'] += int(count)
            continue
        if '[FO2 CALLER]' in line:
            row = CALLER.search(line)
            if not row:
                raise ValueError('Malformed caller record')
            program, target, count, stack = row.groups()
            if resolve:
                stack = '/'.join(resolve(int(pc, 16)) for pc in stack.split(',') if pc != '0')
            chains[f'{program}/{target}/{stack}'] += int(count)
            continue
        if '[FO2 LOOP' not in line and '[FO2 RANGE]' not in line:
            continue
        if row := LOOP.search(line):
            va, slot, shader, family, blend, result, count = row.groups()
            if va not in LOOPS:
                raise ValueError(f'Unexpected scene entry {va}')
            pending[LOOPS[va], slot, shader, family, blend, result] += int(count)
        elif row := RANGE.search(line):
            scope, program, accepted, count = map(int, row.groups())
            draws[scope, program, accepted] += count
        elif row := WINDOW.search(line):
            index, length, calls, submissions = map(int, row.groups())
            if (index != windows+1 or length != 120 or calls != sum(pending.values())
                    or submissions != sum(draws.values())):
                raise ValueError(f'Incomplete scene loop window {index}')
            if chains and sum(chains.values()) != sum(n for (scope, _, _), n in draws.items() if scope == 21):
                raise ValueError('Caller count mismatch')
            if measured:
                if pending_dependencies is None:
                    raise ValueError(f'Missing dependency counters for window {index}')
                dependencies.update(pending_dependencies)
                pending_dependencies = None
            routes.update(pending_routes)
            pending_routes.clear()
            callers.update(chains)
            chains.clear()
            windows += 1
            frames += length
            loops.update(pending)
            ranges.update(draws)
            pending.clear()
            draws.clear()
        else:
            raise ValueError('Malformed loop audit record')
    if not loops or not windows:
        raise ValueError('No complete scene loop windows')
    projections = Counter()
    outcomes, by_loop, guest = Counter(), {}, Counter()
    for (name, slot, shader, family, blend, result), count in loops.items():
        outcome = result if result in ('queued', 'culled') else 'guest'
        outcomes[outcome] += count
        by_loop.setdefault(name, Counter())[outcome] += count
        if (name, slot, shader, family) == ('material', '4', '15', '0') and blend in ('5', '6'):
            projections[2 if blend == '5' else 1] += count
        if outcome == 'guest':
            guest[f'{name}/{slot}/{shader}/{family}/{blend}/{result}'] += count
    programs, scopes, by_scope = Counter(), Counter(), {}
    for (scope, program, accepted), count in ranges.items():
        if accepted:
            programs[program] += count
            scopes[scope] += count
            by_scope.setdefault(scope, Counter())[program] += count
    projectors = paired_projectors(text, frames) if '[FO2 PROJECTOR]' in text else None
    return dict(projectors=projectors, dependencies=dict(dependencies) if measured else None, projections=projections, group_routes=routes, callers=dict(callers.most_common()), frames=frames, entries=sum(loops.values()), outcomes=outcomes, loops=by_loop,
                guest=dict(guest.most_common()), ranges=sum(ranges.values()),
                declined=sum(n for (_, _, accepted), n in ranges.items() if not accepted),
                accepted_programs=programs, accepted_scopes=scopes, programs_by_scope=by_scope)


def native_storage(text):
    """Cumulative handle counts. Shader and state creation can be absent in prepared races."""
    rows = re.findall(r'\[FO2 STORAGE\] ([^\n]+)', text)
    if not rows:
        return None
    snapshots = [dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', row)) for row in rows]
    if any(row.get('legacy') != 0 for row in snapshots):
        return None
    final = snapshots[-1]
    if not all(final.get(k, 0) > 0 for k in ('textures', 'cubes', 'layouts', 'geometry')):
        return None
    # Older captures published handles for all surfaces. With direct uploads
    # require evidence that attachment and texture work actually occurred.
    if 'surfaces' not in final:
        return None
    if not final['surfaces'] and not re.search(
            r'\[FO2 SURFACES\].*?\btargetPairs=[1-9]\d* .*?\bmipTargets=[1-9]', text):
        return None
    return final


def check_standalone(report, case, *, pause=False):
    # The only unscoped ranges left in these four races are the two
    # foliage passes per detail batch or billboard list (Static2x).
    deps = report['dependencies'] or {}
    foliage = 2 * (deps.get('detailBatches', 0) + deps.get('billboard', 0))
    scopes = report['programs_by_scope']
    overlays, meshes = scopes.get(22, {}), scopes.get(23, {})
    # Materials can have zero or several meshes. Count only draws made
    # after native setup and pass selection, independently of total ranges.
    begins = deps.get('meshBegins', 0)
    if (not begins or begins != deps.get('meshInputs') or begins != deps.get('meshEnds')
            or begins != deps.get('plannedBegins') or begins != deps.get('plannedEnds')
            or deps.get('meshDraws') != sum(meshes.values())
            or deps.get('plannedDraws') != deps.get('meshDraws')):
        return False
    # Each accepted HUD flush uploads one complete batch of 1..256 quads.
    uploads = deps.get('overlayUploads', 0)
    if uploads != sum(overlays.values()) or not 0 < uploads <= deps.get('overlayQuads', 0) <= 256 * uploads:
        return False
    if deps.get('overlayRaw', 0) + deps.get('overlayRects', 0) != deps['overlayQuads']:
        return False
    # Derby can pass depth but have no element above the game's byte
    # threshold. Only credit complete lists checked against the upload.
    flares = deps.get('flareInputs')
    if uploads != deps.get('overlayInputs') or flares != overlays.get(13, 0):
        return False
    dim = deps.get('flareDim')
    if dim is None or dim != deps.get('flareDimVerified', 0) or (dim and case != 'derby'):
        return False
    if (deps.get('flareMismatch') != 0 or deps.get('flareVisible') != flares
            or deps.get('flareDepth', -1) + dim + flares != report['frames']
            or any(deps.get(k) != 0 for k in ('flareDisabled', 'flareEmpty'))):
        return False
    if (case == 'rocket' and not flares) or (case == 'stunt' and flares != report['frames']):
        return False
    if deps.get('mapMismatch') != 0 or deps.get('mapRequests') != meshes.get(12, 0):
        return False
    if case == 'stunt':
        if meshes.get(26) != report['frames']:
            return False
    else:
        hidden = deps.get('mapPaused')
        if (hidden is None or bool(hidden) != pause or not deps['mapRequests']
                or deps['mapRequests'] + hidden != report['frames']):
            return False
    return (not report['declined'] and foliage > 0 and scopes.get(21) == {3: foliage}
            and overlays.get(10, 0) > 0)


PROJECTOR_CASES = ('impact', 'derby')
PROJECTOR = re.compile(
    r'\[FO2 PROJECTOR\] view=(\d+) node=([0-9a-f]{8}) queries=(-?\d+),(-?\d+) '
    r'filtered=(-?\d+) vertices=(\d+),(\d+) blend=(\d+),(\d+) paused=[01]')
PROJECTOR_DRAWS = re.compile(r'\[FO2 PROJECTOR DRAWS\] view=(\d+) shadow=(\d+) modulate=(\d+)')


def paired_projectors(text, frames):
    """Match the eight paired projectors to accepted draws in each complete view."""
    fleet = set()
    # Both Derby Bowl grids park the AI. Allow empty surface queries for
    # at most one projector across the run, independently for each part.
    intermittent = set()
    seen = set()
    view = 1
    shadow = modulate = 0
    totals = Counter()
    for line in text.splitlines():
        if '[FO2 PROJECTOR]' in line:
            row = PROJECTOR.search(line)
            if not row or int(row[1]) != view:
                return None
            node = row[2]
            first, second, filtered, a, b, blend_a, blend_b = map(int, row.groups()[2:])
            # The spare single-material projector never requests either surface.
            if (blend_a, blend_b) == (5, 0) and (first, second, filtered, a, b) == (-1, -1, -1, 0, 0):
                continue
            if (blend_a, blend_b) != (5, 6) or node in seen or min(first, second) < 0:
                return None
            seen.add(node)
            # 4C298A skips clipping on an empty query. A missing query or a
            # positive query with lost vertices must never earn coverage.
            if first == 0:
                if filtered != -1 or a:
                    return None
            elif not 0 < filtered <= 256 or a != 3 * filtered:
                return None
            if b != 3 * min(second, 256):
                return None
            if not a or not b:
                intermittent.add(node)
            shadow += int(a > 0)
            modulate += int(b > 0)
        elif '[FO2 PROJECTOR DRAWS]' in line:
            row = PROJECTOR_DRAWS.search(line)
            if not row or tuple(map(int, row.groups())) != (view, shadow, modulate):
                return None
            if view == 1:
                if len(seen) != 8 or shadow != 8 or modulate != 8:
                    return None
                fleet = seen.copy()
            if seen != fleet or len(intermittent) > 1:
                return None
            totals[2] += shadow
            totals[1] += modulate
            if view == frames:
                return totals
            view += 1
            seen.clear()
            shadow = modulate = 0
    return None


def check_projections(report, case):
    # Rocket can add projected shadows mid-race. Check both programs against
    # their actual inputs, retaining the baseline for each traversal.
    expected = report['projections']
    baseline = report['frames'] * (1 if case == 'stunt' else 8)
    covered = (report.get('projectors') == expected if case in PROJECTOR_CASES
               else min(expected[1], expected[2]) >= baseline)
    return (covered and
            sum(expected.values()) == report['group_routes']['4/native'] and
            expected == report['programs_by_scope'].get(4, {}))


def two_pass_ranges(report):
    """Program totals for the two slots consumed by the 554380 sorter."""
    programs = Counter()
    for slot in (6, 19):
        programs.update(report['programs_by_scope'].get(slot, {}))
    return programs


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    parser.add_argument('--binary', type=Path, help='Exact unstripped macOS player used by the run')
    args = parser.parse_args()
    resolve = symbolizer(args.binary) if args.binary else None
    print(json.dumps({str(log): summarize(log.read_text(errors='replace'), resolve) for log in args.logs}, indent=2))
