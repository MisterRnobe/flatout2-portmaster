"""Static D3D9 migration inventory. Run from the repo root after a full macOS production build."""
import argparse
import csv
from collections import Counter
from pathlib import Path
import re
import subprocess

from graphics_sites import DEPENDENCY, scan
from check_renderer_dependencies import RETIRED_IMPORTS, OFFLINE_ROUTES, check_guest_routes


def symbols(path, defined):
    output = subprocess.check_output(['nm', '-gU' if defined else '-gu', str(path)], text=True)
    return {line.split()[-1] for line in output.splitlines() if line.strip()}


def constant_calls(path, lines, sites):
    """Read the original four arguments, including fallbacks and unhooked writers."""
    hooks = {va: (hook, int(site.slot)) for (src, va, hook), site in sites.items()
             if src == path and site.slot in ('94', '109') and hook.startswith('DEVICE_')}
    call = re.compile(r'0x([A-F0-9]{8}): call dword ptr \[\w+ \+ 0x(178|1b4)\]', re.I)
    push = re.compile(r'PUSH32\(esp, (\w+)\);')
    native = re.compile(r'fo2_set_float_constants\(FO2_CONSTANT_(VERTEX|PIXEL), (\d+), (\d+|edx), '
                        r'\(const void\*\)ADDR\((\w+(?: \+ 0x[0-9A-F]+)?)\)\); /\* (?:constants |reference 0x|palette )([0-9A-F]{8}) \*/')
    for n, line in enumerate(lines):
        if 'fo2_set_float_constants(' in line:
            if not (match := native.search(line)):
                raise ValueError(f'Unclassified float constant at {path}:{n+1}')
            stage, first, count, data, pc = match.groups()
            yield (path, n+1, '0x'+pc, 'NATIVE', 'VS' if stage == 'VERTEX' else 'PS', first, count, data)
            continue
        if not (match := call.search(line)):
            continue
        va, slot = int(match[1], 16), int(match[2], 16)//4
        if va not in hooks and 'FO2_SLOT(' not in line:
            continue
        hook, expected = hooks.pop(va, ('VIRTUAL', slot))
        window = '\n'.join(lines[max(0, n-96):n]).rsplit(': call ', 1)[-1]
        args = push.findall(window)[-4:]
        if slot != expected or len(args) != 4 or f'{args[-1]} = MEM32(0x8DA788)' not in window:
            raise ValueError(f'Check constant receiver and stack at {va:08X}')
        count, data, first, device = args
        yield (path, n+1, f'0x{va:08X}', hook, 'VS' if slot == 94 else 'PS', first, count, data)
    if hooks:
        raise ValueError(f'Unclassified constant hooks in {path}: {sorted(hooks)}')


# Address arguments in the lift are zero-padded unsigned C constants.
_SUFFIX = r'(?:u(?:ll?)?|ll?u?)?\b'
_GLOBAL = re.compile(r'\b0x0*(8da7(?:18|84|88))' + _SUFFIX, re.I)
_ENTRY = re.compile(r'^void (sub_[0-9a-f]{8})\(', re.I)
_PC = re.compile(r'/\* 0x([0-9A-Fa-f]{8}):')


def global_accesses(path, lines):
    """Literal access forms only. Keep address arguments distinct from loads."""
    function = ''
    for n, line in enumerate(lines, 1):
        if entry := _ENTRY.match(line):
            function = entry[1]
        if '8da7' not in line.lower():
            continue
        code = line.partition('/*')[0].partition('//')[0]
        for match in _GLOBAL.finditer(code):
            before, after = code[:match.start()].rstrip(), code[match.end():].lstrip()
            if before.endswith(('MEM32(', 'read32(')) and after.startswith(')'):
                access = 'store' if re.match(r'\)\s*=(?!=)', after) else 'load'
            elif before.endswith('PUSH32(esp,'):
                access = 'push-address'
            else:
                access = 'literal'
            pc = _PC.search(line)
            yield str(path), n, '0x'+pc[1] if pc else '', match[1].lower(), function, access


def display_queries(path, lines):
    """Match the typed query inside each verified display instruction window."""
    query = None
    for n, line in enumerate(lines, 1):
        if ': native display */' in line:
            query = None
        if call := re.search(r'\beax = fo2_display_(\w+)\(', line):
            query = (n, call[1])
        if ': display */' in line:
            if not query or not (pc := _PC.search(line)):
                raise ValueError(f'Incomplete display query at {path}:{n}')
            yield str(path), query[0], '0x'+pc[1], query[1]
            query = None


