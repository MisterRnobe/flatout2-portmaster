"""Model complete, executed ARM paths rather than straight-lining both branch arms."""
from collections import Counter
import json
import re
import subprocess

BOX = ('visibleBoxScalar', 'visibleBox4')
SKIN = ('skinDriverScalar', 'skinDriverNeon')
BATCH = 771


def paths(trace, disassembly, names=BOX+SKIN):
    entries = {name: int(pc, 16) for pc, name in
               re.findall(r'^([0-9a-f]+) <(\w+)>:', disassembly, re.M)}
    code = {}
    for pc, line in re.findall(r'^([0-9a-f]+):[ \t]+([^\n]+)', disassembly, re.M):
        line = line.split('@')[0].strip()
        # Branch destinations are already resolved by the execution trace.
        code[int(pc, 16)] = re.sub(r'^(b\w*)\s+0x[0-9a-f]+ <.*>$', r'\1 #0', line)
    blocks = {}
    result = {key: [] for key in names}
    for block in trace.split('----------------\n'):
        if block.startswith('IN: '):
            pcs = [int(x, 16) for x in re.findall(r'^0x([0-9a-f]+):', block, re.M)]
            if pcs:
                blocks[pcs[0]] = pcs
        for pc, name in re.findall(r'^Trace \d+: \S+ \[\w+/(\w+)/[^\]]+\] (\w+)', block, re.M):
            if name not in result:
                continue
            start = int(pc, 16)
            if start == entries[name]:
                result[name].append([])
            result[name][-1].extend(code[x] for x in blocks[start])
    for name, calls in result.items():
        if len(calls) != BATCH*(4 if name in BOX else 1):
            raise ValueError(f'Unexpected call count for {name}: {len(calls)}')
        if any(not re.match(r'^(bx\s+lr|pop.*pc\})$', path[-1]) for path in calls):
            raise ValueError(f'Truncated path for {name}')
    return result


def estimate(mca, path):
    result = subprocess.run([mca, '-mtriple=armv7-apple-ios10', '-mcpu=swift',
                             '-iterations=1', '-json'], input='\n'.join(path)+'\n',
                            capture_output=True, text=True, timeout=20)
    if result.returncode or result.stderr:
        raise RuntimeError(result.stderr[:1000])
    region, = json.loads(result.stdout)['CodeRegions']
    summary = region['SummaryView']
    info = region['InstructionInfoView']['InstructionList']
    if summary['Instructions'] != len(path) or len(info) != len(path):
        raise ValueError('MCA skipped instructions')
    return dict(instructions=len(path), cycles=summary['TotalCycles'],
                uops=summary['TotaluOps'], loads=sum(i['mayLoad'] for i in info),
                stores=sum(i['mayStore'] for i in info),
                branches=sum(bool(re.match(r'^(?:b\w{0,2}\s+#|bx\s|pop.*pc\})', x)) for x in path))


def model(llvm, elf, trace, batches, variants=None):
    asm = subprocess.check_output([llvm/'llvm-objdump', '-d', '--no-show-raw-insn', elf], text=True)
    calls = paths(trace.read_text(), asm, tuple(variants.values()) if variants else BOX+SKIN)
    cache = {}
    for i, batch in enumerate(batches):
        for variant, name in (variants.items() if variants else zip(('scalar', 'neon'), BOX if i<4 else SKIN)):
            start = (i%4)*BATCH
            counts = Counter(tuple(path) for path in calls[name][start:start+BATCH])
            totals = Counter()
            for path, freq in counts.items():
                if path not in cache:
                    cache[path] = estimate(llvm/'llvm-mca', path)
                for k, v in cache[path].items():
                    totals[k] += v*freq
            # Timed loops additionally contain the caller, loop and counter reads.
            overhead = batch[variant]['qemu']-totals['instructions']
            if not 0 <= overhead <= 32*BATCH:
                raise ValueError(f'QEMU path vs timer mismatch for {name}: {overhead}')
            batch[variant].update(totals, paths=len(counts))
        if variants:
            continue
        batch['ratios'] = {key: batch['scalar'][key]/batch['neon'][key]
                           for key in ('qemu','cycles','uops')}
