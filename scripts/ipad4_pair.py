"""Measure the lifted 005691C0 and 00566C40 on synthetic vehicle boxes."""
from collections import Counter
import argparse
import json
import os
from math import cos, sin, radians
from random import Random
import re
import struct
import subprocess
import tempfile

from ipad4_collision import BASE, ROOT, prepare_headers, build, executed_blocks
from ipad4_tire import libm
from ipad4_rust import physics_object

OUT = BASE/'pair'
UNITS = {0: ['401960','401990','40CFD0','40CFE0'], 17: ['52AC00'],
         21: ['566260','566840','566C40'], 22: ['5691C0']}
# X,Y,Z offset, yaw, roll, split mask, pair contact limit.
CASES = {
    'apart': (3,0,0,0,0,0,8),
    'front': (0,0,3.8,180,0,0,8),
    'side': (1.7,0,0,0,0,0,8),
    'cross': (2.6,0,0,90,0,0,8),
    'oblique': (1.3,0,2.4,35,0,0,8),
    'tilt': (1.7,0.6,2.5,35,25,0,8),
    'corner': (1.3,0.6,3.15,35,25,0,8),
    'near_miss': (2.5,0.35,3.6,35,25,0,8),
    'rotated': (0,1.05,0,35,0,0,8),
    'reduce': (0,1.05,0,35,0,0,4),
    'reduce_two': (0,1.05,0,35,0,0,2),
    'reduce_one': (0,1.05,0,35,0,0,1),
    'split_a': (1.7,0,0,0,0,1,8),
    'split_b': (1.7,0,0,0,0,2,8),
    'split_both': (1.7,0,0,0,0,3,8),
}


def fixture(x,y,z,yaw,roll,mask,limit,spin=0,tilt=0):
    a,b = map(radians,(yaw,roll))
    c,s,u,v = cos(a),sin(a),cos(b),sin(b)
    def car(matrix,split):
        # Apply the same rigid transformation to both vehicles. It preserves
        # the reference SAT result but exercises all rows of both rotations.
        if spin or tilt:
            t,w = map(radians,(spin,tilt))
            for k in range(0,16,4):
                i,j,l = matrix[k:k+3]
                j,l = j*cos(w)-l*sin(w), j*sin(w)+l*cos(w)
                matrix[k:k+3] = i*cos(t)+l*sin(t),j,l*cos(t)-i*sin(t)
        boxes = '{{0,0,0,.95,.65,2.1},{0,0,-1.05,.95,.65,1.05},{0,0,1.05,.95,.65,1.05}}'
        return '{{'+','.join(map(str,matrix))+'},'+str(split)+','+boxes+'}'
    first = car([1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1],mask&1)
    second = car([c*u,v,-s*u,0,-c*v,u,s*v,0,s,0,c,0,x,y,z,1],mask>>1)
    return '{{'+first+','+second+'},'+str(limit)+'}'


def lift_units(groups):
    units = []
    for index,names in groups.items():
        src = (ROOT/f'work/gen/recomp_{index:04d}.c').read_text()
        for name in names:
            start = src.index(f'void sub_00{name}(void) {{')
            code = src[start:src.index('\n}',start)+2]
            precision = 'float' if index==21 or name in ('5692B0','56A850') else 'double'
            units.append(code.replace('RECOMP_REGS_LOCALS',precision+' window[32], *_st=window+16;'))
    code = '\n'.join('static '+u.split('{')[0]+';' for u in units)+'\n'
    code += '\n'.join('static __attribute__((noinline)) '+u for u in units)
    return code


