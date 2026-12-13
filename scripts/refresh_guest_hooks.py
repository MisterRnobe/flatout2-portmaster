"""Add shared runtime hooks to already lifted Zoom game code."""
import re
from pathlib import Path
from tempfile import NamedTemporaryFile


# Match the entire argument setup. Offsets in the fast branch are relative
# to ESP before any pushes. Keep register and draw-cache writes on success.
DRAW_RANGES = (
    ("""    ecx = MEM32(eax); /* 0x005AB6D1: mov ecx, dword ptr [eax] */
    PUSH32(esp, edx); /* 0x005AB6D3: push edx */
    edx = MEM32(esp + 0x14); /* 0x005AB6D4: mov edx, dword ptr [esp + 0x14] */
    PUSH32(esp, 0); /* 0x005AB6D8: push 0 */
    PUSH32(esp, ebp); /* 0x005AB6DA: push ebp */
    PUSH32(esp, 0); /* 0x005AB6DB: push 0 */
    PUSH32(esp, edx); /* 0x005AB6DD: push edx */
    PUSH32(esp, 4); /* 0x005AB6DE: push 4 */
    PUSH32(esp, eax); /* 0x005AB6E0: push eax */
    RECOMP_ICALL(MEM32(ecx + 0x148)); /* 0x005AB6E1: call dword ptr [ecx + 0x148] */""",
     """FO2_DRAW_RANGE(eax, 1, 4, 0, edx, MEM32(esp + 0x10), 0, ebp)""",
     """        edx = MEM32(esp + 0x10);"""),
    ("""    edx = MEM32(eax); /* 0x005AD569: mov edx, dword ptr [eax] */
    PUSH32(esp, ecx); /* 0x005AD56B: push ecx */
    ecx = MEM32(esp + 0x10); /* 0x005AD56C: mov ecx, dword ptr [esp + 0x10] */
    PUSH32(esp, ecx); /* 0x005AD570: push ecx */
    ecx = MEM32(esi + 0x14); /* 0x005AD571: mov ecx, dword ptr [esi + 0x14] */
    PUSH32(esp, ecx); /* 0x005AD574: push ecx */
    PUSH32(esp, eax); /* 0x005AD575: push eax */
    MEM32(0x8DA7AC) = edi; /* 0x005AD576: mov dword ptr [0x8da7ac], edi */
    MEM32(0x8DA7B0) = ebx; /* 0x005AD57C: mov dword ptr [0x8da7b0], ebx */
    RECOMP_ICALL(MEM32(edx + 0x144)); /* 0x005AD582: call dword ptr [edx + 0x144] */""",
     """FO2_DRAW_RANGE(eax, 0, MEM32(esi + 0x14), MEM32(esp + 0xC), ecx, 0, 0, 0)""",
     """        ecx = MEM32(esi + 0x14);
        MEM32(0x8DA7AC) = edi;
        MEM32(0x8DA7B0) = ebx;"""),
    ("""    edx = MEM32(eax); /* 0x005AD62C: mov edx, dword ptr [eax] */
    PUSH32(esp, ecx); /* 0x005AD62E: push ecx */
    ecx = MEM32(esp + 0x14); /* 0x005AD62F: mov ecx, dword ptr [esp + 0x14] */
    PUSH32(esp, ecx); /* 0x005AD633: push ecx */
    ecx = (uint32_t)MEM16(esi + 0x18); /* 0x005AD634: movzx ecx, word ptr [esi + 0x18] */
    PUSH32(esp, ecx); /* 0x005AD638: push ecx */
    ecx = (uint32_t)MEM16(esi + 0x20); /* 0x005AD639: movzx ecx, word ptr [esi + 0x20] */
    PUSH32(esp, ecx); /* 0x005AD63D: push ecx */
    ecx = MEM32(esp + 0x1C); /* 0x005AD63E: mov ecx, dword ptr [esp + 0x1c] */
    PUSH32(esp, ecx); /* 0x005AD642: push ecx */
    ecx = MEM32(esi + 0x14); /* 0x005AD643: mov ecx, dword ptr [esi + 0x14] */
    PUSH32(esp, ecx); /* 0x005AD646: push ecx */
    PUSH32(esp, eax); /* 0x005AD647: push eax */
    MEM32(0x8DA7C0) = edi; /* 0x005AD648: mov dword ptr [0x8da7c0], edi */
    RECOMP_ICALL(MEM32(edx + 0x148)); /* 0x005AD64E: call dword ptr [edx + 0x148] */""",
     """FO2_DRAW_RANGE(eax, 1, MEM32(esi + 0x14), MEM32(esp + 0x10), ecx,
                       MEM32(esp + 0xC), MEM16(esi + 0x20), MEM16(esi + 0x18))""",
     """        ecx = MEM32(esi + 0x14);
        MEM32(0x8DA7C0) = edi;"""),
)


