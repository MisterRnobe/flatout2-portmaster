"""Measure the complete 0056C850 update on isolated bodies over packed terrain."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

from ipad4_qemu import executed_blocks
from ipad4_solver import prepare_lift, BASE, ROOT, physics_object, build
from ipad4_tree import KERNELS
from ipad4_tire import libm

VEHICLE_KERNELS = (*KERNELS,'solver','wheel','sweep','suspension','tire')


def ios_link():
    out=BASE.parent/'rust-world-ios'
    cache=BASE.parent/'rust-tree-ios/tree/rust/target'
    objects=[physics_object(out/k,k,True,target_dir=cache) for k in (*VEHICLE_KERNELS,'box_pair')]
    exports=['process_vehicle_pairs','collide_vehicle_pair','query_terrain_contacts','step_rigid_bodies','update_tire_forces','update_wheel_suspension']
    lib=out/'world.dylib'
    subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],'-arch','armv7',
                    '-miphoneos-version-min=10.0','-dynamiclib',
                    *['-Wl,-exported_symbol,_'+sym for sym in exports],*objects,'-o',lib],check=True)
    subprocess.run(['file',lib],check=True)
    subprocess.run(['nm','-g',lib],check=True)


def setup(out,vehicle,fleet=False,motion="both"):
    prepare_lift(out,True,vehicle,fleet)
    h=(ROOT/'work/ios/include/recomp_types.h').read_text()
    with (out/'carry.inc').open('w') as f:
        for name in ('recomp_carry','recomp_flags_sbb'):
            start=h.index('static inline uint32_t '+name+'(')
            f.write(h[start:h.index('\n}',start)+2]+'\n')
    kernels=VEHICLE_KERNELS if vehicle else (*KERNELS,'solver')
    if fleet: kernels=(*kernels,"box_pair")
    objects=[physics_object(out/k,k,target_dir=BASE/'rust-tree/tree/rust/target',motion=motion) for k in kernels]
    return objects+libm(out) if vehicle else objects


def measure(llvm,elf,cmd,vehicle,out,scenes,modes):
    listing=subprocess.check_output([llvm/'llvm-nm','-nS',elf],text=True)
    symbols={name:(int(pc,16),int(n,16)) for pc,n,name in
             re.findall(r'^(\w+) (\w+) [Tt] (\w+)$',listing,re.M)
             if name not in ('bench','_start','setup','print') and int(n,16)}
    spans=','.join(f'0x{pc:x}+0x{n:x}' for pc,n in symbols.values())
    pattern=re.compile(r'^Trace .*?\[\w+/(\w+)/[^\]]+\] (\w+)')
    entry='vehicle_step' if vehicle else 'sub_0056C850'
    runs=[]
    phases=[]
    phase=None
    fleet=modes[-1]=='batch'
    steps=[]
    step=None
    active=None
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        trace=Path(tmp)/'exec'
        args=cmd+['-accel','tcg,one-insn-per-tb=on','-d','exec,nochain','-dfilter',spans,'-D',trace]
        log=subprocess.check_output(args,stderr=subprocess.STDOUT,text=True,timeout=120)
        with trace.open() as stream:
            for line in executed_blocks(stream):
                match=pattern.match(line)
                if not match:
                    raise ValueError('Unresolved symbol: '+line[:160])
                pc,name=int(match[1],16),match[2]
                if fleet:
                    if name=='sub_0056C850' and pc==symbols[name][0]:
                        if step is not None:
                            raise ValueError('Nested simulation')
                        step=Counter()
                        steps.append(step)
                    if name==entry:
                        step=None
                    if step is not None:
                        step[name]+=1
                # This lifted routine is noinline and called once by the world.
                # Follow its dynamic extent to attribute shared helpers (including
                # fo2RustDispatch) to the correct caller without changing the ELF.
                if name=='sub_005692B0' and pc==symbols[name][0]:
                    if active is None or phase is not None or len(phases)!=len(runs)-1:
                        raise ValueError('Unexpected collision entry')
                    phase=dict(branches=Counter(),exclusive=Counter(),calls=Counter(),terrain=Counter())
                    phases.append(phase)
                if phase is not None:
                    if name=='sub_0056C850':
                        phase=None
                    elif name in (entry,'end_sample'):
                        raise ValueError('Missing return from collision phase')
                    else:
                        if name=='sub_005692B0':
                            branch='self'
                        elif branch=='self':
                            branch=name
                            phase['calls'][branch]+=1
                        phase['branches'][branch]+=1
                        phase['exclusive'][name]+=1
                        if branch=='query_terrain_contacts':
                            phase['terrain'][name]+=1
                if name==entry and pc==symbols[entry][0]:
                    active=Counter()
                    runs.append(active)
                if name=='end_sample':
                    active=None
                if active is not None:
                    active[name]+=1
    times=re.findall(r't=(\d+) hits=(\d+)',log)
    if not log.strip().endswith('errors=0') or len(times)!=len(scenes)*4 or len(times)!=len(runs):
        raise ValueError(log[-450:])
    if phase is not None or len(phases)!=len(runs):
        raise ValueError('Incomplete collision trace')
    player = modes[-1]=='player'
    counters=re.findall(r'regions=(\d+) bytes=(\d+)',log)
    if player and len(counters)!=len(runs):
        raise ValueError('Missing dispatch counters')
    pair_counts=re.findall(r'pairs=(\d+) body_hits=(\d+)',log)
    if fleet and (len(steps)!=len(runs) or len(pair_counts)!=len(runs) or step is not None):
        raise ValueError('Incomplete simulation trace')
    rows={}
    for i,(counts,(ticks,hits)) in enumerate(zip(runs,times)):
        scene=scenes[i//4]
        mode=modes[i%4]
        total=sum(counts.values())
        if abs(total-16*int(ticks))>24:
            raise ValueError(f'{scene}/{mode}: count={total}, clock={16*int(ticks)}')
        world = mode!='current' if player or fleet else bool(i&1)
        solver = world if vehicle else bool(i&2)
        if bool(counts['query_terrain_contacts'])!=world or bool(counts['step_rigid_bodies'])!=solver:
            raise ValueError(f'Unexpected path in {scene}/{mode}')
        if vehicle:
            for sym in ('update_tire_forces','update_wheel_suspension','query_wheel_triangles','sweep_wheel_sphere'):
                # An empty triangle list skips all four sweeps in both implementations.
                expected=(world if player or fleet else bool(i&2)) and (sym!='sweep_wheel_sphere' or scene!='air')
                if bool(counts[sym])!=expected:
                    raise ValueError(f'Unexpected {sym} in {scene}/{mode}')
        if i%4==3 and any(counts[s] for s in ('sub_00573780','sub_00574A50','sub_00570040')):
            raise ValueError(f'Unexpected fallback in {scene}')
        rows.setdefault(scene,{})[mode]=dict(total=total,hits=int(hits),exclusive=counts)
        collision=phases[i]
        collision['total']=sum(collision['branches'].values())
        if collision['branches']['self']!=counts['sub_005692B0']:
            raise ValueError('Unattributed collision instructions')
        rows[scene][mode]['collision']=collision
        if fleet:
            pairs,body_hits=map(int,pair_counts[i])
            step=steps[i]
            if (bool(step['collide_vehicle_pair'])!=(mode in ('single','batch')) or
                bool(step['process_vehicle_pairs'])!=(mode=='batch') or
                bool(step['sub_005691C0'])!=(mode in ('current','world_wheels')) or
                not step['sub_0056D830'] or not step['sub_0056A850'] or
                not step['step_rigid_bodies' if world else 'sub_00573780'] or
                not step['query_terrain_contacts' if world else 'sub_00570040']):
                raise ValueError((scene,mode,step.most_common(12)))
            rows[scene][mode].update(step=sum(step.values()),step_exclusive=step,pairs=pairs,body_hits=body_hits)
        if player:
            regions,copied=map(int,counters[i])
            if bool(copied)!=bool(mode=='player') or bool(regions)!=bool(copied):
                raise ValueError('Unexpected snapshot coverage')
            rows[scene][mode].update(regions=regions,copied=copied)
    return rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--motion',choices=('scalar','inertia','integration','both'),default='both',
                        help='NEON stages for --fleet, independent of the contact matrix')
    parser.add_argument('--fleet',action='store_true',help='Include collisions between two to four chassis')
    parser.add_argument('--vehicle',action='store_true',help='Include tire forces and suspension')
    parser.add_argument('--ios-link',action='store_true',help='Link all Rust components for iOS armv7')
    parser.add_argument('--player-check',action='store_true',help='Test the Forest dispatch on ARM')
    parser.add_argument('--player-cost',action='store_true',help='Measure the player bridge vs direct Rust')
    parser.add_argument('--detailed-terrain',action='store_true',help='Set body flag 0x01000000 for SAT depth in --fleet')
    args=parser.parse_args()
    if args.detailed_terrain and (not args.fleet or args.ios_link):
        parser.error('--detailed-terrain requires --fleet without --ios-link')
    if args.motion!='both' and (not args.fleet or args.ios_link):
        parser.error('--motion comparisons require --fleet and no --ios-link')
    if args.player_check and args.player_cost:
        parser.error('Choose one player experiment')
    if args.ios_link:
        ios_link()
        return
    if args.fleet and (args.player_check or args.player_cost): parser.error("Fleet uses direct Rust")
    vehicle=args.fleet or args.vehicle or args.player_check or args.player_cost
    out=BASE/('fleet' if args.fleet else 'player-bridge' if args.player_cost else 'player-check' if args.player_check else 'vehicle' if vehicle else 'world')
    if vehicle:
        scenes=['air','sparse','rolling','edge','braking','reverse','incline','slide']
        modes=['current','world','wheels','both']
    else:
        scenes=['pair','miss','dense','linked','filtered','side','two_misses','four']
        modes=['current','terrain','solver','both']
    if args.fleet:
        modes=['current','world_wheels','single','batch']
    if args.motion!='both':
        out=BASE/('fleet-'+args.motion)
    if args.detailed_terrain: out=out.with_name(out.name+'-detailed')
    objects=setup(out,vehicle,args.fleet,args.motion)
    flags=['-x','c','-std=gnu11','-fno-strict-aliasing']
    if args.fleet: flags.append("-DFLEET")
    if args.detailed_terrain: flags.append("-DDETAILED_TERRAIN")
    if vehicle: flags.append("-DVEHICLE")
    if args.player_check or args.player_cost: flags.append('-DPLAYER_CHECK')
    if args.player_cost:
        flags.append('-DPLAYER_COST')
        modes=['current','direct_simd','direct','player']
    source=ROOT/'tests/ipad4_world.c'
    cmd=build(out,source,flags+['-DCHECK_WORLD'],objects=objects)[-1]
    result=subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=60).strip()
    print(result,flush=True)
    if result!='errors=0':
        raise ValueError(result)
    if args.player_check: return
    info,llvm,elf,cmd=build(out,source,flags,objects=objects)
    rows=measure(llvm,elf,cmd,vehicle,out,scenes,modes)
    if rows!=measure(llvm,elf,cmd,vehicle,out,scenes,modes):
        raise ValueError('Unstable instruction trace')
    for k,row in rows.items():
        print(k,row['current']['hits'],*[v['total'] for v in row.values()])
    totals={m:sum(r[m]['total'] for r in rows.values()) for m in modes}
    print('total',totals)
    if args.fleet:
        print('0056C850',{m:sum(r[m]['step'] for r in rows.values()) for m in modes})
    for mode in modes:
        branches=Counter()
        for row in rows.values():
            branches.update(row[mode]['collision']['branches'])
        print('005692B0',mode,sum(branches.values()),dict(branches))
    if args.fleet:
        terrain=Counter()
        for row in rows.values():
            terrain.update(row['batch']['collision']['terrain'])
        print('00570040 batch',sum(terrain.values()),dict(terrain.most_common()))
    if args.player_cost:
        print('regions, bytes, copy instructions, range instructions:',
              *[sum(row['player'][key] for row in rows.values()) for key in ('regions','copied')],
              *[sum(row['player']['exclusive'][name] for row in rows.values())
                for name in ('snapshotCopy','fo2RustRegion')])
    (out/'report.json').write_text(json.dumps(dict(setup=info,trials=1024,verification=result,
        repeats=2,scenes=rows,totals=totals),indent=2))

if __name__=='__main__':
    main()
