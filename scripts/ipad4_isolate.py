"""Summarize live/no-draw windows and CRC-checked render-only loops separately."""
import argparse
import math
from pathlib import Path
import re
from statistics import median


def records(log, prefix):
    return [dict(re.findall(r'(\w+)=(\S+)', line)) for line in log.splitlines() if prefix in line]


def limit_samples(log):
    effects = records(log, '[EFFECT] mode=')
    stages = records(log, '[STAGE] mode=')
    discard = bool(effects and 'hudtest' in effects[0])
    mask = bool(effects and 'maskhud' in effects[0])
    order = (('stock', 'maskhud', 'maskworld', 'both') if mask else
             ('stock', 'hudtest', 'planttest', 'other', 'test') if discard else
             ('stock', 'test', 'blend', 'plants', 'hud', 'particles') if effects else
             ('stock', 'grey', 'single', 'alpha', 'light', 'detail') if stages else
             ('base', 'off', 'half', 'flat', 'thin'))
    effect_keys = order[1:]
    order += order[::-1]
    checks = records(log, '[LIMIT] check=')
    rows = records(log, '[LIMIT] mode=')
    targets = records(log, '[LIMIT] target=')
    if (records(log, '[BACKEND]') != [{'end': 'complete'}] or len(rows) != len(order)*6 or
            len(checks) != len(order)*2):
        raise ValueError('Incomplete renderer comparison')
    if stages or effects:
        if len(stages or effects) != len(checks) or targets:
            raise ValueError('Incomplete stage counters')
    else:
        if len(targets) != 2 or targets[0] != targets[1]:
            raise ValueError('Missing half resolution')
        size = tuple(map(int, targets[0]['target'].split('x')))
        if len(size) != 2 or targets[0]['half'] != 'x'.join(str(n//2) for n in size):
            raise ValueError('Unexpected half resolution')
    for i, mode in enumerate(order):
        draws = 0
        for j in range(2):
            c = checks[i*2+j]
            total = int(checks[j]['total'])
            expected = (total+1)//2 if mode == 'thin' else total
            if effects:
                tags = effects[i*2+j]
                if (tags['mode'] != mode or int(tags['i']) != j or
                        any(not 0 <= int(tags[k]) <= total or tags[k] != effects[j][k]
                            for k in effect_keys)):
                    raise ValueError('Different effect inputs')
                if mask:
                    enabled = 0 if mode=='stock' else int(tags[mode])
                    if (tags['test']!=effects[j]['test'] or int(tags['masked'])!=enabled or
                            int(tags['maskhud'])+int(tags['maskworld'])!=int(tags['both']) or
                            not 0 <= int(tags['both']) <= int(tags['test']) <= total):
                        raise ValueError('Different blended mask workload')
                if discard and sum(int(tags[k]) for k in ('hudtest','planttest','other')) != int(tags['test']):
                    raise ValueError('Discard groups must partition all tested draws')
                if mode in ('plants', 'hud', 'particles'):
                    expected -= int(tags[mode])
            if stages:
                stage = stages[i*2+j]
                if (stage['mode'] != mode or int(stage['i']) != j or
                        stage != stages[order.index(mode)*2+j] or
                        not 0 <= int(stage['directional']) <= int(stage['fog']) <= total or
                        not 0 <= int(stage['terrain']) <= total):
                    raise ValueError('Inconsistent shader counters')
            same = c['crc'] == checks[j]['crc']
            if (c['check'] != mode or int(c['frame']) != j or total < 1 or
                    int(c['total']) != total or int(c['draws']) != expected or
                    c != checks[order.index(mode)*2+j] or
                    (not stages and not effects and same != (mode in ('base', 'off')))):
                raise ValueError('Inconsistent draw count or framebuffer')
            draws += expected
        for k, row in enumerate(rows[i*6:i*6+6], 1):
            if (row['mode'] != mode or int(row['loop']) != k or row['frames'] != '8' or
                    int(row['shows']) != (0 if mode == 'off' else 8) or int(row['draws']) != draws*4):
                raise ValueError('Unexpected renderer workload')
    return rows


def samples(log):
    if '[LIMIT]' in log:
        rows = limit_samples(log)
    elif '[BAKE]' in log:
        rows = records(log, '[BAKE] mode=')
        tapes = records(log, '[BAKE] frame=')
        order = ('fast', 'resident', 'baked', 'baked', 'resident', 'fast')
        if (records(log, '[BACKEND]') != [{'end': 'complete'}] or len(rows) != 36 or
                [t['frame'] for t in tapes] != ['0', '1', '0', '1'] or
                any(t['valid'] != '1' or int(t['calls']) < int(t['draws']) or
                    int(t['draws']) < 1 for t in tapes)):
            raise ValueError('Incomplete baked replay')
        draws = sum(int(t['draws']) for t in tapes[:2])*4
        for i, row in enumerate(rows):
            if (row['mode'] != order[i//6] or int(row['loop']) != i%6+1 or
                    row['frames'] != '8' or row['shows'] != '8' or int(row['draws']) != draws):
                raise ValueError('Different baked workload')
    elif '[BACKEND]' in log:
        order = ('full', 'resident', 'simple', 'offscreen')
        order += order[::-1]
        data = records(log, '[BACKEND]')
        if len(data) != 8*13+1 or data[-1].get('end') != 'complete':
            raise ValueError('Incomplete backend run')
        shader = data[0].get('mode') == 'stock'
        if shader:
            order = ('stock', 'fast', 'fast', 'stock', 'fast', 'stock', 'stock', 'fast')
            checks = records(log, '[SHADER] changed=')
            if (len(checks) != 1 or checks[0]['frames'] != data[0]['frames'] or
                    not 0 <= int(checks[0]['changed']) <= int(data[0]['frames'])):
                raise ValueError('Missing shader comparison')
        elif data[13].get('mode') == 'client':
            order = ('full', 'client', 'client', 'full', 'client', 'full', 'full', 'client')
        size = int(data[0]['frames'])
        stream = int(data[0]['streamBytes'])
        draws, uploads, amount = (int(data[1][k]) for k in ('draws', 'uploads', 'bytes'))
        if not 1 <= size <= 4 or min(stream, draws, amount) <= 0 or (uploads != 0 if shader else uploads <= 0):
            raise ValueError('Invalid backend clip')
        rows = []
        for i, mode in enumerate(order):
            check, *arm = data[13*i:13*i+13]
            if (check.get('check') != ('record' if (mode, i) in [('simple', 2), ('stock', 0)] else 'verified') or
                    check['mode'] != mode or int(check['frames']) != size or int(check['streamBytes']) != stream):
                raise ValueError('Unverified backend clip')
            for loop, row in enumerate(arm, 1):
                if (row['mode'] != mode or int(row['loop']) != loop or int(row['frames']) != size or
                        int(row['draws']) != draws or int(row['shows']) != (0 if mode == 'offscreen' else size) or
                        int(row['uploads']) != (0 if mode in ('resident', 'client') else uploads) or
                        int(row['bytes']) != (0 if mode == 'resident' else amount)):
                    raise ValueError('Unexpected backend workload')
            rows.extend(arm)
    elif '[ISOLATE]' in log:
        verified = records(log, '[REPLAY] verified=')
        rows = records(log, '[ISOLATE] mode=')
        pixel = records(log, '[RASTER] pixelCRC=')
        loops = 9 if pixel else 3
        draw_test = any(row['mode'] == 'skip' for row in rows)
        if (len(rows) != (6 if draw_test else 4)*loops or len(verified) != (2 if pixel else 4) or
                log.count('[ISOLATE] end=complete') != 1 or '[ISOLATE] end=failed' in log):
            raise ValueError('Incomplete render isolation run')
        size = int(rows[0]['frames'])
        if not 1 <= size <= 48 or any(int(v['verified']) != size for v in verified):
            raise ValueError('Unverified clip')
        order = ('prepare', 'frozen', 'frozen', 'prepare')
        if pixel:
            middle = ('pixel', 'skip', 'skip', 'pixel') if draw_test else ('pixel', 'pixel')
            order = ('full', *middle, 'full')
            counts = {int(row['draws']) for row in rows}
            if (len(counts) != 1 or min(counts) <= 0 or
                    tuple(v.get('mode', 'pixel') for v in pixel) != middle or
                    any(int(v['frames']) != size for v in pixel)):
                raise ValueError('Raster clip or draw count mismatch')
            for mode in set(middle):
                checks = [v for v in pixel if v.get('mode', 'pixel') == mode]
                if ([v['pixelCRC'] for v in checks] != ['record', 'verified'] or
                        checks[0]['first'] != checks[1]['first']):
                    raise ValueError('Raster checksum mismatch')
            if draw_test and any(int(r['issued']) != (0 if r['mode']=='skip' else int(r['draws']))
                                 for r in rows):
                raise ValueError('Unexpected number of GL draws')
        for i, row in enumerate(rows):
            expected = order[i//loops]
            if row['mode'] != expected or int(row['loop']) != i%loops+1 or int(row['frames']) != size:
                raise ValueError('Unexpected replay order or frame count')
    else:
        rows = records(log, '[CPU RACE] block=')
        if len(rows) != 8 or log.count('[CPU RACE] end=complete') != 1:
            raise ValueError('Incomplete no-draw run')
        order = ['gles', 'cpu', 'cpu', 'gles', 'cpu', 'gles', 'gles', 'cpu']
        start = 120
        if any(row['mode'] == 'lite' for row in rows):
            order = ['lite' if m == 'cpu' else 'full' for m in order]
            saved = records(log, '[FOLIAGE] block=')
            if len(saved) != 8:
                raise ValueError('Missing foliage counters')
            for i, (row, counter) in enumerate(zip(rows, saved), 1):
                if int(counter['block']) != i or (row['mode'] == 'full' and int(counter['savedQuads'])):
                    raise ValueError('Unexpected foliage pass')
                row['savedQuads'] = counter['savedQuads']
        elif rows[0]['mode'] in ('stock', 'fast'):
            start = 80
            order = ['fast' if m == 'cpu' else 'stock' for m in order]
        elif rows[0]['mode'] in ('full', 'client'):
            start = 80
            order = ['client' if m == 'cpu' else 'full' for m in order]
        if rows[0]['mode'] in ('cpu', 'client', 'lite', 'fast'):
            order.reverse()
        for i, row in enumerate(rows):
            if (int(row['block']) != i+1 or int(row['frames']) != 60 or
                    int(row['race']) != start+68*(i+1) or row['mode'] != order[i]):
                raise ValueError('Unexpected no-draw window')
    counters = ('ms', 'renderCPU')
    if '[BAKE]' not in log and '[LIMIT]' not in log:
        counters += ('gameCPU',)
    for row in rows:
        if float(row['ms']) <= 0 or any(not math.isfinite(float(row[k])) or float(row[k]) < 0
                                       for k in counters):
            raise ValueError('Invalid timing or missing CPU counter')
    return rows


def summary(rows):
    for mode in dict.fromkeys(r['mode'] for r in rows):
        arm = [r for r in rows if r['mode'] == mode]
        frames = sum(int(r['frames']) for r in arm)
        ms = sum(float(r['ms']) for r in arm)
        result = dict(fps=frames*1000/ms, ms=ms/frames)
        for key in ('gameCPU', 'renderCPU'):
            if key not in arm[0]:
                continue
            result[key] = sum(float(r[key])*int(r['frames']) for r in arm)/frames
        if 'uploads' in arm[0]:
            result['medianLoopMsPerFrame'] = median(float(r['ms'])/int(r['frames']) for r in arm)
            for key in ('uploads', 'bytes', 'shows'):
                result[key+'PerFrame'] = sum(int(r[key]) for r in arm)/frames
        for key in ('items', 'sprites', 'savedQuads'):
            if key in arm[0]:
                result[key+'PerFrame'] = sum(int(r[key]) for r in arm)/frames
        if 'draws' in arm[0]:
            result['drawsPerFrame'] = sum(int(r.get('issued', r['draws'])) for r in arm)/frames
        yield mode, frames, result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    for path in parser.parse_args().logs:
        log = path.read_text(errors='replace')
        groups = [('', samples(log))]
        for check in records(log, '[SHADER] changed='):
            print(path.parent.name, f"CRC changed {check['changed']}/{check['frames']}")
        if '[BACKEND]' in log and '[CPU RACE]' in log and '[BAKE]' not in log and '[LIMIT]' not in log:
            live = '\n'.join(line for line in log.splitlines() if '[CPU RACE]' in line)
            groups = [('replay/', groups[0][1]), ('live/', samples(live))]
        for label, rows in groups:
            for mode, frames, result in summary(rows):
                print(path.parent.name, label+mode, frames, *(f'{k}={v:.2f}' for k,v in result.items()))