# All three mesh paths bind stream zero at offset zero. Verify every
# push, including fixed fields, before omitting the guest call.
BUFFER_BINDS = (
    ("""    ecx = MEM32(eax); /* 0x005AB64F: mov ecx, dword ptr [eax] */
    PUSH32(esp, 0x18u); /* 0x005AB651: push 0x18 */
    PUSH32(esp, 0); /* 0x005AB653: push 0 */
    PUSH32(esp, edi); /* 0x005AB655: push edi */
    PUSH32(esp, 0); /* 0x005AB656: push 0 */
    PUSH32(esp, eax); /* 0x005AB658: push eax */
    RECOMP_ICALL(MEM32(ecx + 0x190)); /* 0x005AB659: call dword ptr [ecx + 0x190] */""",
     "FO2_BIND_BUFFER(eax, 0, edi, 24)", ""),
    ("""    ecx = MEM32(eax); /* 0x005AB686: mov ecx, dword ptr [eax] */
    PUSH32(esp, edi); /* 0x005AB688: push edi */
    PUSH32(esp, eax); /* 0x005AB689: push eax */
    RECOMP_ICALL(MEM32(ecx + 0x1A0)); /* 0x005AB68A: call dword ptr [ecx + 0x1a0] */""",
     "FO2_BIND_BUFFER(eax, 1, edi, 0)", ""),
    ("""    ecx = MEM32(eax); /* 0x005AD551: mov ecx, dword ptr [eax] */
    PUSH32(esp, ebx); /* 0x005AD553: push ebx */
    PUSH32(esp, 0); /* 0x005AD554: push 0 */
    PUSH32(esp, edi); /* 0x005AD556: push edi */
    PUSH32(esp, 0); /* 0x005AD557: push 0 */
    PUSH32(esp, eax); /* 0x005AD559: push eax */
    RECOMP_ICALL(MEM32(ecx + 0x190)); /* 0x005AD55A: call dword ptr [ecx + 0x190] */""",
     "FO2_BIND_BUFFER(eax, 0, edi, ebx)", ""),
    ("""    ecx = MEM32(eax); /* 0x005AD5ED: mov ecx, dword ptr [eax] */
    PUSH32(esp, ebx); /* 0x005AD5EF: push ebx */
    PUSH32(esp, 0); /* 0x005AD5F0: push 0 */
    PUSH32(esp, edi); /* 0x005AD5F2: push edi */
    PUSH32(esp, 0); /* 0x005AD5F3: push 0 */
    PUSH32(esp, eax); /* 0x005AD5F5: push eax */
    RECOMP_ICALL(MEM32(ecx + 0x190)); /* 0x005AD5F6: call dword ptr [ecx + 0x190] */""",
     "FO2_BIND_BUFFER(eax, 0, edi, ebx)", ""),
    ("""    edx = MEM32(eax); /* 0x005AD619: mov edx, dword ptr [eax] */
    PUSH32(esp, edi); /* 0x005AD61B: push edi */
    PUSH32(esp, eax); /* 0x005AD61C: push eax */
    RECOMP_ICALL(MEM32(edx + 0x1A0)); /* 0x005AD61D: call dword ptr [edx + 0x1a0] */""",
     "FO2_BIND_BUFFER(eax, 1, edi, 0)", ""),
)


def range_branch(original: str, condition: str, updates: str) -> str:
    fallback = '\n'.join('    ' + line for line in original.splitlines())
    writes = updates + '\n' if updates else ''
    return (f'    if ({condition}) {{\n{writes}        eax = 0;\n'
            f'    }} else {{\n{fallback}\n    }}')


