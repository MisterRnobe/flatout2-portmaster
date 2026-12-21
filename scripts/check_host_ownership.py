"""Compare the two Apple player builds with the 23.7.2.1 ownership ledger."""
import argparse
import csv
from pathlib import Path
import subprocess

from check_target_build import audit

LEDGER = Path(__file__).resolve().parents[1] / 'docs/host-ownership-23.csv'
TRANSITIONS = LEDGER.with_name('host-transitions-23.csv')
PAIR = ('d3d9_bridge', 'metal_adapter')


def baseline(rows):
    expected = set()
    seen = set()
    for row in rows:
        symbol, provider = row['symbol'], row['provider']
        if (not symbol or symbol in seen or provider not in PAIR or not row['owner']
                or not row['step'] or not row['name'] or not row['definition']):
            raise ValueError(f'Invalid or duplicate ownership for {symbol}')
        seen.add(symbol)
        if not any(row[k] for k in ('macos', 'iphone15', 'internal')):
            raise ValueError(f'No consumers for {symbol}')
        for target in ('macos', 'iphone15'):
            consumers = row[target].split()
            if set(consumers).intersection(PAIR):
                raise ValueError(f'Internal consumer in external list for {symbol}')
            if row['internal']:
                if row['internal'] not in PAIR or row['internal'] == provider:
                    raise ValueError(f'Invalid internal consumer for {symbol}')
                consumers.append(row['internal'])
            expected.update((target, c, provider, symbol) for c in consumers)
    return expected


# Verify intermediate migrations against the same immutable ownership ledger.
COMMAND_STEPS = {
    '23.7.2.6.1': {'backendAllocateProgram', 'backendProgramData', 'backendCreateMaterialBindings',
                   'backendDestroyMaterialBindings', 'backendMaterialPrograms', 'backendVerifyMaterialPrograms'},
    '23.7.2.6.2': {'fo2render::submitFloatConstants', 'fo2SubmitMaterialRegisters', 'fo2SubmitRegisters',
                   'fo2_verify_effect_registers', 'fo2_verify_material_registers', 'fo2QueueDriverPalette'},
    '23.7.2.6.3': {
        'fo2AuditColorTarget', 'fo2AuditUploadSequence', 'fo2BeginGroupPacket', 'fo2BoundDraw',
        'fo2EndGroupPacket', 'fo2GroupContext', 'fo2GroupCurrent', 'fo2GroupState',
        'fo2GroupTraversal', 'fo2QueueMaterialBatch', 'fo2BindPackedMaterial', 'fo2GroupBindings',
        'fo2MaterialBindings', 'fo2ReleaseMaterialBindings', 'fo2SetMaterialTexture',
        'nfsD3dShortcutsEnabled', 'fo2render::resetTextureStages', 'fo2render::submitFrameClear',
        'fo2render::submitRaster', 'fo2render::submitSampler', 'fo2render::submitSurfaceMaterial',
        'fo2render::submitTransform', 'fo2render::submitViewport', 'd3d9QueueCarProbeCamera',
        'fo2QueueScene', 'fo2_skip_guest_post',
    },
    '23.7.2.6.4': {
        'backendAllocateSnapshot', 'backendApplyState', 'backendClear', 'backendRasterPass',
        'backendReadBinding', 'backendReadState', 'backendStateBlock', 'backendMaterialBindings',
        'backendMaterialPass',
    },
    '23.7.2.6.5': {
        'backendSubmit', 'backendMaterialDefaults', 'backendResolveSingle',
        'fo2guest::bindGroupResources', 'fo2DrawScene', 'fo2MetalSetRayOnly',
    },
}
STREAM = 'command_stream'


def stream_edges(edges):
    # A moved caller is still a dependency. Only internal edges of the old
    # pair have a successor, including Metal's calls back into queue tests.
    return {(target, STREAM if caller == PAIR[0] else caller,
             STREAM if provider == PAIR[0] and caller == PAIR[1] else provider, symbol)
            for target, caller, provider, symbol in edges}


