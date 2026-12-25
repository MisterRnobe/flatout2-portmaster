"""Offline ARMv7 instruction benchmark. No iOS runtime, device or game assets."""
import argparse
import hashlib
import json
import os
import shutil
import re
import subprocess
from pathlib import Path

if __package__:
    from .ipad4_mca import model
    from .ipad4_calibration import references
else:
    from ipad4_mca import model
    from ipad4_calibration import references

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'work/ios/ipad4/qemu'


def kernels():
    # Keep the actual function bodies, without pulling a hosted C++ library
    # or the rest of the renderer into this freestanding image.
    scene = ROOT / 'runtime/scene'
    source = """#include <arm_neon.h>
struct Bounds { float lo[3], hi[3]; };
struct Matrix {
    float a[16];
    float operator[](unsigned i) const { return a[i]; }
    float* data() { return a; }
    const float* data() const { return a; }
};
"""
    for header, name in [('track_selection.h', 'visibleBoxScalar'), ('box4.h', 'visibleBox4')]:
        text = (scene/header).read_text()
        start = text.index('inline bool '+name+'(')
        body = text[start:text.index('\n}', start)+2]
        source += body.replace('inline bool', 'extern "C" __attribute__((noinline)) bool')+'\n'
    # Isolate the per-vertex lambdas, preserving weight rounding and the
    # order of arithmetic. The iPad timer also includes stream allocation.
    pose = (scene/'pose.h').read_text()
    for struct in ('Influence', 'PosedVertex'):
        start = pose.index('struct '+struct+' {')
        source += pose[start:pose.index('};', start)+2]+'\n'
    weights = pose[pose.index('inline constexpr auto driverWeights'):pose.index('inline bool skinDriverNeon')]
    source += """struct Weights {
    float a[256];
    constexpr float& operator[](unsigned i) { return a[i]; }
    constexpr float operator[](unsigned i) const { return a[i]; }
    constexpr unsigned size() const { return 256; }
};
"""
    source += weights.replace('std::array<float,256>', 'Weights')
    for name in ('skinDriverScalar', 'skinDriverNeon'):
        start = pose.index('inline bool '+name)
        body = pose[start:].split('PosedVertex& v) {',1)[1].split('    })) return false;',1)[0]
        source += f'extern "C" __attribute__((noinline)) bool {name}(const uint8_t* src,PosedVertex& v,const Matrix* bones,unsigned count) {{\n'
        source += body.replace('std::memcpy','__builtin_memcpy').replace('std::sqrt','__builtin_sqrtf').replace('world[12+j]', 'bones[0][12+j]')+'}\n'
    return source


def parse_run(output):
    rows = re.findall(r'^(visible|skin)=(\d+) scalar_ticks=(\d+) neon_ticks=(\d+) mismatches=0$', output, re.M)
    calibration = re.findall(r'^ticks_16000_nop=(\d+)$', output, re.M)
    fingerprints = re.findall(r'^output=(\d+)$', output, re.M)
    if (len(fingerprints) != 1 or output.splitlines()[-1:] != ['PASS'] or len(calibration) != 1 or not int(calibration[0])
            or [r[0] for r in rows] != ['visible']*4+['skin'] or rows[-1][1] != '771'
            or any(not int(a) or not int(b) for _,_,a,b in rows)):
        raise ValueError(f'Invalid QEMU result: {output}')
    return int(calibration[0]), rows, fingerprints[0]


def compare(current, previous):
    if current['setup'] != previous['setup']:
        raise ValueError('Different toolchains, settings or input harness')
    if current['fingerprint'] != previous['fingerprint']:
        raise ValueError('Scalar output changed')
    old = previous['batches']
    if [r['case'] for r in current['batches']] != [r['case'] for r in old]:
        raise ValueError('Different test cases or visibility results')
    for row, before in zip(current['batches'], old):
        for mode in ('scalar', 'neon'):
            delta = {k: 100*(row[mode][k]/before[mode][k]-1) for k in ('qemu', 'cycles')}
            print(f"{row['case']} {mode} vs baseline: instructions {delta['qemu']:+.2f}%  MCA {delta['cycles']:+.2f}%")


def executed_blocks(stream):
    # QEMU logs a block before checking the icount budget. A cancelled
    # block is retried and logged again. Count only the executed attempt.
    pending = None
    for line in stream:
        if line.startswith('Trace '):
            if pending is not None:
                yield pending
            pending = line
        elif line.startswith('Stopped execution of TB chain before '):
            if pending is None or line.split('[')[1].split(']')[0] != pending.split('/')[1]:
                raise ValueError('Unmatched QEMU block cancellation')
            pending = None
    if pending is not None:
        yield pending


