"""Summarize complete --gles-profile runs of one iPad 4 build."""
import argparse
from pathlib import Path
import re


def blocks(log):
    begin = '[CPU RACE] begin race=120 uncapped'
    end = '[CPU RACE] end=complete cap restored'
    if log.count(begin) != 1 or log.count(end) != 1:
        raise ValueError('Expected one complete race profile')
    measured = log.split(begin)[1].partition(end)[0]
    rows = [dict(re.findall(r'(\w+)=(\S+)', line)) for line in measured.splitlines()
            if '[CPU RACE] block=' in line]
    if len(rows) != 16:
        raise ValueError('Expected 16 measured blocks')
    for index, row in enumerate(rows, 1):
        if (row['mode'] != 'gles' or int(row['block']) != index or int(row['frames']) != 60
                or int(row['race']) != 120 + 68 * index or float(row['ms']) <= 0
                or min(float(row[key]) for key in ('gameCPU', 'renderCPU')) < 0):
            raise ValueError(f'Invalid GLES block {index}')
    return rows


def summary(rows):
    frames = sum(int(row['frames']) for row in rows)
    ms = sum(float(row['ms']) for row in rows)
    result = dict(frames=frames, fps=1000 * frames / ms, ms=ms / frames)
    for key in ('gameCPU', 'renderCPU'):
        result[key] = sum(float(row[key]) * int(row['frames']) for row in rows) / frames
    for key in ('items', 'sprites'):
        result[key] = sum(int(row[key]) for row in rows) / frames
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='+', type=Path)
    runs = []
    for path in parser.parse_args().logs:
        run = blocks(path.read_text(errors='replace'))
        runs.extend(run)
        print(path.parent.name, *(f'{k}={v:.2f}' for k, v in summary(run).items()))
    print('Total', *(f'{k}={v:.2f}' for k, v in summary(runs).items()))