def step_edges(rows, complete):
    # The original ledger stays fixed. Count temporary interfaces separately,
    # including their callers, until their scheduled removal.
    with TRANSITIONS.open(newline='') as source:
        interim = list(csv.DictReader(source))
    # A later step can add a caller to an existing interface. Keep earlier
    # snapshots exact and reject conflicting ownership or repeated edges.
    if '23.7.2.6' in complete and '23.7.2.6.3' not in complete:
        complete = [*complete, '23.7.2.6.3']
    active, owners = set(), {}
    for row in interim:
        if row['introduced'] not in complete or row['step'] in complete:
            continue
        edges = baseline([row])
        owner = tuple(row[k] for k in ('owner', 'provider', 'definition', 'name', 'step'))
        if owners.setdefault(row['symbol'], owner) != owner or active & edges:
            raise ValueError(f"Conflicting temporary dependency for {row['symbol']}")
        active.update(edges)
    moved = set().union(*(names for step, names in COMMAND_STEPS.items() if step in complete))
    original = baseline(row for row in rows if row['step'] not in complete
                        and not (row['step'] == '23.7.2.6' and row['name'] in moved))
    if '23.7.2.6.3' in complete:
        original = stream_edges(original)
    return original, active


def check_command_exports(target, rows, complete, exports):
    # Prove a transfer, not just disappearance from the old pair. Later
    # context/ABI steps may deliberately retire these signatures.
    owners = {'23.7.2.6.3': STREAM, '23.7.2.6.4': 'metal_state', '23.7.2.6.5': 'metal_scene'}
    for step, owner in owners.items():
        if step not in complete:
            continue
        required = set()
        for row in rows:
            if row['name'] not in COMMAND_STEPS[step] or not (row[target] or row['internal']):
                continue
            symbol = row['symbol']
            if row['name'] == 'nfsD3dShortcutsEnabled' and '4.4' in complete:
                continue
            if row['name'] == 'fo2MetalSetRayOnly' and '5.4' in complete:
                if any(symbol in names for names in exports.values()):
                    raise ValueError(f'{target} legacy ray setter still exported')
                symbol = '__ZN9fo2render12RayOnlyScope7currentE'
                if symbol not in exports.get('command_consumer', set()):
                    raise ValueError(f'{target} missing shared ray scope in consumer')
                if '__ZN9fo2render15backendControlsEv' not in exports.get('renderer', set()):
                    raise ValueError(f'{target} missing backend controls')
            if row['name'] == 'd3d9QueueCarProbeCamera':
                symbol = symbol.replace('23d3d9QueueCarProbeCamera', '19queueCarProbeCamera')
            if row['name'] == 'backendAllocateSnapshot' and '23.7.2.7' in complete:
                if symbol in exports.get(owner, set()):
                    raise ValueError(f'{target} legacy device snapshot still exported')
                symbol = '__Z23backendAllocateSnapshotPN9fo2render14CommandContextE'
            if row['name'] == 'fo2guest::bindGroupResources' and '4.1' in complete:
                symbol = ('__ZN9fo2render18bindGroupResourcesEPNS_14CommandContextE'
                          'RKNS_17MaterialOverridesINS_14BackendHandlesEEERKNS_17GeometryOverridesI15BackendGeometryEE')
            required.add(symbol)
        missing = required - exports.get(owner, set())
        if missing:
            raise ValueError(f'{target} missing definitions in {owner}: {sorted(missing)}')


FIXTURES = 'metal_fixtures'


# These wrapper calls used to be hidden in the pixel implementation.
# Only the diagnostic producer can still reference their exact signatures.
PIXEL_FIXTURES = {'backendAcquireTexture', 'backendCreateCubeTexture', 'backendCreateTexture',
                  'backendSurface', 'backendTexture'}


def fixture_edges(rows, pixels=False):
    # Keep tracking both directions across the old boundary after the split.
    def moved(name):
        return {PAIR[0]: STREAM, PAIR[1]: FIXTURES}.get(name, name)
    return {(t, moved(c), moved(p), symbol) for t, c, p, symbol in
            baseline(r for r in rows if (r['owner'] == 'tests/renderer' and r['step'] == '23.7.2.7')
                     or (pixels and r['step'] == '23.7.2.4' and r['name'] in PIXEL_FIXTURES))}


