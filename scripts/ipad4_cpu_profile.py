"""Decode a thread in iPad 4 Forest spindumps to weighted TSV."""
import argparse
from collections import Counter
import re
from pathlib import Path

from ipad4_profile import symbols


def running_stacks(body, pattern, names):
    stack = []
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
            yield int(count), [name for _, name in stack if name]


# First match wins. Attribute child paths before their parents.
GROUPS = ('sub_00570040', 'observeScene', 'sub_004C9DC0', 'sub_004B88D0',
          'sub_00479200', 'sub_0056C850', 'sub_00478FC0', 'sub_005A6170')


def group(frames):
    return next((key for key in GROUPS if any(key in name for name in frames)), 'other')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('library', type=Path)
    parser.add_argument('reports', nargs='+', type=Path)
    parser.add_argument('--groups', action='store_true', help='aggregate exclusive branches')
    parser.add_argument('--rank', type=int, default=1, help='Thread by descending CPU time (1 = busiest)')
    args = parser.parse_args()
    totals = Counter()
    for path in args.reports:
        report = path.read_bytes().split(b'\x00')[0].decode(errors='replace')
        pattern, names = symbols(report, args.library)
        threads = []
        for thread in report.split('\n  Thread ')[1:]:
            header, _, body = thread.partition('\n')
            cpu = re.search(r'cpu time ([\d.]+)', header)
            if cpu:
                threads.append((float(cpu[1]), header.split()[0], body))
        if not 1 <= args.rank <= len(threads):
            parser.error(f'{path}: expected thread rank in 1..{len(threads)}')
        _, tid, body = sorted(threads, reverse=True)[args.rank - 1]
        for count, frames in running_stacks(body, pattern, names):
            if args.groups:
                totals[group(frames)] += count
                continue
            print(path.stem, tid, count, *frames, sep='\t')

    for key, n in totals.most_common():
        print(key, n, f'{n / sum(totals.values()):.1%}', sep='\t')


if __name__ == '__main__':
    main()
