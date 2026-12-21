"""Summarize iOS 10 spindump and concurrent ipad4_monitor.sh samples.

Run spindump PID 15 15 -onlyTarget -o REPORT on the iPad. Record date +%s
just before sampling. Supply the matching unstripped armv7 split library.
"""
import argparse
from collections import Counter
from pathlib import Path
import re
import statistics
import subprocess


def gpu_samples(log, start, duration):
    timestamp = None
    for line in log.splitlines():
        if line.isdigit():
            timestamp = int(line)
        elif timestamp is not None and '"PerformanceStatistics" =' in line:
            if start <= timestamp < start + duration:
                fields = dict(re.findall(r'"(Device|Tiler|Renderer) Utilization %"=(\d+)', line))
                if len(fields) == 3:
                    yield {key: int(value) for key, value in fields.items()}
            timestamp = None


def symbols(report, library):
    ids = subprocess.check_output(['dwarfdump', '--uuid', library], text=True)
    uuid = re.search(r'UUID: ([\w-]+) \(armv7\)', ids)[1]
    image = re.search(r'^\s*(0x\w+) - [^\n]*?<' + uuid + '>', report, re.M | re.I)
    if not image:
        raise ValueError('armv7 library UUID missing from report')
    pattern = re.compile(r'\(<' + uuid + r'> \+ \d+\) \[(0x\w+)\]', re.I)
    addresses = sorted(set(pattern.findall(report)))
    names = {}
    for i in range(0, len(addresses), 256):
        chunk = addresses[i:i+256]
        lines = subprocess.check_output(['atos', '-arch', 'armv7', '-o', library,
                                         '-l', image[1], *chunk], text=True).splitlines()
        if len(lines) != len(chunk):
            raise ValueError('unexpected atos output')
        for addr, line in zip(chunk, lines):
            function = line.split(' (in ')[0].split('(fo2render')[0]
            location = re.search(r'\([^()]+:\d+\)$', line)
            names[addr] = function + (' ' + location[0] if location else '')
    return pattern, names


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('library', type=Path)
    parser.add_argument('spin', type=Path)
    parser.add_argument('monitor', type=Path)
    parser.add_argument('start', type=int)
    args = parser.parse_args()
    report = args.spin.read_bytes().split(b'\x00')[0].decode(errors='replace')
    duration = float(re.search(r'^Duration:\s+([\d.]+)s', report, re.M)[1])
    rows = list(gpu_samples(args.monitor.read_text(), args.start, duration))
    print('System GPU samples', len(rows))
    for key in rows[0] if rows else ():
        values = [row[key] for row in rows]
        print(f'{key} mean {statistics.mean(values):.1f}% range {min(values)}–{max(values)}%')
    pattern, names = symbols(report, args.library)
    for thread in report.split('\n  Thread ')[1:]:
        header, _, body = thread.partition('\n')
        cpu = re.search(r'cpu time ([\d.]+)', header)
        if not cpu or float(cpu[1]) < duration * .05:
            continue
        label = re.search(r'Thread name "([^"]+)"', header)
        print(label[1] if label else header.split()[0], f'{float(cpu[1])/duration:.1%} of one core')
        # Heavy format includes sleeping samples. Attribute each running leaf
        # only to its closest application frame, including calls into GL.
        stack, hits = [], Counter()
        for line in body.splitlines():
            match = re.match(r'^(\s*\*?)(\d+)\s+(.*)', line)
            if not match:
                continue
            indent, count, text = match.groups()
            while stack and stack[-1][0] >= len(indent):
                stack.pop()
            address = pattern.search(text)
            stack.append((len(indent), names[address[1]] if address else None))
            if text.endswith('(running)'):
                hits[next((n for _, n in reversed(stack) if n), '<outside game>')] += int(count)
        print('  Running samples', sum(hits.values()))
        for name, count in hits.most_common(6):
            print(' ', count, name[:140])


if __name__ == '__main__':
    main()