def direct_ranges(source: str, path: Path) -> str:
    for original, condition, updates in DRAW_RANGES + BUFFER_BINDS:
        load, setup = original.split('\n', 1)
        register = load.split()[0]
        # Migrate already lifted units with the old token-taking hooks.
        target = setup.split('RECOMP_ICALL(')[1].split(');')[0]
        old = condition.replace('(', '(' + target + ', ', 1)
        previous = load + '\n' + range_branch(setup, old, updates)
        # On success the hook returns the original guest register value.
        # On decline the first fallback instruction reloads it from eax.
        block = range_branch(original, f'({register} = {condition}) != 0', updates)
        legacy = original.replace('RECOMP_ICALL', 'FO2_SPRITE_CALL')
        source = source.replace(previous, original).replace(block, original).replace(legacy, original)
        if source.count(original) != 1:
            raise ValueError(f'Unexpected render setup at {original.splitlines()[-1]} in {path}')
        source = source.replace(original, block)
    return source


SHARED_HOOKS = {
    'recomp_0023.c': {},
    'recomp_0024.c': {},
    'recomp_0004.c': {
        '004622DA': 'edi = MEM32(eax * 4 + 0x8DD040); /* 0x004622DA: mov edi, dword ptr [eax*4 + 0x8dd040] */',
    },
    'recomp_0014.c': {
        '004FF087': 'edx = eax; /* 0x004FF087: mov edx, eax */',
        '004FF405': 'RECOMP_CALL(sub_004FF1D0); /* 0x004FF405: call 0x4ff1d0 */',
        '004FF41A': 'RECOMP_CALL(sub_0060048F); /* 0x004FF41A: call 0x60048f */',
        '005021D8': 'eax = MEM32(0x8D7800); /* 0x005021D8: mov eax, dword ptr [0x8d7800] */',
        '00502185': 'esi = POP32_VAL(esp); /* 0x00502185: pop esi */',
    },
    'recomp_0017.c': {
        '00524294': 'eax = esi; /* 0x00524294: mov eax, esi */',
    },
}


# Restrict rewriting to the engine renderer and lifted D3DX effect code.
# The runtime verifies the device handle and arity before dispatch.
STATE_UNITS = {'recomp_0023.c', 'recomp_0024.c', 'd3dx_recomp_0003.c',
               'd3dx_recomp_0004.c', 'd3dx_recomp_0017.c', 'd3dx_recomp_0020.c',
               'd3dx_recomp_0021.c', 'd3dx_recomp_0033.c'}
# Slots 4/5 belong to a state block, 59-61 to its device. Check the
# interface token before consuming even a single stack argument.
STATE_WORDS = {4: 1, 5: 1, 59: 3, 60: 1, 61: 2,
               37: 3, 39: 2, 44: 3, 46: 3, 47: 2, 49: 2, 57: 3, 65: 3, 67: 4, 69: 4,
               75: 2, 87: 2, 89: 2, 92: 2, 94: 4, 96: 4, 98: 4, 102: 3, 107: 2,
               109: 4, 111: 4, 113: 4}
STATE_CALL = re.compile(r'^    RECOMP_ICALL(?P<lw>_LW\(0, |\()(?P<target>MEM32\((?P<table>e[abcd]x|e[sd]i|ebp) \+ 0x([0-9A-F]+)\))\);( /\* 0x[0-9A-F]+: call .*? \*/)$')
# Never move a stack-relative read, an expression with side effects, or a label.
STATE_PUSH = re.compile(r'^    PUSH32\(esp, (e[abcd]x|e[sd]i|ebp|(?:0x[0-9A-F]+|\d+)u?|MEM32\((?:e[abcd]x|e[sd]i|ebp)(?: \+ (?:0x[0-9A-F]+|\(-0x[0-9A-F]+\)))?\))\); /\* .* \*/$')


