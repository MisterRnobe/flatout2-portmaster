"""Cross-check 562BB0 and profile its impact inside the full 570040 tree."""
import argparse
import subprocess
import re
from ipad4_collision import BASE, ROOT, prepare, build, measure

OUT = BASE/'leaf'
MODES = ['lifted','all','scalar','neon']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rust', action='store_true')
    rust = parser.parse_args().rust
    out = BASE/'rust-leaf' if rust else OUT
    modes = MODES + ['rust','simd'] if rust else MODES
    objects = []
    if rust:
        from ipad4_rust import leaf_object
        objects.append(leaf_object(out))
    prepare(out, False)
    unit = out/'lift.inc'
    code = unit.read_text()
    marker = '    RECOMP_CALL(sub_00562BB0); /* 0x0057057F: call 0x562bb0 */'
    if code.count(marker) != 1:
        raise ValueError('Unexpected tree leaf call site')
    unit.write_text(code.replace(marker, '''    if (leafMode) {
        const int32_t *l=(int32_t*)ADDR(esi),*h=(int32_t*)ADDR(edx);
        const float *s=(float*)ADDR(eax),*a=(float*)ADDR(MEM32(esp)),*b=(float*)ADDR(MEM32(esp+4));
#ifdef FO2_RUST_LEAF
        if (leafMode==3) eax=fo2_leaf_rust(l,h,s,a,b);
        else if (leafMode==4) eax=fo2_leaf_rust_simd(l,h,s,a,b);
        else
#endif
        eax=leafMode==1 ? fo2LeafScalar(l,h,s,a,b) : fo2LeafNeon(l,h,s,a,b);
    } else { RECOMP_CALL(sub_00562BB0); }'''))
    source = ROOT/'tests/ipad4_collision.c'
    flags = ['-x','c','-std=gnu11','-fno-strict-aliasing','-DLEAF_TEST']
    if rust:
        flags.append('-DFO2_RUST_LEAF')
    cmd = build(out, source, flags+['-DVERIFY_LEAF'], objects=objects)[-1]
    result = subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=30).strip()
    print(result, flush=True)
    prefix = 'rust=0 simd=0 ' if rust else ''
    if not re.fullmatch(prefix+r'hits=[1-9]\d{0,4} scalar=0 neon=0 errors=0',result):
        raise ValueError('Leaf parity failed')
    if rust:
        print('Separate C ABI functions')
        compare(out, source, flags+['-DFO2_LEAF_OUTLINE'], objects, modes, True)
    print('Normal C inlining')
    compare(out, source, flags, objects, modes, False)


def compare(out, source, flags, objects, modes, outline):
    cmd = build(out, source, flags, objects=objects)[-1]
    rows = measure(cmd,out,False,modes)
    if rows!=measure(cmd,out,False,modes):
        raise ValueError('Unstable traces')
    print('ARM instructions:', *modes)
    for name,row in rows.items():
        for key in modes[2:]:
            if row[key]['edges']!=row['all']['edges'] or row[key]['exclusive']['sub_00562BB0']:
                raise ValueError('Changed loop count or unexpected lifted leaf')
        print(name, *(row[k]['instructions'] for k in modes))
    print('total', *(sum(r[k]['instructions'] for r in rows.values()) for k in modes))
    if outline:
        names = ('sub_00562BB0','leafScalarC','leafNeonC','fo2_leaf_rust','fo2_leaf_rust_simd')
        totals = []
        for key, symbol in zip(modes[1:],names):
            count = sum(r[key]['exclusive'][symbol] for r in rows.values())
            if not count:
                raise ValueError(f'No trace for {symbol}')
            totals.append(count)
        print('Leaf bodies only:', *modes[1:])
        print('total', *totals)


if __name__=='__main__':
    main()
