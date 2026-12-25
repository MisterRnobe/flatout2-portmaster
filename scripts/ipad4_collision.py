"""Full 570040 call graph on synthetic packed terrain under ARM QEMU."""
import argparse
import hashlib
import json
import re
import struct
import subprocess
import tempfile
from collections import Counter
from pathlib import Path
from ipad4_qemu import ROOT, OUT, build, executed_blocks
from ipad4_clip import adapt
from ipad4_wheel_lift import terrain_call, wheel_calls

BASE = OUT
FUNCS = {21:['562BB0'], 22:['56CE10','56D1C0','56D330','56D6D0','56D3D0','570040','571080','570910','56F7D0'],
         24:['5B1940'],32:['6042B0']}


def prepare(out, terrain, wheels=False, *, all_readers=False):
    out.mkdir(exist_ok=True, parents=True)
    pe = (ROOT/'work/ios/ipad4/player/FlatOut2.app/gamedata/FlatOut2.exe').read_bytes()
    if struct.unpack_from('<6I',pe,0x29bd28)[3::2] != (0x56d1c0,0x56d330):
        raise ValueError('Unexpected reader table')
    constants = [0x67db6c,0x67db70,0x67db74,0x67db78,0x67de60,0x67e148,0x69bd34,0x69bd3c]
    if all_readers:
        readers = (0x56ce10,0x56cfa0,0x56d120,0x56d1c0,0x56d250,0x56d330)
        if struct.unpack_from('<6I',pe,0x29bd28) != readers:
            raise ValueError('Unexpected full reader table')
        constants.extend([0x69bd28,0x69bd2c,0x69bd30,0x69bd38])
    if wheels:
        constants += [0x67db9c,0x67dba8,0x67ddd0,0x67dc60,0x67dc64,0x67dbd8,0x67dcfc,0x67dc24]
    (out/'constants.inc').write_text(''.join(f'MEM32({a})={struct.unpack_from("<I",pe,a-0x400000)[0]}u;\n' for a in constants))
    units = []
    funcs = dict(FUNCS)
    if all_readers:
        funcs[22] = funcs[22]+['56CFA0','56D120','56D250']
    if wheels:
        funcs[1] = ['42BCC0']
        funcs[17] = ['5291D0','529300','5298B0']
        funcs[21] = funcs[21]+['5639E0','563FF0']
    for index, names in funcs.items():
        code = (ROOT/f'work/gen/recomp_{index:04}.c').read_text()
        if index == 22:
            code = adapt(code)
        if terrain and index == 21:
            names = names + ['562DA0','5630D0']
        for name in names:
            start = code.index(f'void sub_00{name}(void) {{')
            unit = code[start:code.index('\n}',start)+2]
            if wheels:
                unit = wheel_calls(unit, name)
            if wheels and index in (1,17):
                unit = unit.replace('RECOMP_REGS_LOCALS','double window[32], *_st=window+16;')
                unit = unit.replace('sqrt(', '__builtin_sqrt(').replace('fabs(', '__builtin_fabs(')
            units.append(terrain_call(unit) if name=='5630D0' else unit)
    (out/'lift.inc').write_text(''.join(u.split('{')[0]+';\n' for u in units)+
                                '\n'.join('__attribute__((noinline)) '+u for u in units))
    prepare_headers(out)


def prepare_headers(out):
    header = (ROOT/'work/ios/include/recomp_types.h').read_text()
    def section(a,b):
        i = header.index(a)
        return header[i:header.index(b,i)+len(b)]+'\n'
    flags = section('#define CMP_EQ', '#define TEST_LE(a, b)  (TEST_Z(a, b) || TEST_S(a, b))')
    flags += section('enum {\n    FK_NONE', '#define FPU_CMP(x, y) ((x) < (y) ? -1 : (x) > (y) ? 1 : (x) == (y) ? 0 : 2)')
    flags += section('#define RECOMP_EFLAGS_FIXED', '    return e;\n}')
    (out/'flags.inc').write_text(flags)
    (out/'math.h').write_text('#define fabs __builtin_fabsf\n#define fabsf __builtin_fabsf\n#define sqrtf __builtin_sqrtf\n#define isfinite __builtin_isfinite\n')
    (out/'string.h').write_text('#define memcpy __builtin_memcpy\n#define memmove __builtin_memmove\n')
    boot = (ROOT/'tests/ipad4_qemu_boot.h').read_text().replace("char('0'+n%10)","(char)('0'+n%10)")
    (out/'boot.inc').write_text(re.sub(r'R"\((.*?)\)"',lambda m:json.dumps(m[1]),boot,flags=re.S))