def direct_state(source: str) -> str:
    lines = []
    source_lines = source.splitlines(keepends=True)
    stream = enumerate(source_lines)
    for i, line in stream:
        match = STATE_CALL.match(line)
        if not match:
            lines.append(line)
            continue
        form, target, table, offset, comment = match.groups()
        method, remainder = divmod(int(offset, 16), 4)
        words = STATE_WORDS.get(method)
        if remainder or not words:
            lines.append(line)
            continue
        # LW(0) leaves the local x87 window unchanged. Only the original
        # call spills flags, so keep its paired reload inside the fallback.
        lw = form.startswith('_LW')
        if lw:
            if (method not in (44, 57, 69, 94, 109) or i+1 >= len(source_lines)
                    or source_lines[i+1] != '    RECOMP_FLAGS_IN();\n'):
                lines.append(line)
                continue
            line += '    ' + next(stream)[1]
        pushes = [STATE_PUSH.match(s) for s in lines[-words:]]
        if len(pushes) == words and all(pushes):
            args = ', '.join(p[1] for p in reversed(pushes))
            fallback = ''.join('    ' + s for s in lines[-words:] + [line])
            del lines[-words:]
            lines.append(f'    if (FO2_STATE_ARGS({target}, {method}, {words}, {args})) {{\n'
                         f'        eax = 0;\n    }} else {{\n{fallback}    }}\n')
        elif lw:
            lines.append(f'    FO2_DEVICE_STACK_LW({table}, {method}, {words});{comment}\n')
        else:
            lines.append(f'    FO2_STATE_STACK({target}, {method}, {words});{comment}\n')
    return ''.join(lines)


# Match the canonical hooks, including those in previously lifted units.
# A split setup can be shared by multiple branches. Never move a load
# across a label, or past an argument that depends on its destination.
DEVICE_HOOK = re.compile(
    r'^(?P<load>    (?P<dest>e[abcd]x|e[sd]i|ebp) = MEM32\((?P<self>e[abcd]x|e[sd]i|ebp)\); /\* [^\n]+ \*/\n)?'
    r'    (?P<guard>if \()?FO2_STATE_(?P<form>ARGS|STACK)\(MEM32\((?P<table>e[abcd]x|e[sd]i|ebp) \+ 0x(?P<offset>[0-9A-F]+)\), '
    r'(?P<method>\d+), (?P<words>\d+)(?P<tail>, [^\n]+?\)\) \{\n        eax = 0;\n    \} else \{\n|\);)', re.M)


def device_setters(source: str) -> str:
    def replace(m):
        method, words = int(m['method']), int(m['words'])
        if (method in (4, 5, 59, 60, 61) or STATE_WORDS.get(method) != words
                or int(m['offset'], 16) != method * 4):
            return m[0]
        load, table = m['load'] or '', m['table']
        if m['form'] == 'STACK':
            return load + f'    FO2_DEVICE_STACK({table}, {method}, {words});'
        args = m['tail'][2:].rsplit(')) {', 1)[0]
        if (load and table == m['dest'] and args.startswith(m['self'] + ', ')
                and table not in args):
            return (f'    if (({table} = FO2_DEVICE_DIRECT({method}, {words}, {args})) != 0) {{\n'
                    f'        eax = 0;\n    }} else {{\n    {load}')
        return load + f'    if (FO2_DEVICE_ARGS({table}, {method}, {words}{m["tail"]}'
    return DEVICE_HOOK.sub(replace, source)


# Split D3DX setters can share one load across shader branches. Substitute
# only the load itself, never hoist it or change the value of the register.
SPLIT_SETTER = re.compile(r'^    (?:if \()?FO2_DEVICE_(?:STACK(?:_LW)?|ARGS)\((e[abcd]x|e[sd]i|ebp),')
TABLE_LOAD = re.compile(r'^    (e[abcd]x|e[sd]i|ebp) = MEM32\((e[abcd]x|e[sd]i|ebp)\); /\* ')
SETTER_ENTRY = re.compile(r'^L_([0-9A-F]+):\n' + SPLIT_SETTER.pattern[1:], re.M)
TAIL_CALL = re.compile(r'^    RECOMP_ITAIL\(0x([0-9A-F]+)u\);')


def split_device_loads(source: str) -> str:
    lines = source.splitlines(keepends=True)
    entries = dict(SETTER_ENTRY.findall(source))
    for i, line in enumerate(lines):
        if 'FO2_DEVICE_' not in line and 'RECOMP_ITAIL(' not in line:
            continue
        setter = SPLIT_SETTER.match(line)
        tail = TAIL_CALL.match(line)
        reg = setter[1] if setter else entries.get(tail[1]) if tail else None
        if not reg:
            continue
        for j in range(i - 1, max(-1, i - 32), -1):
            prev = lines[j]
            if ('RECOMP_ENTER' in prev or 'RECOMP_RETURN' in prev or 'CALL(' in prev
                    or 'FO2_' in prev or prev.startswith('}')):
                break
            if prev.startswith('    ' + reg + ' = '):
                if TABLE_LOAD.match(prev):
                    lines[j] = prev.replace('MEM32(', 'FO2_DEVICE_LOAD(', 1)
                break
    return ''.join(lines)


