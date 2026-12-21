"""Add shared runtime hooks to already lifted Zoom game code."""
import hashlib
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


# Each tuple identifies one closed acquire / convert / release sequence.
# Overlapping lifted entries each need their own local destination.
UPLOAD_SITES = (
    (('005A9BB0',), '005A9BEB', '005A9BF0'),
    (('005ADDF0', '005ADE0C'), '005ADE51', '005ADE69'),
    (('005AE2BA', '005AE2D6'), '005AE306', '005AE314'),
    (('005AE863', '005AE87F'), '005AE8AF', '005AE8BD'),
)


def direct_mip_writes(source: str) -> str:
    """Only 2D locks. Cube calls have an extra face argument at the same slots."""
    if '/* native mip write */' in source:
        return source
    lines = source.splitlines(keepends=True)
    guard = '#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)'
    for i, line in enumerate(lines):
        match = re.match(r'    FO2_RESOURCE_(STACK|TAIL)\((\w+), (19|20)\);.* /\* 0x(\w+):', line)
        if not match:
            continue
        kind, table, method, site = match.groups()
        tail = site == '005AEA8D'
        if site in ('005AE1DA', '005AE76E'):
            obj, offset = ('esi', '5C') if site == '005AE1DA' else ('ebp', '58')
            expected = ['PUSH32(esp, 0);', 'PUSH32(esp, 0);', f'ecx = esp + 0x{offset};',
                        'PUSH32(esp, ecx);', 'PUSH32(esp, edx);', f'PUSH32(esp, {obj});']
            signature = ('STACK', 'eax', '19')
            call = f'fo2_begin_mip({obj},eax,edx,esp+0x{offset}-8,0,0)'
            restore = f'ecx=esp+0x{offset}-8; '
        elif site == '005AEA1F':
            expected = ['PUSH32(esp, edx);', 'edx = MEM32(esp + 0x1C);', 'PUSH32(esp, edx);',
                        'edx = esp + 0x8;', 'PUSH32(esp, edx);', 'edx = MEM32(esp + 0x1C);',
                        'PUSH32(esp, edx);', 'PUSH32(esp, ecx);']
            signature = ('STACK', 'eax', '19')
            call = 'fo2_begin_mip(ecx,eax,MEM32(esp+16),esp,MEM32(esp+24),edx)'
            restore = 'edx=MEM32(esp+16); '
        elif site in ('005AE248', '005AE80B'):
            obj, reg, level = ('esi', 'ecx', 'edx') if site == '005AE248' else ('ebp', 'eax', 'ecx')
            expected = [f'PUSH32(esp, {level});', f'PUSH32(esp, {obj});']
            signature = ('STACK', reg, '20')
            call = f'fo2_end_mip({obj},{reg},{level})'
            restore = ''
        elif tail:
            expected = ['MEM32(esp + 0x4) = ecx;']
            signature = ('TAIL', 'eax', '20')
            call = 'fo2_end_mip(ecx,eax,MEM32(esp+8))'
            restore = ''
        else:
            continue
        start = i - len(expected)
        if (kind, table, method) != signature or [row.split('/*')[0].strip() for row in lines[start:i]] != expected:
            raise ValueError(f'Changed mip arguments at {site}')
        finish = ' RECOMP_FLAGS_OUT(); esp+=12; RECOMP_RETURN();' if tail else ''
        lines[start] = f'''    {{ /* native mip write */
{guard}
    extern uint64_t fo2_begin_mip(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    extern uint64_t fo2_end_mip(uint32_t,uint32_t,uint32_t);
    const uint64_t result={call};
    if (result) {{ {restore}eax=(uint32_t)result;{finish} }}
    else
#endif
    {{
''' + lines[start]
        lines[i] += '    }\n    }\n'
    return ''.join(lines)


def direct_texture_ops(source: str) -> str:
    """Replace only the identified texture queries and whole-texture copy."""
    guard = '#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)'
    # Each pair of 2D/cube paths converges on two comparisons. Other uses
    # of slot 13 include LockRect and must keep the original argument list.
    extents = {
        '005AE157': ('esi', 'edx', 'ecx', 'eax', '005AE17E', '005AE18F'),
        '005AE173': ('esi', 'eax', 'edx', 'ecx', '005AE17E', '005AE18F'),
        '005AE6E8': ('ebp', 'edx', 'ecx', 'eax', '005AE710', '005AE721'),
        '005AE705': ('ebp', 'eax', 'edx', 'ecx', '005AE710', '005AE721'),
    }
    functions = source.split('void sub_')
    for index, body in enumerate(functions):
        if 'FO2_SURFACE_STACK(' not in body or '/* native texture operations */' in body:
            continue
        lines = body.splitlines(keepends=True)
        changed = False
        comparisons = {}
        for i, line in enumerate(lines):
            call = re.match(r'    FO2_SURFACE_STACK\((\w+), (\d+), .* /\* 0x(\w+):', line)
            if not call:
                continue
            table, method, site = call.groups()
            if site in ('005AD9AE', '005ADB21'):
                expected = ['PUSH32(esp, eax);']
                signature = ('edx', '13')
                hook = """    extern uint32_t fo2_texture_levels(uint32_t,uint32_t);
    const uint32_t levels=fo2_texture_levels(eax,edx);
    if (levels) { eax=levels; }"""
            elif site in extents:
                texture, receiver, level, output, width, height = extents[site]
                expected = [f'PUSH32(esp, {reg});' for reg in (output, level, texture)]
                signature = (receiver, '17')
                comparisons.update({width: '(uint32_t)fo2_extent', height: '(uint32_t)(fo2_extent>>32)'})
                hook = f"""    extern uint64_t fo2_texture_extent(uint32_t,uint32_t,uint32_t);
    fo2_extent=fo2_texture_extent({texture},{receiver},{level});
    if (fo2_extent) {{ eax=0; }}"""
            elif site == '005AEAB4':
                expected = ['PUSH32(esp, ecx);', 'ecx = MEM32(esp + 0x8);',
                            'ecx = MEM32(ecx + 0x50);', 'PUSH32(esp, ecx);', 'PUSH32(esp, eax);']
                signature = ('edx', '31')
                # The destination is ECX before the first push. The source
                # object is at entry ESP+4 and replaces ECX on success.
                hook = """    extern int fo2_copy_texture(uint32_t,uint32_t,uint32_t,uint32_t);
    const uint32_t source=MEM32(MEM32(esp + 4) + 0x50);
    if (fo2_copy_texture(eax,edx,source,ecx)) { ecx=source; eax=0; }"""
            else:
                continue
            start = i - len(expected)
            if (table, method) != signature or [row.split('/*')[0].strip() for row in lines[start:i]] != expected:
                raise ValueError(f'Changed texture arguments at {site}')
            lines[start] = f'    {{\n{guard}\n{hook}\n    else\n#endif\n    {{\n' + lines[start]
            lines[i] += '    }\n    }\n'
            changed = True
        if not changed:
            continue
        reg = lines.index('    RECOMP_REGS_LOCALS\n')
        lines[reg] += '    /* native texture operations */\n'
        if comparisons:
            lines[reg] += '    uint64_t fo2_extent=0;\n'
            for site, value in comparisons.items():
                matches = [i for i, row in enumerate(lines) if f'0x{site}: cmp ' in row]
                if len(matches) != 1 or '_flag_b = (uint32_t)(MEM32(esp +' not in lines[matches[0]+1]:
                    raise ValueError(f'Changed texture dimension comparison at {site}')
                pos = matches[0]+1
                lines[pos] = lines[pos].replace('_flag_b = ', f'_flag_b = fo2_extent ? {value} : ')
        functions[index] = ''.join(lines)
    return 'void sub_'.join(functions)


def direct_mip_uploads(source):
    guard = '#if defined(FO2_STATE_HOOKS) && defined(__APPLE__) && !defined(FO2_GRAPHICS_SITES)'
    functions = source.split('void sub_')
    for index, body in enumerate(functions):
        if 'FO2_SURFACE_STACK(' not in body or 'fo2_upload_local' in body:
            continue
        for queries, convert, release in UPLOAD_SITES:
            if not any(f'0x{site}:' in body for site in queries):
                continue
            markers = (*queries, convert, release)
            positions = [body.find(f'0x{site}:') for site in markers]
            if positions != sorted(positions) or any(body.count(f'0x{site}:') != 1 for site in markers):
                raise ValueError(f'Incomplete texture upload near {convert}')
            lines = body.splitlines(keepends=True)
            reg = lines.index('    RECOMP_REGS_LOCALS\n')
            lines[reg] += f"""{guard}
    uint32_t fo2_upload_local[3] = {{0}};
    extern int fo2_locate_upload(uint32_t,uint32_t,uint32_t,uint32_t*);
    extern uint32_t fo2_upload_mip(uint32_t,const uint32_t*);
#endif
"""
            for i, line in enumerate(lines):
                if any(f'0x{site}:' in line for site in queries):
                    match = re.match(r'    FO2_SURFACE_STACK\((\w+), 18,', line)
                    if not match:
                        raise ValueError(f'Changed texture query near {convert}')
                    words = 4 if len(queries)==2 and queries[0] in line else 3
                    lines[i] = f"""{guard}
    if (fo2_locate_upload({match[1]},esp,{words},fo2_upload_local)) {{ eax=0; esp+={4*words}; }}
    else
#endif
""" + line
                elif f'0x{convert}:' in line:
                    if 'sub_005FFA86)' not in line:
                        raise ValueError(f'Changed surface import at {convert}')
                    lines[i] = f"""{guard}
    if (fo2_upload_local[0]) {{ eax=fo2_upload_mip(esp,fo2_upload_local); esp+=40; }}
    else
#endif
""" + line
                elif f'0x{release}:' in line:
                    if lines[i+1] != '    {\n' or 'FO2_RESOURCE_REF(eax, 1)' not in lines[i+2]:
                        raise ValueError(f'Changed surface release at {release}')
                    lines[i] += f"""{guard}
    if (fo2_upload_local[0]) {{ fo2_upload_local[0]=0; eax=0; }}
    else
#endif
"""
            functions[index] = ''.join(lines)
            break
    return 'void sub_'.join(functions)