def renderer_fields(path, lines):
    """Trace renderer and device register copies within straight-line blocks."""
    load = re.compile(r'^(e\w\w) = MEM32\(0x0*(8da7(?:18|98|88))' + _SUFFIX + r'\);', re.I)
    assign = re.compile(r'^(e\w\w) = (.*);')
    field = re.compile(r'MEM32\((e\w\w) \+ 0x4\)')
    aliases = {}
    for n, line in enumerate(lines, 1):
        code = line.partition('/*')[0].strip()
        if code.startswith(('void sub_', 'L_', 'RECOMP_CALL', 'RECOMP_ICALL', 'RECOMP_ITAIL',
                            'RECOMP_RETURN', 'goto ', 'if (', 'FO2_', 'RECOMP_HOOK')):
            aliases.clear()
        if not aliases and '8da7' not in code.lower():
            continue
        pc = _PC.search(line)
        for ref in field.finditer(code):
            register = ref[1]
            store = code.startswith(ref[0] + ' = ')
            value = code[len(ref[0])+3:].rstrip(';') if store else ''
            origin = aliases.get(register)
            if store and aliases.get(value) == '8da788':
                origin = '8da788'
            elif origin not in ('8da718', '8da798'):
                continue
            yield str(path), n, '0x'+pc[1] if pc else '', origin, 'store' if store else 'load', code
        if found := load.match(code):
            aliases[found[1]] = found[2].lower()
        elif write := assign.match(code):
            origin = aliases.get(write[2])
            if origin:
                aliases[write[1]] = origin
            else:
                aliases.pop(write[1], None)
        elif code.startswith('SET_'):
            aliases.clear()


def direct_virtuals(path, lines, sites):
    """Candidates with a literal receiver, table load and final push in one call window.

    Excludes hook fallbacks. This is a linear scan, not alias or control-flow analysis.
    """
    hooked = {va for src, va, _ in sites if src == path}
    load = re.compile(r'^(e\w\w) = MEM32\(0x0*(8DA78[48])' + _SUFFIX + r'\);', re.I)
    table = re.compile(r'^(e\w\w) = MEM32\((e\w\w)\);')
    call = re.compile(r'RECOMP_ICALL\(FO2_SLOT\((\w+),(0x\w+)\)\); /\* 0x(\w+):')
    write = re.compile(r'^(e\w\w) = ')
    receivers, tables = {}, {}
    # Display-mode setup writes two fields after pushing the receiver.
    # Only skip simple non-stack stores. A stack write may replace it.
    field_store = re.compile(r'^MEM32\(e(?:ax|bx|cx|dx|si|di|bp) \+ 0x[0-9A-Fa-f]+\) = (?:e\w\w|[0-9]+);$')
    last = ''
    for n, line in enumerate(lines, 1):
        code = line.strip()
        if match := call.match(code):
            reg, offset, pc = match.groups()
            receiver = tables.get(reg)
            if receiver in receivers and last == f'PUSH32(esp, {receiver});' and int(pc, 16) not in hooked:
                yield path, n, '0x'+pc, receivers[receiver], int(offset, 16)//4
        if code.startswith(('void sub_', 'RECOMP_CALL(', 'RECOMP_ICALL(', 'RECOMP_ITAIL(', 'FO2_', 'RECOMP_FLAGS_IN(')):
            receivers.clear()
            tables.clear()
        if match := write.match(code):
            reg = match[1]
            receivers.pop(reg, None)
            tables = {r: v for r, v in tables.items() if reg not in (r, v)}
            if match := load.match(code):
                receivers[reg] = match[2].lower()
            elif match := table.match(code):
                tables[reg] = match[2]
        statement = code.partition(' /*')[0]
        if not field_store.fullmatch(statement):
            last = statement