def prepare(cases,rust=False,verify=False,native_clip=False,native_reduce=False,native_pair=False):
    OUT.mkdir(exist_ok=True,parents=True)
    prepare_headers(OUT)
    code = lift_units(UNITS)
    if rust:
        start = code.index('static __attribute__((noinline)) void sub_005691C0')
        pair = code[start:].replace('RECOMP_CALL(sub_00566C40);','RECOMP_CALL(rust_box_pair);')
        if pair.count('RECOMP_CALL(rust_box_pair);')!=5:
            raise ValueError('Unexpected pair dispatcher')
        if verify:
            pair = pair.replace('void sub_005691C0(', 'void rust_dispatch_pair(')
            if code.count('RECOMP_CALL(sub_00566260);') != 1:
                raise ValueError('Unexpected face clip call')
            code = 'static void check_clip(void);\n'+code.replace('RECOMP_CALL(sub_00566260);','check_clip();')
            if code.count('RECOMP_CALL(sub_00566840);') != 1:
                raise ValueError('Unexpected face reduction call')
            code = 'static void check_selection(void);\n'+code.replace('RECOMP_CALL(sub_00566840);','check_selection();')
        if native_pair:
            pair = ''
        code = (code if verify else code[:start]) + '\n#include "ipad4_pair_rust.inc"\n' + pair
    (OUT/'lift.inc').write_text(code)
    pe = (ROOT/'work/ios/ipad4/player/FlatOut2.app/gamedata/FlatOut2.exe').read_bytes()
    constants = {int(k,16) for k in re.findall(r'(?:ADDR|MEM32)\(0x(6[0-9A-F]{5})\)',code)}
    (OUT/'constants.inc').write_text(''.join(f'MEM32({k})={struct.unpack_from("<I",pe,k-0x400000)[0]}u;\n'
                                            for k in sorted(constants)))
    (OUT/'pairs.inc').write_text('static const Pair pairs[] = {\n'+
                                 ',\n'.join(fixture(*case) for case in cases.values())+'\n};\n')
    flags=['-x','c','-std=gnu11','-fno-strict-aliasing','-I',ROOT.as_posix()+'/tests']
    objects=libm(OUT)
    if rust:
        objects.append(physics_object(OUT,'box_pair',target_dir=BASE/'rust-tree/tree/rust/target'))
    if verify:
        flags.append('-DVERIFY_PAIR')
    if native_clip:
        flags.append('-DNATIVE_BOX_CLIP')
    if native_pair:
        flags.append('-DNATIVE_PAIR')
    if native_reduce:
        flags.append('-DNATIVE_BOX_REDUCE')
    return build(OUT, ROOT/'tests/ipad4_pair.c',flags,objects=objects)


def overlap(case):
    """Independent 15-axis test. The two half boxes exactly tile the parent."""
    x,y,z,yaw,roll,_,_ = case[:7]
    a,b = map(radians,(yaw,roll))
    c,s,u,v = cos(a),sin(a),cos(b),sin(b)
    first = ((1,0,0),(0,1,0),(0,0,1))
    second = ((c*u,v,-s*u),(-c*v,u,s*v),(s,0,c))
    def dot(p,q):
        return sum(i*j for i,j in zip(p,q))
    def radius(box,axis):
        return sum(h*abs(dot(row,axis)) for h,row in zip((.95,.65,2.1),box))
    axes = list(first+second)
    for i,j,k in first:
        for l,m,n in second:
            axes.append((j*n-k*m,k*l-i*n,i*m-j*l))
    return all(abs(dot((x,y,z),axis)) <= radius(first,axis)+radius(second,axis) for axis in axes)


def validate(log,cases):
    for line in log.splitlines():
        if line.startswith('selection '):
            raise ValueError('Contact selection mismatch '+line)
    if 'case ' in log:
        raise ValueError('Pair comparison failed: '+next(l for l in log.splitlines() if l.startswith('case ')))
    lines = re.findall(r'ticks=(\d+) hits=(\d+) hash=(\d+) errors=(\d+)',log)
    if len(lines)!=len(cases):
        raise ValueError(log[-300:])
    results = {}
    for (name,case),line in zip(cases.items(),lines):
        ticks,hits,digest,errors = map(int,line)
        limit = case[6]
        if case[5] in (1,2):
            limit = 2*min(4,limit)
        if errors or bool(hits)!=overlap(case) or hits>limit:
            raise ValueError((name,case,line,overlap(case)))
        results[name] = dict(ticks=ticks,hits=hits,digest=digest)
    return results


