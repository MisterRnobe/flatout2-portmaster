"""Measure the 0x570800 packed triangle decode against its private C lift."""
import argparse
from collections import Counter
from pathlib import Path
import json
import re
import subprocess

if __package__:
    from .ipad4_qemu import ROOT, OUT, build, model
else:
    from ipad4_qemu import ROOT, OUT, build, model

VARIANTS = dict(lifted='decodeLifted', scalar='decodeScalar', neon='decodeNeon')


def decode_loop(code):
    body = code.split('void sub_00570040(void) {',1)[1].split('\n}',1)[0]
    start = body.index('L_00570800:')
    end = body.index('L_00570847:', start)
    return body[start:end]


def parse(output):
    m = re.fullmatch(r'ticks_16000_nop=(\d+) lifted=(\d+) scalar=(\d+) neon=(\d+) mismatches=0\nPASS\n',output)
    if not m or not all(map(int,m.groups())):
        raise ValueError(output)
    return tuple(map(int,m.groups()))


def collisions(path):
    counts = Counter()
    for line in path.read_text().splitlines():
        _, _, weight, *stack = line.split('\t')
        if 'sub_005692B0' in stack:
            # One inclusive sample per function even if recursion repeats it.
            frames = stack[stack.index('sub_005692B0'):]
            for frame in set(frames):
                if re.fullmatch(r'sub_[0-9A-F]{8}', frame):
                    counts[frame] += int(weight)
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stacks', type=Path, nargs='+', help='Weighted TSV from ipad4_cpu_profile.py')
    args = parser.parse_args()
    out = OUT/'decode'
    out.mkdir(parents=True,exist_ok=True)
    loop = decode_loop((ROOT/'work/gen/recomp_0022.c').read_text())
    (out/'decode_loop.inc').write_text(loop)
    setup, llvm, elf, command = build(out, ROOT/'tests/ipad4_decode.cpp', ['-fno-strict-aliasing'])
    def run(args):
        return parse(subprocess.check_output(args, text=True, stderr=subprocess.STDOUT, timeout=15))
    samples = [run(command) for _ in range(3)]
    if len(set(samples)) != 1:
        raise ValueError(f'Unstable measurements: {samples}')
    calibration, *times = samples[0]
    batch = {key:dict(qemu=round(t*16000/calibration)) for key,t in zip(VARIANTS,times)}
    trace = out/'decode.trace'
    run(command[:-2]+['-d','exec,nochain,in_asm','-D',trace])
    model(llvm,elf,trace,[batch],VARIANTS)
    report = dict(setup=setup,repeats=3,triangles=771,results=batch)
    if args.stacks:
        samples = sum((collisions(p) for p in args.stacks), Counter())
        if not samples:
            raise ValueError('No collision stacks')
        report['inclusive_samples'] = dict(sorted(samples.items()))
        print('Historical samples including callees:', samples.most_common(6))
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    print('771 triangles x 3 identical runs, zero byte mismatches')
    for mode, data in batch.items():
        print(mode, data)


if __name__ == '__main__':
    main()