def inventory(dest):
    gen = Path('work/gen')
    obj = Path('work/production/obj')
    guest = Path('work/macos/obj')
    units = sorted(gen.glob('recomp_[0-9][0-9][0-9][0-9].c'))
    if not units:
        raise SystemExit('Missing game lift')
    variants = {'recomp_0023': obj/'models/recomp_0023_models.c',
                'recomp_0024': guest/'recomp_0024_materials.c'}
    sites = {}
    viewports = surface_materials = stage_resets = 0
    constants = []
    matrices = []
    matrix = re.compile(r'fo2_set_transform\(FO2_MATRIX_(\w+), \(const void\*\)ADDR\((\w+)\)\); /\* matrix ([A-F0-9]{8}) \*/')
    raster_writes = []
    raster = re.compile(r'fo2_set_raster\(FO2_RASTER_(\w+), (\w+)\); /\* raster ([A-F0-9]{8}) \*/')
    samplers = []
    sampler = re.compile(r'fo2_set_sampler\((\w+), FO2_SAMPLER_(\w+), (\w+)\); /\* sampler ([A-F0-9]{8}) \*/')
    displays = []
    device_refs = []
    lifetime = []
    fields = []
    virtuals = []
    slots = Counter()
    for unit in units:
        path = variants.get(unit.stem, unit)
        source = path.read_text()
        slots[str(path)] = source.count('FO2_SLOT(')
        viewports += source.count('fo2_set_viewport(')
        surface_materials += source.count('fo2_reset_surface_material(')
        stage_resets += source.count('fo2_reset_texture_stages();')
        if 'fo2_set_transform(' in source:
            for n, line in enumerate(source.splitlines(), 1):
                if match := matrix.search(line):
                    matrices.append((str(path), n, '0x'+match[3], match[1], match[2]))
        if 'fo2_set_raster(' in source:
            for n, line in enumerate(source.splitlines(), 1):
                if match := raster.search(line):
                    raster_writes.append((str(path), n, '0x'+match[3], match[1], match[2]))
        if 'fo2_set_sampler(' in source:
            for n, line in enumerate(source.splitlines(), 1):
                if match := sampler.search(line):
                    samplers.append((str(path), n, '0x'+match[4], *match.groups()[:3]))
        if 'fo2_display_' in source:
            displays.extend(display_queries(path, source.splitlines()))
        if '8da7' in source.lower():
            fields.extend(renderer_fields(path, source.splitlines()))
            refs = list(global_accesses(path, source.splitlines()))
            device_refs.extend(sorted({row[:4] for row in refs}))
            lifetime.extend(('lift', *row) for row in refs if row[3] != '8da718')
        if 'FO2_' in source:
            lines = source.splitlines()
            scan(str(path), lines, {}, sites)
            if '8da78' in source.lower():
                virtuals.extend(direct_virtuals(str(path), lines, sites))
            if 'fo2_set_float_constants(' in source or '0x178]' in source or '0x1b4]' in source:
                constants.extend(constant_calls(str(path), lines, sites))
            del lines
    dest.mkdir(parents=True, exist_ok=True)
    with (dest/'constants.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'hook', 'stage', 'first', 'count', 'data'])
        writer.writerows(constants)
    print('Constant writes:', Counter((row[4], 'native' if row[3]=='NATIVE' else 'legacy') for row in constants))
    with (dest/'matrices.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'slot', 'operand'])
        writer.writerows(matrices)
    print('Native transforms:', len({row[2] for row in matrices}), 'addresses,',
          len(matrices), 'copies,', len({row[3] for row in matrices}), 'slots')
    with (dest/'raster.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'property', 'value'])
        writer.writerows(raster_writes)
    print('Native raster writes:', len({row[2] for row in raster_writes}), 'addresses,',
          len(raster_writes), 'copies,', len({row[3] for row in raster_writes}), 'properties')
    with (dest/'samplers.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'slot', 'property', 'value'])
        writer.writerows(samplers)
    print('Native viewport writes:', viewports, 'surface material resets:', surface_materials)
    print('Native texture stage resets:', stage_resets)
    print('Native sampler writes:', len({row[2] for row in samplers}), 'addresses,', len(samplers), 'copies')
    with (dest/'display.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'query'])
        writer.writerows(displays)
    print('Native display queries:', len({row[2] for row in displays}), 'addresses,', len(displays), 'copies')
    with (dest/'device.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'global'])
        writer.writerows(sorted(device_refs))
    for key in ('8da788', '8da784', '8da718'):
        refs = [(p, va) for p, _, va, k in device_refs if k == key]
        print(key, len(refs), 'literal lines,', len({va for _, va in refs if va}),
              'annotated addresses,', Counter(Path(p).name for p, _ in refs))
    for path in sorted(Path('runtime').rglob('*')):
        if path.suffix not in {'.cpp', '.inc', '.h', '.mm', '.c'}:
            continue
        with path.open() as stream:
            lifetime.extend(('runtime', *row) for row in global_accesses(path, stream) if row[3] != '8da718')
    with (dest/'renderer_fields.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'origin', 'access', 'code'])
        writer.writerows(fields)
    print('Renderer +4 candidates:', len(fields))
    with (dest/'device_lifetime.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['scope', 'source', 'line', 'address', 'global', 'lift_function', 'access'])
        writer.writerows(lifetime)
    print('Adapter/device access forms:', Counter((scope, key, access)
          for scope, _, _, _, key, _, access in lifetime))
    with (dest/'direct_virtuals.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'line', 'address', 'global', 'slot'])
        writer.writerows(virtuals)
    print('Direct virtual candidates outside hooks:', len({row[2] for row in virtuals}), 'addresses,',
          len(virtuals), 'copies')
    with (dest/'hooks.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['source', 'address', 'hook', 'dependency', 'slot', 'lines'])
        for (path, va, hook), site in sorted(sites.items()):
            writer.writerow([path, f'0x{va:08X}', hook, DEPENDENCY[hook], site.slot,
                             ' '.join(map(str, sorted(site.copies)))])
    print(len(units), 'units,', len(sites), 'hook sites,',
          len({va for _, va, _ in sites}), 'addresses,',
          sum(len(s.copies) for s in sites.values()), 'copies')
    print('Mixed virtual calls (not D3D9 counts):', sum(slots.values()))
    for hook in sorted(DEPENDENCY):
        rows = [s for s in sites.values() if s.hook == hook]
        print(hook, len(rows), sum(len(s.copies) for s in rows))
    imports = re.findall(r'"(d3d[^"]+![^"]+)"', (gen/'recomp_imports.c').read_text(), re.I)
    if imports:
        raise ValueError(f'Unexpected game graphics imports: {imports}')
    print('Game graphics imports:', len(imports))
    # Global exports alone miss file-local token decoders and shortcut tables.
    with (dest/'guest_routes.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['binary', 'route', 'present'])
        for name in ('fo2', 'fo2-diagnostics', 'fo2-model-reference', 'fo2-effects'):
            linked = subprocess.check_output(['nm', '-C', str(obj.parent/name)], text=True)
            found = check_guest_routes(linked, offline=name=='fo2-effects')
            writer.writerows((name, route, int(route in found)) for route in RETIRED_IMPORTS + OFFLINE_ROUTES)
            print(name, 'legacy graphics routes:', len(found))
    # Use the actual player variant, excluding the offline compiler and reference objects.
    host = [obj/(name+'.o') for name in ('clean/main', 'models/guest_runtime', 'clean/command_stream', 'command_consumer',
            'renderer', 'material_draw', 'thread_stats', 'frame_stats',
            'display', 'session', 'metal_presentation', 'images', 'metal_pixels', 'metal_pixel_input', 'geometry', 'metal_geometry', 'metal_programs', 'registers', 'state_input', 'metal_state', 'metal_scene')]
    providers = {p: symbols(p, True) for p in host}
    objects = host + [obj/'port_native.o', obj/'fo2_video.o']
    objects += [(obj/'models' if p.stem in ('recomp_0021', 'recomp_0023') else guest)/(p.stem+'.o')
                for p in sorted(gen.glob('recomp_*.c'))]
    player = symbols(obj.parent/'fo2', True)
    edges = Counter()
    with (dest/'links.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(['consumer', 'provider_candidate', 'symbol', 'exported_in_player'])
        for consumer in objects:
            refs = symbols(consumer, False)
            for provider, exports in providers.items():
                for name in sorted(refs & exports):
                    writer.writerow([consumer, provider, name, int(name in player)])
                    if name in player:
                        edges['lift' if consumer.stem.startswith('recomp_') else consumer.stem,
                              provider.stem] += 1
    for (consumer, provider), count in sorted(edges.items()):
        print(consumer, '->', provider, count)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=Path('work/abi-inventory'))
    inventory(parser.parse_args().out)
