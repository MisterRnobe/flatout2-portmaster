"""Differential ARM trace of 005692B0 for active vehicle pairs."""
from collections import Counter
import json
import re
import struct
import subprocess
import tempfile
from pathlib import Path
from ipad4_pair import (BASE, ROOT, UNITS, build, executed_blocks, libm, lift_units,
                        physics_object, prepare_headers)

OUT=BASE/'pairs'
MODES=('original','rust_pair','rust_batch')
TIMED=[(8,0,1,0),(24,0,2,0),(64,0,3,0),(100,0,4,0),(24,1,5,0)]

def prepare(batches,verify=False):
    OUT.mkdir(exist_ok=True,parents=True)
    prepare_headers(OUT)
    groups={**UNITS,21:UNITS[21]+['565220'],22:['5691C0','5692B0','56A850']}
    code=lift_units(groups)
    excluded=set(re.findall(r'RECOMP_CALL\(sub_(\w+)\)',code))-set(re.findall(r'void sub_(\w+)\(',code))
    pre=''.join('static void sub_'+k+'(void){__builtin_trap();}\n' for k in sorted(excluded))
    h=(ROOT/'work/ios/include/recomp_types.h').read_text()
    for name in ('recomp_carry','recomp_flags_sbb'):
        start=h.index('static inline uint32_t '+name+'(')
        pre+=h[start:h.index('\n}',start)+2]+'\n'
    pre+="""
#define SET_LO16(a,b) ((a)=((a)&0xffff0000u)|(uint16_t)(b))
#define LO16(a) ((uint16_t)(a))
#undef RECOMP_ICALL_LW
#define RECOMP_ICALL_LW(i,target) do { if ((target)!=0x565220) __builtin_trap(); RECOMP_CALL(sub_00565220); } while(0)
static unsigned mode;
#define NATIVE_PAIR
#define NATIVE_BOX_CLIP
#define NATIVE_BOX_REDUCE
#include "ipad4_pair_rust.inc"
"""
    assert code.count('RECOMP_CALL(sub_005691C0);')==1
    code=code.replace('RECOMP_CALL(sub_005691C0);',
        'if(mode) RECOMP_CALL(rust_dispatch_pair); else RECOMP_CALL(sub_005691C0);')
    (OUT/'lift.inc').write_text(pre+code)
    pe=(ROOT/'work/ios/ipad4/player/FlatOut2.app/gamedata/FlatOut2.exe').read_bytes()
    constants={int(k,16) for k in re.findall(r'(?:ADDR|MEM32)\(0x(6[0-9A-F]{5})\)',code)}
    (OUT/'constants.inc').write_text(''.join(f'MEM32({k})={struct.unpack_from("<I",pe,k-0x400000)[0]}u;\n' for k in sorted(constants)))
    (OUT/'batches.inc').write_text('static const unsigned batches[][4]={'+','.join('{%d,%d,%d,%d}'%v for v in batches)+'};')
    obj=physics_object(OUT,'box_pair',target_dir=BASE/'rust-tree/tree/rust/target')
    flags=['-x','c','-std=gnu11','-fno-strict-aliasing','-I',ROOT.as_posix()+'/tests']
    if verify:
        flags.append('-DCHECK_BATCH')
    return build(OUT,ROOT/'tests/ipad4_pairs.c',flags,objects=[obj,*libm(OUT)])

def run(cmd,batches):
    log=subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=120)
    rows=[tuple(map(int,line.split())) for line in log.splitlines() if re.fullmatch(r'\d+ \d+ \d+ \d+',line)]
    if len(rows)!=3*len(batches) or any(row[-1] for row in rows):
        raise ValueError((batches[(len(rows)-1)//3],log[-240:]))
    return rows

def measure(llvm,elf,cmd):
    listing=subprocess.check_output([llvm/'llvm-nm','-nS',elf],text=True)
    symbols={name:(int(pc,16),int(n,16)) for pc,n,name in
             re.findall(r'^(\w+) (\w+) [Tt] (\w+)$',listing,re.M)
             if name not in ('bench','_start','setup','print') and int(n,16)}
    spans=','.join(f'0x{pc:x}+0x{n:x}' for pc,n in symbols.values())
    pattern=re.compile(r'^Trace .*?\[\w+/(\w+)/[^\]]+\] (\w+)')
    traces=[]
    active=None
    with tempfile.TemporaryDirectory(dir=OUT) as tmp:
        path=Path(tmp)/'exec'
        rows=run(cmd+['-accel','tcg,one-insn-per-tb=on','-d','exec,nochain','-dfilter',spans,'-D',path],TIMED)
        with path.open() as stream:
            for line in executed_blocks(stream):
                m=pattern.match(line)
                if not m:
                    raise ValueError(line[:120])
                pc,name=int(m[1],16),m[2]
                if name=='run_batch' and pc==symbols[name][0]:
                    if active is not None:
                        raise ValueError('Nested batch')
                    active,calls=Counter(),Counter()
                    traces.append((active,calls))
                if name=='end_batch':
                    active=None
                if active is not None:
                    active[name]+=1
                    if pc==symbols[name][0]:
                        calls[name]+=1
    if len(traces)!=len(rows) or active is not None:
        raise ValueError('Missing batch')
    result=[]
    for i,((counts,calls),(ticks,hits,edges,_)) in enumerate(zip(traces,rows)):
        case=TIMED[i//3]
        mode=i%3
        total=sum(counts.values())
        if (abs(total-16*ticks)>32 or calls['sub_005692B0']!=(mode!=2) or
            calls['process_vehicle_contacts']!=(mode==2) or calls['sub_0056A850']!=hits or
            calls['sub_005691C0']!=(case[0] if not mode else 0) or
            calls['collide_vehicle_pair']!=(case[0] if mode else 0)):
            raise ValueError((case,mode,total,16*ticks,calls))
        result.append(dict(case=case,mode=MODES[mode],total=total,hits=hits,edges=edges,exclusive=counts,calls=calls))
    return result

def main():
    checks=[(n,r,s,0) for n in (0,1,2,8,16,17,32,33,48,49,96,97,120)
            for r in (0,1) for s in range(1,9)]
    checks.extend((16,0,1,n) for n in (1,1019,1023,1024))
    rows=run(prepare(checks,verify=True)[-1],checks)
    summary=dict(declines=5,batches=len(checks),pairs=sum(c[0] for c in checks),contacts=sum(r[1] for r in rows[::3]))
    print('tested',summary,flush=True)
    target=prepare(TIMED)[1:]
    result=measure(*target)
    if result!=measure(*target):
        raise ValueError('Unstable traces')
    for i,case in enumerate(TIMED):
        print(case,result[3*i]['hits'],*[r['total'] for r in result[3*i:3*i+3]])
    print('SUM',*[sum(r['total'] for r in result[i::3]) for i in range(3)])
    (OUT/'results.json').write_text(json.dumps(dict(validation=summary,repeats=2,results=result),indent=2))

if __name__=='__main__':
    main()