def measure(llvm,elf,cmd,rust=False):
    listing = subprocess.check_output([llvm/'llvm-nm','-nS',elf],text=True)
    symbols = {name:(int(pc,16),int(n,16)) for pc,n,name in
               re.findall(r'^(\w+) (\w+) [Tt] (\w+)$',listing,re.M)
               if name not in ('bench','print','_start') and int(n,16)}
    entry = 'rust_dispatch_pair' if 'rust_dispatch_pair' in symbols else 'sub_005691C0'
    spans = ','.join(f'0x{pc:x}+0x{n:x}' for pc,n in symbols.values())
    pattern = re.compile(r'^Trace .*?\[\w+/(\w+)/[^\]]+\] (\w+)')
    runs = []
    active = None
    with tempfile.TemporaryDirectory(dir=OUT) as tmp:
        trace = tmp+'/exec'
        args = cmd+['-accel','tcg,one-insn-per-tb=on','-d','exec,nochain','-dfilter',spans,'-D',trace]
        log = subprocess.check_output(args,stderr=subprocess.STDOUT,text=True,timeout=60)
        rows = validate(log,CASES)
        with open(trace) as stream:
            for line in executed_blocks(stream):
                match = pattern.match(line)
                if not match:
                    raise ValueError(line[:150])
                pc,name = int(match[1],16),match[2]
                if name==entry and pc==symbols[name][0]:
                    if active is not None:
                        raise ValueError('Nested pair')
                    active = Counter()
                    calls = Counter()
                    runs.append((active,calls))
                if name=='end_pair':
                    active = None
                if active is not None:
                    active[name] += 1
                    if pc==symbols[name][0]:
                        calls[name] += 1
    if len(runs)!=len(rows) or active is not None:
        raise ValueError('Incomplete trace')
    for (name,row),(counts,calls) in zip(rows.items(),runs):
        total = sum(counts.values())
        kernel='collide_oriented_boxes' if rust else 'sub_00566C40'
        expected=2 if CASES[name][5] in (1,2) else 1
        if abs(total-16*row.pop('ticks'))>24 or calls[kernel]!=expected or (rust and calls['sub_00566C40']):
            raise ValueError((name,total,calls))
        row.update(total=total,exclusive=counts,calls=calls)
    return rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rust',action='store_true',help='Compare all contact bytes and measure both paths')
    parser.add_argument('--ios-link',action='store_true',help='Link only the ARMv7 box kernel for iOS 10')
    args=parser.parse_args()
    if args.ios_link:
        out=BASE.parent/'rust-pair-ios'
        obj=physics_object(out,'box_pair',True,target_dir=BASE.parent/'rust-tree-ios/tree/rust/target')
        lib=out/'box_pair.dylib'
        subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],'-arch','armv7',
                        '-miphoneos-version-min=10.0','-dynamiclib',obj,'-o',lib,
                        '-Wl,-exported_symbol,_process_vehicle_contacts',
                        '-Wl,-exported_symbol,_collide_vehicle_pair',
                        '-Wl,-exported_symbol,_collide_oriented_boxes','-Wl,-exported_symbol,_clip_box_face',
                        '-Wl,-exported_symbol,_select_face_contacts'],check=True)
        subprocess.run(['file',lib],check=True)
        subprocess.run(['nm','-g',lib],check=True)
        return
    rng = Random(0x5691c0)
    cases = {i:(rng.uniform(-3,3),rng.uniform(-2,2),rng.uniform(-5,5),
                rng.uniform(-180,180),rng.uniform(-60,60),i%4,1<<((i//4)%4)) for i in range(1024)}
    for i in range(128):
        cases[1024+i] = (rng.uniform(-1.85,1.85),rng.uniform(-1.25,1.25),
                         rng.uniform(-4.15,4.15),0,0,0,8)
    if args.rust:
        cases.update(CASES)
        rng = Random(266)
        for i in range(4096):
            cases[f'rotated_{i}'] = (rng.uniform(-3,3),rng.uniform(-2,2),rng.uniform(-5,5),
                rng.uniform(-180,180),rng.uniform(-60,60),i%4,1<<((i//4)%4),
                rng.uniform(-180,180),rng.uniform(-80,80))
    cmd = prepare(cases,rust=args.rust,verify=args.rust,native_clip=args.rust,
                  native_reduce=args.rust,native_pair=args.rust)[-1]
    log = subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=60)
    result = validate(log,cases)
    if args.rust:
        clips,vertices=map(int,re.search(r'clips=(\d+) vertices=(\d+)',log).groups())
        if not clips or not vertices:
            raise ValueError('No clip coverage')
        selections,indices=map(int,re.search(r'selections=(\d+) indices=(\d+)',log).groups())
        if not selections or not indices:
            raise ValueError('No reduction coverage')
        print('clips',clips,'vertices',vertices,'selections',selections,'indices',indices)
    touching = sum(bool(v['hits']) for v in result.values())
    print('SAT',len(result),'overlaps',touching)
    info,llvm,elf,cmd = prepare(CASES)
    rows = measure(llvm,elf,cmd)
    if rows!=measure(llvm,elf,cmd):
        raise ValueError('Unstable traces or changed contacts')
    if args.rust:
        variants = {'baseline':rows}
        for key in ('guest_clip','guest_reduce','guest_dispatch','rust'):
            _,llvm,elf,cmd=prepare(CASES,True,native_clip=key!='guest_clip',native_reduce=key in ('guest_dispatch','rust'),native_pair=key=='rust')
            native=measure(llvm,elf,cmd,True)
            if native!=measure(llvm,elf,cmd,True):
                raise ValueError('Unstable Rust traces')
            for name,row in rows.items():
                if any(row[k]!=native[name][k] for k in ('hits','digest')):
                    raise ValueError('Contact mismatch '+name)
                calls=native[name]['calls']
                if (calls['sub_00566260' if key!='guest_clip' else 'clip_box_face'] or
                    calls['clip_box_face' if key!='guest_clip' else 'sub_00566260']!=row['calls']['sub_00566260']):
                    raise ValueError('Unexpected clip path '+name)
                if (calls['collide_vehicle_pair'] != int(key=='rust') or
                    calls['sub_005691C0'] != int(key!='rust')):
                    raise ValueError('Unexpected dispatcher '+name)
                reduced=key in ('guest_dispatch','rust')
                if (calls['sub_00566840' if reduced else 'select_face_contacts'] or
                    calls['select_face_contacts' if reduced else 'sub_00566840']!=row['calls']['sub_00566840']):
                    raise ValueError('Unexpected reduction path '+name)
            variants[key]=native
        print('case',*variants)
        for name in CASES:
            print(name,*(v[name]['total'] for v in variants.values()))
        print('total',*(sum(r['total'] for r in v.values()) for v in variants.values()))
        print('00566C40 with calls',*(sum(r['total']-sum(r['exclusive'].get(f,0) for f in ('sub_005691C0','rust_dispatch_pair','collide_vehicle_pair'))
              for r in v.values()) for v in variants.values()))
        (OUT/'rust.json').write_text(json.dumps(dict(setup=info,cases=CASES,**variants,
            trials=len(result),overlaps=touching,clips=clips,vertices=vertices,selections=selections,indices=indices,selection_boundary_cases=408,clip_boundary_cases=101,repeats=2),indent=2))
        return
    print('case contacts boxes total wrapper box_self clip_self reduction_self atan2')
    for name,row in rows.items():
        counts = row['exclusive']
        print(name,row['hits'],row['calls']['sub_00566C40'],row['total'],
              *(counts['sub_00'+k] for k in ('5691C0','566C40','566260','566840')), counts['atan2'])
    (OUT/'report.json').write_text(json.dumps(dict(setup=info,cases=CASES,rows=rows,
        trials=len(result),overlaps=touching,repeats=2),indent=2))


if __name__=='__main__':
    main()