MODES = ['lifted','tree','readers','both','decode','contact','all']
SCENES = ['pair','reject','dense','simple','filtered','one_side','reject_x','reject_y']


def profile(trace, entry='sub_00570040', *, pcs=None):
    # One instruction per translation block avoids ambiguous counts when QEMU
    # recompiles a block at an existing PC. Exclude fixture setup and checks.
    runs = []
    current = None
    pattern = re.compile(r'^Trace .*?\] (\w*)')
    with trace.open() as stream:
        for line in executed_blocks(stream):
            match = pattern.match(line)
            if not match:
                continue
            name = match[1]
            if name=='bench':
                current = None
            elif name==entry and current is None:
                current = Counter()
                runs.append(current)
            if current is not None:
                current[name] += 1
                if pcs is not None:
                    pcs[(len(runs)-1) % len(pcs)][int(line.split('/', 2)[1], 16)] += 1
    return runs


def measure(cmd, out, terrain, variants=None, *, pcs=None):
    modes = variants or (['lifted','native'] if terrain else MODES)
    # The virt machine timer advances once per 16 instructions at icount=0.
    with tempfile.TemporaryDirectory(dir=out) as temp:
        trace = temp+'/trace'
        args = cmd+['-accel','tcg,one-insn-per-tb=on','-d','exec,nochain','-D',trace]
        log = subprocess.check_output(args,stderr=subprocess.STDOUT,text=True,timeout=30)
        rows = re.findall(r't=(\d+) edges=(\d+) n=(\d+) err=(\d+)',log)
        runs = profile(Path(trace), 'sub_005630D0' if terrain else 'sub_00570040', pcs=pcs)
    if len(rows)!=len(SCENES)*len(modes) or len(runs)!=len(rows):
        raise ValueError(f'Incomplete trace: {len(runs)} calls, {log[:200]}')
    scenes = ['rotated' if terrain and s=='simple' else s for s in SCENES]
    results = {scene:{} for scene in scenes}
    for j,(row,counts) in enumerate(zip(rows,runs)):
        scene, mode = scenes[j//len(modes)], modes[j%len(modes)]
        ticks,edges,n,errors = map(int,row)
        total = sum(counts.values())
        expected = [2,0,8,8,4,4,0,0] if terrain else [2,0,3,3,2,2,0,0]
        if errors or n != expected[j//len(modes)]:
            raise ValueError(f'{scene}/{mode}: contacts={n}, errors={errors}')
        if abs(total-16*ticks)>24 or '' in counts:
            raise ValueError(f'{scene}/{mode}: timer vs trace {16*ticks} / {total}')
        if mode in ('tree','readers','both','decode','native') and edges!=results[scene]['lifted']['edges']:
            raise ValueError(f'{scene}/{mode}: changed backedge count')
        results[scene][mode] = dict(instructions=total,contacts=n,edges=edges,exclusive=counts)
    coverage = ('00562DA0',) if terrain else ('00570910','0056F7D0','005B1940')
    for name in coverage+('0056D1C0','0056D330','00562BB0'):
        if not results['dense']['lifted']['exclusive']['sub_'+name]:
            raise ValueError('Missing coverage: '+name)
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--terrain', action='store_true', help='Profile 5630D0 inside 42BCC0')
    terrain = parser.parse_args().terrain
    modes = ['lifted','native'] if terrain else MODES
    out = BASE/('terrain' if terrain else 'collision')
    prepare(out, terrain)
    setup,_,_,cmd = build(out, ROOT/'tests/ipad4_collision.c',
                          ['-x','c','-std=gnu11','-fno-strict-aliasing']+(['-DTERRAIN'] if terrain else []))
    setup['elf_sha256'] = hashlib.sha256((out/'bench.elf').read_bytes()).hexdigest()
    results = measure(cmd, out, terrain)
    if results != measure(cmd, out, terrain):
        raise ValueError('Repeated traces differ')
    print('ARM instructions per query:', *modes)
    for scene, data in results.items():
        print(scene, *(d['instructions'] for d in data.values()))
    totals = {}
    for mode in modes:
        counts = sum((d[mode]['exclusive'] for d in results.values()), Counter())
        total = sum(counts.values())
        totals[mode] = dict(instructions=total, exclusive=counts)
        delta = (total/totals['lifted']['instructions']-1)*100
        print(f'{mode:8} {total:6} {delta:+.2f}%')
    for mode in (modes[0],modes[-1]):
        print(mode,totals[mode]['exclusive'].most_common())
    report = dict(setup=setup, repeats=2, scenes=results, totals=totals,
                  metric='Dynamic ARM instruction count, synthetic queries, warm readers')
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__=='__main__':
    main()