# A one-argument COM call with the same register as receiver and
# vtable owner. Slot offsets alone also occur on unrelated game objects.
REFERENCE_CALL = re.compile(
    r'^    (?P<table>e[abcd]x|e[sd]i|ebp) = MEM32\((?P<obj>e[abcd]x|e[sd]i|ebp)\); /\* [^\n]+ \*/\n'
    r'    PUSH32\(esp, (?P=obj)\); /\* [^\n]+ \*/\n'
    r'    RECOMP_ICALL(?:_LW\(0, |\()MEM32\((?P=table) \+ 0x(?P<slot>[48])\)\); /\* [^\n]+ \*/$', re.M)


# The effect parameter assignment in sub_00AFBCAF retains the new
# texture before releasing the old one. Keep that order in both branches.
EFFECT_REFS = {'00AFBCE4': '4', '00AFBCF1': '8', '00AFBD26': '4', '00AFBD33': '8'}
SETUP_REFS = {
    'd3dx_recomp_0015.c': dict.fromkeys(('00AD7CB2', '00AD7751', '00AD7761', '00AD7771', '00AD7781'), '8'),
    'd3dx_recomp_0020.c': {
        '00B09C0F': '4',
        **dict.fromkeys(('00AFF5A3', '00AFF5E6', '00AFF5FF', '00AFF60F',
                         '00AFF696', '00AFF6D9', '00AFF6F2', '00AFF702',
                         '00B04A1F', '00B04A36', '00B04A46', '00B04B55', '00B04B6C', '00B04B7C',
                         '00B04C8B', '00B04CA2', '00B04CB2', '00B04DC1', '00B04DD8', '00B04DE8'), '8'),
    },
    'd3dx_recomp_0021.c': {'00B0B965': '4', '00B0BA38': '8'},
}
REFERENCE_UNITS = {'d3dx_recomp_0019.c', 'recomp_0023.c', 'recomp_0024.c'}


def direct_references(source: str, sites=None) -> str:
    def replace(m):
        if sites is not None:
            address = re.search(r'/\* 0x([0-9A-F]+): call ', m[0])
            if not address or sites.get(address[1]) != m['slot']:
                return m[0]
        if m['table'] == m['obj']:
            return m[0]
        fallback = '\n'.join('        ' + line for line in m[0].splitlines())
        release = int(m['slot'] == '8')
        return (f'    {{\n        const uint64_t ref_result = FO2_RESOURCE_REF({m["obj"]}, {release});\n'
                f'        if (ref_result) {{\n            {m["table"]} = (uint32_t)(ref_result >> 32);\n'
                f'            eax = (uint32_t)ref_result;\n        }} else {{\n'
                f'{fallback}\n        }}\n    }}')
    return REFERENCE_CALL.sub(replace, source)


# Both streaming lock functions save EBP before this sequence. Preserve
# the saved word, the LEA destination and the table register on success.
BUFFER_LOCK = re.compile(
    r'^    ebp = MEM32\(eax\); /\* 0x005B0(?:D1B|F8B): [^\n]+\n'
    r'    PUSH32\(esp, edx\); /\* [^\n]+\n'
    r'    edi = esi \+ (?P<offset>0x28|0x30); /\* [^\n]+\n'
    r'    PUSH32\(esp, edi\); /\* [^\n]+\n'
    r'    PUSH32\(esp, ebx\); /\* [^\n]+\n'
    r'    PUSH32\(esp, ecx\); /\* [^\n]+\n'
    r'    PUSH32\(esp, eax\); /\* [^\n]+\n'
    r'    RECOMP_ICALL\(MEM32\(ebp \+ 0x2C\)\); /\* 0x005B0(?:D25|F95): [^\n]+$', re.M)
VERTEX_UNLOCK = re.compile(
    r'^    eax = MEM32\(ecx\); /\* 0x005B0FD6: [^\n]+\n'
    r'    PUSH32\(esp, ecx\); /\* 0x005B0FD8: [^\n]+\n'
    r'    RECOMP_ICALL\(MEM32\(eax \+ 0x30\)\); /\* 0x005B0FD9: [^\n]+$', re.M)

