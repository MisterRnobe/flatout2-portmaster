"""0044E0F0 tire forces: differential checks and ARM instruction traces."""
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

OUT=BASE/'tire'
SCENES=['air','light','rolling','braking','corner','reverse','slow','free','locked','bank','fallback','slide']


def libm(out=OUT):
    # Build only the local SDL math units, without any hosted OS dependencies.
    src=ROOT/'work/ios/SDL/src/libm'
    folder=out/'math'
    folder.mkdir(exist_ok=True)
    (folder/'math_libm.h').write_text((src/'math_libm.h').read_text().replace('#include "../SDL_internal.h"','#include <stdint.h>'))
    (folder/'math_private.h').write_text((src/'math_private.h').read_text())
    (folder/'SDL_endian.h').write_text('#define SDL_FLOATWORDORDER 1234\n#define SDL_BIG_ENDIAN 4321\n')
    (folder/'SDL_assert.h').write_text('''#define SDL_assert(x) ((void)0)
#define SDL_arraysize(a) (sizeof(a)/sizeof((a)[0]))
#define SDL_memset __builtin_memset
''')
    units='s_atan e_atan2 s_cos k_cos k_sin e_rem_pio2 k_rem_pio2 s_scalbn s_floor s_fabs s_copysign'.split()
    clang=Path(os.environ.get('LLVM_BIN','/opt/homebrew/opt/llvm/bin'))/'clang'
    for k in units:
        (folder/(k+'.c')).write_bytes((src/(k+'.c')).read_bytes())
    subprocess.run([clang,'--target=armv7-none-eabi','-mcpu=swift','-marm','-mfpu=neon-vfpv4',
                    '-mfloat-abi=hard','-O3','-ffp-contract=off','-ffreestanding','-fno-strict-aliasing',
                    '-DSDL_uclibc_atan2=atan2','-DSDL_uclibc_cos=cos','-c',*[k+'.c' for k in units]],
                    cwd=folder,check=True)
    return [folder/(k+'.o') for k in units]


def setup():
    OUT.mkdir(exist_ok=True,parents=True)
    prepare_headers(OUT)
    text=(ROOT/'work/gen/recomp_0003.c').read_text()
    i=text.index('void sub_0044E0F0(void) {')
    code=text[i:text.index('\n}',i)+2]
    (OUT/'lift.inc').write_text('__attribute__((noinline)) '+code)
    pe=(ROOT/'work/ios/ipad4/player/FlatOut2.app/gamedata/FlatOut2.exe').read_bytes()
    constants=sorted({int(x,16) for x in re.findall(r'(?:ADDR|MEM32)\(0x(6[0-9A-F]{5})\)',code)}-{0x6d5fac,0x6d5fb0})
    if len(constants)!=27:
        raise ValueError("Unexpected tire constant table")
    (OUT/'constants.inc').write_text(''.join(f'MEM32({k})={struct.unpack_from("<I",pe,k-0x400000)[0]}u;\n' for k in constants))
    obj=physics_object(OUT,'tire',target_dir=BASE/'rust-tree/tree/rust/target')
    return [obj,*libm()]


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
                if name in ('rust_entry','sub_0044E0F0') and pc==syms[name][0]:
                    runs.append(Counter())
                runs[-1][name]+=1
    times=list(map(int,re.findall(r't=(\d+)',log)))
    if not log.strip().endswith('errors=0') or len(times)!=len(SCENES)*2 or len(times)!=len(runs):
        raise ValueError(log[:400])
    rows={}
    for i,(counts,ticks) in enumerate(zip(runs,times)):
        scene=SCENES[i//2]
        mode='rust' if i%2 else 'lifted'
        total=sum(counts.values())
        if abs(total-16*ticks)>24 or bool(counts['update_tire_forces'])!=bool(i%2):
            raise ValueError(f'{scene}/{mode}: count={total}, clock={16*ticks}')
        body=sum(n for k,n in counts.items() if k in ('sub_0044E0F0','rust_entry','update_tire_forces') or 'fo2_tire' in k)
        rows.setdefault(scene,{})[mode]=dict(total=total,body=body,math=total-body,exclusive=counts)
    for scene,pair in rows.items():
        if pair['lifted']['math']!=pair['rust']['math']:
            raise ValueError(f'Math workload differs: {scene}')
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
    totals={mode:{k:sum(r[mode][k] for r in rows.values()) for k in ('total','body','math')}
            for mode in ('lifted','rust')}
    for name,pair in rows.items():
        print(name,pair['lifted']['total'],pair['rust']['total'],pair['rust']['math'])
    print(totals)
    (OUT/'report.json').write_text(json.dumps(dict(setup=info,verification=result,trials=65536,
        math='SDL uClibc',repeats=2,scenes=rows,totals=totals),indent=2))


def host_test(source):
    obj=OUT/'host.o'
    subprocess.run(['rustc','+nightly','--edition=2021','--crate-type=lib','--emit=obj','-Cpanic=abort','-O',
                    ROOT/'runtime/guest/rust/tire.rs','-o',obj],check=True)
    exe=OUT/'host'
    subprocess.run(['clang','-O3','-ffp-contract=off','-fno-strict-aliasing','-DHOST','-DVERIFY',
                    '-iquote',OUT,source,obj,'-lm','-o',exe],check=True)
    log=subprocess.check_output([exe],text=True,timeout=30).strip()
    print('Host',log,flush=True)
    if log!='trials=65536 active=54612 errors=0':
        raise ValueError('Host differential test failed')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ios-link',action='store_true')
    parser.add_argument('--verify-only',action='store_true')
    args=parser.parse_args()
    if args.ios_link:
        out=BASE.parent/'rust-tire-ios'
        obj=physics_object(out,'tire',True,target_dir=BASE.parent/'rust-tree-ios/tree/rust/target')
        lib=out/'tire.dylib'
        subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],'-arch','armv7',
                        '-miphoneos-version-min=10.0','-dynamiclib','-Wl,-exported_symbol,_update_tire_forces',
                        obj,'-o',lib],check=True)
        for cmd in (['file',lib],['nm','-g',lib]):
            subprocess.run(cmd,check=True)
        return
    objects=setup()
    flags=['-x','c','-std=gnu11','-fno-strict-aliasing']
    source=ROOT/'tests/ipad4_tire.c'
    host_test(source)
    cmd=build(OUT,source,flags+['-DVERIFY'],objects=objects)[-1]
    result=subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=120).strip()
    print(result,flush=True)
    if result!='trials=65536 active=54612 errors=0':
        raise ValueError('Tire differential test failed')
    if not args.verify_only:
        benchmark(source,flags,objects,result)


if __name__=='__main__':
    main()
