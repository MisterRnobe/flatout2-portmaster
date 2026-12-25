"""Profile the full 42BCC0 call including four sphere sweeps on ARMv7."""
from collections import Counter
import argparse
import hashlib
import os
import json
import re
import subprocess
import tempfile
from pathlib import Path

from ipad4_collision import BASE, ROOT, prepare, build

OUT = BASE/'wheels'
SCENES = {'empty':0, 'pair':3, 'dense':15, 'offset':10, 'masked':10, 'short':15, 'slope':15}
MODES = dict(lifted=0, previous=3, edge=7, planes=11, combined=15)
ROOT_FN = 'sub_0042BCC0'
SWEEP = ('sub_005639E0','sub_005291D0','sub_005298B0','sub_00563FF0','sub_00529300','fo2WheelEdge')


def launch(cmd):
    return subprocess.check_output(cmd, text=True, stderr=subprocess.STDOUT, timeout=30)


def measure(cmd, symbols, mode):
    # Only trace the guest code. The fixture resets 48 KiB between queries.
    ranges = ','.join(f'0x{pc:x}+0x{size:x}' for pc,size in symbols.values())
    pattern = re.compile(r'^Trace .*?\[\w+/(\w+)/[^\]]+\] (\w+)')
    runs = []
    with tempfile.TemporaryDirectory(dir=OUT) as folder:
        trace = Path(folder)/'exec.trace'
        log = launch(cmd+['-accel','tcg,one-insn-per-tb=on','-d','exec,nochain',
                          '-dfilter',ranges,'-D',trace])
        with trace.open() as stream:
            for line in stream:
                match = pattern.match(line)
                if not match:
                    continue
                addr, name = int(match[1],16), match[2]
                if name==ROOT_FN and addr==symbols[name][0]:
                    runs.append((Counter(),Counter()))
                if not runs:
                    raise ValueError('Unexpected instruction before 42BCC0')
                counts,calls = runs[-1]
                counts[name]+=1
                calls[name]+=addr==symbols[name][0]
    rows = re.findall(r'state=([a-f0-9]{24576}) t=(\d+) edges=(\d+) mask=(\d+) err=(\d+)',log)
    if len(rows)!=len(SCENES) or len(runs)!=len(rows):
        raise ValueError(f'Incomplete trace: {len(runs)} calls, {log[:200]}')
    results = {}
    for i,(row,(counts,calls)) in enumerate(zip(rows,runs)):
        scene = list(SCENES)[i]
        state = bytes.fromhex(row[0])
        ticks,edges,mask,errors = map(int,row[1:])
        total = sum(counts.values())
        if errors or mask!=SCENES[scene] or abs(total-16*ticks)>24:
            raise ValueError(f'{scene}/{mode}: {row[1:]}, trace={total}')
        full = mode=='suspension'
        if calls['update_wheel_suspension']!=int(full):
            raise ValueError('Unexpected suspension implementation')
        if full and any(k.startswith('sub_') and k!=ROOT_FN for k in counts):
            raise ValueError('Nested guest call in full Rust mode')
        if calls['sub_005630D0']!=int(not full) or calls['sub_005639E0']!=(0 if full or scene=='empty' else 4):
            raise ValueError(f'Unexpected sweep count: {calls}')
        if calls['query_wheel_triangles']!=int(bool(MODES[mode]&16)):
            raise ValueError('Unexpected query implementation')
        if calls['sweep_wheel_sphere']!=(4 if MODES[mode]&32 and scene!='empty' else 0):
            raise ValueError('Unexpected Rust sweep count')
        if mode!='lifted' and calls['sub_005291D0']:
            raise ValueError('Native face mode used the lifted test')
        if mode!='lifted' and calls['sub_00562DA0']:
            raise ValueError('Native terrain mode used the lifted test')
        if MODES[mode]&4 and calls['sub_005298B0']:
            raise ValueError('Native edge mode called lifted edge')
        results[scene] = dict(instructions=total, edges=edges, mask=mask, calls=calls,
                              exclusive=counts, sweep=sweep_total(counts), state=state)
    if mode=='lifted':
        for fn in SWEEP:
            if fn.startswith('sub_') and not any(r['calls'][fn] for r in results.values()):
                raise ValueError('Missing coverage: '+fn)
        if not results['offset']['calls']['sub_005298B0'] or results['masked']['calls']['sub_005298B0']:
            raise ValueError('Missing edge mask contrast')
    return results


