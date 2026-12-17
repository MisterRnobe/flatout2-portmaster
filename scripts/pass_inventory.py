"""Inspect a Metal pass trace without rescheduling any game commands."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
import json
from pathlib import Path
import re


@dataclass
class Pass:
    name: str
    samples: set
    loads: set
    writes: set
    tags: list


def frames(lines):
    pattern = re.compile(r'\[FO2 PASS INVENTORY\] frame=(\d+) race=([01]) count=(\d+) (.*)')
    for line in lines:
        if '[FO2 PASS INVENTORY]' not in line:
            continue
        match = pattern.search(line)
        if not match:
            raise ValueError('Malformed pass inventory header')
        frame, race, count, data = match.groups()
        events = []
        for record in data.split(';') if data else ():
            name, samples, loads, writes, tags = record.split('|')
            resources = [set(map(int, filter(None, field.split(',')))) for field in (samples, loads, writes)]
            events.append(Pass(name, *resources, list(filter(None, tags.split(',')))))
        if len(events) != int(count):
            raise ValueError(f'Incomplete pass inventory at frame {frame}')
        yield int(frame), 'race' if race == '1' else 'frontend', events


def dependencies(events):
    """Emit (hazard, source pass, destination pass, texture) for one frame.

    An attachment load reads the prior version before the same pass writes.
    Readers since the last write must finish before an overwrite. -1 denotes
    external data, including previous-frame outputs and uploaded assets.
    """
    writers = {}
    readers = defaultdict(set)
    for index, event in enumerate(events):
        for key in sorted(event.samples | event.loads):
            yield 'RAW', writers.get(key, -1), index, key
            if key not in event.writes:
                readers[key].add(index)
        for key in sorted(event.writes):
            if key in writers:
                yield 'WAW', writers[key], index, key
            for reader in sorted(readers.pop(key, ())):
                yield 'WAR', reader, index, key
            writers[key] = index


def summarize(lines):
    phases = {name: dict(frames=0, passes=Counter(), tags=Counter(), hazards=Counter(),
                         imports=Counter(), edges=Counter(), orders=Counter())
              for name in ('frontend', 'race')}
    for _, phase, events in frames(lines):
        report = phases[phase]
        report['frames'] += 1
        report['orders'][' > '.join(p.name for p in events)] += 1
        for event in events:
            report['passes'][event.name] += 1
            report['tags'].update(event.tags)
        for kind, src, dst, _ in dependencies(events):
            if src == -1:
                report['imports'][events[dst].name] += 1
                continue
            report['hazards'][kind] += 1
            report['edges'][f'{events[src].name} -> {events[dst].name} ({kind})'] += 1
    for report in phases.values():
        report['orders'] = report['orders'].most_common(5)
    return phases


def check_phase(report, mode, frontend=False):
    """Require the requested route, including actual inter-pass data flow."""
    passes, edges = report['passes'], report['edges']
    if not passes.get('present') or not edges.get('draw -> present (RAW)'):
        return False
    if frontend:
        return True
    if not edges.get('hdr -> resolve (RAW)') or not report['tags'].get('hud'):
        return False
    if mode == 'taa':
        return bool(edges.get('resolve -> taa (RAW)') and passes.get('camera-motion'))
    if mode == 'ssr':
        return bool(report['tags'].get('ssr') and report['tags'].get('composite') and
                    edges.get('snapshot -> draw (RAW)'))
    return bool(edges.get('resolve -> SMAA edge detection (RAW)'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--frame', type=int, help='Show the ordered texture accesses and edges for one frame')
    args = parser.parse_args()
    with args.log.open(errors='replace') as lines:
        if args.frame is None:
            print(json.dumps(summarize(lines), indent=2))
            return
        for number, phase, events in frames(lines):
            if number != args.frame:
                continue
            for i, event in enumerate(events):
                print(i, event.name, *event.tags, 'samples', sorted(event.samples),
                      'loads', sorted(event.loads), 'writes', sorted(event.writes))
            for kind, src, dst, key in dependencies(events):
                if src != -1:
                    print(f'{src} -> {dst} {kind} texture {key}')
            return
    parser.error(f'No trace for frame {args.frame}')


if __name__ == '__main__':
    main()
