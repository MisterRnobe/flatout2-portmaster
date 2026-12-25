"""Measure 0x00571080 inside the 0x00570040 ARMv7 replay."""
from collections import Counter
import re
import subprocess

from ipad4_collision import BASE, ROOT, prepare, build, measure
from ipad4_rust import physics_object


def combined_call(code, condition):
    start = code.index('        int n=fo2ClipTriangle(&polygon,tri,')
    end = code.index('        if (fo2ClipMode == 3) contactMiddle',start)
    return code[:start]+f"""        if ({condition}) {{
        contactStatus=fo2_triangle_box_contact(&contact,tri,(void*)ADDR(MEM32(ebp+0x18)),
            (void*)ADDR(MEM32(ebp+0x1C)),halfSize,(void*)ADDR(MEM32(ebp+0x14)),
            MEM32(ebp+0x10),MEM32(ebp+0xC),MEM32(ebp+0x24)!=0);
        }} else {{
"""+code[start:end]+"        }\n"+code[end:]


def annotate(llvm, elf, modes, pcs):
    """Attach dynamic instruction counts to each ARM address in this ELF."""
    listing = subprocess.check_output(
        [llvm/'llvm-objdump', '-dC', '--no-show-raw-insn', elf], text=True)
    remaining = set().union(*pcs)
    path = elf.with_suffix('.counts.txt')
    with path.open('w') as stream:
        print(*(f'{mode:>12}' for mode in modes), ' ARM', file=stream)
        for line in listing.splitlines():
            match = re.match(r'^\s*([0-9a-f]+):', line)
            if match:
                address = int(match[1], 16)
                remaining.discard(address)
                print(*(f'{counts[address]:12}' for counts in pcs), line, file=stream)
            elif line.endswith('>:'):
                print('\n'+line, file=stream)
    if remaining:
        raise ValueError(f'No disassembly for {len(remaining)} executed addresses')
    print('Annotated assembly:', path)


def main():
    out = BASE/'rust-contact'
    obj = physics_object(out, 'contact')
    prepare(out, False)
    unit = out/'lift.inc'
    code = unit.read_text()
    code = combined_call(code, 'contactMode==3')
    for name, variant, threshold in [('fo2ClipTriangle','fo2_clip_triangle_to_box',1),
                                     ('fo2FinishContact','fo2_compute_triangle_contact',2)]:
        start = code.index(name+'(', code.index('int contactStatus = -1;'))
        end = code.index(';',start)
        call = code[start:end]
        code = (code[:start]+f'(contactMode>={threshold} ? '+call.replace(name,variant)
                +' : '+call+')'+code[end:])
    code = code.replace('        if (fo2ClipMode == 3) contactMiddle',
                        '        if (contactStatus<0) ++errors;\n        if (fo2ClipMode == 3) contactMiddle')
    unit.write_text(code)
    flags = ['-x','c','-std=gnu11','-fno-strict-aliasing','-DFO2_RUST_CONTACT']
    _, llvm, elf, cmd = build(out,ROOT/'tests/ipad4_collision.c',flags,objects=[obj])
    modes = ['lifted','current','rust_clip','rust_contact','fused']
    pcs = [Counter() for _ in modes]
    rows = measure(cmd,out,False,modes,pcs=pcs)
    if rows!=measure(cmd,out,False,modes):
        raise ValueError('Unstable traces')
    print('ARM instructions:', *modes)
    for name,row in rows.items():
        for key in modes[2:]:
            if row[key]['edges']!=row['current']['edges']:
                raise ValueError('Changed loop count')
        print(name, *(row[k]['instructions'] for k in modes))
    if not rows['dense']['fused']['exclusive']['fo2_triangle_box_contact']:
        raise ValueError('Missing fused contact trace')
    for symbol in ('fo2_clip_triangle_to_box','fo2_compute_triangle_contact'):
        if not rows['dense']['rust_contact']['exclusive'][symbol]:
            raise ValueError('No trace for '+symbol)
    totals = [sum(r[k]['instructions'] for r in rows.values()) for k in modes]
    if totals != [sum(counts.values()) for counts in pcs]:
        raise ValueError('Instruction count mismatch')
    print('total', *totals)
    print('Rust minus C: clip', totals[2]-totals[1], 'finish', totals[3]-totals[2])
    annotate(llvm, elf, modes, pcs)


if __name__=='__main__':
    main()