def rust_build(ios):
    from ipad4_wheel_query import CALL, ENTRY
    from ipad4_rust import physics_object
    out = BASE.parent/'rust-sweep-ios' if ios else OUT
    cache = (BASE.parent/'rust-tree-ios' if ios else BASE/'rust-tree')/'tree/rust/target'
    objects = [physics_object(out/name,name,ios,target_dir=cache)
               for name in ('tree','leaf','contact','readers','bounds','wheel','sweep','suspension')]
    if ios:
        lib = out/'wheels.dylib'
        subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],'-arch','armv7',
                        '-miphoneos-version-min=10.0','-dynamiclib','-Wl,-exported_symbol,_query_wheel_triangles',
                        '-Wl,-exported_symbol,_sweep_wheel_sphere',
                        '-Wl,-exported_symbol,_update_wheel_suspension',*objects,'-o',lib],check=True)
        for args in (['file',lib],['nm','-g',lib]):
            subprocess.run(args,check=True)
        return
    unit = out/'lift.inc'
    text = unit.read_text()
    sweep = '    RECOMP_ENTER(0x005639E0u);'
    if text.count(ENTRY)!=1 or text.count(sweep)!=1:
        raise ValueError('Unexpected wheel entry')
    outer = '    RECOMP_ENTER(0x0042BCC0u);'
    if text.count(outer)!=1:
        raise ValueError('Unexpected suspension entry')
    text = text.replace(outer,outer+"""
    if (rustSuspension) {
        if (update_wheel_suspension(ram,sizeof(ram),edi,MEM32(0x8da758),esp,queryControl,
                                    wheelScratch,&suspensionCache,&g_backedges,~0u)<0) ++errors;
        eax=edi+0x28bc; ecx=4;
        edx=MEM32(edi+0xcf8+3*0x3a0+0x3c) ? MEM32(edi+0xcf8+3*0x3a0+0x5c) : 0;
        esp+=4;
        RECOMP_RETURN();
    }
""")
    text = text.replace(ENTRY,ENTRY+CALL.replace('terrainNative==3','rustQuery'))
    unit.write_text(text.replace(sweep,sweep+"""
    if (rustSweep) {
        int ok=sweep_wheel_sphere(ADDR(eax),ecx,ADDR(MEM32(esp+8)),*(float*)ADDR(esp+12),
            (float*)ADDR(MEM32(esp+16)),ADDR(MEM32(esp+4)),LO8(MEM32(esp+20)),cache,&g_backedges);
        if(ok<0) ++errors;
        eax=ok;
        esp+=24;
        RECOMP_RETURN();
    }
"""))
    return objects


def sweep_total(counts):
    return sum(v for k,v in counts.items() if k in SWEEP or k=='sweep_wheel_sphere' or 'fo2_sweep' in k)


def main():
    global OUT
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rust',action='store_true')
    parser.add_argument('--ios-link',action='store_true')
    parser.add_argument('--verify-only',action='store_true')
    args=parser.parse_args()
    if args.ios_link:
        return rust_build(True)
    if args.rust:
        OUT = BASE/'rust-sweep'
        MODES.update(query=31,rust=63,suspension=127)
    prepare(OUT, True, True)
    objects=rust_build(False) if args.rust else []
    source = ROOT/'tests/ipad4_collision.c'
    flags = ['-x','c','-std=gnu11','-fno-strict-aliasing','-DTERRAIN','-DWHEELS']
    if args.rust:
        flags.extend(['-DFO2_RUST_WHEEL','-DFO2_RUST_SWEEP'])
    check=launch(build(OUT,source,flags+['-DVERIFY_WHEELS','-mno-unaligned-access'],objects=objects)[-1]).strip()
    if args.rust:
        if not re.fullmatch(r'stationary hits=[1-9]\d* moving hits=[1-9]\d*\nfixture errors=0 kernel errors=0',check):
            raise ValueError(check)
    elif check!='fixture errors=0 kernel errors=0':
        raise ValueError(check)
    print(check,flush=True)
    if args.verify_only:
        return
    results = {scene:{} for scene in SCENES}
    baseline, setup = {}, {}
    for mode, bits in MODES.items():
        info,llvm,elf,cmd = build(OUT,source,flags+[f'-DWHEEL_FIXED={bits}'], objects=objects if bits&16 else [])
        info['elf_sha256'] = hashlib.sha256(elf.read_bytes()).hexdigest()
        setup[mode] = info
        listing = launch([llvm/'llvm-nm','-nS',elf])
        symbols = {name:(int(addr,16),int(size,16)) for addr,size,name in
                   re.findall(r'^(\w+) (\w+) [Tt] (\w+)$',listing,re.M)
                   if name not in ('bench','_start') and int(size,16)}
        rows = measure(cmd,symbols,mode)
        if measure(cmd,symbols,mode)!=rows:
            raise ValueError('Repeated traces differ: '+mode)
        for scene, row in rows.items():
            state = (row.pop('state'),row['edges'])
            if baseline.setdefault(scene,state)!=state:
                raise ValueError(f'State or backedges differ: {scene}/{mode}')
            results[scene][mode] = row
    print('ARM instructions:', *MODES)
    for scene, data in results.items():
        print(scene, *(row['instructions'] for row in data.values()))
    totals = {}
    for mode in MODES:
        counts = sum((d[mode]['exclusive'] for d in results.values()),Counter())
        totals[mode] = dict(instructions=sum(counts.values()),exclusive=counts,
                            sweep=sweep_total(counts))
        print(mode, totals[mode]['instructions'], 'sweep',totals[mode]['sweep'])
    print(totals['lifted']['exclusive'].most_common())
    (OUT/'report.json').write_text(json.dumps(dict(setup=setup,repeats=2,verification=check,scenes=results,
                                  totals=totals,metric='Dynamic ARM instructions'),indent=2)+'\n')


if __name__=='__main__':
    main()