def check_fixture_links(target, rows, objects, symbols, pixels=False):
    if set(PAIR).intersection(objects) or not {STREAM, FIXTURES} <= set(objects):
        raise ValueError(f'{target} missing split queue/fixtures or legacy adapter linked')
    exported = symbols(FIXTURES, '-gUj')
    observed = {(target, caller, FIXTURES, symbol) for caller in objects if caller != FIXTURES
                for symbol in symbols(caller, '-guj') & exported}
    observed.update((target, FIXTURES, STREAM, symbol)
                    for symbol in symbols(FIXTURES, '-guj') & symbols(STREAM, '-gUj'))
    expected = {e for e in fixture_edges(rows, pixels) if e[0] == target}
    if observed != expected:
        raise ValueError(f'{target} unexpected or missing fixture links: {sorted(observed ^ expected)}')
    # A renamed provider of a retired operation is also a regression.
    with TRANSITIONS.open(newline='') as source:
        retired = {r['symbol'] for r in csv.DictReader(source) if r['step'] == '23.7.2.7'}
    retired.update(r['symbol'] for r in rows if r['step'] == '23.7.2.7' and r['owner'] != 'tests/renderer')
    for caller in (STREAM, 'metal_presentation'):
        stale = symbols(caller, '-guj') & retired
        if stale:
            raise ValueError(f'{target} stale {caller} dependencies: {sorted(stale)}')
    print(f'{target}: {len(observed)} fixture references verified separately')


STORAGE_STEPS = {
    '23.7.2.8.2': ('metal_geometry', ('backendAllocateGeometry', 'backendAllocateDeclaration')),
    '23.7.2.8.3': ('metal_programs', ('backendAllocateProgram', 'backendProgramSource')),
    '23.7.2.8.4': ('metal_pixels', ('backendMip', 'backendSurfacePixels', 'backendCopyTexture', 'backendTransfer')),
}


def check_storage_units(target, complete, inputs, objects, symbols):
    units = [spec for step, spec in STORAGE_STEPS.items() if step in complete]
    if '4.1' in complete:
        units.extend([
            ('metal_state', ('backendApplyState', 'backendReadState', 'backendAllocateSnapshot')),
            ('metal_scene', ('backendSubmit', 'fo2DrawScene')),
            ('metal_presentation', ('fo2render::openSession', 'fo2render::backendDisplayProfile')),
        ])
    if '4.2' in complete:
        units.append(('command_consumer', ('fo2render::fifo::Consumer::run', 'fo2render::fifo::Consumer::exec')))
    if '4.3' in complete:
        units.append(('metal_pixel_input', ('backendAllocateTexture', 'backendAllocateSurface',
                                             'backendPixelInfo', 'backendMapPixels', 'backendCaptureFrame')))
    for unit, entrypoints in units:
        if unit not in objects or unit not in inputs:
            raise ValueError(f'{target} missing compiler or link evidence for {unit}')
        if inputs[unit]:
            raise ValueError(f'{target} legacy headers in {unit}: {inputs[unit]}')
        exports = symbols(unit, '-gUj')
        for name in entrypoints:
            parts = name.split('::')
            prefix = '__ZN' if len(parts) > 1 else '__Z'
            prefix += ''.join(f'{len(part)}{part}' for part in parts)
            if not any(s.startswith(prefix) for s in exports):
                raise ValueError(f'{target} missing {name} in {unit}')
        forbidden = ('fo2guest', 'D3D', 'GraphicsObject', 'DeviceHandle', 'backendProgramData')
        if unit == 'command_consumer':
            forbidden += ('__ZN2rt', 'requestGuestRuntimeStop', 'backendSnapshot', 'backendPipelineResource')
            if not any(s.startswith('__ZN9fo2render4fifo8Consumer3runE') for s in
                       exports & symbols(STREAM, '-guj')):
                raise ValueError(f'{target} producer does not start the native worker')
        stale = sorted(s for s in exports | symbols(unit, '-guj') if any(t in s for t in forbidden))
        if stale:
            raise ValueError(f'{target} guest ABI symbols in {unit}: {stale}')
        print(f'{target}: verified native storage in {unit}')


