"""Find candidate queue writers in lifted x86 and report independent race counters."""
import argparse
import json
from pathlib import Path
import re

from scene_loop_audit import summarize

FUNCTION = re.compile(rb'^void sub_([0-9A-F]{8})\(void\) \{', re.M)
INSTRUCTION = re.compile(rb'/\* 0x([0-9A-F]{8}): (.*?) \*/')
CAPACITY = re.compile(rb'cmp (\w+), dword ptr \[(\w+) \+ 8\]')
SORT = re.compile(r'\[FO2 SORT\] mode=native queues=(\d+) records=(\d+) declined=(\d+) direct=(\d+) fallback=(\d+)')
VIEWS = re.compile(r'\[FO2 VIEWS\] primary=(\d+) secondary=(\d+) multi=(\d+) invalid=(\d+)')


def writers(source):
    """Match end/capacity checks followed by a 16-byte advance and end store."""
    parts = FUNCTION.split(source)
    for name, body in zip(parts[1::2], parts[2::2]):
        if b', 0x10 */' not in body or b' + 8] */' not in body:
            continue
        # The lifter may emit several operations with the same x86 comment.
        ops = list(dict(INSTRUCTION.findall(body)).items())
        for i, (pc, op) in enumerate(ops):
            match = CAPACITY.fullmatch(op)
            if not match:
                continue
            end, base = match.groups()
            field = b'dword ptr [' + base + b' + 4]'
            if not any(ins == b'mov ' + end + b', ' + field for _, ins in ops[max(0, i-6):i]):
                continue
            for j in range(i+1, min(i+22, len(ops))):
                addr, store = ops[j]
                if store.startswith(b'mov ' + field + b', '):
                    reg = store.split(b', ')[1]
                    if any(ins == b'add ' + reg + b', 0x10' for _, ins in ops[i+1:j]):
                        yield dict(function=name.decode(), capacity=pc.decode(), publish=addr.decode())
                    break


def race(text):
    report = summarize(text)
    samples = SORT.findall(text)
    views = VIEWS.findall(text)
    if not report['frames'] or not samples or not views or '[FO2 SORT] mode=verify' in text:
        raise ValueError('Expected native race with loop, sort and view diagnostics')
    return dict(frames=report['frames'], entries=report['entries'], guest=sum(report['guest'].values()),
                ranges=report['ranges'], declined_ranges=report['declined'],
                outside=report['accepted_scopes'][21],
                last_sort=dict(zip(('queues', 'records', 'declined', 'direct', 'fallback'), map(int, samples[-1]))),
                last_views=dict(zip(('primary', 'secondary', 'multi', 'invalid'), map(int, views[-1]))))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--generated', type=Path)
    parser.add_argument('logs', type=Path, nargs='*')
    args = parser.parse_args()
    result = {}
    if args.generated:
        files = sorted(args.generated.glob('recomp_????.c'))
        if not files:
            parser.error('No lifted recomp_????.c files found')
        result['candidate_writers'] = [row for path in files for row in writers(path.read_bytes())]
    if args.logs:
        result['races'] = {str(path): race(path.read_text(errors='replace')) for path in args.logs}
    if not result:
        parser.error('Supply --generated or race logs')
    print(json.dumps(result, indent=2))
