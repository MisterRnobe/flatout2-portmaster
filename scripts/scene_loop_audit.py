"""Summarize complete primary-camera windows from check_native_races.py --audit-loops."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re

LOOPS = {'00557060': 'material', '00557140': 'driver', '00555a60': 'trunk', '00555b60': 'leaves'}
LOOP = re.compile(r'\[FO2 LOOP\] va=(\w+) slot=(\d+) shader=(\d+) family=(\d+) blend=(\d+) result=(\w+) count=(\d+)')
RANGE = re.compile(r'\[FO2 RANGE\] scope=(\d+) program=(\d+) accepted=([01]) count=(\d+)')
WINDOW = re.compile(r'\[FO2 LOOP WINDOW\] id=(\d+) frames=(\d+) calls=(\d+) ranges=(\d+)')


def summarize(text):
    if 'Capture disabled after read failure' in text:
        raise ValueError('Capture was disabled')
    loops, ranges = Counter(), Counter()
    pending, draws = Counter(), Counter()
    frames = windows = 0
    for line in text.splitlines():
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
    outcomes, by_loop, guest = Counter(), {}, Counter()
    for (name, slot, shader, family, blend, result), count in loops.items():
        outcome = result if result in ('queued', 'culled') else 'guest'
        outcomes[outcome] += count
        by_loop.setdefault(name, Counter())[outcome] += count
        if outcome == 'guest':
            guest[f'{name}/{slot}/{shader}/{family}/{blend}/{result}'] += count
    programs, scopes, by_scope = Counter(), Counter(), {}
    for (scope, program, accepted), count in ranges.items():
        if accepted:
            programs[program] += count
            scopes[scope] += count
            by_scope.setdefault(scope, Counter())[program] += count
    return dict(frames=frames, entries=sum(loops.values()), outcomes=outcomes, loops=by_loop,
                guest=dict(guest.most_common()), ranges=sum(ranges.values()),
                declined=sum(n for (_, _, accepted), n in ranges.items() if not accepted),
                accepted_programs=programs, accepted_scopes=scopes, programs_by_scope=by_scope)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    args = parser.parse_args()
    print(json.dumps({str(log): summarize(log.read_text(errors='replace')) for log in args.logs}, indent=2))