# Other setups interleave stack reads, branches and writes. Keep them
# intact and replace only the call at the verified instruction address.
RESOURCE_SITES = {
    11: ('005B0CC4', '005B0F22'), 12: ('005B0D91',),
    19: ('005AE1C4', '005AE1DA', '005AE757', '005AE76E', '005AEA00', '005AEA1F'),
    20: ('005AE238', '005AE248', '005AE7FA', '005AE80B', '005AEA7E'),
    23: ('005AD99A',), 25: ('005ADB0D',), 26: ('005ABE55', '005ABF34', '005B0EC7'),
    27: ('005ABEC2', '005ABFA4', '005B0C64'),
}


def direct_resources(source: str) -> str:
    def inline(m):
        fallback = '\n'.join('        ' + line for line in m[0].splitlines())
        if m.re is BUFFER_LOCK:
            out = 'esi + ' + m['offset']
            call = f'11, eax, ecx, ebx, {out}, edx'
            writes = f'            edi = {out};\n            ebp = (uint32_t)(resource_result >> 32);\n'
        else:
            call, writes = '12, ecx', ''
        return (f'    {{\n        const uint64_t resource_result = FO2_RESOURCE_ARGS({call});\n'
                f'        if (resource_result) {{\n{writes}            eax = (uint32_t)resource_result;\n'
                f'        }} else {{\n{fallback}\n        }}\n    }}')

    def stacked(m):
        table, offset, comment, address = m.groups()
        method, remainder = divmod(int(offset, 16), 4)
        if remainder or address not in RESOURCE_SITES.get(method, ()):
            return m[0]
        return f'    FO2_RESOURCE_STACK({table}, {method});{comment}'

    # Tail transfer keeps the caller's return address above the arguments.
    source = source.replace(
        '    RECOMP_ITAIL(MEM32(eax + 0x50)); RECOMP_RETURN(); /* 0x005AEA8D: jmp dword ptr [eax + 0x50] */',
        '    FO2_RESOURCE_TAIL(eax, 20); RECOMP_RETURN(); /* 0x005AEA8D: jmp dword ptr [eax + 0x50] */')
    source = VERTEX_UNLOCK.sub(inline, BUFFER_LOCK.sub(inline, source))
    return re.sub(r'^    RECOMP_ICALL\(MEM32\((e[abcd]x|ebp) \+ 0x([0-9A-F]+)\)\);'
                  r'( /\* 0x([0-9A-F]+): call [^\n]+ \*/)$', stacked, source, flags=re.M)


# Only known startup call sites. Several slots overlap state blocks, so
# match both raw calls and the guarded fallback in already refreshed lifts.
SETUP_SITES = {
    3: ('00AFF568', '00AFF5C1', '00AFF65B', '00AFF6B4'),
    4: ('005A5887', '005A6BA8', '00AFF551', '00AFF57F', '00AFF5C8',
        '00AFF644', '00AFF672', '00AFF6BB'),
    5: ('005AD974', '005B0AEE'),
    6: ('005B06B9',), 7: ('005B06F7', '00B0908D'), 9: ('005B0785',),
    10: ('005A6A11', '005A6BF4', '005A6C0F', '005A6C2D', '005A6C55',
         '005A6C7D', '005A6CAB', '005A6CD9', '005A6D01', '005AEB28',
         '005AEB54', '005AEB80', '005AEBAC', '005AEBD8', '005AEC04',
         '005B0969', '005B0985', '005B09A1'),
    11: ('005B09E6',), 14: ('005A58AB', '005A63B8', '005B0A97'),
    16: ('005A6B95',), 60: ('00B04D0A',), 70: ('00B0B853',),
    86: ('005ACDD5', '00B0B706', '00B0BA11'),
    91: ('00AF3F5A',), 106: ('00AF3FBD',),
}


def direct_setup(source: str) -> str:
    def replace(m):
        method, remainder = divmod(int(m['offset'], 16), 4)
        if remainder or m['address'] not in SETUP_SITES.get(method, ()):
            return m[0]
        if m['state'] and m['state'] != f', {method}, 1':
            return m[0]
        return f'{m["indent"]}FO2_SETUP_STACK({m["table"]}, {method});{m["comment"]}'
    return re.sub(r'^(?P<indent> +)(?:RECOMP_ICALL|FO2_STATE_STACK)\(MEM32\('
                  r'(?P<table>e[abcd]x|e[sd]i|ebp) \+ 0x(?P<offset>[0-9A-F]+)\)'
                  r'(?P<state>, \d+, \d+)?\);(?P<comment> /\* 0x(?P<address>[0-9A-F]+): call [^\n]+ \*/)$',
                  replace, source, flags=re.M)


