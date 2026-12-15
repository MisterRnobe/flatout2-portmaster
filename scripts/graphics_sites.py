"""Map lifted graphics hooks and observed indirect calls to original x86 addresses."""
import argparse
import csv
import re
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path


# Successful hooks can consume a descriptor or preserve it in a register.
DEPENDENCY = {
    'OPEN_ADAPTER': 'factory', 'DEVICE_ACTION': 'status',
    'DEVICE_LOAD': 'load',
    'STATE_ARGS': 'state', 'STATE_STACK': 'state',
    'DEVICE_ARGS': 'descriptor', 'DEVICE_STACK': 'descriptor', 'DEVICE_STACK_LW': 'descriptor',
    'SETUP_STACK': 'descriptor', 'SURFACE_STACK': 'descriptor',
    'RESOURCE_STACK': 'descriptor', 'RESOURCE_TAIL': 'descriptor',
    'DEVICE_DIRECT': 'restore', 'RESOURCE_REF': 'restore', 'RESOURCE_ARGS': 'restore',
    'SCENE_BOUNDARY': 'restore', 'CLEAR_FRAME': 'restore', 'PRESENT_FRAME': 'restore',
    'BIND_BUFFER': 'restore', 'DRAW_RANGE': 'restore',
}
HOOK = re.compile(r'\bFO2_(' + '|'.join(DEPENDENCY) + r')\(')
INSTRUCTION = re.compile(r'/\* 0x([\dA-Fa-f]{8}): (call|jmp|mov) (.*?) \*/')
OFFSET = re.compile(r'dword ptr \[\w+ \+ (0x[\da-fA-F]+|\d+)\]')
TRACE = re.compile(r'\[FO2 SITE\] ((?:d3dx_)?recomp_\d+(?:_models|_materials)?\.c):(\d+) ([\da-f]{8})')


@dataclass
class Site:
    hook: str
    slot: str
    copies: set = field(default_factory=set)
    accepted: bool = False
    declined: bool = False
    targets: set = field(default_factory=set)
    overwritten: set = field(default_factory=set)

    def discards_table(self):
        return bool(self.copies) and self.copies == self.overwritten


def observations(paths):
    events = defaultdict(set)
    for path in paths:
        found = False
        with path.open(errors='replace') as source:
            for line in source:
                match = TRACE.search(line)
                if match:
                    unit, number, value = match.groups()
                    events[unit, int(number)].add(int(value, 16))
                    found = True
        if not found:
            raise ValueError(f'No FO2 SITE records in {path}')
    return events


