#!/usr/bin/env python3
"""Exercise the native macOS player in isolated game directories."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time

from prepare_scene import prepare_scene
from prepare_test_scenario import ROOT, prepare, prepare_seed

CASES = {
    'rocket': ('timberlands', dict(FO2_TEST_ROCKET='1', FO2_SCENE_DRIVE='1', FO2_SCENE_RESET_CAPTURE='1')),
    'derby': ('water-derby', dict(FO2_TEST_SCENE='derby-puddle', FO2_SCENE_DRIVE='1',
                                 FO2_CAR_PROBE_MOTION_CAPTURE='1')),
    'impact': ('water-derby', dict(FO2_TEST_SCENE='derby-puddle', FO2_SCENE_DRIVE='1',
                                  FO2_CAR_PROBE_MOTION_CAPTURE='1')),
    'stunt': ('stone-skipping', dict(FO2_TEST_SCENE='stone-skipping')),
}


POOL_PASSES = ('graph-water-surface', 'graph-water-trace', 'graph-water-composite')
POOL_EDGES = ('draw -> water-z (RAW)', 'water-z -> draw (RAW)',
              'draw -> water-color (RAW)', 'water-color -> draw (RAW)')


def check_pool_graph(tags, edges):
    # Stone Skipping has one pool per frame, with separate depth and color copies.
    pools = tags.get('graph-pool', 0)
    return (pools > 0 and tags.get('graph-water-copy') == 2 * pools
            and all(tags.get(tag) == pools for tag in POOL_PASSES)
            and all(edges.get(edge) == pools for edge in POOL_EDGES))


def check_gpu(text, disable_bc, rt=False):
    rows = re.findall(r'\[FO2 GPU\] bc123=([01]) astc4x4=([01]) rt_api=([01]) unified=[01] '
                      r'max_buffer=([1-9]\d*) use_bc=([01]) allow_astc=([01])', text)
    # RT inspects materials on the CPU and requires uncompressed textures.
    valid = bool(rows) and all((not rt or api == '1') and
                               int(use) == (int(bc) and not disable_bc and not rt) and
                               int(allow) == (int(astc) and not rt)
                               for bc, astc, api, _, use, allow in rows)
    return valid, valid and rows[-1][4] == '1'


def rt_frames(text):
    # The developer player has no production STRICT windows. Require a
    # completed same-frame trace with geometry, secondary rays and hits.
    return [int(frame) for frame in re.findall(
        r'\[FO2 RT WATER\] frame=(\d+) same-frame, triangles=[1-9]\d*, [1-9]\d*x[1-9]\d* rays: '
        r'secondary=[1-9]\d* hit=[1-9]\d* ', text)]


def check_rt_raster(text, loops, case, *, pause=False):
    from scene_producer_audit import check_producer, check_visibility, native_sorts, producer_samples
    from scene_loop_audit import check_standalone
    samples = producer_samples(text)
    posts = re.findall(r'\[FO2 POST\] calls=(\d+) bypassed=(\d+) retained=(\d+)', text)
    sources = re.findall(r'\[FO2 RT POPULATION\] frame=.*? source=(\w+)', text)
    return {
        'RT native visibility': check_visibility(text, samples) and check_producer(samples, case),
        'RT native population source': bool(sources) and set(sources) == {'native'},
        'RT native sort': bool(native_sorts(text)),
        'RT native post': bool(posts) and all(total == skipped and retained == '0'
                                              for total, skipped, retained in posts),
        'RT native passes': not loops['guest'] and (loops['dependencies'] or {}).get('guestGroups') == 0 and
                            check_standalone(loops, case, pause=pause),
        'RT visible paint': bool(re.search(r'\[FO2 RT SCENE\].*?car_pixels=[1-9]', text)),
    }


def check_submissions(text):
    return {
        'strict draws': '[FO2 STRICT DROP]' not in text and not re.search(r'\[FO2 STRICT\].*?dropped=[1-9]', text),
        'frontend draws': not re.search(r'\[FO2 FRONTEND\].*?rejected=[1-9]', text),
        'scene submissions': '[FO2 SCENE REJECT]' not in text and 'restoring guest pass loop' not in text,
    }


def check_native_materials(text):
    # Only older players and the compiler log a guest DLL handle.
    modules = re.findall(r'host imports, module=([0-9a-fA-F]+)', text)
    rows = re.findall(r'\[FO2 FX\] source=\d+ program=\d+ object=([0-9a-fA-F]+) prepared=(\d+)', text)
    return (bool(rows) and all(int(handle, 16) == 0 for handle in modules)
            and all(int(obj, 16) != 0 and ready == '1' for obj, ready in rows))


def check_dispatches(frames, calls):
    return all(frames.get(phase, 0) > 0 for phase in ('frontend', 'race')) and not any(calls.values())


def check_direct_uploads(text, storage):
    uploads = re.findall(r'\[FO2 D3DX\] (\S+) src=.*? upload=(\w+)', text)
    return (storage is not None and storage.get('surfaces') == 0 and
            any(route == 'native' for route, _ in uploads) and
            all(dst == 'mip' and route in ('native', 'native-cache', 'native-blocks')
                for route, dst in uploads))


def direct_mip_writes(text):
    """Count complete windows across startup and play, including repeated writes."""
    keys = ('mipBegins', 'mipEnds', 'orderedMaps', 'mipReads', 'pinnedMips',
            'pinnedBytes', 'copiedMips', 'rects', 'uploads')
    totals = dict.fromkeys(keys, 0)
    rows = re.findall(r'\[FO2 RESOURCES\] ([^\n]*)', text)
    for row in rows:
        values = dict(re.findall(r'(\w+)=(\d+)', row))
        if not all(key in values for key in keys):
            return None
        for key in keys:
            totals[key] += int(values[key])
    if not rows or values.get('openRects') != '0' or totals['rects'] or totals['uploads']:
        return None
    if not totals['mipBegins'] or totals['mipBegins'] != totals['mipEnds']:
        return None
    # The standard scenarios include repeated video writes. A regression
    # to ordered mapping can still have balanced direct begin/end calls.
    if totals['orderedMaps'] or totals['mipEnds'] != totals['pinnedMips'] + totals['copiedMips']:
        return None
    if not totals['pinnedMips'] or not totals['pinnedBytes'] or totals['mipReads'] > totals['mipEnds']:
        return None
    return totals


def direct_texture_operations(text):
    """Include startup and frontend windows, where texture creation and copies occur."""
    keys = ('levelCounts', 'extents', 'textureCopies', 'queries', 'copies')
    totals = dict.fromkeys(keys, 0)
    for row in re.findall(r'\[FO2 SURFACES\] ([^\n]*)', text):
        values = dict(re.findall(r'(\w+)=(\d+)', row))
        if not all(key in values for key in keys):
            return None
        for key in keys:
            totals[key] += int(values[key])
    if not totals['levelCounts'] or not totals['textureCopies'] or totals['queries'] or totals['copies']:
        return None
    return totals


def check_mip_targets(totals):
    # The standard race passes must bind real views without querying guest
    # surface handles. Cube faces are a subset of the direct binds.
    binds = totals.get('mipTargets', 0)
    return binds > 0 and totals.get('levels') == 0 and 0 <= totals.get('cubeTargets', -1) <= binds


def check_group_fifo(totals, fifo_baseline):
    if fifo_baseline:
        return (totals.get('singles', 0) > 0 and totals.get('inheritedGeometry') == 0 and
                not any(totals[k] for k in ('groups', 'groupPackets', 'groupSteps', 'groupDraws',
                                             'groupUploads', 'groupMaterials', 'objects')))
    steps = totals['groupSteps']
    return (0 < totals['groups'] <= totals['groupPackets'] < steps and totals['groupDraws'] > 0 and
            totals['groupDraws'] + totals['groupUploads'] + totals['groupMaterials'] <= steps)


def check_registers(text, stunt, verify):
    rows = re.findall(r'\[FO2 REGISTERS\] transforms=(\d+) vector=(\d+) rejected=(\d+) '
                      r'verified=(\d+) mismatch=(\d+) stunt=(\d+)(?: groupChecked=(\d+))?', text)
    total = 0
    for row in rows:
        transforms, vector, rejected, verified, mismatch, count, group = (int(v or 0) for v in row)
        # Only the lifted path can verify Stunt.
        if rejected or mismatch or group > transforms + vector or \
                verified + group != (transforms + vector + count if verify else 0):
            return False
        total += count
    return bool(rows) and len(rows) == text.count('[FO2 REGISTERS]') and (not stunt or total > 0)


def check_material_registers(text, verify):
    rows = re.findall(r'\[FO2 MATERIAL REGISTERS\] vs=(\d+) ps=(\d+) light=\d+ tint=\d+ '
                      r'declined=(\d+) verified=(\d+) mismatch=(\d+) groupChecked=(\d+)', text)
    for row in rows:
        vs, ps, declined, verified, mismatch, group = map(int, row)
        if declined or mismatch or ps > vs or verified + group != (vs if verify else 0):
            return False
    return bool(rows) and len(rows) == text.count('[FO2 REGISTERS]') == text.count('[FO2 MATERIAL REGISTERS]')


def check_track_geometry(text):
    rows = re.findall(r'\[FO2 TRACK\] format=FTG1 found=(\d+) surfaces=(\d+) '
                      r'eligible=(\d+) native=(\d+) compared=(\d+)', text)
    return bool(rows) and all(found == 1 and 0 < eligible == native == compared <= total
                              for found, total, eligible, native, compared in
                              (map(int, row) for row in rows))


def check_model_parser(text, files, reference):
    closed = text.count('[FO2 MODEL CONSTRUCTOR]')
    paths = text.count(' storage=fac1 path=')
    if not files:
        return False
    if not reference:
        return (paths == closed == files and
                text.count('[FO2 MODEL CONSTRUCTOR] entry=0058d1d0 closed=1') == files and
                '[FO2 MODEL VERSION]' not in text and '[FO2 MODEL FALLBACK]' not in text)
    if closed or paths:
        return False
    versions = re.findall(r'\[FO2 MODEL VERSION\] file=([0-9a-f]+) version=00020000 direct=([01])', text)
    fallbacks = re.findall(r'\[FO2 MODEL FALLBACK\] file=([0-9a-f]+) section=(\w+) position=(\d+) strict=([01])', text)
    if len(versions) != files or any(direct != '0' for _, direct in versions):
        return False
    # The reference pass deliberately reads each header via the window.
    # An unprepared file would escape the existing per-FAC1 counters.
    headers = [file for file, section, pos, _ in fallbacks if section == 'header' and pos == '0']
    return (headers == [file for file, _ in versions] and
            all(section != 'unprepared' and strict == '0' for _, section, _, strict in fallbacks))


def check_model_access(text, files, reference):
    tables = text.count('[FO2 MODEL TABLES]')
    reads = text.count('[FO2 MODEL READ]')
    if not files:
        return False
    if not reference:
        return (tables == files == text.count('[FO2 MODEL TABLES] format=FMD1 ') and
                reads == 0 and '[FO2 MODEL HEADER]' not in text)
    rows = re.findall(r'\[FO2 MODEL READ\] raw=(\d+) window=(\d+) words=(\d+)', text)
    return (not tables and len(rows) == reads == files and
            all(int(raw) and window == raw and words == '0' for raw, window, words in rows))


def check_model_builds(text, reference):
    expected = re.findall(r'\[FO2 MODEL FILE\].* streams=(\d+) materials=(\d+)', text)
    built = re.findall(r'\[FO2 MODEL BUILD\] (materials|streams)=(\d+)', text)
    nodes = re.findall(r'\[FO2 MODEL FILE\].* nodes=(\d+),(\d+),(\d+)', text)
    sections = re.findall(r'\[FO2 MODEL BUILD\] nodes=(\d+) count=(\d+)', text)
    if reference:
        return not built and not sections
    if len(nodes) != len(expected) or sections != [(str(k), n) for row in nodes
                                                    for k, n in enumerate(row) if int(n)]:
        return False
    return bool(expected) and built == [row for streams, materials in expected
                                        for row in (('materials', materials), ('streams', streams))]


def check_model_arrays(text, reference):
    if reference:
        return '[FO2 MODEL ARRAY]' not in text and '[FO2 MODEL DELETE]' not in text
    surfaces = re.findall(r'\[FO2 MODEL SURFACES\] mode=direct count=(\d+)', text)
    nodes = re.findall(r'\[FO2 MODEL FILE\].* nodes=(\d+),(\d+),(\d+)', text)
    if not nodes or len(nodes) != len(surfaces):
        return False
    expected = [(str(k), n, '4' if k < 2 else '16')
                for count, row in zip(surfaces, nodes)
                for k, n in enumerate((count, *row)) if int(n)]
    arrays = re.findall(r'\[FO2 MODEL ARRAY\] section=(\d+) count=(\d+) prefix=(\d+)', text)
    deleted = re.findall(r'\[FO2 MODEL DELETE\] section=(\d+) cycles=(\d+)', text)
    return arrays == expected and sorted(deleted) == [(k, '3') for k in sorted({a[0] for a in expected})]


def buffer_windows(text, pooled):
    rows = re.findall(r'\[FO2 BUFFERS\] frame=(\d+) racing=(\d) pooled=(\d) creates=(\d+) '
                      r'pages=(\d+) reused=(\d+) bytes=(\d+) hits=(\d+) saved=(\d+)', text)
    previous = None
    windows = []
    for row in rows:
        frame, racing, enabled, *counts = map(int, row)
        if enabled != pooled:
            return []
        if racing and previous == frame-120:
            windows.append(counts)
        previous = frame if racing else None
    return windows


def geometry_windows(text, label="GEOMETRY"):
    previous = None
    windows = []
    for frame, racing, fields in re.findall(rf'\[FO2 {re.escape(label)}\] frame=(\d+) racing=(\d) ([^\n]+)', text):
        frame = int(frame)
        if racing == '1' and previous == frame-120:
            windows.append({k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', fields)})
        previous = frame if racing == '1' else None
    return windows


def recovery_pack(source, destination):
    """Hide optional HotDDS entries in a private copy. Keep required model tables."""
    from prepare_content import read_directory, HEADER, ENTRY, HOT_DDS, digest
    with source.open('rb') as original:
        entries = read_directory(original)
        start = original.tell() - len(entries) * ENTRY.size
    directory = b''.join(ENTRY.pack(*key, sha, offset, size)
                         for key, (offset, size, sha) in entries.items() if key[0] != HOT_DDS)
    count = len(directory) // ENTRY.size
    if count == len(entries):
        raise ValueError('Recovery requires optional HotDDS entries')
    shutil.copyfile(source, destination)
    with destination.open('r+b') as out:
        out.seek(start)
        out.write(directory)
        out.truncate()
        out.seek(0)
        out.write(HEADER.pack(b'FAC1', count, digest(directory)))


def capture_complete(session):
    records = list(session.glob('ssr-inspect/slot-*/inspection.json'))
    for path in records:
        meta = json.loads(path.read_text())
        pixels = meta['width'] * meta['height']
        view = path.parent / 'motion-view.f32'
        if not view.is_file() or view.stat().st_size != 128:
            return False
        if not (session / f"frame-{meta['frame']}.ppm").is_file():
            return False
        for layer, stride in [('scene-hdr.rgba16f', 8), ('motion.rg16f', 4), ('opaque-depth.f32', 4)]:
            data = path.parent / layer
            if not data.is_file() or data.stat().st_size != pixels * stride:
                return False
    return bool(records)


def check_throttle(text):
    """Match the scripted key interval to full throttle on the human car."""
    keys = re.findall(r'\[FO2 THROTTLE\] frame=(\d+) held=([01])', text)
    if len(keys) != 2 or [held for _, held in keys] != ['1', '0']:
        return False
    down, up = (int(frame) for frame, _ in keys)
    # The physics and host threads can observe the same Present counter.
    # A pause or exit can stop physics before the key is released.
    inputs = re.findall(r'\[FO2 THROTTLE INPUT\] frame=(\d+) tick=(\d+) human=([0-9a-f]{8}) '
                        r'car=([0-9a-f]{8}) full=1\b', text)
    return any(down <= int(frame) <= up and int(tick) and int(player, 16) and int(car, 16)
               for frame, tick, player, car in inputs)


def rocket_reset_checks(text):
    """Distinguish a manual reset from an automatic recovery or an unrelated fade."""
    keys = [(int(f), held) for f, held in re.findall(r'\[FO2 RESET\] frame=(\d+) held=([01])', text)]
    decisions = re.findall(r'\[FO2 RESET DECISION\] frame=(\d+) stage=(\w+) player=(\d+) mode=\d+ active=(\d+)', text)
    # stdout and stderr can arrive out of order. Use the present counters.
    accepted = set()
    if len(keys) == 2 and keys[0][1] == '1' and keys[1][1] == '0':
        down, up = keys[0][0], keys[1][0]
        events = {(int(f), stage, player, active) for f, stage, player, active in decisions}
        for frame, stage, player, active in events:
            if stage != 'requested' or active != '0' or not down <= frame <= up:
                continue
            if (frame, 'input', player, '0') in events:
                accepted.update(f for f, kind, owner, state in events
                                if kind == 'accepted' and owner == player and state == '1' and frame <= f <= up)
    draws = [int(f) for f in re.findall(r'\[FO2 FADE\] frame=(\d+) grouped=1', text)]
    windows = [int(f) for f in re.findall(r'\[FO2 LIT\] frame=(\d+).*faded_paint=[1-9].*faded_driver=[1-9]', text)]
    fade = any(start <= draw < end <= draw + 300 for start in accepted for draw in draws for end in windows)
    return dict(reset=bool(accepted), fade=fade)


def profile_aa_counts(text, ready):
    counts = dict(smaa=0, taa=0, metalfx=0)
    pattern = r'\[FO2 NATIVE\] frame=(\d+) .*? smaa=(\d+) taa=(\d+) metalfx=(\d+)'
    for frame, *values in re.findall(pattern, text):
        if int(frame) >= ready + 120:
            for name, value in zip(counts, values):
                counts[name] += int(value)
    return counts


def run_case(name, player, output, verify_content=False, *, audit_graphics=None, audit_loops=False, audit_rt=False, buffers=None,
             pass_inventory=None, post_heap_baseline=False, frame_heap_baseline=False, profile=False, profile_cap=60, profile_size="960x540", trace_content=False, cold_surfaces=False,
             batch_baseline=False, sort_opaque=False, cull_baseline=False, static_baseline=False,
             index_baseline=False, stream_baseline=False, quad_baseline=False,
             gather_baseline=False, material_baseline=False, fifo_baseline=False, small_fifo=False, sync_surface_locks=False,
             texture_memory=None, intro=False, disable_bc=False, pause=False, stunt_drive=False, content_pack=None, require_astc=False, recovery=False, capture_layers=False, transition=None, guest_post=False,
             profile_passes=False, profile_ssr=False, profile_capture=False, profile_aa=None):
    from scene_loop_audit import PROJECTOR_CASES
    level, settings = ('', {}) if name == 'garage' else CASES[name]
    session = output / name
    session.mkdir()
    status = session / 'scenario.json'
    log = session / 'session.log'
    # Keep only logs and captures after the child exits. Archives can be several GiB.
    with tempfile.TemporaryDirectory(dir=session) as folder:
        root = Path(folder)
        game = prepare(ROOT / 'gamedata', root, ROOT / 'work/metal/scenarios/auto-race/seed')
        if name in ('derby', 'impact'):
            grid = 'derby-impact' if name == 'impact' else 'derby-puddle'
            prepare_scene(ROOT / f'scripts/scenes/{grid}.json', game,
                          source_archive=ROOT / 'gamedata/data.bfs')
        env = {k: v for k, v in os.environ.items() if not k.startswith(('FO2_', 'NFSU2_'))}
        # Keep the game's audio callbacks running without opening the system output.
        env.update(settings, SDL_AUDIODRIVER='dummy', FO2_METAL_SESSION_DIR=str(root), FO2_SCENARIO_STATUS=str(status),
                   FO2_TEST_SCENARIO='auto-race', FO2_TEST_LEVEL=level, FO2_REFLECTION_MODE='standard',
                   FO2_SKIP_LOGO='1', FO2_SKIP_INTRO='1', FO2_SCREENSHOT_DIR=str(session),
                   FO2_SCENE_STATS='1', FO2_SCENE_INVENTORY='1', FO2_VERIFY_MATERIALS='1',
                   FO2_D3DX_TRACE='1', FO2_RENDER='960x540', NFSU2_SCREEN='960x540')
        if guest_post:
            env['FO2_SCENE_DIRECT_POST'] = '0'
        if transition:
            env['FO2_TEST_TRANSITION'] = transition
        if recovery:
            recovery_pack(player.with_name('fo2-content.bin'), root / 'recovery.bin')
            env.update(FO2_CONTENT_PACK=str(root / 'recovery.bin'), FO2_CONTENT_TRACE='1')
        if capture_layers:
            env.update(FO2_CAPTURE_LAYERS='1', FO2_SCENE_MOTION='1')
        if frame_heap_baseline:
            env['FO2_FRAME_HEAP_BASELINE'] = '1'
        if post_heap_baseline:
            env['FO2_POST_HEAP_BASELINE'] = '1'
        if pass_inventory:
            env['FO2_PASS_INVENTORY'] = '1'
            if pass_inventory == 'ssr':
                env['FO2_REFLECTION_MODE'] = 'ssr'
            if pass_inventory == 'cube':
                env.update(FO2_SCENE_CUBE='1', FO2_SCENE_MOTION='1')
            if pass_inventory == 'taa':
                env['FO2_SCENE_TAA'] = '1'
            if pass_inventory == 'fx':
                env['FO2_SCENE_METALFX'] = '1'
            if pass_inventory == 'direct':
                env.update(FO2_SCENE_SMAA='0', FO2_SCENE_AUTO_EXPOSURE='0', FO2_SCENE_BLOOM='0')
        if profile:
            env.update(FO2_FRAME_PROFILE='1', FO2_FRAME_LOG='1', FO2_RENDER=profile_size)
            if profile_capture:
                env['FO2_PROFILE_CAPTURE'] = '1'
            else:
                env.update(FO2_RT_GEOMETRY_CAPTURE='0', FO2_RT_WATER_CAPTURE='0')
            if profile_ssr:
                env['FO2_REFLECTION_MODE'] = 'ssr'
            if profile_aa:
                env.update(FO2_SCENE_TAA='1' if profile_aa == 'taa' else '0',
                           FO2_SCENE_METALFX='1' if profile_aa == 'metalfx' else '0')
                if profile_ssr:
                    env['FO2_SSR_MATERIALS'] = '1'
            if profile_passes:
                env['FO2_PASS_PROFILE'] = '1'
            if profile_cap > 60:
                env['FO2_PROFILE_NO_VSYNC'] = '1'
            env.pop('FO2_VERIFY_MATERIALS', None)
        if stunt_drive and name == 'stunt':
            env.update(FO2_SCENE_DRIVE='1', FO2_SCENE_BRAKE_CAPTURE='1')
        if pause:
            env['FO2_TEST_PAUSE'] = '1'
        if intro:
            env.update(FO2_SKIP_LOGO='0', FO2_SKIP_INTRO='0')
        if sort_opaque:
            env['FO2_SORT_OPAQUE'] = '1'
        if sync_surface_locks:
            env['FO2_ASYNC_SURFACE_LOCKS'] = '0'
        if small_fifo:
            env['FO2_QUEUE_BITS'] = '10'
        if fifo_baseline:
            env['FO2_FIFO_BASELINE'] = '1'
        if buffers:
            env['FO2_BUFFER_STATS'] = '1'
            if material_baseline:
                env['FO2_MATERIAL_BASELINE'] = '1'
            if gather_baseline:
                env['FO2_GATHER_BASELINE'] = '1'
            if cull_baseline:
                env['FO2_CULL_BASELINE'] = '1'
            if quad_baseline:
                env['FO2_QUAD_BASELINE'] = '1'
            if stream_baseline:
                env['FO2_STREAM_BASELINE'] = '1'
            if index_baseline:
                env['FO2_INDEX_BASELINE'] = '1'
            if static_baseline:
                env['FO2_STATIC_BASELINE'] = '1'
            if batch_baseline:
                env['FO2_BATCH_BASELINE'] = '1'
            if buffers == 'baseline':
                env['FO2_BUFFER_BASELINE'] = '1'
        if texture_memory:
            env['FO2_TEXTURE_STATS'] = '1'
            if texture_memory == 'eager':
                env['FO2_EAGER_TEXTURES'] = '1'
        if content_pack:
            env['FO2_CONTENT_PACK'] = str(content_pack.resolve())
        if disable_bc:
            env['FO2_DISABLE_BC'] = '1'
        if audit_rt:
            env.update(FO2_NATIVE_SCENE='1', FO2_SCENE_HDR='1', FO2_REFLECTION_MODE='rt', FO2_RT_WATER='1', FO2_RT_CAR_SCENE='1',
                       FO2_DEBUG_VIEW='ssr', FO2_WATER_LEGACY_CUBE='0', FO2_SSR_MATERIALS='1')
            env.pop('FO2_VERIFY_MATERIALS', None)
        if audit_loops or audit_rt or (name == 'garage' and audit_graphics == 'player'):
            env['FO2_AUDIT_LOOPS'] = '1'
        if audit_loops and name in PROJECTOR_CASES:
            env['FO2_AUDIT_PROJECTORS'] = '1'
        if audit_graphics:
            env['FO2_FRAME_PHASES'] = '1'
            env['FO2_D3D9_INVENTORY'] = '1'
            if audit_graphics == 'registers':
                env['FO2_EFFECT_EVAL'] = 'verify'
            if audit_graphics in ('player', 'registers'):
                # Player runs keep lazy program creation even for Box4.
                env.pop('FO2_VERIFY_MATERIALS', None)
        if cold_surfaces:
            env['FO2_STARTUP_SURFACE_CACHE_DIR'] = str(root/'cold-surfaces')
        if trace_content:
            env['FO2_CONTENT_TRACE'] = '1'
        if verify_content:
            env.update(FO2_VERIFY_CONTENT='1', FO2_CONTENT_TRACE='1')
            if name == 'impact':
                player = player.with_name('fo2-model-reference')
                if not player.is_file():
                    raise RuntimeError('Rebuild with build_macos.py --production for model comparison')
                env['FO2_COMPARE_MODEL_SURFACES'] = '1'
                env['FO2_COMPARE_MODEL_STREAMS'] = '1'
                env['FO2_COMPARE_MODEL_MATERIALS'] = '1'
                env['FO2_COMPARE_MODEL_OBJECTS'] = '1'
                env['FO2_COMPARE_MODEL_SCALARS'] = '1'
            else:
                env['FO2_STRICT_MODELS'] = '1'
                env['FO2_VERIFY_MODEL_ARRAYS'] = '1'
        with log.open('wb') as stream:
            process = subprocess.Popen([player, game, '--windowed', f'--cap={profile_cap}'], env=env,
                                       stdout=stream, stderr=subprocess.STDOUT)
            deadline = time.monotonic() + 195
            ready = False
            try:
                while process.poll() is None and time.monotonic() < deadline:
                    time.sleep(.25)
                    if name == 'garage':
                        if not ready and b'[FO2 SCENARIO] step 8/8: confirm' in log.read_bytes():
                            ready = True
                            deadline = time.monotonic() + 3
                        continue
                    if not ready and status.exists():
                        try:
                            result = json.loads(status.read_text())
                        except json.JSONDecodeError:
                            continue
                        if result.get('state') != 'ready' or result.get('test_level') != (level or 'default'):
                            break
                        ready = True
                        deadline = time.monotonic() + 17
                completed = ready and process.poll() is None and time.monotonic() >= deadline
            finally:
                if process.poll() is None:
                    process.terminate()
                    try:
                        process.wait(timeout=10)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()
    text = log.read_text(errors='replace')
    refusal = re.search(r'\[FO2 GROUP FAILURE\].*', text)
    if refusal:
        # A first-view refusal can precede every complete loop window.
        print(f'{name}: {refusal.group()}', flush=True)
        return False
    windows = re.findall(r'\[FO2 STRICT\] frame=(\d+) frames=120 dropped=(\d+)', text)
    reports = text.count('[FO2 STRICT DROP]')
    gpu_valid, bc_enabled = check_gpu(text, disable_bc, audit_rt)
    checks = {
        'GPU texture policy': gpu_valid,
        'silent audio': 'SDL audio driver: dummy' in text and 'SDL2 stereo float audio started:' in text,
        'scenario': completed and process.returncode == 0,
        **check_submissions(text),
        'native materials': check_native_materials(text),
        'native post': '[FO2 POST] Native HDR did not start' not in text,
        'program comparison': not re.search(r'\[FO2 GROUPS\].*mismatches=[1-9]', text),
        'runtime': '[FO2 CRASH]' not in text and 'Guest integration boundary:' not in text
                   and '[FO2 MODEL ERROR]' not in text,
    }
    if guest_post:
        passes = re.findall(r'\[FO2 PROJECTED POST\] program=(\d+) stride=(\d+) samples=(\d+)', text)
        checks['projected post'] = (len({p for p, _, _ in passes}) >= 7 and
                                    {stride for _, stride, _ in passes} == {'24', '48'})
        print(f'{name}: projected post programs={passes}', flush=True)
    if transition:
        steps = re.findall(r'\[FO2 TRANSITION\] step=(\d+) frame=(\d+) menu=(\d) race=(\d) visible=(\d)', text)
        checks['menu sequence'] = (len(steps) == 7 and steps[0][2:] == ('0', '1', '1')
                                   and all(step[2:] == ('1', '0', '1') for step in steps[1:4])
                                   and steps[-1][2:] == (('1', '0', '0') if transition == 'exit' else ('0', '1', '1')))
        print(f'{name}: {transition} samples={steps}', flush=True)
    if recovery:
        checks['BFS recovery'] = ('[FO2 HOT DDS]' not in text and
                                  bool(re.search(r'\[FO2 BFS TEXTURE\].* compressed=1 ', text)))
    if capture_layers:
        checks['matched layer captures'] = capture_complete(session)
    if profile and completed:
        from frame_profile import summarize_frames
        report = summarize_frames(text, result['frame'], tuple(map(int, profile_size.split('x'))))
        report['cap'] = profile_cap
        if profile_aa:
            counts = profile_aa_counts(text, result['frame'])
            report['aa'] = dict(requested=profile_aa, counts=counts)
            checks['requested AA active'] = counts[profile_aa] == sum(counts.values()) > 0
        report['capture']['requested'] = profile_capture
        screenshots = len(list(session.glob('frame-*.ppm')))
        report['capture']['screenshots'] = screenshots
        if profile_capture:
            checks['diagnostic captures'] = screenshots > 0 and report['capture']['total'] > 0
        else:
            checks['capture-free profile'] = not (screenshots or report['capture']['total'] or
                                                  (session / 'ssr-inspect').exists())
        presentation = report.get('presentation')
        if presentation:
            print(f"{name}: screenshots={screenshots} drawable attempts={presentation['attempts']} "
                  f"missed={presentation['missed']} unknown={presentation['unknown']} waits>=25ms="
                  f"{sum(e['wait_ms'] >= 25 for e in presentation['stalls'])} "
                  f"max={presentation['longest']['wait_ms']:.3f} ms", flush=True)
        (session / 'profile.json').write_text(json.dumps(report, indent=2) + '\n')
        if profile_passes:
            passes = report.get('passes', {})
            checks['pass timestamps'] = bool(passes) and '[FO2 PASS]' not in text
            for label, stats in sorted(passes.items(), key=lambda item: -item[1]['fragment']['median']):
                print(f"{name}: {label} frames={stats['frames']} median encoders={stats['encoders']['median']:g} "
                      "median vertex/fragment ms "
                      f"{stats['vertex']['median']:.3f}/{stats['fragment']['median']:.3f}")
        checks['complete timings'] = report['samples'] >= max(120, .99*report['eligible'])
        if report['samples']:
            fields = ' '.join(f"{key}={report[key]['median']:.2f}/{report[key]['p95']:.2f}"
                              for key in ('wall', 'game', 'render', 'gpu', 'pace', 'drawable', 'slot'))
            print(f"{name}: {report['samples']}/{report['eligible']} frames {report['fps']:.1f} FPS "
                  f"median/p95 ms {fields}", flush=True)
    if audit_rt:
        checks['RT race rendering'] = completed and any(f >= result['frame'] + 120 for f in rt_frames(text))
    elif name != 'garage':
        checks['race rendering'] = completed and any(int(frame) >= result['frame'] + 120 for frame, _ in windows)
    if pause:
        checks['pause menu'] = '[FO2 PAUSE] open frame=' in text and '[FO2 PAUSE] resumed frame=' in text
    if intro:
        checks['startup video'] = bool(re.search(r'\[FO2 VIDEO\] decoded [1-9]', text))
    if buffers:
        windows_gpu = buffer_windows(text, buffers == 'pooled')
        checks['geometry uploads'] = bool(windows_gpu) and sum(row[3] for row in windows_gpu) > 0
        if windows_gpu:
            frames_gpu = 120*len(windows_gpu)
            creates, pages, reused, copied, hits, saved = (sum(col)/frames_gpu for col in zip(*windows_gpu))
            print(f'{name}: {buffers} per frame ({frames_gpu} frames) buffers={creates:.2f} pages={pages:.2f} '
                  f'reused={reused:.2f} geometry={copied/1024:.2f} KiB hits={hits:.2f} saved={saved/1024:.2f} KiB',
                  flush=True)
        streams = geometry_windows(text, 'STREAM')
        enabled = buffers == 'pooled' and not stream_baseline
        checks['stream residency'] = bool(streams) and len(streams) == len(windows_gpu) and all(
            row.keys() >= {'enabled', 'scene', 'other', 'served', 'uploaded', 'creates', 'hits', 'resident'} and
            row['enabled'] == int(enabled) and row['resident'] <= (8 << 20) and
            row['creates'] <= row['hits'] and row['served'] <= row['scene'] and
            bool(row['creates']) == bool(row['uploaded']) and bool(row['hits']) == bool(row['served']) and
            row['scene'] + row['other'] - row['served'] + row['uploaded'] <= gpu[3] and
            (enabled or not (row['served'] or row['uploaded'] or row['resident']))
            for row, gpu in zip(streams, windows_gpu))
        if checks['stream residency']:
            fields = ' '.join(f'{key}={sum(r[key] for r in streams)/frames_gpu/1024:.2f}'
                              for key in ('scene', 'other', 'served', 'uploaded'))
            peak = max(r['resident'] for r in streams)
            print(f'{name}: streams KiB/frame {fields} sampledResidentMax={peak/1024:.2f} KiB', flush=True)
        quads = geometry_windows(text, 'QUAD')
        compact = buffers == 'pooled' and not quad_baseline
        checks['sprite uploads'] = bool(quads) and len(quads) == len(streams) and all(
            row.keys() >= {'enabled', 'sprites', 'overlay', 'other', 'indices', 'packed', 'saved', 'reused'} and
            row['enabled'] == int(compact) and
            row['sprites'] + row['overlay'] + row['other'] + row['indices'] == stream['other'] and
            bool(row['packed']) == bool(row['saved']) and row['saved'] % 28 == 0 and
            row['saved'] // 28 * 68 <= row['sprites'] and
            (compact or not (row['packed'] or row['reused']))
            for row, stream in zip(quads, streams))
        if checks['sprite uploads']:
            fields = ' '.join(f'{key}={sum(r[key] for r in quads)/frames_gpu/1024:.2f}'
                              for key in ('sprites', 'overlay', 'other', 'indices', 'saved'))
            print(f'{name}: draw uploads KiB/frame {fields}', flush=True)
        batches = geometry_windows(text, 'BATCH')
        checks['draw batches'] = bool(batches) and len(batches) == len(windows_gpu) and all(
            row.keys() >= {'enabled', 'sceneCalls', 'scene', 'shadowCalls', 'shadow', 'sets', 'skips', 'joined', 'runs', 'indexBytes', 'indexHits', 'indexSaved', 'contiguousCalls', 'motion', 'motionCalls'} and
            row['enabled'] == int(not batch_baseline) and
            0 <= row['sceneCalls'] <= row['contiguousCalls'] <= row['scene'] and 0 <= row['shadowCalls'] <= row['shadow'] and
            0 <= row['motionCalls'] <= row['motion'] <= 15*row['motionCalls'] and
            (not batch_baseline or row['motionCalls'] == row['motion']) and
            2*row['runs'] <= row['joined'] <= row['scene'] and
            row['sceneCalls'] + row['joined'] - row['runs'] <= row['scene'] and
            bool(row['runs']) == bool(row['joined']) and
            row['indexHits'] <= row['runs'] and
            bool(row['indexHits']) == bool(row['indexSaved']) and
            bool(row['runs'] - row['indexHits']) == bool(row['indexBytes']) and
            (not index_baseline or not row['indexHits']) and
            (not (batch_baseline or static_baseline) or not row['joined']) and
            (not batch_baseline or (row['sceneCalls'] == row['scene'] and
                                    row['shadowCalls'] == row['shadow'] and not row['skips']))
            for row in batches)
        if checks['draw batches']:
            fields = ' '.join(f'{key}={sum(r[key] for r in batches)/frames_gpu:.2f}'
                              for key in ('scene', 'sceneCalls', 'shadow', 'shadowCalls', 'sets', 'skips', 'joined', 'runs', 'indexBytes', 'indexHits', 'indexSaved', 'contiguousCalls', 'motion', 'motionCalls'))
            print(f'{name}: batches per frame {fields}', flush=True)
        cull = geometry_windows(text, 'CULL')
        keys = ('objects', 'hidden', 'triangles', 'casters', 'unused', 'tiles', 'shadowTriangles')
        checks['visibility counters'] = bool(cull) and len(cull) == len(windows_gpu) and all(
            row.keys() >= set(keys) and row.get('enabled') == int(not cull_baseline) and
            row['hidden'] <= row['objects'] and row['unused'] <= row['casters'] and
            row['tiles'] <= 2*row['unused'] and
            (not cull_baseline or not any(row[k] for k in keys if k not in ('objects', 'casters')))
            for row in cull)
        if checks['visibility counters']:
            fields = ' '.join(f'{key}={sum(r[key] for r in cull)/frames_gpu:.2f}' for key in keys)
            print(f'{name}: visibility per frame {fields}', flush=True)
        gather = [dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', line))
                  for line in re.findall(r'\[FO2 GATHER\] ([^\n]+)', text)]
        if gather or gather_baseline:
            keys = ('surfaces', 'skipped', 'vertices', 'reused', 'indices', 'indexHits', 'early', 'ns')
            checks['shadow gather'] = bool(gather) and all(
                row.keys() >= set(keys) and row.get('views') == 120 and
                row.get('enabled') == int(not gather_baseline) and
                row['skipped'] <= row['surfaces'] and row['reused'] <= row['vertices'] and
                row['indexHits'] + row['early'] <= row['indices'] and
                (not gather_baseline or not any(row[k] for k in ('skipped', 'reused', 'indexHits', 'early')))
                for row in gather)
            if checks['shadow gather']:
                views = 120*len(gather)
                avg = {key: sum(row[key] for row in gather)/views for key in keys}
                fields = ' '.join(f'{key}={avg[key]:.0f}' for key in keys[:-1])
                print(f"{name}: gather per view ({views} views) {avg['ns']/1e6:.3f} ms {fields}", flush=True)
        materials = geometry_windows(text, 'MATERIAL CACHE')
        pairs = (('names', 'nameHits'), ('pipeline', 'pipelineHits'), ('depth', 'depthHits'),
                 ('sampler', 'samplerHits'), ('constants', 'constantHits'))
        checks['material reuse'] = bool(materials) and len(materials) == len(windows_gpu) and all(
            row.get('enabled') == int(not material_baseline) and
            all(0 <= row.get(hits, -1) <= row.get(total, -1) and
                (not material_baseline or row[hits] == 0) for total, hits in pairs) and
            80*row['constantHits'] <= row.get('savedBytes', -1) <= 128*row['constantHits']
            for row in materials)
        if checks['material reuse']:
            avg = {key: sum(row[key] for row in materials)/frames_gpu for key in materials[0]}
            fields = ' '.join(f'{key}={avg[hits]:.1f}/{avg[key]:.1f}' for key, hits in pairs)
            print(f"{name}: material hits/requests per frame {fields} saved={avg['savedBytes']/1024:.2f} KiB", flush=True)
        cpu = geometry_windows(text)
        keys = ('arena', 'mesh', 'matched', 'pose', 'strip', 'repair')
        zeros = ('guestZero', 'storageZero', 'registryZero')
        checks['CPU geometry counters'] = bool(cpu) and len(cpu) == len(windows_gpu) and all(
            row.keys() >= set(keys + zeros) for row in cpu)
        if checks['CPU geometry counters']:
            def kib(key):
                return sum(row[key] for row in cpu)/(120*len(cpu)*1024)
            fields = ' '.join(f'{key}={kib(key):.2f}' for key in keys)
            print(f'{name}: CPU geometry KiB/frame cleared={sum(map(kib, zeros)):.2f} {fields}', flush=True)
    if texture_memory:
        rows = re.findall(r'\[FO2 TEXMEM\] live=(\d+) peak=(\d+) raw=(\d+) rgba=(\d+) restored=(\d+) blocks=(\d+)', text)
        checks['texture counters'] = bool(rows) and int(rows[-1][1]) > 0
        if rows:
            live, peak, raw, rgba, restored, blocks = map(int, rows[-1])
            print(f'{name}: {texture_memory} CPU mip storage peak={peak/2**20:.2f} MiB live={live/2**20:.2f} MiB '
                  f'raw={raw/2**20:.2f} rgba={rgba/2**20:.2f} restored={restored} blocks={blocks}', flush=True)
        rss = re.findall(r'\[FO2 TEXMEM\].*?\bmaxrss=(\d+)', text)
        if rss:
            print(f'{name}: process peak RSS={int(rss[-1])/2**20:.2f} MiB', flush=True)
    if completed and (audit_rt or (audit_loops and audit_graphics == 'player')):
        from scene_producer_audit import pass_inputs, frame_memory
        passes = pass_inputs(text)
        if name == 'impact' and not audit_rt:
            from scene_producer_audit import check_hdr_handoff
            checks['HDR handoff'] = check_hdr_handoff(text)
        memory = frame_memory(text)
        (session / 'frame-memory.json').write_text(json.dumps(memory, indent=2) + '\n')
        checks['mesh pass'] = bool(passes.get('checked'))
        checks['group snapshots'] = bool(passes.get('groupChecks') and passes.get('publications'))
        checks['single objects'] = bool(passes.get('singleChecks') and passes['single']['draws'])
        checks['sprite inputs'] = bool(passes.get('candidates') and passes.get('sprites'))
        if name in ('rocket', 'stunt'):
            checks['sprite blend coverage'] = all(passes.get(k) for k in ('alpha', 'additive', 'strips'))
        checks['water inputs'] = 'pools' in passes and (name != 'stunt' or passes['pools'] > 0)
        if name == 'stunt' and pass_inventory == 'ssr':
            checks['water reflection basis'] = passes.get('bases') == passes.get('pools')
        checks['native screen'] = bool(passes.get('hud') and passes.get('overlays'))
        # RT still excludes lighting and vehicle passes in MaterialSelector.
        if not audit_rt:
            checks['native groups'] = passes.get('groupFallbacks') == 0
            checks['native singles'] = passes.get('singleFallbacks') == 0
        checks['driver defaults'] = 'poses' in passes and (name != 'rocket' or passes['poses'] > 0)
        checks['two-pass defaults'] = bool(passes.get('pairs'))
        checks['projection pass'] = bool(passes.get('shadow') and passes.get('modulate'))
        checks['pass inputs'] = bool(passes['windows'] and passes['meshes'] and
                                      not passes['misses'] and '[FO2 HDR MISS]' not in text)
        print(f'{name}: pass inputs {passes}', flush=True)
    if audit_rt and completed:
        from scene_loop_audit import summarize
        loops = summarize(text)
        checks.update(check_rt_raster(text, loops, name, pause=pause))
        checks['RT population'] = ('[FO2 RT POPULATION] frame=' in text and
                                   'Further collection disabled' not in text)
        rt = loops['dependencies'] or {}
        checks['RT native lists'] = bool(rt.get('rtLists') == loops['frames'] and
                                         rt.get('rtNodes') and rt.get('rtDraws'))
        checks['RT ray-only draws'] = bool(re.search(r'\[FO2 RT CAR\].*?ray-only-draws=[1-9]', text))
        checks['RT submission'] = '[FO2 RT POPULATION] Extra draw rejected' not in text
        print(f"{name}: RT frames={loops['frames']} guest entries={sum(loops['guest'].values())} "
              f"dependencies={loops['dependencies']}", flush=True)
    if audit_loops:
        from scene_producer_audit import check_producer, check_visibility, native_sorts, producer_samples
        samples = producer_samples(text)
        checks["native visibility"] = check_visibility(text, samples)
        checks['native producer'] = check_producer(samples, name) and '[FO2 NODES]' not in text
        if samples:
            print(f'{name}: native producer {samples[-1]}', flush=True)
        from scene_loop_audit import check_projections, native_storage, summarize as summarize_loops, two_pass_ranges
        loops = summarize_loops(text)
        dependencies = loops['dependencies']
        checks['native material groups and cars'] = bool(dependencies and dependencies.get('guestGroups') == 0
                                                         and not dependencies['rtNodes']
                                                         and not dependencies.get('rtLists')
                                                         and not dependencies.get('rtDraws'))
        checks['native billboards'] = bool(samples and dependencies and
            dependencies.get('quads') == samples[-1].get('slot15', 0) + samples[-1].get('slot16', 0))
        checks['native tree detail'] = bool(samples and dependencies and
            dependencies.get('detailRecords') == samples[-1].get('slot13', 0) + samples[-1].get('slot14', 0)
            and dependencies['detailQuads'] >= dependencies['detailRecords']
            and dependencies['detail'] <= dependencies['detailBatches'] <= dependencies['detailRecords']
            and dependencies['detailRecords'] <= 64 * dependencies['detailBatches'])
        print(f'{name}: dependencies={dependencies}', flush=True)
        two_pass = loops['loops'].get('two_pass', {})
        programs = two_pass_ranges(loops)
        print(f"{name}: two-pass groups={two_pass.get('queued', 0)} "
              f"guest={two_pass.get('guest', 0)} ranges={sum(programs.values())}", flush=True)
        if audit_graphics == 'player':
            sorts = native_sorts(text)
            checks['scene sort and host groups'] = bool(sorts)
            if sorts:
                queues, records, groups, direct = sorts[-1]
                print(f'{name}: queues={queues} records={records} groups={groups} direct={direct}', flush=True)
            storage = native_storage(text)
            checks['native resource ownership'] = storage is not None
            checks['direct startup uploads'] = check_direct_uploads(text, storage)
            print(f'{name}: storage={storage}', flush=True)
            routes = loops['group_routes']
            print(f"{name}: packed groups {dict(routes)}", flush=True)
            checks['packed two-pass groups'] = (routes['6/native'] + routes['19/native'] ==
                                                 two_pass.get('queued', 0))
            checks['packed projection groups'] = check_projections(loops, name)
            if name in PROJECTOR_CASES:
                print(f"{name}: views={loops['frames']} projector geometry={loops['projectors']} "
                      f"inputs={loops['projections']} accepted={loops['programs_by_scope'].get(4)}", flush=True)
            from scene_loop_audit import check_standalone
            checks['standalone scene draws'] = check_standalone(loops, name, pause=pause)
            scopes = loops['programs_by_scope']
            print(f"{name}: overlays={dict(scopes.get(22, {}))} meshes={dict(scopes.get(23, {}))} "
                  f"other={dict(scopes.get(21, {}))}", flush=True)
            checks['scene loops'] = not loops['guest']
            if name == 'rocket':
                checks['packed reset'] = (routes['2/native'] > 0 and routes['17/native'] > 0 and
                                          loops['programs_by_scope'].get(17, {}).get(21, 0) > 0)
            checks['packed submissions'] = not loops['declined'] and all(k.endswith('/native') for k in routes)
            checks['two-pass groups'] = (two_pass.get('queued', 0) > 0 and
                                         not two_pass.get('guest') and bool(programs))
            if name == 'stunt':
                # The stationary start camera has a stable 15.2 reference.
                stationary = {key: n * loops['frames'] for key, n in ((3, 776), (6, 474), (25, 192))}
                if stunt_drive:
                    # Moving changes visibility, but both passes must still pair up.
                    checks['moving Stunt programs'] = (programs != stationary and programs.keys() == stationary.keys()
                                                       and all(n > 0 and n % 2 == 0 for n in programs.values()))
                else:
                    checks['two-pass Stunt programs'] = programs == stationary

        print(f"{name}: {loops['frames']} camera frames, loops={loops['entries']} "
              f"queued={loops['outcomes']['queued']} culled={loops['outcomes']['culled']} "
              f"guest={loops['outcomes']['guest']} ranges={loops['ranges']} declined={loops['declined']}",
              flush=True)
    if audit_graphics == 'player' and (audit_loops or name == 'garage'):
        writes = direct_mip_writes(text)
        checks['direct mip writes'] = writes is not None
        print(f'{name}: mip writes={writes}', flush=True)
        texture_ops = direct_texture_operations(text)
        checks['direct texture metadata and copies'] = texture_ops is not None
        print(f'{name}: texture operations={texture_ops}', flush=True)
    if audit_graphics and name == 'garage':
        from scene_producer_audit import pass_inputs
        passes = pass_inputs(text)
        checks['native frontend'] = bool(passes.get('frontend') and passes.get('singleFallbacks') == 0)
        print(f'{name}: frontend singles={passes.get("frontend")} fallback={passes.get("singleFallbacks")}', flush=True)
        from d3d9_inventory import summarize
        frames, calls, _ = summarize(text.splitlines())
        checks['frontend inventory'] = frames['frontend'] > 0 and not any(calls.values())
        print(f'{name}: frontend frames={frames["frontend"]} dispatches={sum(calls.values()) if "[FO2 D3D9] frame=" in text else "n/a"}', flush=True)
    elif audit_graphics:
        from d3d9_inventory import race_windows, summarize
        frames, calls, _ = summarize(text.splitlines())
        samples, totals = race_windows(text, audit=True)
        checks['graphics inventory'] = frames['frontend'] > 0 and samples > 0
        if samples and 'slots' in totals:
            fused = sum(totals[key] for key in ('drawPrefix', 'scenePrefix', 'statePrefix'))
            fused += totals.get('groupMaterials', 0)
            if audit_loops and audit_graphics == 'player':
                checks['scene FIFO'] = (totals.get('meshes', 0) > 0 and totals.get('singles', 0) > 0 and
                                        totals['inheritedGeometry'] == 0 and
                                        totals.get('objects') == totals.get('groupDraws'))
            if 'groupPackets' in totals:
                packets, steps = totals['groupPackets'], totals['groupSteps']
                checks['group FIFO'] = check_group_fifo(totals, fifo_baseline)
                print(f"{name}: group FIFO packets={packets} steps={steps} draws={totals['groupDraws']}", flush=True)
            elif audit_loops:
                checks['group FIFO'] = False
            checks['FIFO accounting'] = (totals['compact'] == (0 if fifo_baseline else samples//120) and
                                         totals['packets'] == totals['standalone'] + fused and
                                         totals['materialBytes'] <= totals['fixedBytes'] and
                                         (not fifo_baseline or not fused))
            print(f"{name}: FIFO per frame slots={totals['slots']/samples:.1f} fused={fused/samples:.1f} "
                  f"standalone={totals['standalone']/samples:.1f} fields={totals['materialBytes']/samples/1024:.2f} "
                  f"of {totals['fixedBytes']/samples/1024:.2f} KiB", flush=True)
        else:
            checks['FIFO accounting'] = False
        if audit_graphics == 'player' and audit_loops:
            checks['direct texture targets'] = check_mip_targets(totals)
        if audit_graphics in ('player', 'verified'):
            if '[FO2 D3D9] frame=' in text:
                checks['no indirect graphics dispatches'] = check_dispatches(frames, calls)
            else:
                checks['native frame phases'] = frames['frontend'] > 0 and frames['race'] > 0
            checks['no race state blocks'] = totals['blocks'] == totals['directBlocks'] == 0
            checks['native frame operations'] = not any(
                totals[key] for key in ('legacy', 'oldPresent', 'oldClear', 'oldSurfaceRefs'))
        checks['material bindings'] = (0 < totals.get('local', 0) == totals.get('ended') and
                                       totals.get('localDraws', 0) > 0 and
                                       totals.get('captures') == totals.get('restores') == totals.get('rawLocal') == 0)
        checks['packed material selection'] = totals.get('binds', 0) > 0
        if audit_graphics == 'verified':
            checks['Box4 program'] = '[FO2 PROGRAMS] Box4 shader verified' in text
        if audit_graphics in ('player', 'registers'):
            checks['material registers'] = check_material_registers(text, audit_graphics == 'registers')
            checks['vertex registers'] = check_registers(text, name == 'stunt', audit_graphics == 'registers')
        for phase, count in frames.items():
            total = sum(n for (section, *_), n in calls.items() if section == phase)
            print(f'{name}: {phase} frames={count} dispatches={total if "[FO2 D3D9] frame=" in text else "n/a"}', flush=True)
        if samples:
            rates = ' '.join(f'{key}={value/samples:.1f}' for key, value in totals.items()
                             if key not in ('compact', 'slots', 'standalone', 'materialBytes', 'fixedBytes'))
            print(f'{name}: producer averages over {samples} race frames: {rates}', flush=True)
    if verify_content:
        files = text.count('[FO2 MODEL FILE] ')
        checks['track geometry'] = check_track_geometry(text)
        checks['model parser'] = check_model_parser(text, files, name == 'impact')
        checks['model access'] = check_model_access(text, files, name == 'impact')
        checks['model arrays'] = check_model_arrays(text, name == 'impact')
        checks['model resources'] = check_model_builds(text, name == 'impact')
        print(f"{name}: {files} constructors, "
              f"{text.count('[FO2 MODEL FALLBACK]')} compatibility reads", flush=True)
        if name in ('impact', 'rocket'):
            checks['prepared model files'] = files > 0
            mode = 'compare' if name == 'impact' else 'direct'
            nodes = re.findall(r'\[FO2 MODEL FILE\].* nodes=(\d+),(\d+),(\d+)', text)
            actual = re.findall(rf'\[FO2 MODEL NODE\] mode={mode} kind=(\d+) slot=(\d+)', text)
            expected_nodes = [(str(k), str(i)) for row in nodes for k, n in enumerate(row) for i in range(int(n))]
            checks['model hierarchy'] = (len(nodes) == files and all(int(row[0]) for row in nodes)
                                         and actual == expected_nodes)
            print(f'{name}: {len(actual)} hierarchy records ({mode})', flush=True)
            tables = re.findall(r'\[FO2 MODEL FILE\].* materials=(\d+)', text)
            slots = re.findall(rf'\[FO2 MODEL MATERIAL\] mode={mode} slot=(\d+)', text)
            checks['model materials'] = (len(tables) == files and bool(slots) and
                                         list(map(int, slots)) == [i for n in tables for i in range(int(n))]
                                         and 'FAC1 material ' not in text)
            print(f'{name}: {len(slots)} materials ({mode})', flush=True)
            expected = re.findall(r'\[FO2 MODEL FILE\].* streams=(\d+)', text)
            streams = re.findall(rf'\[FO2 MODEL STREAM\] mode={mode} kind=([12]) bytes=(\d+)', text)
            checks['model streams'] = (len(expected) == files and len(streams) == sum(map(int, expected))
                                       and {k for k, _ in streams} == {'1', '2'}
                                       and 'FAC1 stream payload mismatch' not in text)
            print(f'{name}: {len(streams)} streams, {sum(int(b) for _, b in streams)} bytes ({mode})', flush=True)
            counts = re.findall(rf'\[FO2 MODEL SURFACES\] mode={mode} count=(\d+)', text)
            checks['prepared surface objects'] = (len(counts) == files and all(map(int, counts)) and
                                                  'FAC1 surface object mismatch' not in text)
            print(f'{name}: {sum(map(int, counts))} surface objects ({mode})', flush=True)
        hits = text.count('[FO2 CONTENT] rgba ')
        checks['prepared pixels'] = hits > 0 and 'Cooked texture mismatch' not in text
        paths = text.count('[FO2 TEXTURE PATH] ')
        direct = text.count(' path=FTX1')
        bc = text.count('[FO2 BC] ')
        astc = text.count('[FO2 ASTC] ')
        astc_levels = text.count('[FO2 METAL ASTC] ')
        checks['ASTC uploads'] = bool(astc) == bool(astc_levels) and not (bc_enabled and astc)
        if require_astc:
            checks['required ASTC'] = astc > 0 and astc_levels > 0
        print(f'{name}: {astc} ASTC chains, {astc_levels} Metal ASTC levels', flush=True)
        sampled = text.count('[FO2 METAL BC] ')
        checks['texture paths'] = 0 < paths <= direct + bc + astc and direct <= hits
        checks['block uploads'] = (bc > 0 and sampled > 0) if bc_enabled else (bc == sampled == 0)
        print(f'{name}: {bc} BC chains, {sampled} Metal BC levels', flush=True)
        print(f'{name}: {paths} direct texture requests, {direct} FTX1 uploads', flush=True)
        geometry = re.findall(r'\[FO2 MODELS\] frame=\d+ pairs=(\d+) indices_only=(\d+) layered=(\d+)', text)
        pairs, indices, bodies = (sum(int(row[i]) for row in geometry) for i in range(3))
        early = re.findall(r'\[FO2 MODELS\].* early_indices=(\d+) early_vertices=(\d+)', text)
        early_i, early_v = (sum(int(row[i]) for row in early) for i in range(2))
        checks['geometry recognized on upload'] = 0 < early_i <= pairs + indices and 0 < early_v <= pairs
        checks['prepared geometry'] = (pairs > 0 and indices > 0 and bodies > 0 and
                                       'Capture disabled' not in text and 'Cooked geometry mismatch' not in text)
        print(f'{name}: {files} prepared model files, {hits} verified RGBA uploads, {pairs} geometry pairs, '
              f'{indices} index-only draws, {bodies} layered draws, '
              f'{early_i} early indices, {early_v} early vertices', flush=True)
    if name == 'garage':
        cars = re.findall(r'\[FO2 FRONTEND\].*?paint=([1-9]\d*) diffuse=([1-9]\d*) glass=(\d+)', text)
        checks['garage car draws'] = bool(cars) and '[FO2 SCENARIO] step 7/8: right' in text
        print(f'{name}: car windows={len(cars)} glass draws={sum(int(row[2]) for row in cars)}', flush=True)
    elif name == 'rocket':
        checks.update(**rocket_reset_checks(text),
                      particles=re.search(r'\[FO2 METAL PARTICLES\].*direct_sprites=[1-9]', text))
    elif name in ('derby', 'impact'):
        checks.update(grid=completed and result.get('scene_layout_verified'),
                      throttle=check_throttle(text))
    elif name == 'stunt':
        if stunt_drive and (not profile or profile_capture):
            checks['stunt captures'] = len(list(session.glob('frame-*.ppm'))) >= 3
        rows = re.findall(r'\[FO2 SCENE\] attempted=(\d+) queued=(\d+) .*enqueue_fail=(\d+)', text)
        checks['scene queue'] = bool(rows) and all(a == q and failed == '0' for a, q, failed in rows)
        checks['unlit scene'] = bool(re.search(r'\[FO2 SCENE\] unlit_draws=[1-9]', text))
        checks.update(pool=re.search(r'\[FO2 GROUPS\].*texture=[1-9].*water=[1-9]', text))
    if pass_inventory:
        from pass_inventory import capture_lines, check_buffers, check_phase, summarize, verify_geometry_windows, verify_object_graph, verify_opaque_order, verify_live_graph, verify_plans
        trace, partial = capture_lines(text, stopped=checks['scenario'])
        if partial:
            print(f"{name}: omitted one incomplete final trace at scenario stop", flush=True)
        inventory = summarize(trace, require_post=True, require_presentation=True, require_geometry=True)
        heaps = [dict((k, int(v)) for k, v in re.findall(r'(\w+)=(\d+)', line))
                 for line in re.findall(r'\[FO2 POST HEAP\] ([^\n]+)', text)]
        inventory['post_heaps'] = heaps
        checks['post heaps'] = (not heaps or (not post_heap_baseline and all(
            0 < h['heap'] < h['separate'] and h['saved'] == h['separate'] - h['heap'] for h in heaps)))
        print(f'{name}: post heaps={len(heaps)} last={heaps[-1:]}', flush=True)
        inventory['plan'] = verify_plans(trace, require_schedule=True)
        live = inventory['live'] = verify_live_graph(trace)
        allocations = inventory['frame_heap_images'] = [
            dict(image=kind, width=int(w), height=int(h), bytes=int(size), heap=int(heap))
            for kind, w, h, size, heap in re.findall(
                r'\[FO2 FRAME HEAP\] image=(\w+) width=(\d+) height=(\d+) bytes=(\d+) heap=(\d+)', text)]
        transfers = live.get('storage_transfers', 0)
        checks['frame storage'] = (all(0 < a['bytes'] <= a['heap'] for a in allocations)
                                   and (not transfers or len(allocations) >= 2)
                                   and (not frame_heap_baseline or not allocations))
        print(f'{name}: frame images={[a["image"] for a in allocations[:8]]} transfers={transfers}', flush=True)
        objects = inventory['objects'] = verify_object_graph(trace)
        checks['object graph'] = (objects.get('frames') == live['frames'] and
                                  (name == 'garage' or objects.get('issued', 0) > 0))
        print(f'{name}: object graph={objects}', flush=True)
        geometry = inventory['geometry'] = verify_geometry_windows(trace)
        order = inventory['order'] = verify_opaque_order(trace, sort_opaque and pass_inventory != 'cube')
        checks['opaque order'] = order.get('frames') == geometry.get('frames') and order['eligible'] <= geometry['packets']
        print(f'{name}: opaque order={order}', flush=True)
        checks['geometry windows'] = (geometry.get('frames') == inventory['plan']['frames'] and
                                      (name == 'garage' or geometry.get('grouped', 0) > 0))
        print(f'{name}: geometry windows={geometry}', flush=True)
        inventory['plan']['partial_tail'] = partial
        print(f"{name}: verified frame plans={inventory['plan']}", flush=True)
        (session / 'passes.json').write_text(json.dumps(inventory, indent=2) + '\n')
        phase = inventory['frontend' if name == 'garage' else 'race']
        checks['upload ranges'] = bool(phase['page_ranges'].get('RAW') and
                                       not any(phase['page_ranges'].get(k) for k in ('import', 'WAR', 'WAW')))
        checks['frame dispatch'] = live.get('dispatched_frames') == live['frames'] and live.get('streams', 0) > 0
        checks['whole frame'] = live.get('planned_frames') == live['frames'] and live.get('merged_frames', 0) > 0
        checks['live uploads'] = bool(inventory['live'].get('buffer_edges') and inventory['live'].get('texture_edges'))
        if pass_inventory in ('taa', 'cube') and name != 'garage':
            checks['replayed buffers'] = bool(inventory['live'].get('replay_edges'))
        checks['buffer inventory'] = check_buffers(phase, pass_inventory, name == 'garage')
        if name == 'garage':
            checks['frontend graph'] = bool(phase['tags'].get('graph-frontend'))
        else:
            checks['HUD graph'] = bool(phase['tags'].get('graph-hud'))
            if pass_inventory == 'ssr':
                checks['pre-HUD capture'] = bool(phase['tags'].get('graph-pre-hud'))
            edges = phase['edges']
            tags = phase['tags']
            if name == 'rocket':
                checks['particle and transparency graphs'] = bool(tags.get('graph-additive') and tags.get('graph-transparent'))
            if name == 'stunt' and pass_inventory == 'ssr':
                checks['pool reflection graph'] = check_pool_graph(tags, edges)
            checks['live graph'] = all(inventory['live'].get(k) for k in ('scene_frames', 'overlay_frames', 'shadow_frames'))
            checks['geometry graph'] = bool(tags.get('graph-geometry') and tags.get('mesh'))
            checks['shadow graph'] = bool(tags.get('graph-receiver') and edges.get('sun -> hdr (RAW)'))
            if name == 'derby' or (name == 'impact' and pass_inventory == 'ssr'):
                checks['water graph'] = bool(tags.get('graph-water') and edges.get('hdr -> water-depth (RAW)'))
            if pass_inventory == 'ssr':
                checks['scene masks'] = bool(tags.get('graph-material') and tags.get('graph-vehicle'))
            if pass_inventory in ('taa', 'fx', 'cube'):
                checks['motion graph'] = bool(edges.get('camera-motion -> object-motion (RAW)'))
                if pass_inventory != 'cube':
                    target = 'taa' if pass_inventory == 'taa' else 'fx-scale'
                    checks['velocity input'] = bool(edges.get(f'object-motion -> {target} (RAW)'))
            if pass_inventory == 'cube':
                checks['cube graph'] = all(phase['tags'].get(f'cube-face-{i}') for i in range(6))
                checks['cube reuse'] = bool(tags.get('graph-probe') and edges.get('hdr -> cube-face (WAR)'))
        if pass_inventory == 'ssr' and name != 'garage':
            checks['reflection graph'] = bool(phase['tags'].get('graph-trace') and phase['tags'].get('graph-composite'))
        checks['pass inventory'] = check_phase(phase, pass_inventory, name == 'garage')
        print(f"{name}: {phase['frames']} traced frames, {len(phase['passes'])} pass types", flush=True)
    failed = [label for label, ok in checks.items() if not ok]
    window_count = len(rt_frames(text)) if audit_rt else len(windows)
    unit = 'RT trace samples' if audit_rt else 'windows'
    print(f'{name}: {unit}={window_count} rejection reports={reports} failed={failed}', flush=True)
    return not failed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--jobs', type=int, default=1, help='Concurrent isolated correctness runs')
    parser.add_argument('--pass-inventory', choices=('standard', 'ssr', 'taa', 'fx', 'direct', 'cube', 'matrix'),
                        help='Record pass order, texture and buffer dependencies in passes.json')
    parser.add_argument('--profile', action='store_true', help='Save matched CPU/GPU timings after warmup, suppressing screenshots by default')
    parser.add_argument('--profile-capture', action='store_true',
                        help='Include screenshot readbacks in --profile for diagnostic comparisons only')
    parser.add_argument('--profile-aa', choices=('smaa', 'taa', 'metalfx'),
                        help='Select and verify the AA mode during profiling')
    parser.add_argument('--profile-ssr', action='store_true', help='Profile SSR without collecting a full pass inventory')
    parser.add_argument('--profile-passes', action='store_true', help='Sample Metal vertex and fragment timestamps every tenth frame with --profile')
    parser.add_argument('--profile-cap', type=int, choices=(60, 120, 240), default=60,
                        help='Caps above 60 also disable Metal display sync for profiling')
    parser.add_argument('--profile-size', default='960x540', choices=('640x360', '960x540', '1920x1080'))
    parser.add_argument('--case', choices=(*CASES, 'garage'), action='append')
    parser.add_argument('--audit-rt', action='store_true', help='Measure the separate RT water and car path in Derby or Impact')
    parser.add_argument('--audit-loops', action='store_true', help='Trace guest loop decisions and material ranges for race cameras')
    parser.add_argument('--audit-graphics', nargs='?', const='verified', choices=('verified', 'player', 'registers'),
                        help='Record frame phases and legacy dispatches when available. Use player for normal draws or registers to compare lifted writes and check native group rows.')
    parser.add_argument('--cold-surfaces', action='store_true', help='Use an empty startup surface cache per case')
    parser.add_argument('--trace-content', action='store_true', help='Log content reads without enabling reference comparisons')
    parser.add_argument('--verify-content', action='store_true', help='Require and compare FAC1 pixels and geometry')
    parser.add_argument('--buffers', choices=('baseline', 'pooled'), help='Measure geometry uploads per race frame')
    parser.add_argument('--texture-memory', choices=('eager', 'lazy'), help='Report CPU texture mip storage')
    parser.add_argument('--stunt-drive', action='store_true', help='Confirm the Stunt tutorial, accelerate and capture the turbines')
    parser.add_argument('--guest-post', action='store_true', help='Exercise the original Derby post sequence on native materials')
    parser.add_argument('--transition', choices=('restart', 'exit'), help='Capture camera change and Derby pause-menu navigation')
    parser.add_argument('--pause', action='store_true', help='Open and close the pause menu after race start')
    parser.add_argument('--intro', action='store_true', help='Keep startup movies and require decoded frames')
    parser.add_argument('--disable-bc', action='store_true', help='Disable BC to test ASTC or RGBA on Mac')
    parser.add_argument('--recovery', action='store_true', help='Exercise BFS recovery on a private FAC1 copy without HotDDS records')
    parser.add_argument('--capture-layers', action='store_true', help='Save SSR HDR and velocity with dedicated frame storage')
    parser.add_argument('--content-pack', type=Path, help='Use a separate cooked FAC1 pack')
    parser.add_argument('--require-astc', action='store_true', help='Require ASTC uploads during content verification')
    parser.add_argument('--quad-baseline', action='store_true', help='Keep original sprite vertex layout')
    parser.add_argument('--stream-baseline', action='store_true', help='Disable cross-frame scene stream reuse')
    parser.add_argument('--index-baseline', action='store_true', help='Rebuild joined indices every frame')
    parser.add_argument('--static-baseline', action='store_true', help='Disable static index joining only')
    parser.add_argument('--frame-heap-baseline', action='store_true', help='Keep HDR storage separate from later frame passes')
    parser.add_argument('--post-heap-baseline', action='store_true', help='Use separate bloom and SMAA textures')
    parser.add_argument('--sort-opaque', action='store_true', help='Group independent opaque track materials')
    parser.add_argument('--batch-baseline', action='store_true', help='Disable instancing and binding cache')
    parser.add_argument('--cull-baseline', action='store_true', help='Disable transformed object and shadow receiver culling')
    parser.add_argument('--gather-baseline', action='store_true', help='Scan all track surfaces and shadow geometry')
    parser.add_argument('--material-baseline', action='store_true', help='Disable material classification, state and constant reuse')
    parser.add_argument('--fifo-baseline', action='store_true', help='Publish separate fixed-size material passes')
    parser.add_argument('--sync-surface-locks', action='store_true', help='Disable guest surface shadows and order locks through the render FIFO')
    parser.add_argument('--small-fifo', action='store_true', help='Exercise wraparound with the minimum 1024 queue entries')
    parser.add_argument('--player', type=Path, help='Use an isolated production player and its prepared packs')
    args = parser.parse_args()
    if args.player and args.audit_rt:
        parser.error('--player is for production builds only')
    if args.guest_post and (args.case != ['derby'] or args.audit_rt or args.profile or args.pass_inventory):
        parser.error('--guest-post requires a separate --case derby run')
    if args.transition and (args.case != ['derby'] or args.pause or args.audit_rt or args.profile):
        parser.error('--transition requires a separate --case derby run')
    if args.stunt_drive and (args.case != ['stunt'] or args.pause):
        parser.error('--stunt-drive needs --case stunt without the separate pause script')
    if args.audit_rt and (not args.case or set(args.case) - {'derby', 'impact'} or args.audit_loops
                          or args.audit_graphics or args.pass_inventory or args.verify_content):
        parser.error('--audit-rt requires a separate --case derby or --case impact run')
    if args.jobs < 1 or (args.jobs > 1 and args.profile):
        parser.error('--jobs must be positive and profiling requires --jobs 1')
    if args.pass_inventory == 'matrix' and args.case:
        parser.error('The inventory matrix already selects its four scenarios')
    if args.profile and args.capture_layers and not args.profile_capture:
        parser.error('Use --profile-capture for layer captures during profiling')
    if args.profile_aa and (not args.profile or args.pass_inventory or args.audit_rt):
        parser.error('--profile-aa requires --profile without --pass-inventory or --audit-rt')
    if args.profile_ssr and (args.pass_inventory or args.audit_rt):
        parser.error('--profile-ssr conflicts with --pass-inventory and --audit-rt')
    if not args.profile and (args.profile_capture or args.profile_ssr or args.profile_passes or args.profile_cap != 60 or args.profile_size != '960x540'):
        parser.error('profile options require --profile')
    if args.profile and ('garage' in (args.case or []) or args.verify_content or args.audit_graphics in ('verified', 'registers')):
        parser.error('--profile requires a race without reference verification')
    if args.fifo_baseline and (not args.audit_graphics or 'garage' in (args.case or [])):
        parser.error('--fifo-baseline requires --audit-graphics and race cases')
    if args.material_baseline and not args.buffers:
        parser.error('--material-baseline requires --buffers')
    if args.gather_baseline and not args.buffers:
        parser.error('--gather-baseline requires --buffers')
    if args.cull_baseline and not args.buffers:
        parser.error('--cull-baseline requires --buffers')
    if args.quad_baseline and args.buffers != 'pooled':
        parser.error('--quad-baseline requires --buffers pooled')
    if args.stream_baseline and args.buffers != 'pooled':
        parser.error('--stream-baseline requires --buffers pooled')
    if args.index_baseline and not args.buffers:
        parser.error('--index-baseline requires --buffers')
    if args.static_baseline and not args.buffers:
        parser.error('--static-baseline requires --buffers')
    if args.batch_baseline and not args.buffers:
        parser.error('--batch-baseline requires --buffers')
    if args.recovery and (args.content_pack or args.verify_content or args.disable_bc):
        parser.error('--recovery requires BC and the default FAC1 pack without --verify-content')
    if args.capture_layers:
        if args.pass_inventory != 'ssr' or (args.case and 'garage' in args.case):
            parser.error('--capture-layers requires --pass-inventory ssr and race cases')
        args.frame_heap_baseline = True
    if args.content_pack and not args.content_pack.is_file():
        parser.error('Content pack does not exist')
    if args.require_astc and not args.verify_content:
        parser.error('--require-astc needs --verify-content')
    if 'garage' in (args.case or []) and (args.audit_loops or args.buffers or args.pause or args.verify_content or args.audit_graphics not in (None, 'player')):
        parser.error('Garage is a frontend-only check. Run race-only checks separately.')
    if args.audit_graphics in ('player', 'registers') and args.verify_content:
        parser.error('Use --audit-graphics verified for content verification and the reference player')
    player = ROOT / ('work/metal/fo2-metal' if args.audit_rt else 'work/production/fo2')
    if args.player:
        player = args.player.resolve(strict=True)
    if args.audit_rt and not player.is_file():
        parser.error('Build the developer player with scripts/build_macos.py before --audit-rt')
    if args.audit_graphics:
        from check_renderer_dependencies import check_player
        check_player(player)
    output = Path(tempfile.mkdtemp(prefix='races-', dir=player.parent))
    print(output, flush=True)
    matrix = args.pass_inventory == 'matrix'
    cases = [('standard', 'rocket'), ('standard', 'stunt'), ('ssr', 'stunt'), ('taa', 'derby')] if matrix else [
        (args.pass_inventory, case) for case in dict.fromkeys(args.case or CASES)]

    def run(job):
        mode, case = job
        folder = output / mode if matrix else output
        folder.mkdir(exist_ok=True)
        return run_case(case, player, folder, args.verify_content, audit_graphics=args.audit_graphics, audit_loops=args.audit_loops, audit_rt=args.audit_rt,
                        pass_inventory=mode, post_heap_baseline=args.post_heap_baseline,
                        frame_heap_baseline=args.frame_heap_baseline, profile=args.profile,
                        profile_passes=args.profile_passes, profile_ssr=args.profile_ssr, profile_capture=args.profile_capture,
                        profile_cap=args.profile_cap, profile_size=args.profile_size, profile_aa=args.profile_aa,
                        trace_content=args.trace_content, cold_surfaces=args.cold_surfaces,
                        buffers=args.buffers, batch_baseline=args.batch_baseline, sort_opaque=args.sort_opaque, cull_baseline=args.cull_baseline,
                        quad_baseline=args.quad_baseline, stream_baseline=args.stream_baseline,
                        index_baseline=args.index_baseline,
                        static_baseline=args.static_baseline, gather_baseline=args.gather_baseline,
                        material_baseline=args.material_baseline, fifo_baseline=args.fifo_baseline,
                        small_fifo=args.small_fifo, sync_surface_locks=args.sync_surface_locks,
                        texture_memory=args.texture_memory, intro=args.intro, disable_bc=args.disable_bc, pause=args.pause, stunt_drive=args.stunt_drive,
                        content_pack=args.content_pack, require_astc=args.require_astc,
                        recovery=args.recovery, capture_layers=args.capture_layers, transition=args.transition,
                        guest_post=args.guest_post)

    if args.jobs == 1:
        results = list(map(run, cases))
    else:
        prepare_seed(ROOT / 'gamedata', ROOT / 'work/metal/scenarios/auto-race/seed')
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            results = list(pool.map(run, cases))
    if matrix:
        for (mode, case), ok in zip(cases, results):
            print(f"{mode}/{case} {'passed' if ok else 'failed'}")
    return 0 if all(results) else 1


if __name__ == '__main__':
    raise SystemExit(main())
