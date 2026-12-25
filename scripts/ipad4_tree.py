"""Compare the complete Rust 00570040 query with the original and partial ports."""
import argparse
import os
from collections import Counter
import subprocess
from ipad4_collision import BASE, ROOT, prepare, build, measure
from ipad4_contact import annotate, combined_call
from ipad4_rust import physics_object

KERNELS = ('tree','leaf','contact','readers','reduce','bounds','query')
MODES = ['lifted', 'current', 'neon', 'simd', 'walk', 'split', 'fused', 'contacts', 'expanded', 'reduced', 'bounds', 'bounds_simd', 'rust_query']

WALK = """
    if (treeMode==2 || treeMode==3 || treeMode==5 || treeMode==6 || treeMode>=7) {
        int n=collect_collision_leaves(ADDR(ebx),sizeof(ram)-ebx,
            ADDR(esp+0x1e4),ADDR(esp+0x194),ADDR(esp+0xdc),ADDR(esp+0x50),
            ADDR(esp+0x80),ADDR(esp+0x100),ADDR(esp+0x1a0),ADDR(esp+0x7e0),&g_backedges);
        if (n<0) { ++errors; n=0; }
        MEM32(esp+0x18)=n;
        goto L_00570643;
    }
"""

CONTACTS = """
    if (treeMode==3 || treeMode>=7) {
        int n=collect_triangle_contacts(ram,sizeof(ram),ADDR(edi),eax,ADDR(esi+12),
            ADDR(MEM32(ebp+0x18)),ADDR(esp+0x150),ADDR(esp+0x90),ADDR(esp+0x50),
            ADDR(MEM32(ebp+0x10)),MEM32(ebp+0x20)!=0,ADDR(MEM32(ebp+0x14)),&g_backedges);
        if (n<0) { ++errors; n=0; }
        ebx=n;
        MEM32(ebp+0x14)+=n*56;
        goto L_005708B9;
    }
"""

