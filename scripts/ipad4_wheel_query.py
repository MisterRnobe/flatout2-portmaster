"""Differential test and dynamic ARM counts for the complete 005630D0 query."""
import argparse
import json
import os
import subprocess
from ipad4_collision import BASE, ROOT, prepare, build, measure
from ipad4_rust import physics_object

MODES = ['lifted','native','direct','rust']
ENTRY = '    RECOMP_ENTER(0x005630D0u);'
CALL = """
    if (terrainNative==3) {
        int n=query_wheel_triangles(ram,sizeof(ram),MEM32(esp+4),MEM32(esp+8),
            MEM32(esp+12),MEM32(esp+16),MEM32(esp+20),MEM32(esp+24),MEM32(esp+28),
            queryControl,wheelScratch,&g_backedges);
        if(n<0) { ++errors; n=0; }
        eax=n;
        esp+=32;
        RECOMP_RETURN();
    }
"""


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ios-link',action='store_true')
    ios=parser.parse_args().ios_link
    out=BASE.parent/'rust-wheel-ios' if ios else BASE/'wheel-query'
    cache=(BASE.parent/'rust-tree-ios' if ios else BASE/'rust-tree')/'tree/rust/target'
    objects=[physics_object(out/name,name,ios,target_dir=cache) for name in ('tree','leaf','contact','readers','bounds','wheel')]
    if ios:
        lib=out/'wheel.dylib'
        subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],'-arch','armv7',
                        '-miphoneos-version-min=10.0','-dynamiclib','-Wl,-exported_symbol,_query_wheel_triangles',
                        *objects,'-o',lib],check=True)
        subprocess.run(['file',lib],check=True)
        subprocess.run(['nm','-g',lib],check=True)
        return
    prepare(out,True,all_readers=True)
    unit=out/'lift.inc'
    code=unit.read_text()
    if code.count(ENTRY)!=1:
        raise ValueError('Unexpected wheel query entry')
    unit.write_text(code.replace(ENTRY,ENTRY+CALL))
    source=ROOT/'tests/ipad4_collision.c'
    flags=['-x','c','-std=gnu11','-fno-strict-aliasing','-DTERRAIN','-DFO2_RUST_WHEEL','-DQUERY_ROUNDING']
    _,_,_,verify=build(out,source,flags+['-DVERIFY_WHEEL'],objects=objects)
    log=subprocess.check_output(verify,stderr=subprocess.STDOUT,text=True,timeout=90).strip()
    print(log,flush=True)
    if not log.startswith('queries=8192 ') or not log.endswith('errors=0'):
        raise ValueError('Wheel differential test failed')
    setup,_,_,cmd=build(out,source,flags,objects=objects)
    results=measure(cmd,out,True,MODES)
    if results!=measure(cmd,out,True,MODES):
        raise ValueError('Repeated traces differ')
    for scene,row in results.items():
        print(scene,*(row[k]['instructions'] for k in MODES),flush=True)
        rust=row['rust']
        if rust['edges']!=row['lifted']['edges'] or not rust['exclusive']['query_wheel_triangles']:
            raise ValueError(f'Unexpected Rust query path or edge count in {scene}')
    totals={k:sum(r[k]['instructions'] for r in results.values()) for k in MODES}
    print(totals,flush=True)
    (out/'report.json').write_text(json.dumps(dict(verify=log,tools=setup['tools'],totals=totals,results=results),indent=2))


if __name__=='__main__':
    main()