SURFACE_UNITS = {'recomp_0023.c', 'recomp_0024.c', 'd3dx_recomp_0015.c'}
SURFACE_SITES = {
    12: ('00AD7609', '00AD77EC'),
    13: ('005AD9AE', '005ADB21', '00AD7617', '00AD762F', '00AD7A90', '00AD7BD9', '00AD7C26', '00AD7E0B', '005AEA39'),
    14: ('00AD76C2', '00AD76C8', '00AD76F2', '005AEA96'),
    17: ('005AE157', '005AE173', '005AE6E8', '005AE705'),
    18: ('005A9BB0', '005AAE90', '005AAE96', '005ADDF0', '005ADE0C',
         '005AE2BA', '005AE2D6', '005AE863', '005AE87F', '00AD7933'),
    30: ('00AD771F',), 31: ('005AEAB4',),
    34: ('005A9CC6', '005AA46D', '00AD79AE'), 36: ('005AAF6D',),
    38: ('005AAD4F', '005A9C3F', '005AA3E0'), 40: ('005AAD62',),
}


def direct_surfaces(source: str) -> str:
    # Preserve the original x87 window convention when declining a call.
    def replace(m):
        call, table, offset, comment, address = m.groups()
        method, remainder = divmod(int(offset, 16), 4)
        if remainder or address not in SURFACE_SITES.get(method, ()):
            return m[0]
        return f'    FO2_SURFACE_STACK({table}, {method}, {call});{comment}'
    return re.sub(r'^    (RECOMP_ICALL(?:_LW\(0, |\()MEM32\((e[abcd]x|e[sd]i|ebp) \+ 0x([0-9A-F]+)\)\));'
                  r'( /\* 0x([0-9A-F]+): call [^\n]+ \*/)$', replace, source, flags=re.M)


# Clear saves ESI before pushing six parameters. The original depth
# bits and color are at ESP+8 and ESP+4 before that save.
FRAME_CLEAR = """    edx = MEM32(ecx); /* 0x005A57EF: mov edx, dword ptr [ecx] */
    PUSH32(esp, esi); /* 0x005A57F1: push esi */
    esi = MEM32(esp + 0xC); /* 0x005A57F2: mov esi, dword ptr [esp + 0xc] */
    PUSH32(esp, 0); /* 0x005A57F6: push 0 */
    PUSH32(esp, esi); /* 0x005A57F8: push esi */
    esi = MEM32(esp + 0x10); /* 0x005A57F9: mov esi, dword ptr [esp + 0x10] */
    PUSH32(esp, esi); /* 0x005A57FD: push esi */
    PUSH32(esp, eax); /* 0x005A57FE: push eax */
    PUSH32(esp, 0); /* 0x005A57FF: push 0 */
    PUSH32(esp, 0); /* 0x005A5801: push 0 */
    PUSH32(esp, ecx); /* 0x005A5803: push ecx */
    RECOMP_ICALL(MEM32(edx + 0xAC)); /* 0x005A5804: call dword ptr [edx + 0xac] */"""
FRAME_PRESENT = """    PUSH32(esp, edi); /* 0x005A617A: push edi */
    PUSH32(esp, edi); /* 0x005A617B: push edi */
    PUSH32(esp, edi); /* 0x005A617C: push edi */
    PUSH32(esp, edi); /* 0x005A617D: push edi */
    ebx = ecx; /* 0x005A617E: mov ebx, ecx */
    ecx = MEM32(eax); /* 0x005A6180: mov ecx, dword ptr [eax] */
    PUSH32(esp, eax); /* 0x005A6182: push eax */
    RECOMP_ICALL(MEM32(ecx + 0x44)); /* 0x005A6183: call dword ptr [ecx + 0x44] */"""


# Only these device calls are scene markers. The same slots occur on
# unrelated game objects. Restore flags only if the original call ran.
FRAME_BEGIN = """    ecx = MEM32(eax); /* 0x005AAC29: mov ecx, dword ptr [eax] */
    PUSH32(esp, eax); /* 0x005AAC2B: push eax */
    RECOMP_ICALL(MEM32(ecx + 0xA4)); /* 0x005AAC2C: call dword ptr [ecx + 0xa4] */
    RECOMP_FLAGS_IN();"""
