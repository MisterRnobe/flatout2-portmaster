"""Read native frame phases or legacy dispatch counts from a single run."""
import argparse
from collections import Counter
from pathlib import Path
import re

SDK = Path(__file__).resolve().parents[1] / 'runtime/sdk/include/dxvk/native/directx/d3d9.h'
# Indexed by Kind in resource_registry.inc. The SDK repeats inherited slots.
KINDS = ('', '', 'Device', 'Texture', 'CubeTexture', 'Surface', 'VertexBuffer',
         'IndexBuffer', 'VertexShader', 'PixelShader', 'VertexDeclaration',
         'StateBlock', 'Query', 'SwapChain', 'VolumeTexture', 'Volume')


def names():
    methods = {(0, 0): 'Direct3DCreate9'}
    tables = re.split(r'DECLARE_INTERFACE_\(IDirect3D(\w*?)9,', SDK.read_text())
    for name, body in zip(tables[1::2], tables[2::2]):
        if name not in KINDS[1:]:
            continue
        kind = KINDS.index(name, 1)
        slots = re.findall(r'^\s*STDMETHOD(?:_\([^,]+,\s*|\()(\w+)\)', body.split('};', 1)[0], re.M)
        for index, slot in enumerate(slots):
            methods[kind, index] = f"{name or 'D3D9'}.{slot}"
    return methods


def summarize(lines):
    frames = Counter()
    calls = Counter()
    active = Counter()
    for line in lines:
        match = re.search(r'\[FO2 (?:D3D9|FRAME)\] frame=(\d+) (race|frontend)(.*)', line)
        if not match:
            continue
        number, phase, data = match.groups()
        if int(number) != sum(frames.values()) + 1:
            raise ValueError(f'Unexpected frame {number}. Supply a complete log from one run.')
        frames[phase] += 1
        for entry in data.split():
            path, count = entry.split('=')
            route, kind, method = path.split('/')
            key = phase, route, int(kind), int(method)
            calls[key] += int(count)
            active[key] += 1
    return frames, calls, active


def race_windows(text, *, audit=False):
    """Direct producer counters for complete 120-present windows wholly in a race."""
    phases = re.findall(r'\[FO2 (?:D3D9|FRAME)\] frame=\d+ (race|frontend)', text)
    # Counters precede the frame marker. Discard an unfinished final Present.
    last = max(text.rfind('[FO2 D3D9] frame='), text.rfind('[FO2 FRAME] frame='))
    text = text[:max(0, last)]
    complete = len(phases) // 120
    windows = [i for i in range(complete)
               if 'frontend' not in phases[i * 120:(i + 1) * 120]]
    totals = {}
    fields = [('STATE', 'direct'), ('STATE', 'blocks'), ('MATERIAL PASS', 'packets'),
              ('RESOURCES', 'locks'), ('SURFACES', 'targets')]
    if audit:
        fields.extend(('STATE', key) for key in ('legacy', 'directBlocks', 'reads'))
        fields.extend(('FRAME', key) for key in ('oldPresent', 'oldClear', 'oldSurfaceRefs'))
    if re.search(r'\[FO2 SURFACES\].*?\btargetPairs=', text):
        fields.extend(('SURFACES', key) for key in ('targetPairs', 'levels'))
    if re.search(r'\[FO2 SURFACES\].*?\bmipTargets=', text):
        fields.extend(('SURFACES', key) for key in ('mipTargets', 'cubeTargets'))
    # Older captures predate native material snapshots.
    if re.search(r'\[FO2 MATERIAL PASS\].*?\b(?:captures|restores)=', text):
        fields.extend([('MATERIAL PASS', 'captures'), ('MATERIAL PASS', 'restores')])
    if re.search(r'\[FO2 MATERIAL PASS\].*?\bbinds=', text):
        fields.append(('MATERIAL PASS', 'binds'))
    if re.search(r'\[FO2 MATERIAL PASS\].*?\blocal=', text):
        fields.extend(('MATERIAL PASS', key) for key in ('local', 'ended', 'localDraws', 'rawLocal'))
    if '[FO2 FIFO]' in text:
        fields.extend(('FIFO', key) for key in ('compact', 'slots', 'standalone', 'drawPrefix',
                                               'scenePrefix', 'statePrefix', 'materialBytes', 'fixedBytes'))
    if '[FO2 GROUP FIFO]' in text:
        fields.extend(('GROUP FIFO', key) for key in ('groups', 'groupPackets', 'groupSteps',
                                                     'groupDraws', 'groupUploads', 'groupMaterials'))
    if '[FO2 SCENE FIFO]' in text:
        extra = ('singles', 'inheritedGeometry') if re.search(r'\[FO2 SCENE FIFO\].*?\bsingles=', text) else ('bound',)
        fields.extend(('SCENE FIFO', key) for key in ('meshes', 'objects', *extra))
        compiled = re.findall(r'\[FO2 SCENE FIFO\].*?\bobjects=(\d+)', text)
        submitted = re.findall(r'\[FO2 GROUP FIFO\].*?\bgroupDraws=(\d+)', text)
        if compiled != submitted:
            raise ValueError('SCENE FIFO object count differs from submitted material draws')
    for tag, field in fields:
        values = re.findall(r'\[FO2 ' + tag + r'\].*?\b' + field + r'=(\d+)', text)
        # A log may end during the next Present. Never align missing rows by guesswork.
        if len(values) != complete:
            raise ValueError(f'Expected {complete} {tag} windows, found {len(values)}')
        totals[field] = sum(int(values[i]) for i in windows)
    return 120 * len(windows), totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    with args.log.open(errors='replace') as source:
        frames, calls, active = summarize(source)
    if not frames:
        parser.error('No frame markers found')
    methods = names()
    for phase, total in frames.items():
        print(f'{phase} ({total} frames)')
        print('   calls   active   /frame  route     slot    method')
        for key, count in calls.most_common():
            section, route, kind, method = key
            if section == phase:
                slot = f'{kind}/{method}'
                print(f'{count:8} {active[key]:8} {count/total:8.3f}  {route:9} {slot:7} {methods.get((kind, method), "?")}')


if __name__ == '__main__':
    main()