def instruction(lines, start, hook):
    # Fast branches preserve the original call in their else arm. Never
    # associate an unmatched hook with a call belonging to the next hook.
    for i in range(start, min(start + 24, len(lines))):
        if i != start:
            nested = HOOK.search(lines[i])
            # Slots 4/5 may probe a state block before trying shader or
            # adapter setup in the same instruction's fallback arm.
            if nested and not (hook == 'STATE_ARGS' and nested[1] == 'SETUP_STACK'):
                break
            if lines[i].rstrip() == '}':
                break
        match = INSTRUCTION.search(lines[i])
        if match and (match[2] == 'mov') == (hook == 'DEVICE_LOAD'):
            offset = OFFSET.fullmatch(match[3])
            slot = str(int(offset[1], 0) // 4) if offset and int(offset[1], 0) % 4 == 0 else ''
            return i, int(match[1], 16), slot
    raise ValueError(f'Cannot locate original instruction for {lines[start].strip()}')


def discards_result(lines, start, end):
    """Conservative local check. Stop at any branch, label, call or unknown operation."""
    assignment = re.search(r'\b(e[abcd]x) = FO2_DEVICE_DIRECT\(', lines[start])
    if not assignment or start + 2 >= len(lines):
        return False
    register = assignment[1]
    if lines[start + 1].strip() != 'eax = 0;' or lines[start + 2].strip() != '} else {':
        return False
    if register == 'eax':
        return True
    if end + 1 >= len(lines) or lines[end + 1].strip() != '}':
        return False
    for line in lines[end + 2:end + 10]:
        if line.strip() == 'RECOMP_FLAGS_IN();':
            continue
        move = re.fullmatch(r'    (e[abcd]x|e[sd]i|ebp) = ([^;]+); /\* 0x[\dA-F]+: mov .* \*/', line.rstrip())
        if not move or register in move[2]:
            return False
        if move[1] == register:
            return True
    return False


def scan(unit, lines, events, sites):
    by_line = {}
    for i, line in enumerate(lines):
        match = HOOK.search(line)
        if not match:
            continue
        hook = match[1]
        end, va, slot = instruction(lines, i, hook)
        key = (unit, va, hook)
        site = sites.setdefault(key, Site(hook, slot))
        site.copies.add(i + 1)
        if hook == 'DEVICE_ACTION' or (hook == 'DEVICE_DIRECT' and discards_result(lines, i, end)):
            site.overwritten.add(i + 1)
        # Clang may expand __LINE__ at the closing parenthesis of a
        # multiline macro. The fallback itself has a separate source line.
        depth = 0
        for j in range(i, end + 1):
            by_line[j + 1] = site
            part = lines[j][match.end() - 1:] if j == i else lines[j]
            depth += part.count('(') - part.count(')')
            if depth <= 0:
                break
        by_line[end + 1] = site
    for (name, number), values in events.items():
        if unit != name:
            continue
        site = by_line.get(number)
        if site is None:
            if min(values) < 2 or not 1 <= number <= len(lines):
                raise ValueError(f'Stale hook location {unit}:{number}')
            # Unhooked calls must carry their own instruction comment.
            if not INSTRUCTION.search(lines[number-1]):
                raise ValueError(f'Stale indirect location {unit}:{number}')
            _, va, slot = instruction(lines, number - 1, 'INDIRECT')
            site = sites.setdefault((unit, va, 'INDIRECT'), Site('INDIRECT', slot))
            site.copies.add(number)
        site.accepted |= 1 in values
        site.declined |= 0 in values
        for token in values - {0, 1}:
            if not 0x7e001000 <= token < 0x7e010000 or token & 15:
                raise ValueError(f'Invalid graphics token {token:#x}')
            target = ((token >> 12) & 15, (token >> 4) & 255)
            if site.slot and int(site.slot) != target[1]:
                raise ValueError(f'Slot mismatch at {unit}:{number}')
            site.targets.add(target)


def inventory(folder, logs, objects=Path('work/graphics-sites/obj')):
    events = observations(logs)
    sites = {}
    units = {path.name: path for path in sorted(folder.glob('*recomp_*.c'))}
    # __LINE__ refers to the compiled FAC1 and material variants. Preserve
    # the shared unit name as the key when comparing against a control.
    observed = {unit for unit, _ in events}
    for path in (objects / 'models/recomp_0023_models.c', objects / 'recomp_0024_materials.c'):
        if path.name in observed:
            base = path.stem.rsplit('_', 1)[0] + '.c'
            if base in observed:
                raise ValueError(f'Mixed variants of {base}. Use --control for a separate build.')
            units[base] = path
    missing = observed - {p.name for p in units.values() if p.is_file()}
    if not units or missing:
        raise ValueError(f'Missing lift in {folder}: {sorted(missing)}')
    for unit, path in units.items():
        data = path.read_bytes()
        if path.name in observed or b'FO2_' in data.replace(b'FO2_SLOT(', b''):
            if unit != path.name:
                events = {(unit if name == path.name else name, line): values
                          for (name, line), values in events.items()}
            scan(unit, data.decode().splitlines(), events, sites)
    return sites


def report(sites, control, output):
    from d3d9_inventory import names
    labels = names()
    rows = defaultdict(list)
    for key in sorted(sites.keys() | control.keys()):
        unit, va, hook = key
        site = sites.get(key)
        reference = control.get(key)
        source = site or reference
        dependency = DEPENDENCY.get(hook, 'indirect')
        if site:
            rows[dependency].append(site)
        if output:
            def methods(entry):
                if not entry:
                    return ''
                return ' '.join(labels.get(t, f'{t[0]}/{t[1]}') for t in sorted(entry.targets))
            output.writerow([unit, f'0x{va:08X}', hook, dependency, source.slot,
                             ' '.join(map(str, sorted(source.copies | (reference.copies if reference else set())))),
                             int(bool(site and site.accepted)), int(bool(site and site.declined)),
                             methods(site), methods(reference), int(source.discards_table())])
    print('dependency   copies  sites  accepted  declined  indirect')
    for key, group in sorted(rows.items()):
        print(f'{key:12} {sum(len(s.copies) for s in group):6} {len(group):6}'
              f' {sum(s.accepted for s in group):9} {sum(s.declined for s in group):9}'
              f' {sum(bool(s.targets) for s in group):9}')
    for title, group in [('all', sites), ('control', control)]:
        if group:
            print(title, 'unique addresses', len({va for _, va, _ in group}),
                  'accepted', len({va for (_, va, _), s in group.items() if s.accepted}),
                  'indirect', len({va for (_, va, _), s in group.items() if s.targets}))
    discarded = [s for s in sites.values() if s.discards_table()]
    print('device results overwritten locally', len(discarded),
          'accepted', sum(s.accepted for s in discarded))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--gen', type=Path, default=Path('work/gen'))
    parser.add_argument('--objects', type=Path, default=Path('work/graphics-sites/obj'))
    parser.add_argument('--log', type=Path, action='append', default=[])
    parser.add_argument('--control', type=Path, action='append', default=[])
    parser.add_argument('--csv', type=Path)
    args = parser.parse_args()
    sites = inventory(args.gen, args.log, args.objects)
    control = inventory(args.gen, args.control, args.objects) if args.control else {}
    if args.csv:
        with args.csv.open('w', newline='') as dest:
            output = csv.writer(dest)
            output.writerow(['unit','address','hook','dependency','slot','lines','accepted','declined',
                             'indirect','control','overwritten'])
            report(sites, control, output)
    else:
        report(sites, control, None)


if __name__ == '__main__':
    main()
