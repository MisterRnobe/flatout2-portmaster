"""ARMv7 differential benchmark for 00573780, including contact constraints."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from ipad4_collision import BASE, ROOT, prepare_headers, build, executed_blocks
from ipad4_rust import physics_object

OUT=BASE/'solver'
SCENES='free fleet disabled ground pair grip friction mixed'.split()


def prepare_lift(out, world=False, vehicle=False, fleet=False):
    out.mkdir(exist_ok=True,parents=True)
    prepare_headers(out)
    # Resolve the original direct call graph, plus the two contact vtable entries.
    files={}
    for index in ((0,) if fleet else ())+((1,3) if vehicle else ())+(17,21,22,24,31,32):
        text=(ROOT/f'work/gen/recomp_{index:04d}.c').read_text()
        if world and index==22:
            from ipad4_clip import adapt
            text=adapt(text)
        files.update((addr,text) for addr in re.findall(r'void sub_(\w+)\(void\) {',text))
    units={}
    pending=['00573780','0056F2B0','0056F2D0']
    if world:
        pending.extend(['0056C850','0056CE10','00565220','0056D1C0','0056D330'])
        # Unexpected paths stop the run, including allocation and user callbacks.
        allowed=set('56C850 565F10 564A20 5692B0 56EA50 56A850 565220 52AA70 56EC90 56EE30 570040 562BB0 56D3D0 56D6D0 56F7D0 571080 570910 56D1C0 56D330 56CE10'.split())
    if fleet:
        allowed.update('56D830 52A850 5691C0 566C40 566260 566840 52AC00 401960 401990 40CFD0 40CFE0'.split())
        pending.extend(['0040CFD0','0040CFE0'])
    if vehicle:
        pending.extend(['0044E0F0','0042BCC0'])
    excluded=set()
    while pending:
        addr=pending.pop()
        if addr in units:
            continue
        text=files[addr]
        i=text.index('void sub_'+addr+'(void) {')
        unit=text[i:text.index('\n}',i)+2]
        precision='float' if '00562000'<=addr<'00575000' else 'double'
        units[addr]=unit.replace('RECOMP_REGS_LOCALS',precision+' window[32], *_st=window+16;')
        for callee in re.findall(r'RECOMP_CALL\(sub_(\w+)\)',unit):
            if world and addr[2:] in allowed and callee[2:] not in allowed and callee not in ('006042B0','00573780'):
                excluded.add(callee)
            else:
                pending.append(callee)
    if vehicle:
        from ipad4_wheel_lift import terrain_call, wheel_calls
        for k in ('0042BCC0','005639E0'):
            units[k]=wheel_calls(units[k],k[2:])
        units['005630D0']=terrain_call(units['005630D0'])
    code='\n'.join('static '+u.split('{')[0]+';' for u in units.values())+'\n'
    code+='\n'.join('static __attribute__((noinline)) '+u for u in units.values())
    code=code.replace('RECOMP_CALL(sub_00574A50);','RECOMP_CALL(sub_00574A50); LCP_DONE();')
    if world:
        code=''.join(f'static void sub_{va}(void){{unexpected(0x{va});}}\n' for va in sorted(excluded-units.keys()))+code
        code=code.replace('RECOMP_CALL(sub_0056D6D0); /* 0x0056EADC:', 'RECOMP_CALL(run_bounds); /* 0x0056EADC:')
        code=code.replace('RECOMP_CALL(sub_00570040);','RECOMP_CALL(run_query);')
        code=code.replace('RECOMP_CALL(sub_00573780);','RECOMP_CALL(run_island);')
    if fleet:
        marker='    PUSH32(esp, edi); /* 0x005692E9: push edi */'
        if code.count(marker)!=1 or code.count('RECOMP_CALL(sub_005691C0);')!=1:
            raise ValueError('Unexpected 005692B0 layout')
        code=code.replace(marker,marker+'\n    if (fleet_pairs()) goto L_00569D75;')
        code=code.replace('RECOMP_CALL(sub_005691C0);',
            'if (fleet_single()) { PUSH32(esp,0); rust_dispatch_pair(); } else RECOMP_CALL(sub_005691C0);')
    (out/'lift.inc').write_text(code)
    pe=(ROOT/'work/ios/ipad4/player/FlatOut2.app/gamedata/FlatOut2.exe').read_bytes()
    constants={int(x,16) for x in re.findall(r'(?:ADDR|MEM32)\(0x(6[0-9A-F]{5})\)',code)}
    constants.difference_update([0x6d5fac,0x6d5fb0,0x8da758])
    constants.update([0x67bc0c,0x67bc10])
    # Switch tables in the LCP and guest memmove.
    constants.update(range(0x575404,0x575420,4))
    constants.update(range(0x5ffca0,0x5fff48,4))
    assert struct.unpack_from('<II',pe,0x27bc0c)==(0x56f2b0,0x56f2d0)
    if world:
        constants.update([0x67bc14,0x69bd34,0x69bd3c])
    (out/'constants.inc').write_text(''.join(f'MEM32({k})={struct.unpack_from("<I",pe,k-0x400000)[0]}u;\n' for k in sorted(constants)))


def setup():
    prepare_lift(OUT)
    return [physics_object(OUT,'solver',target_dir=BASE/'rust-tree/tree/rust/target')]


def measure(cmd,syms):
    spans=','.join(f'0x{pc:x}+0x{n:x}' for pc,n in syms.values())
    pattern=re.compile(r'^Trace .*?\[\w+/(\w+)/[^\]]+\] (\w+)')
    runs=[]
    with tempfile.TemporaryDirectory(dir=OUT) as tmp:
        trace=Path(tmp)/'exec'
        args=cmd+['-accel','tcg,one-insn-per-tb=on','-d','exec,nochain','-dfilter',spans,'-D',trace]
        log=subprocess.check_output(args,stderr=subprocess.STDOUT,text=True,timeout=60)
        with trace.open() as stream:
            for line in executed_blocks(stream):
                match=pattern.match(line)
                if not match:
                    raise ValueError('Unresolved symbol: '+line[:160])
                pc,name=int(match[1],16),match[2]
                if name in ('rust_entry','sub_00573780') and pc==syms[name][0]:
                    runs.append(Counter())
                runs[-1][name]+=1
    times=list(map(int,re.findall(r't=(\d+)',log)))
    if not log.strip().endswith('errors=0') or len(times)!=len(SCENES)*3 or len(times)!=len(runs):
        raise ValueError(log[:400])
    rows={}
    for i,(counts,ticks) in enumerate(zip(runs,times)):
        scene=SCENES[i//3]
        mode=('lifted','hybrid','rust')[i%3]
        total=sum(counts.values())
        if abs(total-16*ticks)>24 or bool(counts['step_rigid_bodies'])!=bool(i%3):
            raise ValueError(f'{scene}/{mode}: count={total}, clock={16*ticks}')
        rows.setdefault(scene,{})[mode]=dict(total=total,exclusive=counts)
    for scene, pair in rows.items():
        ref=pair['lifted']['exclusive']
        test=pair['hybrid']['exclusive']
        if test['sub_00572FB0'] or test['sub_00574A50']!=ref['sub_00574A50']:
            raise ValueError(f'Unexpected fallback or LCP workload in {scene}')
        native=pair['rust']['exclusive']
        if native['sub_00572FB0'] or native['sub_00574A50']:
            raise ValueError(f'Native trace unexpectedly used lifted contacts in {scene}')
        if bool(test['sub_00574A50'])!=(scene not in ('free','fleet','disabled')):
            raise ValueError(f'Unexpected contact path in {scene}')
    return rows


def benchmark(source,flags,objects,result):
    info,llvm,elf,cmd=build(OUT,source,flags,objects=objects)
    listing=subprocess.check_output([llvm/'llvm-nm','-nS',elf],text=True)
    symbols={name:(int(pc,16),int(n,16)) for pc,n,name in
             re.findall(r'^(\w+) (\w+) [Tt] (\w+)$',listing,re.M)
             if name not in ('bench','_start','setup','print') and int(n,16)}
    rows=measure(cmd,symbols)
    if rows!=measure(cmd,symbols):
        raise ValueError('Repeated traces differ')
    totals={mode:{k:sum(r[mode][k] for r in rows.values()) for k in ('total',)}
            for mode in ('lifted','hybrid','rust')}
    for name,pair in rows.items():
        print(name,pair['lifted']['total'],pair['hybrid']['total'],pair['rust']['total'])
    print(totals)
    (OUT/'report.json').write_text(json.dumps(dict(setup=info,verification=result,trials=65536,
        repeats=2,scenes=rows,totals=totals),indent=2))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ios-link',action='store_true')
    parser.add_argument('--verify-only',action='store_true')
    args=parser.parse_args()
    if args.ios_link:
        out=BASE.parent/'rust-solver-ios'
        obj=physics_object(out,'solver',True,target_dir=BASE.parent/'rust-tree-ios/tree/rust/target')
        lib=out/'solver.dylib'
        subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],'-arch','armv7',
                        '-miphoneos-version-min=10.0','-dynamiclib','-Wl,-exported_symbol,_step_rigid_bodies',
                        obj,'-o',lib],check=True)
        for cmd in (['file',lib],['nm','-g',lib]):
            subprocess.run(cmd,check=True)
        return
    objects=setup()
    flags=['-x','c','-std=gnu11','-fno-strict-aliasing']
    source=ROOT/'tests/ipad4_solver.c'
    cmd=build(OUT,source,flags+['-DVERIFY'],objects=objects)[-1]
    result=subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=120).strip()
    print(result,flush=True)
    # A fallback is correct for breakable joints and removal of the normal.
    # A blanket fallback would pass the bitwise checks but invalidate the port.
    if result!='native=59532 guest=6004 breakable=5959 errors=0':
        raise ValueError('Solver differential test failed')
    cmd=build(OUT,source,flags+['-DVERIFY_LIMITS'],objects=objects)[-1]
    limits=subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=60)
    if not limits.strip().endswith('errors=0') or limits.count('t=')!=18:
        raise ValueError(limits[-300:])
    print('31/32/33 bodies, native and breakable contacts: OK')
    cmd=build(OUT,source,flags+['-DVERIFY_MOTION'],objects=objects)[-1]
    motion=subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=60).strip()
    if motion!='steps=1000 errors=0':
        raise ValueError(motion[-300:])
    print(motion)
    if not args.verify_only:
        benchmark(source,flags,objects,result)


if __name__=='__main__':
    main()