def build(out, harness, extra=(), *, objects=()):
    llvm = Path(os.environ.get('LLVM_BIN', '/opt/homebrew/opt/llvm/bin'))
    if not (llvm/'llvm-mca').is_file():
        llvm = Path(shutil.which('llvm-mca') or llvm/'llvm-mca').parent
    tools = [llvm/'clang++', llvm/'llvm-objdump', llvm/'llvm-mca', 'ld.lld', 'qemu-system-arm']
    versions = {Path(tool).name: subprocess.check_output([tool, '--version'], text=True).splitlines()[0]
                for tool in tools}
    flags = ['--target=armv7-none-eabi','-mcpu=swift','-marm','-mfpu=neon-vfpv4',
             '-mfloat-abi=hard','-std=c++17','-O3','-ffp-contract=off','-fno-exceptions',
             '-fno-rtti','-ffreestanding','-fno-math-errno']
    flags.extend(extra)
    setup = dict(tools=versions, flags=flags, harness=hashlib.sha256((harness.read_bytes()+(ROOT/'tests/ipad4_qemu_boot.h').read_bytes())).hexdigest(),
                 model='swift', qemu='cortex-a15', schema=1)
    out.mkdir(parents=True, exist_ok=True)
    obj, elf = out/'bench.o', out/'bench.elf'
    subprocess.run([llvm/'clang++', *flags, '-I', out, '-c', harness, '-o', obj], check=True)
    subprocess.run(['ld.lld', '--image-base=0x40000000', '-e', '_start', obj, *objects, '-o', elf], check=True)
    # No disk, network or guest OS. Only run our own tiny test image.
    cmd = ['qemu-system-arm', '-machine', 'virt', '-cpu', 'cortex-a15', '-m', '64M',
           '-nodefaults', '-display', 'none', '-nic', 'none', '-serial', 'none',
           '-semihosting-config', 'enable=on,target=native', '-kernel', elf,
           '-icount', 'shift=0,align=off,sleep=off']
    return setup, llvm, elf, cmd


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', type=Path, help='Compare against a saved JSON report')
    parser.add_argument('--output', type=Path, default=OUT/'report.json')
    args = parser.parse_args()
    if args.baseline and args.output.resolve() == args.baseline.resolve():
        parser.error('Choose an output path distinct from the baseline')
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT/'kernels.h').write_text(kernels())
    setup, llvm, elf, cmd = build(OUT, ROOT/'tests/ipad4_qemu.cpp')
    previous = None
    for _ in range(3):
        result = subprocess.run(cmd, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=20)
        result.check_returncode()
        current = parse_run(result.stdout)
        if previous is not None and current != previous:
            raise RuntimeError(f'Unstable instruction counts: {previous} vs {current}')
        previous = current
    calibration, rows, fingerprint = previous
    scale = 16000 / calibration
    batches = [dict(case=kind+'='+n, scalar=dict(qemu=round(int(a)*scale)),
                    neon=dict(qemu=round(int(b)*scale))) for kind,n,a,b in rows]
    trace = OUT/'exec.trace'
    # Separate untimed pass to collect translated block addresses.
    proc = subprocess.run(cmd[:-2]+['-d','exec,nochain,in_asm','-D',trace], text=True,
                          stderr=subprocess.STDOUT, stdout=subprocess.PIPE, timeout=20, check=True)
    _, traced, output = parse_run(proc.stdout)
    if output != fingerprint or [r[:2] for r in traced] != [r[:2] for r in rows]:
        raise RuntimeError('Trace run changed workload')
    model(llvm, elf, trace, batches)
    device = list(references(OUT.parent))
    report = dict(setup=setup, kernels=hashlib.sha256((OUT/'kernels.h').read_bytes()).hexdigest(),
                  fingerprint=fingerprint, repeats=3, calibration_ticks=calibration, batches=batches, hardware=device)
    print('3 stable ARMv7 runs, 3084 boxes and 771 vertices per run, 0 mismatches.')
    print('Case          QEMU instructions (scalar/neon)     Swift MCA cycles (scalar/neon)')
    for row in batches:
        a, b, ratio = row['scalar'], row['neon'], row['ratios']
        print(f"{row['case']:<13} {a['qemu']:7}/{b['qemu']:7}  {ratio['qemu']:.2f}x"
              f"               {a['cycles']:7}/{b['cycles']:7}  {ratio['cycles']:.2f}x")
    print('Historical iPad 4 measurements (different inputs):' if device else 'No local device logs')
    for ref in device:
        print(f"{ref['session']}  {ref['scalar']:.2f}/{ref['neon']:.2f} {ref['unit']}  {ref['ratio']:.2f}x")
    if args.baseline:
        compare(report, json.loads(args.baseline.read_text()))
    args.output.write_text(json.dumps(report, indent=2)+'\n')
    print(args.output)


if __name__ == '__main__':
    main()