def direct_mip_target(source: str) -> str:
    """Bind the transient level-zero view in the lifted target setter."""
    if 'L_005AAE60:' not in source:
        return source
    start = '    edx = esp + 0x8; /* 0x005AAE6F:'
    end = '    eax = MEM32(esp + 0x1C); /* 0x005AAEB9:'
    anchors = ('L_005AAE60:', start, '/* 0x005AAE90:', '/* 0x005AAE96:',
               '/* 0x005AAEB3:', end, 'L_005AAEF8:', 'L_005AAF02:')
    positions = [source.find(a) for a in anchors]
    if positions != sorted(positions) or any(source.count(a) != 1 for a in anchors):
        raise ValueError('Changed transient texture target setter')
    # ESP is 12 bytes below entry. Leave the local surface null so the
    # original epilogue skips Release. Depth selection still uses ESI/EDI.
    hook = """#ifdef FO2_STATE_HOOKS
    { extern int fo2_bind_mip_target(uint32_t, uint32_t, uint32_t, uint32_t);
      if (fo2_bind_mip_target(MEM32(0x8DA788), eax, ecx == 4, ecx == 4 ? MEM32(esp + 0x18) : 0)) {
          MEM32(esp + 0x8) = 0;
          MEM32(0x8DA790) = 0;
          esi = MEM32(esp + 0x14);
          if (esi) edi = MEM32(esi + 0x50);
          goto fo2_mip_depth;
      } }
#endif
"""
    label = 'fo2_mip_depth:\n'
    if hook + start in source and label + end in source:
        return source
    if 'fo2_mip_depth' in source:
        raise ValueError('Partial transient texture target hook')
    return source.replace(start, hook + start).replace(end, label + end)


def direct_target_pair(source: str) -> str:
    """Bypass only the temporary handles, preserving viewport and Z-enable logic."""
    if 'L_005AAD40:' not in source and 'L_005AADB0:' not in source:
        return source
    # Match the four boundaries as a unit. The original code remains usable
    # before the producer knows both attachments and for synchronous builds.
    hooks = (
        ('L_005AAD40:', """
#ifdef FO2_STATE_HOOKS
    { extern int fo2_save_targets(uint32_t);
      if (fo2_save_targets(MEM32(0x8DA788))) goto fo2_saved_viewport; }
#endif"""),
        ('    eax = MEM32(0x8DA2CC); /* 0x005AAD68:', 'fo2_saved_viewport:'),
        ('L_005AADB0:', """
#ifdef FO2_STATE_HOOKS
    { extern int fo2_restore_targets(void);
      const int attachments = fo2_restore_targets();
      if (attachments) {
          PUSH32(esp, esi);
          esi = ecx;
          if (attachments == 1) goto L_005AAE1B;
          goto fo2_enable_depth;
      } }
#endif"""),
        ('    eax = MEM32(0x8DA78C); /* 0x005AADFD:', 'fo2_enable_depth:'),
    )
    if source.count('L_005AAE1B:') != 1:
        raise ValueError('Missing depth-disabled branch')
    for anchor, code in hooks:
        if source.count(anchor) != 1:
            raise ValueError(f'Changed target save/restore boundary {anchor}')
        replacement = anchor + code if anchor.startswith('L_') else code + '\n' + anchor
        if replacement not in source:
            source = source.replace(anchor, replacement)
    return source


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
# unrelated game objects. Match the complete instruction sequences.
FRAME_BEGIN = """    ecx = MEM32(eax); /* 0x005AAC29: mov ecx, dword ptr [eax] */
    PUSH32(esp, eax); /* 0x005AAC2B: push eax */
    RECOMP_ICALL(MEM32(ecx + 0xA4)); /* 0x005AAC2C: call dword ptr [ecx + 0xa4] */
    RECOMP_FLAGS_IN();"""
FRAME_END = """    ecx = MEM32(eax); /* 0x005AACBC: mov ecx, dword ptr [eax] */
    PUSH32(esp, eax); /* 0x005AACBE: push eax */
    RECOMP_ICALL(MEM32(ecx + 0xA8)); /* 0x005AACBF: call dword ptr [ecx + 0xa8] */
    RECOMP_FLAGS_IN();"""


# Both calls pass SDK 32 to the same import thunk. The probe and the
# permanent adapter need distinct guest identities, even in native mode.
ADAPTER_SITES = (('005A5867', '005A5869'), ('005A5A06', '005A5A08'))


def direct_adapter(source: str) -> str:
    for push, call in ADAPTER_SITES:
        original = (f'    PUSH32(esp, 0x20u); /* 0x{push}: push 0x20 */\n'
                    f'    RECOMP_CALL(sub_005FFA80); /* 0x{call}: call 0x5ffa80 */\n'
                    '    RECOMP_FLAGS_IN();')
        fallback = '\n'.join('    ' + line for line in original.splitlines())
        source = source.replace(original, '    if (!(eax = FO2_OPEN_ADAPTER())) {\n' + fallback + '\n    }')
    return source


# BeginScene and EndScene have no pass or device work. Keep the saved
# registers and success status. Begin overwrites ECX before the next call,
# End returns immediately (ECX is volatile). Never rewrite a slot by number.
BEGIN_SAVES = """    PUSH32(esp, esi); /* 0x005AAC25: push esi */
    PUSH32(esp, edi); /* 0x005AAC26: push edi */
    esi = ecx; /* 0x005AAC27: mov esi, ecx */
"""


def remove_scene_boundaries(source: str) -> str:
    for pc, saves, call in (('005AAC20', BEGIN_SAVES, FRAME_BEGIN), ('005AACB7', '', FRAME_END)):
        load = f'    eax = MEM32(0x8DA788); /* 0x{pc}: mov eax, dword ptr [0x8da788] */\n'
        # Accept both a clean lift and the previous incremental hook.
        fallback = '\n'.join('    ' + line for line in call.splitlines())
        previous = ('    if ((ecx = FO2_SCENE_BOUNDARY(eax)) != 0) {\n'
                    '        eax = 0;\n    } else {\n' + fallback + '\n    }')
        result = saves + f'    eax = 0; /* Native scene marker {pc} */'
        for form in (call, previous):
            source = source.replace(load + saves + form, result)
        if source.count(result) != 1 or load in source:
            raise ValueError(f'Unexpected scene marker at {pc}')
    return source


