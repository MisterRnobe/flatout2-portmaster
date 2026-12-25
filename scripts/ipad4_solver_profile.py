"""Profile executed ARM instructions and effective addresses in the --fleet solver."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

FLEET = Path(__file__).resolve().parents[1] / "work/ios/ipad4/qemu/fleet"
LLVM = Path(os.environ.get('LLVM_BIN', '/opt/homebrew/opt/llvm/bin'))


def records(stream):
    # QEMU logs cancelled blocks before retrying them with the new icount budget.
    pending = None
    for line in stream:
        if line.startswith('Trace '):
            if pending:
                yield pending
            pc = int(line.split('/')[1], 16)
            regs = [int(x[4:], 16) for _ in range(4) for x in next(stream).split()]
            psr = int(next(stream)[4:12], 16)
            if len(regs) != 16 or regs[15] != pc:
                raise ValueError('Unexpected CPU dump')
            pending = pc, regs, psr
        elif line.startswith('Stopped execution of TB chain before '):
            if not pending or pending[0] != int(line.split('[')[1].split(']')[0], 16):
                raise ValueError('Unmatched retry')
            pending = None
    if pending:
        yield pending


def operand(name, regs):
    if name.startswith('#'):
        return int(name[1:], 0)
    if name in ('sp','lr','pc'):
        return regs[{'sp':13,'lr':14,'pc':15}[name]] + (8 if name == 'pc' else 0)
    return regs[int(name[1:])]


def classify(op, args, regs, psr, ram):
    if op in ('push','pop','vpush','vpop'):
        return 'stack'
    if op == 'strne' and psr & (1 << 30):
        return 'predicate_skip'
    if op.startswith(('ldr','str','vldr','vstr','vld1','vst1','vstm','vldm','ldm','stm')):
        if '[' in args:
            addr = args.rsplit('[',1)[1].split(']')[0].split(':')[0]
            terms = addr.split(', ')
            if len(terms) == 3 and terms[2].startswith('lsl #'):
                ptr = (operand(terms[0], regs) + (operand(terms[1], regs) << int(terms[2][5:]))) & 0xffffffff
            elif len(terms) <= 2:
                ptr = sum(operand(t, regs) for t in terms) & 0xffffffff
            else:
                raise ValueError(args)
        else:
            ptr = operand(args.split(',')[0].rstrip('!'), regs)
        if 0x43f00000 <= ptr < 0x44000000:
            return 'stack'
        if ram <= ptr < ram + 0x900000:
            area = 'scratch' if ptr >= ram + 0x7f0000 else 'objects'
            return area + ('_store' if op.startswith(('str','vst','stm')) else '_load')
        if 0x40000000 <= ptr < ram:
            return 'literal'
        raise ValueError((op,args,hex(ptr)))
    if op.startswith(('vadd','vsub','vmul','vnmul','vdiv','vsqrt','vneg','vabs','vcmp','vcge','vcvt','vmla','vmls')):
        return 'math'
    if op.startswith(('add','sub')):
        # Only count materialized pointers, not guest offsets or unrelated integers.
        fields = args.split(', ')
        a, b = (operand(f,regs) for f in fields[1:3])
        if len(fields) > 3:
            if not fields[3].startswith(('lsl #','lsr #')):
                raise ValueError(args)
            shift = int(fields[3][5:])
            b = b << shift if fields[3].startswith("lsl") else b >> shift
        ptr = (a+b if op.startswith('add') else a-b) & 0xffffffff
        if ram <= ptr < ram + 0x900000:
            return 'guest_pointer'
    if op.startswith(('mov','vmov','vdup','vorr','vmrs','mvn')):
        return 'moves'
    return 'control_integer'


def profile(elf, report):
    listing = subprocess.check_output([LLVM/'llvm-nm','-nS',elf],text=True)
    symbols = {name:(int(pc,16),int(n,16)) for pc,n,name in
               re.findall(r'^(\w+) (\w+) [Ttb] (\w+)$',listing,re.M)}
    ram, size = symbols['ram']
    if size != 0x900000:
        raise ValueError('Wrong harness')
    selected = {k:v for k,v in symbols.items() if k == 'step_rigid_bodies' or
                ('fo2_solver' in k and 'solve_contact_lcp' not in k)}
    spans = ','.join(f'0x{pc:x}+0x{n:x}' for pc,n in selected.values())
    text = subprocess.check_output([LLVM/'llvm-objdump','-d','--no-show-raw-insn',elf],text=True)
    insns = {int(pc,16):(op,args.strip()) for pc,op,args in
             re.findall(r'^([0-9a-f]+):[ \t]+([a-z][.\w]*)[ \t]*(.*)$',text,re.M)}
    scenes = json.loads(report.read_text())['scenes']
    expected = [sum(scene[m]['step_exclusive'].get(k,0) for k in selected)
                for scene in scenes.values() for m in ('world_wheels','single','batch')]
    passes = []
    with tempfile.TemporaryDirectory(dir=FLEET) as tmp:
        trace = Path(tmp)/'regs'
        cmd = ['qemu-system-arm','-machine','virt','-cpu','cortex-a15','-m','64M','-nodefaults',
               '-display','none','-nic','none','-serial','none','-semihosting-config','enable=on,target=native',
               '-kernel',elf,'-icount','shift=0,align=off,sleep=off','-accel','tcg,one-insn-per-tb=on',
               '-d','exec,cpu,nochain','-dfilter',spans,'-D',trace]
        log = subprocess.check_output(cmd,text=True,stderr=subprocess.STDOUT,timeout=120)
        if not log.strip().endswith('errors=0'):
            raise ValueError(log[-200:])
        with trace.open() as stream:
            for pc, regs, psr in records(stream):
                if pc == selected['step_rigid_bodies'][0]:
                    passes.append(Counter())
                passes[-1][classify(*insns[pc],regs,psr,ram)] += 1
    if [sum(p.values()) for p in passes] != expected:
        raise ValueError('Trace disagrees with fleet report')
    totals = sum(passes[2::3],Counter())
    return dict(symbols=list(selected),total=sum(totals.values()),counts=totals,
                scenes=dict(zip(scenes,passes[2::3])))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--elf',type=Path,default=FLEET/'bench.elf')
    parser.add_argument('--report',type=Path,default=FLEET/'report.json')
    args = parser.parse_args()
    result = profile(args.elf,args.report)
    args.elf.with_suffix('.profile.json').write_text(json.dumps(result,indent=2))
    print(result['total'],dict(result['counts']))