FRAME_END = """    ecx = MEM32(eax); /* 0x005AACBC: mov ecx, dword ptr [eax] */
    PUSH32(esp, eax); /* 0x005AACBE: push eax */
    RECOMP_ICALL(MEM32(ecx + 0xA8)); /* 0x005AACBF: call dword ptr [ecx + 0xa8] */
    RECOMP_FLAGS_IN();"""


def direct_frame(source: str) -> str:
    boundary = """    if ((ecx = FO2_SCENE_BOUNDARY(eax)) != 0) {
        eax = 0;
    } else {"""
    for original, prefix in (
        (FRAME_BEGIN, boundary), (FRAME_END, boundary),
        (FRAME_CLEAR, """    if ((edx = FO2_CLEAR_FRAME(ecx, eax, MEM32(esp + 4), MEM32(esp + 8))) != 0) {
        PUSH32(esp, esi);
        esi = MEM32(esp + 8);
        eax = 0;
    } else {"""),
        (FRAME_PRESENT, """    uint32_t frame_table = 0;
    if (!edi) FO2_PRESENT_FRAME(frame_table);
    if (frame_table) {
        ebx = ecx;
        ecx = frame_table;
        eax = 0;
    } else {"""),
    ):
        fallback = '\n'.join('    ' + line for line in original.splitlines())
        block = prefix + '\n' + fallback + '\n    }'
        if original == FRAME_PRESENT:
            block = '    {\n' + '\n'.join('    ' + line for line in block.splitlines()) + '\n    }'
        source = source.replace(original, block)
    return source


def refresh_unit(path: Path) -> Path:
    source = path.read_text()
    updated = source
    sites = SHARED_HOOKS.get(path.name, {})
    for address, statement in sites.items():
        instruction = '    ' + statement
        hook = f'    RECOMP_HOOK(0x{address}u);\n'
        if instruction not in source:
            raise ValueError(f'Missing guest instruction at 0x{address} in {path}')
        # A lifted block can appear in more than one dispatch entry.
        unhooked = updated.replace(hook + instruction, instruction)
        updated = unhooked.replace(instruction, hook + instruction)
    if path.name == 'recomp_0023.c':
        # Keep effect option initialization and the original register/stack epilogue.
        start = '    RECOMP_CALL(sub_005A7740); /* 0x005AA3B2: call 0x5a7740 */\n    RECOMP_FLAGS_IN();\n'
        hook = '    if (FO2_SKIP_POST()) goto L_005AA71C;\n'
        end = '    esi = MEM32(ebx + 0x488); /* 0x005AA3B7: mov esi, dword ptr [ebx + 0x488] */'
        clean = updated.replace(start + hook + end, start + end)
        tail = clean.partition(start + end)[2].partition('\n}')[0]
        if clean.count(start + end) != 1 or 'L_005AA71C:' not in tail:
            raise ValueError(f'Missing guest postprocess block in {path}')
        updated = direct_frame(clean.replace(start + end, start + hook + end))
    if path.name == 'recomp_0024.c':
        updated = direct_resources(direct_ranges(updated, path))
    if path.name in STATE_UNITS:
        updated = split_device_loads(device_setters(direct_state(updated)))
    if path.name in ('recomp_0023.c', 'recomp_0024.c', 'd3dx_recomp_0019.c',
                      'd3dx_recomp_0020.c', 'd3dx_recomp_0021.c'):
        updated = direct_setup(updated)
    if path.name in REFERENCE_UNITS:
        sites = EFFECT_REFS if path.name == 'd3dx_recomp_0019.c' else None
        updated = direct_references(updated, sites)
        if sites and updated.count('FO2_RESOURCE_REF(') != len(sites):
            raise ValueError(f'Unexpected D3DX resource assignment in {path}')
    if path.name in SETUP_REFS:
        updated = direct_references(updated, SETUP_REFS[path.name])
    if path.name in SURFACE_UNITS:
        updated = direct_surfaces(updated)
    if updated != source:
        with NamedTemporaryFile(dir=path.parent, mode='w', delete=False) as staged:
            staged.write(updated)
        Path(staged.name).replace(path)
    return path


def refresh(folder: Path) -> list[Path]:
    return [refresh_unit(folder / unit) for unit in sorted(STATE_UNITS | REFERENCE_UNITS | SURFACE_UNITS | SHARED_HOOKS.keys())]