# Recognize the old incremental lift without requiring a fresh disassembly.
def _legacy_frame(source: str) -> str:
    for original, prefix in (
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


CLEAR_LOAD = '    ecx = MEM32(0x8DA788); /* 0x005A57E9: mov ecx, dword ptr [0x8da788] */\n'
CLEAR_RESTORE = """
    RECOMP_FLAGS_IN();
    esi = POP32_VAL(esp); /* 0x005A580A: pop esi */"""
PRESENT_LOAD = '    eax = MEM32(0x8DA788); /* 0x005A6170: mov eax, dword ptr [0x8da788] */\n'
PRESENT_SAVES = """    PUSH32(esp, ebx); /* 0x005A6175: push ebx */
    PUSH32(esp, esi); /* 0x005A6176: push esi */
    PUSH32(esp, edi); /* 0x005A6177: push edi */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edi = 0; /* 0x005A6178: xor edi, edi */
    _cf = 0;
    _flag_k = FK_TEST;
"""
PRESENT_PROBE = """
    RECOMP_FLAGS_IN();
    esi = eax; /* 0x005A6186: mov esi, eax */
    /* cmp esi, edi */ /* 0x005A6188: cmp esi, edi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_005A61B1; /* 0x005A618A: jge 0x5a61b1 */

L_005A618C:
    eax = MEM32(0x8DA788); /* 0x005A618C: mov eax, dword ptr [0x8da788] */
    edx = MEM32(eax); /* 0x005A6191: mov edx, dword ptr [eax] */
    PUSH32(esp, eax); /* 0x005A6193: push eax */
    RECOMP_ICALL(MEM32(edx + 0xC)); /* 0x005A6194: call dword ptr [edx + 0xc] */
    RECOMP_FLAGS_IN();
    /* cmp eax, 0x88760869u */ /* 0x005A6197: cmp eax, 0x88760869 */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x88760869u);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_005A61A7; /* 0x005A619C: jne 0x5a61a7 */"""


def direct_frame(source: str) -> str:
    # Clear's only saved register was restored immediately. Present may
    # yield the machine, so publish registers and restore them before
    # branching. EBX carries the game receiver into recovery.
    clear = """    fo2_frame_clear(eax, MEM32(esp + 4), MEM32(esp + 8));
    eax = 0;"""
    present = PRESENT_SAVES + """    ebx = ecx;
    {
        RECOMP_FLAGS_OUT(); RECOMP_REGS_OUT();
        const Fo2FrameResult frame = fo2_frame_present();
        RECOMP_REGS_IN(); RECOMP_FLAGS_IN();
        esi = frame == FO2_FRAME_QUEUED ? 0 : UINT32_MAX;
        if (frame == FO2_FRAME_QUEUED) goto L_005A61B1;
        if (frame != FO2_FRAME_RESET) goto L_005A61A7;
    }"""
    for before, call, after, replacement in (
        (CLEAR_LOAD, FRAME_CLEAR, CLEAR_RESTORE, clear),
        (PRESENT_LOAD + PRESENT_SAVES, FRAME_PRESENT, PRESENT_PROBE, present),
    ):
        for form in (call, _legacy_frame(call)):
            source = source.replace(before + form + after, replacement)
        if source.count(replacement) != 1 or before in source:
            raise ValueError(f'Unexpected frame sequence: {before.splitlines()[0]}')
    return source


# Decode only method operands. Ordinary memory loads, including reads of
# resources and unrelated tables, retain the original MEM32 semantics.
METHOD_OPERAND = re.compile(
    r'(RECOMP_I(?:CALL|TAIL)(?:_LW)?\((?:-?\d+, )?)MEM32\((e[abcd]x|e[sd]i|ebp)'
    r'(?: \+ (0x[0-9A-F]+))?\)(?=\))')
STATE_OPERAND = re.compile(
    r'(FO2_STATE_(?:ARGS|STACK)\()MEM32\((\w+) \+ (0x[0-9A-F]+)\), (\d+),')
SLOT = re.compile(r'FO2_SLOT\((\w+),(0x[0-9A-F]+|0)\)')


def presentation_reset(source):
    original = """    eax = MEM32(0x8DA788); /* 0x005A6222: mov eax, dword ptr [0x8da788] */
    ecx = MEM32(eax); /* 0x005A6227: mov ecx, dword ptr [eax] */
    PUSH32(esp, 0x008DA410u); /* 0x005A6229: push 0x8da410 */
    PUSH32(esp, eax); /* 0x005A622E: push eax */
    RECOMP_ICALL(FO2_SLOT(ecx,0x40)); /* 0x005A622F: call dword ptr [ecx + 0x40] */
"""
    native = """    eax = fo2_frame_reset(0x008DA410u) ? 0 : 0x88760869u; /* reset 005A622F */
"""
    if source.count(native) == 1 and '0x005A622F:' not in source:
        return source
    if source.count(original) != 1 or source.count('0x005A622F:') != 1 or native in source:
        raise ValueError('Unexpected presentation reset at 005A622F')
    return source.replace(original, native)


def descriptor_calls(source):
    def method(m):
        offset = m[3] or '0'
        if int(offset, 0) % 4 or int(offset, 0) > 118 * 4:
            return m[0]
        return f'{m[1]}FO2_SLOT({m[2]},{offset})'

    def state(m):
        if int(m[3], 16) != 4 * int(m[4]):
            raise ValueError(f'Unexpected state offset {m[0]}')
        return f'{m[1]}{m[2]}, {m[4]},'

    return STATE_OPERAND.sub(state, METHOD_OPERAND.sub(method, source))


def original_slots(source):
    return SLOT.sub(lambda m: f'MEM32({m[1]}' + (f' + {m[2]}' if m[2] != '0' else '') + ')', source)


def discard_device_results(source):
    # The same bounded proof drives the inventory and the rewrite.
    from graphics_sites import discards_result, instruction
    lines = source.splitlines(keepends=True)
    candidates = {}
    keep = set()
    for i, line in enumerate(lines):
        if ' = FO2_DEVICE_DIRECT(' not in line and 'if (FO2_DEVICE_ACTION(' not in line:
            continue
        end, address, _ = instruction(lines, i, 'DEVICE_DIRECT')
        # Recheck previously optimized sites if the following code changed.
        if 'FO2_DEVICE_ACTION(' in line:
            load = re.match(r'        (e[abcd]x) = MEM32\(', lines[i+3])
            if not load:
                raise ValueError(f'Cannot restore destination at {address:#x}')
            lines[i] = re.sub(r'if \(FO2_DEVICE_ACTION\((.+)\)\) \{',
                              rf'if (({load[1]} = FO2_DEVICE_DIRECT(\1)) != 0) {{', line)
        if discards_result(lines, i, end):
            candidates.setdefault(address, []).append(i)
        else:
            keep.add(address)
    for address in candidates.keys() - keep:
        for i in candidates[address]:
            lines[i] = re.sub(r'if \(\(e[abcd]x = FO2_DEVICE_DIRECT\((.+)\)\) != 0\) \{',
                              r'if (FO2_DEVICE_ACTION(\1)) {', lines[i])
    return ''.join(lines)


def remove_legacy_effect_hooks(source):
    """Migrate cached compiler lifts. Fresh lifts use the original pass code."""
    marker = '#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)\n'
    blocks = re.compile('^' + re.escape(marker) + r'.*?^#endif\n', re.M | re.S)
    matches = blocks.findall(source)
    if not matches and 'fo2_plan_effect_pass' not in source:
        return source
    # These 17 inserts contained only the obsolete fast paths. Never strip
    # a modified or partial set of preprocessor branches from generated C.
    digest = hashlib.sha256(''.join(matches).encode()).hexdigest()
    if digest != 'd4b1fb8cb08c2307f1ee2ef16cc82b9ee83e55c63883c368ae1c537b8f0becd5':
        raise ValueError('Unexpected D3DX hooks. Regenerate the compiler lift.')
    return blocks.sub('', source)


def direct_material_registers(source):
    from state_calls import cached_reference
    if cached_reference(source, 'material'):
        return source
    start = 'L_005B11AA:\n'
    end = '    MEM32(0x8E5DFC) = edi; /* 0x005B13C0: mov dword ptr [0x8e5dfc], edi */\n'
    before = """#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)
    {
        extern uint32_t fo2_material_registers(uint32_t);
        extern void fo2_verify_material_registers(uint32_t,uint32_t,uint32_t);
        uint32_t descriptor=fo2_material_registers(edi);
        if (descriptor>1) {
            // Recover the scratch registers and the last compare/test.
            _cf=0;
            if (esi==eax) {
                _flag_a=esi;
                _flag_b=eax;
                _flag_k=FK_CMP;
            } else {
                _flag_a=_flag_b=MEM32(0x8E5DF0);
                _flag_k=FK_TEST;
                ecx=_flag_a ? descriptor : MEM32(0x8E570C);
            }
            eax=0;
            edx=descriptor;
        } else {
#endif
"""
    after = """#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)
            if (descriptor==1) fo2_verify_material_registers(ecx,edx,eax);
        }
    }
#endif
"""
    clean = source.replace(start + before, start).replace(after + end, end)
    region = start + clean.partition(start)[2].partition(end)[0]
    digest = '072bb97a69db25c8acdc005a9ae8706e7da108ebb80fe931d995a4af91d98ab6'
    if clean.count(start)!=1 or clean.count(end)!=1 or hashlib.sha256(region.encode()).hexdigest()!=digest:
        raise ValueError('Changed game material registers')
    return clean.replace(start, start + before).replace(end, after + end)


def direct_stunt_registers(source):
    from state_calls import cached_reference
    if cached_reference(source, 'Stunt'):
        return source
    start = '    eax = MEM32(0x8DA788); /* 0x004CDA51: mov eax, dword ptr [0x8da788] */\n'
    end = '    eax = MEM32(esp + 0xC); /* 0x004CDA68: mov eax, dword ptr [esp + 0xc] */\n'
    before = """#ifndef FO2_GRAPHICS_SITES
    {
        extern uint32_t fo2_stunt_registers(uint32_t);
        extern void fo2_verify_effect_registers(uint32_t,uint32_t,uint32_t,uint32_t);
        uint32_t bank=fo2_stunt_registers(esp);
        if (bank>1) {
            eax=0;
            ecx=bank;
            edx=esp+0x10;
        } else {
#endif
"""
    after = """#ifndef FO2_GRAPHICS_SITES
            if (bank==1) fo2_verify_effect_registers(ecx,edx,eax,esp);
        }
    }
#endif
"""
    clean = source.replace(before + start, start).replace(after + end, end)
    region = start + clean.partition(start)[2].partition(end)[0]
    digest = '6a592355fd3484c345e7ea176c49cb054239aa341e3b633bce1c107354fd2888'
    if clean.count(start)!=1 or clean.count(end)!=1 or hashlib.sha256(region.encode()).hexdigest()!=digest:
        raise ValueError('Changed Stunt vertex register producer')
    return clean.replace(start, before + start).replace(end, after + end)


def direct_game_registers(source, transforms):
    from state_calls import cached_reference
    if cached_reference(source, 'transform' if transforms else 'vector'):
        return source
    if transforms:
        start = 'L_005A6D33:\n'
        end = 'L_005A6EDB:\n'
        digest = '9cede5242be7bda1198d97711d2fd35533f98060e45ea7817d75450a64e176f8'
        success = """            MEM32(0x8E5DF4)=0;
            MEM32(0x8E5E04)=0;
            edx=esp;
"""
    else:
        start = '    eax = MEM32(0x8E5710); /* 0x005ACE95: mov eax, dword ptr [0x8e5710] */\n'
        end = '    ebx = MEM32(ebx + 0x54); /* 0x005ACED8: mov ebx, dword ptr [ebx + 0x54] */\n'
        digest = '3a02181617cbee639112a1d289dba4f809acfcb08c03739deb334d598d9f7e96'
        success = '            edx=MEM32(0x8E5718);\n'
    before = """#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)
    {
        extern uint32_t fo2_effect_registers(uint32_t);
        extern void fo2_verify_effect_registers(uint32_t,uint32_t,uint32_t,uint32_t);
        uint32_t bank=fo2_effect_registers(""" + ('esp' if transforms else '0') + """);
        if (bank>1) {
            eax=0;
            ecx=bank;
""" + success + """        } else {
#endif
"""
    after = """#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)
            if (bank==1) fo2_verify_effect_registers(ecx,edx,eax,esp);
        }
    }
#endif
"""
    clean = source.replace(start + before, start) if transforms else source.replace(before + start, start)
    clean = clean.replace(after + end, end)
    region = start + clean.partition(start)[2].partition(end)[0]
    if clean.count(start)!=1 or clean.count(end)!=1 or hashlib.sha256(region.encode()).hexdigest()!=digest:
        raise ValueError('Changed game register producer')
    return clean.replace(start, start + before if transforms else before + start).replace(end, after + end)


def check_matrix_helpers(source):
    for name, digest in (
        ('0052A250', '93499c689e3ea86444e275ced77c9a899f1965840835c0c872f80d78ab2eea47'),
        ('0052AA70', 'f299a437310d88062721c856827a7fbd37eab5ef4c012cc7b7ef31c7342b6cc4'),
    ):
        body = source.partition('void sub_' + name + '(void) {')[2].partition('\n}')[0]
        if hashlib.sha256(body.encode()).hexdigest()!=digest:
            raise ValueError('Changed game matrix helper ' + name)


def model_objects(source):
    # Patch the full constructor only. Mid-function dispatch entries lack
    # the verified stack frame and continue to use their original reads.
    head, marker, tail = source.partition('void sub_0058D1D0(void) {')
    if not marker:
        return source
    body, close, rest = tail.partition('\n}')
    body = re.sub(r'// FAC1 node begin\n.*?// FAC1 node end\n', '', body, flags=re.S)
    blocks = (
        ('DA9E', 'DB91', 0, 0, 'dd854f32bdba92eba4ea41708afa69a146e6537465e9daa7c1cd8e4fb3c4072c'),
        ('DBB0', 'DBC1', 0, 1, 'fd9a940586591ef3b42befe9bb10b466a9087db7892647fb8bcffaf15a31a542'),
        ('DDE0', 'DEAC', 1, 0, 'b1776810abefeea2c8dc3eac8d6667ccca9586f18bd08aa35dc265aefe00a9bc'),
        ('DEF5', 'DF06', 1, 1, '2c1e214701e92e84bc400f099226fbd7dce3f769db8577b90d74e1d363281fb2'),
        ('E0CA', 'E1A6', 2, 0, '5d5d52ff61748f73712e157463455648f99306f4bc7c94c0ecc44b316d92aaf7'),
    )
    def offset(address):
        return body.rindex('\n', 0, body.index('0x0058' + address + ':')) + 1

    def hook(text):
        return '// FAC1 node begin\n#ifdef __APPLE__\n' + text + '\n#endif\n// FAC1 node end\n'

    # After the first read the BFS hook has had a chance to resolve FAC1.
    # This constructor also sees loose files and missing pack entries.
    version = '    PUSH32(esp, 4); /* 0x0058D223: push 4 */'
    if body.count(version) != 1:
        raise ValueError('Missing or ambiguous model version check')
    body = body.replace(version, hook('    { extern void fo2_model_version(uint32_t); '
                                      'fo2_model_version(esp); }') + version)

    decl = 'extern uint32_t fo2_model_node(uint32_t,uint32_t,unsigned,unsigned,uint32_t*);'
    for start, end, kind, phase, digest in blocks:
        i, j = offset(start), offset(end)
        if hashlib.sha256(body[i:j].encode()).hexdigest() != digest:
            raise ValueError('Changed model node block ' + start)
        action = ''
        if not phase and not kind:
            action = 'esi += ecx;'
        elif not phase:
            action = '''eax = name;
          ecx = esi + 0xCC;
          PUSH32(esp, length);
          RECOMP_CALL(sub_00402030);
          RECOMP_FLAGS_IN();'''
        code = f"""    {{ {decl}
      uint32_t length = 0;
      uint32_t name = fo2_model_node(esp,MEM32(ebp + 8),{kind},{phase},&length);
      if (name) {{
          {action}
          goto fo2_node_{end};
      }}
    }}"""
        body = body[:i] + hook(code) + body[i:j] + hook(f'fo2_node_{end}:') + body[j:]
    for kind, address in enumerate(('DC45', 'DF93', 'E1CA')):
        i = offset(address)
        body = body[:i] + hook(f'    {{ {decl} fo2_model_node(esp,MEM32(ebp + 8),{kind},2,0); }}') + body[i:]
    return head + marker + body + close + rest


def model_materials(source):
    start = 'L_0058D2A1:\n'
    end = '    eax = MEM32(ebp + 0x8); /* 0x0058D52E:'
    if start not in source and 'RECOMP_ENTER(0x0058D1D0u)' not in source:
        return source
    before = """#ifdef __APPLE__
    { extern uint32_t fo2_model_material(uint32_t, uint32_t*);
      uint32_t lengths[4];
      uint32_t cursor = fo2_model_material(esp, lengths);
      if (cursor) {
          for (unsigned slot = 0; slot < 4; ++slot) {
              eax = cursor;
              ecx = esp + 0x130 + 28 * slot;
              PUSH32(esp, lengths[slot]);
              RECOMP_CALL(sub_00402030);
              RECOMP_FLAGS_IN();
              cursor += lengths[slot] + 1;
          }
          goto fo2_model_material_ready;
      }
    }
#endif
"""
    after = """#ifdef __APPLE__
fo2_model_material_ready:
    { extern uint32_t fo2_model_material(uint32_t, uint32_t*);
      fo2_model_material(esp, 0); }
#endif
"""
    clean = source.replace(start + before, start).replace(after + end, end)
    body = clean.partition(start)[2].partition(end)[0]
    if clean.count(start)!=1 or clean.count(end)!=1 or hashlib.sha256(body.encode()).hexdigest() != '7aa1a80e6da2f1934e87f941ddb654e8d43fdba6149f4a33c2461121bde684af':
        raise ValueError('Changed model material loop')
    return clean.replace(start, start + before).replace(end, after + end)


def model_streams(source):
    start, end = 'L_0058D5E0:\n', 'L_0058D756:'
    if start not in source and 'RECOMP_ENTER(0x0058D1D0u)' not in source:
        return source
    declaration = 'extern int fo2_model_stream(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,int);'
    header = f"""#ifdef __APPLE__
    {{ {declaration}
      switch (fo2_model_stream(esp,edi,0,0,0,0)) {{
      case 1: goto fo2_model_vertices;
      case 2: goto fo2_model_indices;
      }} }}
#endif
"""
    # Hook just the loader reads. Keep both game buffer constructors and
    # their lock/unlock pairs. Preserve arguments across the comparison read.
    def patch(match):
        body = match[1]
        additions = []
        for kind, label, address, call in ((1, 'vertices', '612', '695'), (2, 'indices', '6E1', '72E')):
            anchor = f'    eax = MEM32(esp + 0xD4); /* 0x0058D{address}:'
            additions.append((anchor, f'#ifdef __APPLE__\nfo2_model_{label}:\n#endif\n' + anchor))
            read = f'    RECOMP_CALL(sub_0054C5A0); /* 0x0058D{call}: call 0x54c5a0 */\n    RECOMP_FLAGS_IN();'
            wrapped = f"""#ifdef __APPLE__
    {{ {declaration}
      const uint32_t target = MEM32(esp + 4), length = MEM32(esp + 8);
      if (fo2_model_stream(esp + 12,edi,{kind},target,length,1)) {{
          esp += 12;
          eax = length;
      }} else {{
#endif
{read}
#ifdef __APPLE__
          fo2_model_stream(esp,edi,{kind},target,length,2);
      }}
    }}
#endif"""
            additions.append((read, wrapped))
        body = body.removeprefix(header)
        for anchor, replacement in additions:
            body = body.replace(replacement, anchor)
        if hashlib.sha256(body.encode()).hexdigest() != 'ac18c07816a2cf34fe9d8cf43df91f8134c6fd1f649a4075deca1707d00644b6':
            raise ValueError('Changed model stream loop')
        for anchor, replacement in additions:
            if body.count(anchor) != 1:
                raise ValueError('Missing model stream instruction')
            body = body.replace(anchor, replacement)
        return start + header + body + end
    updated, count = re.subn(re.escape(start) + '(.*?)' + end, patch, source, flags=re.S)
    if count != 3:
        raise ValueError('Missing model stream loop')
    return updated


def model_surfaces(source):
    start = '    goto L_0058D890; /* 0x0058D888: jmp 0x58d890 */'
    end = 'L_0058DA06:'
    before = """#ifdef __APPLE__
    { extern int fo2_model_surfaces(uint32_t, uint32_t, int);
      if (fo2_model_surfaces(esp, edi, 0)) {
          esi = MEM32(esp + 0x24);
          edi += 0x34u * MEM32(esp + 0x5C);
          goto L_0058DA06;
      } }
#endif
"""
    after = """#ifdef __APPLE__
    { extern int fo2_model_surfaces(uint32_t, uint32_t, int);
      fo2_model_surfaces(esp, edi, 1); }
#endif
"""
    clean = source.replace(before + start, start).replace(after + end, end)
    if start not in clean and 'RECOMP_ENTER(0x0058D1D0u)' not in clean:
        return source
    # Only the four complete copies have the preheader and allocation.
    # Leave lifted entries into the middle of the loop alone.
    if clean.count(start) != 4:
        raise ValueError('Missing model surface loop')
    def patch(match):
        body = match[1]
        if hashlib.sha256(body.encode()).hexdigest() != '60dce3f7b6571d7ee683d7746538d81d066fdb4d3f60bfbfbabfdcf61be8e881':
            raise ValueError('Changed model surface loop')
        return before + start + body + after + end
    updated, count = re.subn(re.escape(start) + '(.*?)' + end, patch, clean, flags=re.S)
    if count != 4:
        raise ValueError('Missing model surface exit')
    return updated


def model_windows(source):
    # The FAC1 constructor bypasses BFS. Only the reference parser needs
    # these callbacks on generic reads, seeks and closes.
    old = '#ifdef __APPLE__\n    { extern int fo2_model_'
    guarded = '#if defined(__APPLE__) && !defined(FO2_DIRECT_MODELS)\n    { extern int fo2_model_'
    source = source.replace(guarded, old)
    # Both synchronous reads and forward seeks use the same refill helper.
    # Preserve the original open/close routines and their zlib ownership.
    # Refresh pre-12.11 generated sources as well as clean lifts. Both
    # storage modes share the same size and digest checks in modelFileIO.
    for call in ('fo2_model_window(edi, 0)', 'fo2_model_scalar(edi, ebp)'):
        source = source.replace('MEM8(edi + 0x4070) && ' + call, call)
    for instruction, action in (
        ('SET_LO8(eax, MEM8(edi + 0x4070)); /* 0x00560720: mov al, byte ptr [edi + 0x4070] */',
         'if (fo2_model_window(edi, 0)) { esp += 4; RECOMP_RETURN(); }'),
        ('PUSH32(esp, esi); /* 0x00560570: push esi */',
         'fo2_model_window(ecx, 1);'),
    ):
        anchor = '    ' + instruction
        block = ('#ifdef __APPLE__\n    { extern int fo2_model_window(uint32_t, int);\n'
                 '      ' + action + ' }\n#endif\n')
        if source.count(anchor) != 1:
            raise ValueError('Missing or ambiguous BFS model hook: ' + instruction)
        source = source.replace(block + anchor, anchor).replace(anchor, block + anchor)
    # On a four-byte read with an empty window, ebp is the destination.
    # Preserve the read epilogue, which returns the destination delta.
    anchor = '    RECOMP_CALL(sub_00560720); /* 0x005605EE: call 0x560720 */'
    block = """#ifdef __APPLE__
    { extern int fo2_model_scalar(uint32_t, uint32_t);
      if (ebx == 4 && fo2_model_scalar(edi, ebp)) {
          ebp += 4; goto L_00560647;
      } }
#endif
"""
    if source.count(anchor) != 1 or source.count('\nL_00560647:\n') != 1:
        raise ValueError('Missing or ambiguous BFS scalar read or epilogue')
    source = source.replace(block + anchor, anchor).replace(anchor, block + anchor)
    return source.replace(old, guarded)


def texture_paths(source):
    # Only the main entry has the path. Separate lifted continuations
    # that start in the file branch must still close their own file.
    if 'fo2_texture_open(' in source:
        return source
    start = '    RECOMP_ENTER(0x005AEED0u);'
    if source.count(start) != 1:
        raise ValueError('Missing named texture constructor')
    before, body = source.split(start)
    body, end, after = body.partition('\n}')
    for anchor, code in (
        ('    PUSH32(esp, ebx); /* 0x005AEFFD: push ebx */', """
    extern void* fo2_texture_open(uint32_t,uint32_t);
    extern void fo2_texture_finish(void*,uint32_t);
    void* cookedTexture=fo2_texture_open(esp+0xCC,esp+0x50);
    if (cookedTexture) goto fo2_texture_setup;"""),
        ('    edx = esp + 0x98; /* 0x005AF159: lea edx, [esp + 0x98] */', 'fo2_texture_setup:'),
        ('    eax = esp + 0x28; /* 0x005AF23B: lea eax, [esp + 0x28] */', """
    if (cookedTexture) {
        fo2_texture_finish(cookedTexture,MEM32(esi+0x50));
        MEM32(esp+0x1C)=esi;
        goto L_005AF2E7;
    }"""),
        ('    eax = esp + 0x28; /* 0x005AF259: lea eax, [esp + 0x28] */', """
    if (cookedTexture) {
        fo2_texture_finish(cookedTexture,0);
        goto L_005AF2E7;
    }"""),
    ):
        if body.count(anchor) != 1:
            raise ValueError('Changed named texture setup: ' + anchor)
        body = body.replace(anchor, '#ifdef __APPLE__\n' + code + '\n#endif\n' + anchor)
    return before + start + body + end + after


# Keep the caller's flag updates and loop bookkeeping. Each skipped
# virtual method takes three stack arguments and returns with ret 0xc.
WRITER_SITES = (
    ('004CA26A', '0x4', 'eax + 4', '0'),
    ('004CA359', '0', 'eax', '1'),
)


def label_statement(hook):
    # C17 requires a statement between a lifted label and an extern declaration.
    return hook.replace('#ifdef FO2_RT_SCENE_OBSERVER\n',
                        '#ifdef FO2_RT_SCENE_OBSERVER\n    ; /* lifted label */\n', 1)


def camera_entry(source):
    source = source.replace('fo2_mirror_nodes && fo2_camera_prepare(', 'fo2_camera_prepare(')
    # All lifted copies of 004C9B80 share the same primary-view tail.
    # Keep sector selection before the host walks.
    anchor = '    ecx = MEM32(0x8DA718); /* 0x004C9D3A: mov ecx, dword ptr [0x8da718] */'
    hook = """#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_camera_prepare(uint32_t,uint32_t);
    extern void fo2_camera_fixed(void);
    extern void fo2_camera_moving(void);
    if (fo2_camera_prepare(ebp,MEM32(esp + 0x28))) {
        fo2_camera_fixed();
        fo2_camera_moving();
        goto L_004C9DB4;
    }
#endif
"""
    # Strip the previous guest refit when refreshing an existing lift.
    refit = """        eax = edi + 0x10;
        PUSH32(esp, eax);
        RECOMP_CALL(sub_0059E240);
        RECOMP_FLAGS_IN();
"""
    sectors = """        edi = MEM32(ebp + 0x1A4);
        eax = MEM32(esp + 0x28);
        PUSH32(esp, edi);
        RECOMP_CALL(sub_0058AEA0);
        RECOMP_FLAGS_IN();
"""
    previous = hook.replace('        fo2_camera_fixed();', sectors + '        fo2_camera_fixed();')
    older = previous.replace('        fo2_camera_moving();', refit + '        fo2_camera_moving();')
    for variant in (older, previous, hook):
        source = source.replace(label_statement(variant) + anchor, anchor)
        source = source.replace(variant + anchor, anchor)
    if not source.count(anchor) or source.count(anchor) != source.count('L_004C9DB4:'):
        raise ValueError('Unexpected primary camera tail')
    return source.replace(anchor, label_statement(hook) + anchor)


# The partition reader formerly copied two arrays to its stack and sorted
# them. The mixed reader consumes object/mask pairs in traversal order.
# Keep the original readers for non-owned views.
AUX_READS = (
    ('00595100', '    _st[0] *= (double)*(float*)ADDR(0x67DC5C);', 'FO2_AUX_SORTED:'),
    ('005952A0', '    edx = MEM32(esp + edx * 4 + 0x110);',
     '''    if (aux_native) {
        edx = ((const uint32_t*)aux_data)[edx];
        ++aux_used;
    } else'''),
    ('00595332', '    eax = MEM32(esp + eax * 4 + 0x110);',
     '    if (aux_native) eax = ((const uint32_t*)aux_data)[eax]; else'),
    ('005955D9', '    edi = POP32_VAL(esp);', '    if (aux_native) fo2_aux_complete(aux_used);'),
    ('005955F0', '    edi = POP32_VAL(esp);', '    if (aux_native) fo2_aux_complete(aux_used);'),
    ('0059633F', '    edi = MEM32(0x8DA718);', 'FO2_AUX_MIXED:'),
    ('005963C9', '    RECOMP_CALL(sub_00553C80);',
     '''    if (aux_native) {
        extern void fo2_aux_queues(uint32_t,uint32_t);
        fo2_aux_queues(ebp + 0x1C0,eax);
        goto L_00596428;
    }'''),
)


def auxiliary_views(source):
    # Remove the old borrowed-pair loop on incremental lifts. Keep the
    # original instructions for views not owned by the native renderer.
    source = source.replace('    uint32_t aux_pair[2];\n', '')
    source = re.sub(r'#ifdef FO2_RT_SCENE_OBSERVER\n    if \(aux_native\)[^#]*?#endif\n'
                    r'(?=    [^\n]+/\* 0x00596(?:3CE|3D8|403|41D):)', '', source)
    source = source.replace("fo2_mirror_nodes && fo2_aux_begin(", "fo2_aux_begin(")
    source = source.replace('    extern void fo2_aux_end(void);\n', '').replace(
        '#ifdef FO2_RT_SCENE_OBSERVER\n        if (fo2_mirror_nodes) fo2_aux_end();\n#endif\n', '')
    # Declare before the early exit at 59501E.
    for entry in ('00595000', '00596110'):
        start = f'void sub_{entry}(void) {{'
        if source.count(start) != 1:
            raise ValueError(f'Unexpected auxiliary reader {entry}')
        declarations = start + """
#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_aux_begin(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,const void**,uint32_t*);
    extern void fo2_aux_complete(uint32_t);
    const void* aux_data = NULL;
    uint32_t aux_count = 0, aux_used = 0;
    int aux_native = 0;
""" + '#endif'
        source = source.replace(declarations, start).replace(start, declarations)

    for pc, target, args, pop, resume in (
        ('00595031', '0058B290', 'MEM32(esp),eax,esi,MEM32(esp + 8),1', 12,
         '''        if (!aux_count) goto L_005955F0;
        MEM32(esp + 0x40) = aux_count;
        esi = MEM32(ebp + 0x10);
        fp_push(*(float*)&MEM32(esi + 0x24));
        goto FO2_AUX_SORTED;'''),
        ('00596335', '0058AF10', 'edi,esi,eax,MEM32(esp),0', 8,
         '''        if (!aux_count) fo2_aux_complete(0);
        _flag_a = aux_count; _flag_b = 0; _cf = 0; _flag_k = FK_CMP;
        goto FO2_AUX_MIXED;'''),
    ):
        call = f'    RECOMP_CALL(sub_{target}); /* 0x{pc}: call {hex(int(target, 16))} */\n    RECOMP_FLAGS_IN();'
        legacy = f"""#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_aux_begin(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
    if (fo2_aux_begin({args})) {{
        esp += {pop};
    }} else
#endif
    {{
{call}
    }}"""
        replacement = f"""#ifdef FO2_RT_SCENE_OBSERVER
    aux_native = fo2_aux_begin({args},&aux_data,&aux_count);
    if (aux_native) {{
        esp += {pop};
{resume}
    }}
#endif
{call}"""
        if source.count(call) != 1:
            raise ValueError(f'Unexpected auxiliary camera site {pc}')
        source = source.replace(legacy, call).replace(replacement, call).replace(call, replacement)
    for pc, statement, hook in AUX_READS:
        anchor = f'{statement} /* 0x{pc}:'
        if source.count(anchor) != 1:
            raise ValueError(f'Unexpected auxiliary load at {pc}')
        replacement = '#ifdef FO2_RT_SCENE_OBSERVER\n' + hook + '\n#endif\n' + anchor
        source = source.replace(replacement, anchor).replace(anchor, replacement)
    return source


def strip_scene_checks(source):
    # Recover the unmodified calls from an incremental pre-18.13 lift.
    guard = r'#ifdef FO2_RT_SCENE_OBSERVER\n'
    wrapped = (guard + r'    extern int fo2_(?:sector_begin|visibility_fixed|index_before|skip_writer)\([^\n]*\n'
               r'(?:    [^\n]*\n){3,4}#endif\n    \{\n'
               r'(    RECOMP_(?:I?CALL[^\n]*)\n    RECOMP_FLAGS_IN\(\);)\n'
               r'(?:#ifdef FO2_RT_SCENE_OBSERVER\n        if \(fo2_mirror_nodes\) fo2_sector_end\(\);\n#endif\n)?    \}')
    source = re.sub(wrapped, r'\1', source)
    source = re.sub(guard + r'    extern void fo2_(?:camera_check|visibility_finish|visibility_moving|verify_ground|verify_dispatch)\([^\n]*\n'
                    r'    if \(fo2_mirror_nodes\) fo2_[^\n]*\n#endif\n', '', source)
    return source


def primary_writers(source):
    source = strip_scene_checks(source)
    entry = '    esi = MEM32(0x8DC890); /* 0x004CA343: mov esi, dword ptr [0x8dc890] */'
    hook = """#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_native_projectors(uint32_t,uint32_t);
    if (fo2_native_projectors(ebx,edi)) goto L_004CA367;
#endif
"""
    if source.count(entry) != 1 or source.count('L_004CA367:') != 1:
        raise ValueError('Unexpected projector loop')
    for pc, offset, operand, _ in WRITER_SITES:
        call = f'    RECOMP_ICALL_LW(0, FO2_SLOT(eax,{offset})); /* 0x{pc}: call dword ptr [{operand}] */'
        if source.count(call) != 1:
            raise ValueError(f'Unexpected primary writer dispatch at {pc}')
    source = source.replace(label_statement(hook), hook)
    return source.replace(hook + entry, entry).replace(entry, label_statement(hook) + entry)


def primary_dispatch(source):
    source = source.replace("fo2_mirror_nodes && fo2_dispatch_visible(", "fo2_dispatch_visible(")
    begin = '    edi = MEM32(ecx + 0x1AC); /* 0x004CA1F3: mov edi, dword ptr [ecx + 0x1ac] */'
    source = strip_scene_checks(source)
    # Remove the previous callback loop from an already refreshed lift.
    legacy = """#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_dispatch_begin(uint32_t,uint32_t,uint32_t);
    extern uint32_t fo2_dispatch_next(uint32_t);"""
    if legacy in source:
        before, _, tail = source.partition(legacy)
        loop, end, after = tail.partition('#endif\n')
        if (not end or not after.startswith(begin) or 'RECOMP_CALL(sub_0058A870);' not in loop or
                'goto L_004CA27B;' not in loop):
            raise ValueError('Unexpected legacy dispatch loop')
        source = before + after
    hook = """#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_dispatch_visible(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint16_t);
    if (fo2_dispatch_visible(ecx,MEM32(esp + 0x2C),MEM32(esp + 0x38),
            MEM32(esp + 0x28),MEM32(esp + 0x48),_fpu_cw)) goto L_004CA27B;
#endif
"""
    if source.count(begin) != 1:
        raise ValueError('Unexpected visible dispatch site')
    return source.replace(hook + begin, begin).replace(begin, hook + begin)


# Accept the slot before the lifted prologue reads any guest list. Both
# functions return with ret 8. Other views keep their original code.
def tree_passes(source):
    # Remove the old split hooks from incremental lifts.
    def migrate(match):
        code = match.group()
        if any(key in code for key in ('fo2_tree_begin(', 'fo2_tree_limit(', 'fo2_write_billboards(',
                                       'FO2_BILLBOARD_LOCK', 'FO2_DETAIL_DONE', 'fo2_submit_billboards(')):
            return ''
        return code

    source = re.sub(r'^#ifdef FO2_RT_SCENE_OBSERVER\n(?:(?!#endif).)*?#endif\n', migrate, source, flags=re.M | re.S)
    source = source.replace('    FO2_TREE_BIND(ebx);\n', '').replace('    FO2_TREE_DONE();\n', '')
    source = source.replace('FO2_TREE_WORD(', 'MEM32(')
    for base in ('eax + edi', 'ebx'):
        source = source.replace(f'FO2_TREE_LIMIT({base})', f'MEM32({base} + 0x4)')
    for pc in ('005548A0', '00554FA0'):
        anchor = f'    RECOMP_ENTER(0x{pc}u);'
        if source.count(anchor) != 1:
            raise ValueError(f'Unexpected tree entry at {pc}')
        entry = anchor + """
#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_tree_pass(uint32_t,uint32_t,uint32_t);
    if (fo2_tree_pass(MEM32(esp + 4),eax,MEM32(esp + 8))) {
        RECOMP_FLAGS_OUT(); esp += 12; RECOMP_RETURN();
    }
#endif"""
        source = source.replace(entry, anchor).replace(anchor, entry)
    return source


def projector_queries(source):
    """Observe count reset, both surface queries and the first part's triangle filter."""
    for anchor, args in (
        ('    MEM16(esi + 0x58) = (uint16_t)(LO16(eax)); /* 0x004C1F22: mov word ptr [esi + 0x58], ax */', 'esi,0,0'),
        ('    RECOMP_CALL(sub_005630D0); /* 0x004C297F: call 0x5630d0 */', 'MEM32(ebp+8),1,eax'),
        ('    RECOMP_CALL(sub_005624E0); /* 0x004C3613: call 0x5624e0 */', 'esi,2,eax'),
        ('    /* cmp ecx, eax */ /* 0x004C2F3D: cmp ecx, eax */', 'MEM32(ebp+8),3,ecx'),
    ):
        if anchor not in source:
            raise ValueError(f'Missing projector instruction {anchor}')
        block = anchor + f"""
#ifdef FO2_RT_SCENE_OBSERVER
    {{
        extern int fo2_trace_projectors;
        extern void fo2_projector_query(uint32_t,uint32_t,uint32_t);
        if (fo2_trace_projectors) fo2_projector_query({args});
    }}
#endif"""
        source = source.replace(block, anchor).replace(anchor, block)
    return source


def reset_decisions(source):
    """Observe the input edge and the actual start of the player's reset timers."""
    for anchor, player, stage in (
        ('L_0046C9F2:', 'ebp', 'input'),
        ('L_0046CBC7:', 'ebp', 'requested'),
        ('    MEM32(esi + 0x4A8) = 1; /* 0x0046ED51: mov dword ptr [esi + 0x4a8], 1 */',
         'esi', 'accepted'),
    ):
        if source.count(anchor) != 1:
            raise ValueError(f'Unexpected reset producer at {anchor}')
        block = anchor + f"""
#ifdef FO2_RESET_AUDIT
    {{
        extern void fo2_reset_decision(uint32_t,const char*);
        fo2_reset_decision({player},"{stage}");
    }}
#endif"""
        if block not in source:
            source = source.replace(anchor, block)
    return source


def flare_decisions(source):
    """Observe the original branches without repeating x87 calculations."""
    if 'void sub_00596980(void) {' not in source:
        return source
    # Remove the old stage-only hooks from incremental lifts.
    for old in ('    extern void fo2_flare_decision(uint32_t);\n    uint32_t flare_stage = 0;',
                '    fo2_flare_decision(flare_stage);', '    flare_stage = 3;'):
        source = source.replace('#ifdef FO2_SPRITE_BATCHES\n' + old + '\n#endif\n', '')
    # Read the byte after x87 conversion, before the original unsigned comparison.
    hooks = [('    RECOMP_ENTER(0x00596980u);',
              '    extern void fo2_flare_decision(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n'
              '    uint32_t flare_stage = 0, flare_expected = 0, flare_count = 0, flare_peak = 0, flare_bright = 0;'),
             ('L_00596BFF:', '    flare_stage = 1;'),
             ('L_00596C0D:', '    flare_stage = 2;'),
             ('L_00596DBF:', '    flare_stage = 3;\n    flare_expected = eax;'),
             ('    SET_LO8(eax, MEM8(esp + 0x10)); /* 0x00596E07: mov al, byte ptr [esp + 0x10] */',
              '    ++flare_count;\n    if (LO8(eax) > flare_peak) flare_peak = LO8(eax);\n'
              '    flare_bright += LO8(eax) > 1;'),
             ('L_00596E13:', '    flare_stage = 4;')]
    hooks += [(f'L_0059{pc}:', '    fo2_flare_decision(flare_stage,flare_expected,flare_count,flare_peak,flare_bright);')
              for pc in ('7069', '7074')]
    for label, code in hooks:
        if source.count(label) != 1:
            raise ValueError(f'Unexpected flare producer at {label}')
        block = label + '\n#ifdef FO2_SPRITE_BATCHES\n' + code + '\n#endif'
        if block not in source:
            source = source.replace(label, block)
    return source


def standalone_draws(source):
    source = flare_decisions(source)
    # Migrate both earlier hooks on already lifted units.
    source = source.replace("""#ifdef FO2_SPRITE_BATCHES
    extern int fo2_scene_overlay(uint32_t,uint32_t);
    if (fo2_scene_overlay(ebp,MEM32(esp + 0x10))) {
        eax = 0;
        goto L_005AB6F3;
    }
#endif
""", "")
    source = source.replace("""#ifdef FO2_SPRITE_BATCHES
    extern int fo2_scene_overlay(uint32_t);
    if (fo2_scene_overlay(esi)) {
        eax = 0;
        goto L_005AB6F3;
    }
#endif
""", "")
    for pc in ('005AB480', '005AB780', '005AB5D0', '005AB4C0', '005AB510'):
        entry = f'void sub_{pc}(void) {{'
        if entry not in source:
            continue
        anchor = f'    RECOMP_ENTER(0x{pc}u);'
        block = source.partition(entry)[2].partition('\n}')[0]
        if source.count(anchor) != 1 or anchor not in block or 'MEM32(0x8DA44C)' not in block:
            raise ValueError(f'Unexpected overlay entry at {pc}')
        if pc in ('005AB4C0', '005AB510'):
            rect = int(pc == '005AB510')
            # Preserve the return count, volatile cursor/UV registers and INC flags.
            registers = ('edx = MEM32(input + 0x10); ecx = MEM32(input + 0x1C);'
                         if rect else 'ecx = MEM32(0x8DA450) + count * 96;')
            hook = f"""#ifdef FO2_SPRITE_BATCHES
    {{
        extern uint32_t fo2_overlay_append(uint32_t,uint32_t,uint32_t);
        uint32_t input = MEM32(esp + 4);
        uint32_t count = fo2_overlay_append(ecx,input,{rect});
        if (count) {{
            {registers}
            eax = count;
            _flag_a = count - 1; _flag_b = 1; _cf = 0; _flag_k = FK_INC;
            RECOMP_FLAGS_OUT(); esp += 8; RECOMP_RETURN();
        }}
    }}
#endif"""
        else:
            hook = """#ifdef FO2_SPRITE_BATCHES
    extern void fo2_overlay_flush(void);
    fo2_overlay_flush();
#endif"""
        patched = anchor + '\n' + hook
        source = source.replace(patched, anchor).replace(anchor, patched)
    # Replace the geometry-only shortcut from 19.6.1 on incremental builds.
    source = source.replace("""#ifdef FO2_SPRITE_BATCHES
    extern uint32_t fo2_scene_mesh(uint32_t);
    uint32_t fo2_table = fo2_scene_mesh(esi);
    if (fo2_table) {
        edx = fo2_table;
        eax = 0;
    } else
#endif""" + '\n', '')
    sites = (
        ('005AB710', '005AB72F', 'uint32_t fo2_mesh_begin(uint32_t,uint32_t)',
         'fo2_mesh_begin(ecx,MEM32(esp + 4))', 'eax = result;', 8),
        ('005AB760', '005AB76F', 'int fo2_mesh_pass(uint32_t)',
         'fo2_mesh_pass(MEM32(esp + 4))', 'eax = 0;', 8),
        ('005AB740', '005AB75F', 'int fo2_mesh_end(void)',
         'fo2_mesh_end()', 'eax = 0;', 4),
        ('005ACF00', '005ACF66', 'uint32_t fo2_scene_mesh(uint32_t,uint32_t)',
         'fo2_scene_mesh(ecx,MEM32(esp + 4))', 'edx = result; eax = 0;', 12),
    )
    for pc, end, declaration, call, success, pop in sites:
        entry = f'void sub_{pc}(void) {{'
        if entry not in source:
            continue
        anchor = f'    RECOMP_ENTER(0x{pc}u);'
        block = source.partition(entry)[2].partition('\n}')[0]
        if (source.count(anchor) != 1 or anchor not in block or
                f'esp += {pop}; RECOMP_RETURN(); /* 0x{end}:' not in block):
            raise ValueError(f'Unexpected standalone material entry at {pc}')
        patched = anchor + f"""
#if defined(FO2_SPRITE_BATCHES) && !defined(FO2_GRAPHICS_SITES)
    {{
        extern {declaration};
        uint32_t result = {call};
        if (result) {{
            {success}
            RECOMP_FLAGS_OUT(); esp += {pop}; RECOMP_RETURN();
        }}
    }}
#endif"""
        source = source.replace(patched, anchor).replace(anchor, patched)
    return source


# Only skip contiguous renderer calls. Producers that update vertices or
# transforms inside a pass keep those writes in the lifted function.
EFFECT_SITES = {
    'recomp_0010.c': (
        ('4CDA7A', '4CDA91', 'ebx'),
        ('4CDDB1', '4CDDCA', 'MEM32(esp + 0x3C)'),
        ('4C6FE1', '4C6FE7'), ('4C7119',), ('4C7121',)),
    'recomp_0022.c': (
        ('58C96F', '58C976'), ('58CA90',), ('58C927',)),
    'recomp_0023.c': (
        ('58D0CA', '58D0F5', '0x69D570u'),
        ('5A29B5', '5A29E0', '0x69D80Cu'),
        ('59526D', '595276'), ('595303',), ('5955CC',), ('5955D6',), ('5955ED',),
        ('596504', '59650B'), ('596521',), ('596529',),
        ('59794D',), ('597A0D',), ('59858C',),
        ('59EDEC', '59EDF3'), ('59F2ED',), ('59F305',),
        ('59F9D6', '59F9DD'), ('59FD8A',), ('59FDA4',),
        ('5A091A', '5A0921'), ('5A0C63',), ('5A0C7C',)),
}


def effect_passes(source, sites):
    guard = '#if defined(FO2_RT_SCENE_OBSERVER) && !defined(FO2_GRAPHICS_SITES) /* effect pass */'
    source = re.sub(re.escape(guard) + r'\n[^#]*?#endif\n', '', source)
    for site in sites:
        pc = site[0]
        anchor = '/* 0x00' + pc + ':'
        if anchor not in source:
            continue

        def patch(match):
            block = match[0]
            args = 'ecx,MEM32(esp)'
            success = 'esp += 4; eax = 0;'
            slots = re.findall(r'FO2_SLOT\(\w+,0x(\w+)\)', block)
            if len(site) > 1:
                expected_slots = ['74', '7C']
                if pc == '5A29B5':
                    expected_slots.append('A4')
                if len(site) == 3:
                    expected_slots.extend(('C8', '78'))
                if slots != expected_slots:
                    raise ValueError(f'Unexpected renderer calls at {pc}')
            if len(site) == 3:
                decl = 'int fo2_effect_single(uint32_t,uint32_t,uint32_t,int)'
                call = f'fo2_effect_single({args},{site[2]},{int(pc == "5A29B5")})'
            elif len(site) == 2 or pc == '59794D':
                decl = 'int fo2_effect_open(uint32_t,uint32_t)'
                call = f'fo2_effect_open({args})'
                if pc == '59794D':
                    success = 'esp += 4; eax = 1;'
            elif pc == '597A0D':
                decl = 'uint32_t fo2_effect_draw(uint32_t)'
                call = 'fo2_effect_draw(0x69D680u)'
                success = 'eax = 1;'
            elif ',0xC8)' in block:
                decl = 'uint32_t fo2_effect_draw(uint32_t)'
                call = 'fo2_effect_draw(MEM32(esp))'
                success = 'esp += 8; edx = fo2_result; eax = 0;'
            elif ',0x78)' in block:
                decl = 'int fo2_effect_close(void)'
                call = 'fo2_effect_close()'
                success = 'eax = 0;'
            else:
                raise ValueError(f'Unexpected effect site {pc}')
            target = 'L_00597A30' if pc == '597A0D' else f'fo2_done_{pc}'
            prefix = f"""{guard}
    {{
        extern {decl};
        uint32_t fo2_result = {call};
        if (fo2_result) {{ {success} goto {target}; }}
    }}
#endif
"""
            if pc == '597A0D':
                return prefix + block
            return prefix + block + f'{guard}\n{target}:;\n#endif\n'

        first = r'^    RECOMP_ICALL[^\n]*' + re.escape(anchor) + r' call [^\n]*\n    RECOMP_FLAGS_IN\(\);\n'
        if len(site) >= 2:
            first += (r'(?:[^\n]*\n){0,45}?    RECOMP_ICALL[^\n]*' +
                      re.escape('/* 0x00' + site[1] + ': call ') + r'[^\n]*\n    RECOMP_FLAGS_IN\(\);\n')
        if pc == '597A0D':
            first = r'^    edi = MEM32\(ebp \+ 0x7C\); /\* 0x00597A0D:[^\n]*\n'
        expected = source.count(anchor)
        source, count = re.subn(first, patch, source, flags=re.M)
        if count != expected:
            raise ValueError(f'Missing effect sequence at {pc}')
    return source


def retire_factory(source, unit):
    """The game lift no longer calls the SDK factory. Keep DLL tables separate."""
    marker = '/* Native session replaces factory 005FFA80. */'
    if unit == 'recomp_0031.c':
        if marker in source and 'sub_005FFA80' not in source:
            return source
        start = source.index('void sub_005FFA80(void) {')
        end = source.index('void sub_005FFA86(void) {', start)
        if hashlib.sha256(source[start:end].encode()).hexdigest() != 'abe09f3653bdde9463d8014e99c439fce3e3dd7066ac755f2fded793ec9e7553':
            raise ValueError('Changed factory thunk at 005FFA80')
        return source[:start] + marker + '\n\n' + source[end:]
    if unit not in ('recomp_dispatch.c', 'recomp_imports.c'):
        return source
    dispatch = unit == 'recomp_dispatch.c'
    entry = ('    { 0x005FFA80u, sub_005FFA80 },' if dispatch else
             '    { 0x006523BCu, "d3d9.dll!Direct3DCreate9" },')
    if source.count(marker) + source.count(entry) != 1:
        raise ValueError(f'Changed graphics factory entry in {unit}')
    source = source.replace(entry, marker)
    if dispatch:
        # Count actual entries even when the lift gains unrelated functions.
        count = 'const uint32_t recomp_dispatch_count = '
        source, n = re.subn(r'^const uint32_t recomp_dispatch_count = .*?;$',
                            count + 'sizeof(recomp_dispatch_table) / sizeof(recomp_dispatch_table[0]);',
                            source, flags=re.M)
        if n != 1:
            raise ValueError('Missing game dispatch count')
    return source


def retire_graphics_imports(source, unit):
    source = retire_factory(source, unit)
    marker = '/* Native surface and material calls replace 005FFA86..005FFA92. */'
    if unit == 'recomp_0031.c':
        if marker not in source:
            start = source.index('void sub_005FFA86(void) {')
            end = source.index('void sub_005FFA98(void) {', start)
            if hashlib.sha256(source[start:end].encode()).hexdigest() != '8cfcf5d84f3d40ad14122835678cbeca41563285f63862563dde404f5798ba50':
                raise ValueError('Changed game surface or material thunks')
            source = source[:start] + marker + '\n\n' + source[end:]
    elif unit in ('recomp_dispatch.c', 'recomp_imports.c'):
        entries = ('    { 0x005FFA86u, sub_005FFA86 },\n'
                   '    { 0x005FFA8Cu, sub_005FFA8C },\n'
                   '    { 0x005FFA92u, sub_005FFA92 },' if unit == 'recomp_dispatch.c' else
                   '    { 0x006523C4u, "d3dx9_30.dll!D3DXLoadSurfaceFromMemory" },\n'
                   '    { 0x006523C8u, "d3dx9_30.dll!D3DXSaveSurfaceToFileA" },\n'
                   '    { 0x006523CCu, "d3dx9_30.dll!D3DXCreateEffect" },')
        source = source.replace(entries, marker)
    else:
        return source
    if source.count(marker) != 1 or re.search(r'sub_005FFA(86|8C|92)|d3dx9_30.dll!', source):
        raise ValueError('Changed game graphics imports in ' + unit)
    return source


def refresh_unit(path: Path, descriptors=False) -> Path:
    source = path.read_text()
    updated = retire_graphics_imports(original_slots(source), path.name) if descriptors else source
    sites = SHARED_HOOKS.get(path.name, {})
    for address, statement in sites.items():
        instruction = '    ' + statement
        hook = f'    RECOMP_HOOK(0x{address}u);\n'
        if instruction not in source:
            raise ValueError(f'Missing guest instruction at 0x{address} in {path}')
        # A lifted block can appear in more than one dispatch entry.
        unhooked = updated.replace(hook + instruction, instruction)
        updated = unhooked.replace(instruction, hook + instruction)
    if descriptors and path.name == 'recomp_0005.c':
        updated = reset_decisions(updated)
    if path.name == 'recomp_0020.c':
        updated = tree_passes(updated)
    if path.name == 'recomp_0022.c':
        updated = strip_scene_checks(updated)
    if path.name == 'recomp_0021.c':
        updated = model_windows(updated)
    if path.name == 'recomp_0023.c':
        # Keep effect option initialization and the original register/stack epilogue.
        start = '    RECOMP_CALL(sub_005A7740); /* 0x005AA3B2: call 0x5a7740 */\n    RECOMP_FLAGS_IN();\n'
        hook = '    if (FO2_SKIP_POST()) goto L_005AA71C;\n'
        end = '    esi = MEM32(ebx + 0x488); /* 0x005AA3B7: mov esi, dword ptr [ebx + 0x488] */'
        clean = updated.replace(start + hook + end, start + end)
        tail = clean.partition(start + end)[2].partition('\n}')[0]
        if clean.count(start + end) != 1 or 'L_005AA71C:' not in tail:
            raise ValueError(f'Missing guest postprocess block in {path}')
        if descriptors:
            clean = direct_frame(remove_scene_boundaries(clean))
        updated = standalone_draws(direct_adapter(clean.replace(start + end, start + hook + end)))
    if path.name == 'recomp_0024.c':
        if 'fo2_create_geometry(' not in updated:
            updated = direct_ranges(updated, path)
        updated = standalone_draws(direct_resources(updated))
        if descriptors:
            updated = texture_paths(updated)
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
        if path.name in ("recomp_0023.c", "recomp_0024.c"):
            updated = direct_mip_uploads(updated)
        if path.name == "recomp_0024.c":
            updated = direct_mip_writes(direct_texture_ops(updated))
    if descriptors:
        if path.name in STATE_UNITS:
            updated = discard_device_results(updated)
        if path.name in ('recomp_0023.c', 'recomp_0024.c'):
            from sampler_calls import sampler_calls
            from texture_stage_calls import texture_stage_calls
            from raster_calls import raster_calls
            from engine_virtual_calls import engine_virtual_calls
            updated = sampler_calls(updated, path.name)
            updated = texture_stage_calls(updated, path.name)
            updated = raster_calls(updated, path.name)
            updated = engine_virtual_calls(updated, path.name)
            if path.name == 'recomp_0023.c':
                from view_material_calls import view_material_calls
                from transform_calls import transform_calls
                updated = transform_calls(view_material_calls(updated))
        updated = descriptor_calls(updated)
        if path.name == 'recomp_0010.c':
            updated = projector_queries(updated)
            updated = camera_entry(primary_dispatch(primary_writers(direct_stunt_registers(updated))))
        if path.name == "d3dx_recomp_0020.c":
            updated = remove_legacy_effect_hooks(updated)
        if path.name in ('recomp_0023.c', 'recomp_0024.c'):
            from constant_calls import constant_calls
            updated = constant_calls(updated, path.name)
            updated = direct_game_registers(updated, path.name=='recomp_0023.c')
        if path.name=='recomp_0024.c':
            updated = direct_material_registers(updated)
        if path.name=='recomp_0017.c':
            check_matrix_helpers(updated)
    if path.name == "recomp_0023.c":
        if 'fo2_save_attachments();' not in updated:
            updated = direct_mip_target(direct_target_pair(updated))
        updated = auxiliary_views(updated)
        updated = model_objects(model_materials(model_streams(model_surfaces(updated))))
    if descriptors and path.name in EFFECT_SITES:
        updated = effect_passes(updated, EFFECT_SITES[path.name])
    if descriptors and path.name in ('recomp_0010.c', 'recomp_0023.c', 'recomp_0024.c'):
        from state_calls import state_calls
        updated = state_calls(updated, path.name)
    if descriptors and path.name == 'recomp_0023.c':
        updated = presentation_reset(updated)
        from color_copy_calls import color_copies
        updated = color_copies(updated)
        from geometry_calls import geometry_unbind
        updated = geometry_unbind(updated)
    if descriptors and path.name in ('recomp_0023.c', 'recomp_0024.c'):
        from texture_calls import texture_calls
        updated = texture_calls(updated, path.name)
        from readback_calls import readback_calls
        updated = readback_calls(updated, path.name)
        from declaration_calls import declaration_calls
        updated = declaration_calls(updated, path.name)
        if path.name == 'recomp_0024.c':
            from geometry_calls import geometry_calls
            updated = geometry_calls(updated)
            from depth_calls import depth_calls
            updated = depth_calls(updated)
        from display_calls import display_calls
        updated = display_calls(updated, path.name)
        if path.name == 'recomp_0023.c':
            from session_calls import session_calls
            updated = session_calls(updated)
    if updated != source:
        with NamedTemporaryFile(dir=path.parent, mode='w', delete=False) as staged:
            staged.write(updated)
        Path(staged.name).replace(path)
    return path


def refresh(folder: Path) -> list[Path]:
    required = STATE_UNITS | REFERENCE_UNITS | SURFACE_UNITS | SHARED_HOOKS.keys()
    paths = {folder / unit for unit in required} | set(folder.glob('*recomp_*.c'))
    return [refresh_unit(path, descriptors=True) for path in sorted(paths)]