def current(target, directory, complete=()):
    report = audit(target, directory)
    edges = set()
    for pair, symbols in report['provider_edges'].items():
        caller, provider = (Path(s).stem for s in pair.split(' -> '))
        edges.update((target, caller, provider, s) for s in symbols)
    # The target audit deliberately omits references within the removal pair.
    objects = {Path(p).stem: Path(p) for p in report['link_inputs'] if p.endswith('.o')}
    def symbols(name, option):
        return set(subprocess.check_output(['nm', option, objects[name]], text=True).splitlines())

    if '4.4' in complete and report['compatibility']:
        raise ValueError(f"{target} compatibility dependencies: {report['compatibility']}")
    if '4.3' in complete:
        if not {'state_input', 'guest_runtime'} <= objects.keys():
            raise ValueError(f'{target} missing input modules')
        for header in ('graphics_abi.h', 'graphics_handles.h', 'backend_compat.h'):
            unexpected = set(report['compatibility_users'].get(header, [])) - {
                'metal_fixtures.cpp', 'command_stream.cpp'}
            if unexpected:
                raise ValueError(f'{target} unexpected {header} users: {sorted(unexpected)}')
    check_storage_units(target, complete, report['storage_inputs'], objects, symbols)
    if '23.7.2.6.3' in complete or FIXTURES in objects:
        with LEDGER.open(newline='') as source:
            rows = list(csv.DictReader(source))
        exports = {name: symbols(name, '-gUj') for name in (STREAM, 'metal_state', 'metal_scene', 'command_consumer', 'renderer')
                   if name in objects}
        check_command_exports(target, rows, complete, exports)
        if '4.4' not in complete and ('23.7.2.7' in complete or FIXTURES in objects):
            pixels = '4.3' in complete or not complete
            check_fixture_links(target, rows, objects, symbols, pixels)
            edges.update(e for e in fixture_edges(rows, pixels) if e[0] == target)

    if STREAM in objects:
        if PAIR[0] in objects:
            raise ValueError('Both guest command producers linked')
        # The target audit already includes command_stream -> metal_adapter.
        # Also count every reverse reference, even though its provider is new.
        pairs = [(PAIR[1], STREAM)]
        with TRANSITIONS.open(newline='') as source:
            tables = {r['symbol'] for r in csv.DictReader(source) if r['provider'] == PAIR[0]}
        if tables & symbols(STREAM, '-gUj'):
            raise ValueError('Temporary producer table still exported')
    else:
        pairs = [PAIR, PAIR[::-1]]
    for caller, provider in pairs:
        if caller in objects and provider in objects:
            shared = symbols(caller, '-guj') & symbols(provider, '-gUj')
            edges.update((target, caller, provider, s) for s in shared)
    return edges


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('macos', type=Path)
    parser.add_argument('iphone15', type=Path)
    with LEDGER.open(newline='') as source:
        rows = list(csv.DictReader(source))
    steps = sorted({row['step'] for row in rows}, key=lambda step: tuple(map(int, step.split('.'))))
    index = steps.index('23.7.2.6')
    steps[index:index] = COMMAND_STEPS
    steps.extend(STORAGE_STEPS)
    steps.extend(('4.1', '4.2', '4.3', '4.4', '5.4'))
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--through', choices=steps, help='Require exactly the removals up to this step')
    mode.add_argument('--exact', action='store_true', help='Require the original baseline including removed edges')
    args = parser.parse_args()
    expected = baseline(rows)
    complete = []
    required = expected
    if args.through:
        complete = steps[:steps.index(args.through) + 1]
        original, active = step_edges(rows, complete)
        required = original | active
        for edge in sorted(active):
            print('Temporary dependency:', *edge)
    if '4.4' not in complete and ('23.7.2.7' in complete or (not args.exact and not args.through)):
        required = required | fixture_edges(rows, '4.3' in complete or not complete)
    actual = set()
    for target in ('macos', 'iphone15'):
        edges = current(target, getattr(args, target), complete)
        actual.update(edges)
        edges = {e for e in edges if FIXTURES not in e[1:3]}
        pair = (STREAM, PAIR[1]) if any(STREAM in e[1:3] for e in edges) else PAIR
        external = {s for _, c, _, s in edges if c not in pair}
        internal = {s for _, c, _, s in edges if c in pair}
        print(f'{target}: {len(external)} external, {len(internal)} internal, '
              f'{len(external | internal)} distinct symbols')
    for edge in sorted(actual - required):
        print('Still linked:' if edge in expected else 'Unclassified:', *edge)
    # Compare against the identity of the original caller so the queue
    # extraction cannot earn credit for renaming a live dependency.
    original = {STREAM: PAIR[0], FIXTURES: PAIR[1]}
    removed = expected - {(t, original.get(c, c), original.get(p, p), name)
                          for t, c, p, name in actual}
    print(f'{len(removed)} retired caller/provider references across both builds')
    if args.exact or args.through:
        for edge in sorted(required - actual):
            print('Missing:', *edge)
    if actual - required or ((args.exact or args.through) and actual != required):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