def instrument(code):
    entry = 'L_00570040:'
    if code.count(entry) != 1:
        raise ValueError('Unexpected 00570040 entry')
    code = code.replace(entry,entry+"""
    if (treeMode==11) {
        int n=query_terrain_contacts(ram,sizeof(ram),MEM32(esp+8),MEM32(esp+12),
            MEM32(esp+16),MEM32(esp+20),MEM32(esp+24),MEM32(esp+28)!=0,
            queryControl,&queryScratch,&g_backedges,0);
        if(n<0) { ++errors; n=0; }
        MEM32(esp+16)+=queryScratch.rawHits*56;
        eax=n;
        esp+=32;
        RECOMP_RETURN();
    }""")
    # Insert before the loop labels so the original backedges remain untouched.
    leaf = '    RECOMP_CALL(sub_00562BB0); /* 0x0057057F: call 0x562bb0 */'
    for marker in ('L_00570542:', 'L_005707D6:', leaf):
        if code.count(marker) != 1:
            raise ValueError('Unexpected 00570040 layout at '+marker)
    call = '    RECOMP_CALL(sub_0056D6D0); /* 0x0057007F: call 0x56d6d0 */'
    if code.count(call) != 1:
        raise ValueError('Unexpected 0056D6D0 call site')
    code = code.replace(call, """    if (treeMode>=9) {
        if(treeMode==9) transform_box_bounds((void*)ADDR(ecx),(void*)ADDR(ebx),
                                            (void*)ADDR(esi),(void*)ADDR(eax));
        else transform_box_bounds_simd((void*)ADDR(ecx),(void*)ADDR(ebx),
                                       (void*)ADDR(esi),(void*)ADDR(eax));
        esp+=12;
    } else { RECOMP_CALL(sub_0056D6D0); }
#ifdef VERIFY_TREE
    checkBounds();
#endif""")
    call = '    RECOMP_CALL(sub_0056D3D0); /* 0x00570789: call 0x56d3d0 */'
    if code.count(call) != 1:
        raise ValueError('Unexpected 0056D3D0 call site')
    code = code.replace(call, """    if (treeMode>=7) {
        unsigned data=MEM32(ecx+56);
        int n=expand_collision_leaves(ADDR(edx),MEM32(esp+8),ADDR(data),sizeof(ram)-data,
            MEM32(ecx+60),ADDR(eax),MEM32(esp+12),&g_backedges);
        if(n<0) { ++errors; n=0; }
        eax=n;
        esp+=16;
    } else { RECOMP_CALL(sub_0056D3D0); }
#ifdef VERIFY_TREE
    checkRecords();
#endif""")
    call = '    RECOMP_CALL(sub_0056F7D0); /* 0x005708D2: call 0x56f7d0 */'
    if code.count(call) != 1:
        raise ValueError('Unexpected 0056F7D0 call site')
    code = code.replace(call, """    if (treeMode>=8) {
        int n=reduce_contacts(ADDR(edi),ebx,edx,ADDR(eax),&g_backedges);
        if(n<0) { ++errors; n=0; }
        eax=n;
        esp+=12;
    } else { RECOMP_CALL(sub_0056F7D0); }
#ifdef VERIFY_TREE
    checkReduction();
#endif""")
    code = combined_call(code, "treeMode==6")
    # Same Rust contact kernels, still called via the existing 00571080 ABI.
    for name,rust in [('fo2ClipTriangle','fo2_clip_triangle_to_box'),
                      ('fo2FinishContact','fo2_compute_triangle_contact')]:
        start = code.index(name+'(', code.index('int contactStatus = -1;'))
        end = code.index(';',start)
        call = code[start:end]
        code = code[:start]+'(treeMode==5 ? '+call.replace(name,rust)+' : '+call+')'+code[end:]
    marker = '        if (fo2ClipMode == 3) contactMiddle'
    code = code.replace(marker, '        if (contactStatus<0) ++errors;\n'+marker)
    for label,check in [('L_00570643:', 'checkLeaves'), ('L_005708B9:', 'checkContacts')]:
        code = code.replace(label, label+f'\n#ifdef VERIFY_TREE\n    {check}();\n#endif')
    return (code.replace('L_00570542:', WALK+'L_00570542:')
            .replace('L_005707D6:', CONTACTS+'L_005707D6:')
            .replace(leaf, '''    if (treeMode==1) {
        eax=fo2_leaf_rust_simd((void*)ADDR(esi),(void*)ADDR(edx),(void*)ADDR(eax),
            (void*)ADDR(MEM32(esp)),(void*)ADDR(MEM32(esp+4)));
    } else if (treeMode==4) {
        eax=fo2LeafNeon((void*)ADDR(esi),(void*)ADDR(edx),(void*)ADDR(eax),
            (void*)ADDR(MEM32(esp)),(void*)ADDR(MEM32(esp+4)));
    } else { RECOMP_CALL(sub_00562BB0); }'''))


def link_ios():
    out = BASE.parent/'rust-tree-ios'
    objects = [physics_object(out/name,name,ios=True) for name in KERNELS]
    library = out/'query.dylib'
    subprocess.run(['xcrun','clang','-isysroot',os.environ['SDKROOT'],
                    '-arch','armv7','-miphoneos-version-min=10.0','-dynamiclib',
                    '-Wl,-exported_symbol,_query_terrain_contacts', *objects,
                    '-o',library],check=True)
    subprocess.run(['file',library],check=True)
    subprocess.run(['nm','-g',library],check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ios-link',action='store_true',help='Link only the iOS 10 audit library')
    parser.add_argument('--guest-rounding',action='store_true',
                        help='Use guest rounding even on the integral timing fixtures')
    options = parser.parse_args()
    if options.ios_link:
        return link_ios()
    out = BASE/'rust-tree'
    objects = [physics_object(out/name, name) for name in KERNELS]
    prepare(out,False,all_readers=True)
    unit = out/'lift.inc'
    unit.write_text(instrument(unit.read_text()))
    flags = ['-x','c','-std=gnu11','-fno-strict-aliasing','-DFO2_RUST_TREE','-DFO2_RUST_LEAF','-DLEAF_TEST']
    if options.guest_rounding:
        flags.append('-DQUERY_ROUNDING')
    source = ROOT/'tests/ipad4_collision.c'
    verify = build(out,source,flags+['-DVERIFY_TREE'],objects=objects)[-1]
    result = subprocess.check_output(verify,stderr=subprocess.STDOUT,text=True,timeout=60).strip()
    print(result,flush=True)
    if result.splitlines() != ['bounds_trials=100000 scalar=0 simd=0',
                               'reduction_trials=32768 errors=0',
                               'reader_trials=4096 records=426005 errors=0',
                               'queries=2048 leaves=4053 hits=1911 errors=0',
                               'transforms=4096 contacts=1388 early=316 errors=0',
                               'terrain_clip_trials=16384 errors=0',
                               'packed_contacts=16 errors=0']:
        raise ValueError('Tree differential test failed')
    _, llvm, elf, cmd = build(out,ROOT/'tests/ipad4_collision.c',flags,objects=objects)
    pcs = [Counter() for _ in MODES]
    rows = measure(cmd,out,False,MODES,pcs=pcs)
    repeat = measure(cmd,out,False,MODES)
    if rows != repeat:
        print([(s,m,rows[s][m]['instructions'],repeat[s][m]['instructions']) for s in rows for m in MODES if rows[s][m]!=repeat[s][m]])
        raise ValueError('Unstable traces')
    print('ARM instructions:', *MODES)
    for name,row in rows.items():
        if len({v['edges'] for v in list(row.values())[1:]}) != 1:
            raise ValueError('Changed loop count: '+name)
        print(name, *(row[k]['instructions'] for k in MODES))
    for mode,symbol in [('walk','collect_collision_leaves'),('contacts','collect_triangle_contacts'),('expanded','expand_collision_leaves'),('reduced','reduce_contacts')]:
        if not rows['dense'][mode]['exclusive'][symbol]:
            raise ValueError('Missing trace for '+symbol)
    for row in rows.values():
        trace = row['rust_query']['exclusive']
        if not trace['query_terrain_contacts'] or any(
                name.startswith('sub_') and name!='sub_00570040' for name in trace):
            raise ValueError('Native query entered the lift')
    totals = [sum(r[k]['instructions'] for r in rows.values()) for k in MODES]
    if totals != [sum(pc.values()) for pc in pcs]:
        raise ValueError('Address counts do not match trace totals')
    print('total', *totals)
    for mode,symbol in [('reduced','sub_0056D6D0'), ('bounds','transform_box_bounds'),
                        ('bounds_simd','transform_box_bounds_simd')]:
        counts = [r[mode]['exclusive'] for r in rows.values()]
        if any(not c[symbol] or (mode!='reduced' and c['sub_0056D6D0']) for c in counts):
            raise ValueError('Unexpected bounds path for '+mode)
        print(symbol, sum(c[symbol] for c in counts))
    active = [r for r in rows.values() if r['expanded']['exclusive']['sub_0056F7D0']]
    if any(r['reduced']['exclusive']['sub_0056F7D0'] or
           not r['reduced']['exclusive']['reduce_contacts'] for r in active):
        raise ValueError('Missing Rust reduction or unexpected fallback')
    print('Queries reaching reduction:',len(active),
          *(sum(r[k]['instructions'] for r in active) for k in ('expanded','reduced')))
    print('Reducer bodies including tangent basis:',
          sum(r['expanded']['exclusive'][f] for r in active for f in ('sub_0056F7D0','sub_005B1940')),
          sum(r['reduced']['exclusive']['reduce_contacts'] for r in active))
    annotate(llvm,elf,MODES,pcs)


if __name__=='__main__':
    main()
