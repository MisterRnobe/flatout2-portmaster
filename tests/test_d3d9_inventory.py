import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from d3d9_inventory import names, race_windows, summarize


class InventoryTest(unittest.TestCase):
    def test_mip_writes_include_loading(self):
        from check_native_races import direct_mip_writes
        row = ('[FO2 RESOURCES] rects=0 uploads=0 mipBegins=5 mipEnds=5 openRects=0 '
               'orderedMaps=0 mipReads=2 pinnedMips=4 copiedMips=1 pinnedBytes=72\n')
        self.assertEqual(direct_mip_writes(row+row)['pinnedBytes'], 144)
        for key in ('rects', 'uploads', 'openRects', 'mipBegins', 'mipEnds',
                    'orderedMaps', 'pinnedMips', 'copiedMips'):
            self.assertIsNone(direct_mip_writes(row+row.replace(key+'=', key+'=9')))
        self.assertIsNone(direct_mip_writes(row.replace('pinnedBytes=72', 'pinnedBytes=0')))
        ordered = row.replace('orderedMaps=0', 'orderedMaps=1').replace('pinnedMips=4', 'pinnedMips=3')
        self.assertIsNone(direct_mip_writes(ordered))
        self.assertIsNone(direct_mip_writes(row.replace('mipReads=2', '')))
        self.assertIsNone(direct_mip_writes(''))

    def test_texture_operations_include_loading(self):
        from check_native_races import direct_texture_operations
        start = '[FO2 SURFACES] queries=0 copies=0 levelCounts=20 extents=0 textureCopies=120\n'
        race = '[FO2 SURFACES] queries=0 copies=0 levelCounts=3 extents=4 textureCopies=0\n'
        self.assertEqual(direct_texture_operations(start+race),
                         dict(levelCounts=23, extents=4, textureCopies=120, queries=0, copies=0))
        for bad in ('', race, start.replace('levelCounts=20', 'levelCounts=0'),
                    start + race.replace('extents=4', ''), start.replace('copies=0', 'copies=1') + race,
                    start + race.replace('queries=0', 'queries=1')):
            self.assertIsNone(direct_texture_operations(bad))

    def test_mip_target_coverage(self):
        from check_native_races import check_mip_targets
        row = dict(levels=0, mipTargets=960, cubeTargets=0)
        self.assertTrue(check_mip_targets(row))
        self.assertTrue(check_mip_targets(dict(row, cubeTargets=720)))
        for bad in ({}, dict(row, levels=1), dict(row, mipTargets=0), dict(row, cubeTargets=961)):
            self.assertFalse(check_mip_targets(bad))

    def test_partial_window_and_scene_rejections(self):
        from check_native_races import check_submissions
        clean = '[FO2 STRICT] frame=120 frames=120 dropped=0\n[FO2 FRONTEND] paint=3 rejected=0\n'
        self.assertTrue(all(check_submissions(clean).values()))
        for error in ('[FO2 STRICT] frame=127 frames=7 dropped=10',
                      '[FO2 STRICT DROP] reason=shader', '[FO2 FRONTEND] glass=0 rejected=1',
                      '[FO2 SCENE REJECT] reason=layout', 'restoring guest pass loop'):
            with self.subTest(error=error):
                self.assertFalse(all(check_submissions(clean + error + '\n' + clean).values()))

    def test_native_materials_without_module_loader(self):
        from check_native_races import check_native_materials
        row = '[FO2 FX] source=1106 program=3 object=10351c20 prepared=1\n'
        self.assertTrue(check_native_materials(row))
        self.assertTrue(check_native_materials('host imports, module=0\n' + row))
        self.assertFalse(check_native_materials('host imports, module=a00000\n' + row))
        self.assertFalse(check_native_materials(row + row.replace('prepared=1', 'prepared=0')))
        self.assertFalse(check_native_materials(row.replace('10351c20', '0')))
        self.assertFalse(check_native_materials('prepared=1'))

    def test_zero_dispatches_requires_both_phases(self):
        from check_native_races import check_dispatches
        rows = ['[FO2 D3D9] frame=1 frontend', '[FO2 D3D9] frame=2 race']
        self.assertTrue(check_dispatches(*summarize(rows)[:2]))
        self.assertFalse(check_dispatches(*summarize(rows[:1])[:2]))
        self.assertFalse(check_dispatches({'race': 1}, {}))
        for phase in ('frontend', 'race'):
            for route in ('sync', 'shortcut', 'factory', 'deferred'):
                self.assertFalse(check_dispatches({'frontend': 1, 'race': 1}, {(phase, route, 3, 19): 1}))

    def test_legacy_frame_counters_require_complete_windows(self):
        rows = []
        for n in range(1, 241):
            if n % 120 == 0:
                rows.extend([f'[FO2 STATE] direct=2 blocks=0 directBlocks=0 legacy=0 reads={n}',
                             f'[FO2 FRAME] oldPresent={n} oldClear=2 oldSurfaceRefs=3',
                             '[FO2 MATERIAL PASS] packets=1', '[FO2 RESOURCES] locks=3',
                             '[FO2 SURFACES] targets=4'])
            phase = 'frontend' if n == 1 else 'race'
            rows.append(f'[FO2 D3D9] frame={n} {phase}')
        log = '\n'.join(rows)
        frames, totals = race_windows(log, audit=True)
        native_log = log.replace('[FO2 D3D9]', '[FO2 FRAME]')
        self.assertEqual(summarize(native_log.splitlines())[0], {'frontend': 1, 'race': 239})
        self.assertEqual(race_windows(native_log, audit=True), (frames, totals))
        self.assertEqual(frames, 120)
        self.assertEqual((totals['reads'], totals['oldPresent'], totals['oldClear']), (240, 240, 2))
        self.assertNotIn('targetPairs', totals)
        pairs = log.replace('targets=4', 'targets=0 levels=1200 targetPairs=120')
        _, counts = race_windows(pairs, audit=True)
        self.assertEqual((counts['targets'], counts['targetPairs'], counts['levels']), (0, 120, 1200))
        self.assertNotIn('mipTargets', counts)
        native = pairs.replace('levels=1200', 'levels=0 mipTargets=1200 cubeTargets=720')
        _, counts = race_windows(native, audit=True)
        self.assertEqual((counts['levels'], counts['mipTargets'], counts['cubeTargets']), (0, 1200, 720))
        fifo = ('[FO2 FIFO] compact=1 slots=230 standalone=2 drawPrefix=10 scenePrefix=3 '
                'statePrefix=4 materialBytes=768 fixedBytes=9880')
        measured = log.replace('[FO2 SURFACES]', fifo + '\n[FO2 SURFACES]')
        _, counters = race_windows(measured, audit=True)
        self.assertEqual((counters['slots'], counters['compact'], counters['drawPrefix']), (230, 1, 10))
        group = ('[FO2 GROUP FIFO] groups=12 groupPackets=13 groupSteps=72 groupDraws=20 '
                 'groupUploads=2 groupMaterials=18')
        grouped = measured.replace('[FO2 FIFO]', group + '\n[FO2 FIFO]')
        _, counters = race_windows(grouped, audit=True)
        self.assertEqual((counters['groupPackets'], counters['groupMaterials']), (13, 18))
        self.assertEqual(counters['packets'], totals['packets'])
        scene = '[FO2 SCENE FIFO] meshes=30 objects=20 bound=12'
        combined = grouped.replace('[FO2 FIFO]', scene + '\n[FO2 FIFO]')
        _, counters = race_windows(combined, audit=True)
        self.assertEqual((counters['meshes'], counters['objects'], counters['bound']), (30, 20, 12))
        snapshots = combined.replace('bound=12', 'singles=12 inheritedGeometry=0')
        _, counters = race_windows(snapshots, audit=True)
        self.assertEqual((counters['singles'], counters['inheritedGeometry']), (12, 0))
        with self.assertRaisesRegex(ValueError, 'SCENE FIFO'):
            race_windows(snapshots.replace(' inheritedGeometry=0', '', 1), audit=True)
        with self.assertRaisesRegex(ValueError, 'SCENE FIFO'):
            race_windows(combined.replace('objects=20', 'objects=19', 1), audit=True)
        with self.assertRaisesRegex(ValueError, 'GROUP FIFO'):
            race_windows(grouped.replace(' groupSteps=72', '', 1), audit=True)
        with self.assertRaisesRegex(ValueError, 'FIFO'):
            race_windows(measured.replace(' statePrefix=4', '', 1), audit=True)
        with self.assertRaisesRegex(ValueError, 'FRAME'):
            race_windows(log.replace(' oldClear=2', '', 1), audit=True)

    def test_production_symbols_and_libraries(self):
        from check_renderer_dependencies import check_dependencies
        check_dependencies('backendReadBinding fo2_material_textures fo2_model_build_nodes fo2_construct_model', ['@rpath/libSDL2-2.0.0.dylib'])
        for symbol in ('_fo2_model_window', '_fo2_model_scalar', '_fo2_model_version', '_fo2_model_material',
                       '_fo2_model_stream', '_fo2_model_surfaces', '_fo2_model_node',
                       '_fo2_scene_boundary', '_fo2_clear_frame', '_fo2_present_frame',
                       'fo2PresentFrame(', 'fo2ClearFrame(', '_getD3D9PresentCount',
                       'setD3D9HostWindow(', 'setD3D9RenderSize(', 'setD3D9Compatibility(',
                       '_nfsD3dShortcutsEnabled', '_d3d9AddNotice', 'fo2CheckMetalMemoryCPU(',
                       'checkMetalRenderer(', 'fo2CheckMetalAdapter(', 'fo2guest::gfx::', '8fo2guest3gfx',
                       '_d3dx_recomp_dispatch_table', '_MOJOSHADER_parse', '_Direct3DCreate9',
                       'backendBindStreamRate(DeviceHandle*, unsigned int)', 'backendPixelConstantsB('):
            with self.assertRaisesRegex(ValueError, symbol.split('(')[0].lstrip('_')):
                check_dependencies(symbol, [])
        for path in ('@rpath/libGLESv2.dylib', 'OpenGL.framework/OpenGL', 'libd3d9.1.dylib'):
            with self.assertRaises(ValueError):
                check_dependencies('', [path])

    def test_group_fifo_modes(self):
        from check_native_races import check_group_fifo
        single = dict(groups=0, groupPackets=0, groupSteps=0, groupDraws=0, groupUploads=0,
                      groupMaterials=0, objects=0, singles=8, inheritedGeometry=0)
        grouped = dict(single, groups=2, groupPackets=2, groupSteps=12, groupDraws=6, objects=6)
        self.assertTrue(check_group_fifo(grouped, False))
        self.assertFalse(check_group_fifo(single, False))
        self.assertTrue(check_group_fifo(single, True))
        for bad in (dict(single, singles=0), dict(single, inheritedGeometry=1)):
            self.assertFalse(check_group_fifo(bad, True))

    def test_stunt_register_comparison(self):
        from check_native_races import check_registers
        row = '[FO2 REGISTERS] transforms=2 vector=3 rejected=0 verified=6 mismatch=0 stunt=1'
        self.assertTrue(check_registers(row, True, True))
        self.assertFalse(check_registers(row, True, False))
        self.assertTrue(check_registers(row.replace('verified=6', 'verified=0'), True, False))
        for change in ('verified=5', 'rejected=1', 'mismatch=1'):
            key = change.split('=')[0]
            bad = ' '.join(change if word.startswith(key + '=') else word for word in row.split())
            self.assertFalse(check_registers(bad, True, True))
        empty = row.replace('stunt=1', 'stunt=0').replace('verified=6', 'verified=5')
        self.assertFalse(check_registers(empty, True, True))
        self.assertTrue(check_registers(empty, False, True))

        mixed = row.replace('verified=6', 'verified=1') + ' groupChecked=5'
        self.assertTrue(check_registers(mixed, True, True))
        self.assertFalse(check_registers(mixed.replace('verified=1', 'verified=0').replace('Checked=5', 'Checked=6'), True, True))

    def test_group_lighting(self):
        from check_native_races import check_material_registers
        row = ('[FO2 REGISTERS]\n[FO2 MATERIAL REGISTERS] vs=5 ps=1 light=2 tint=1 '
               'declined=0 verified=2 mismatch=0 groupChecked=3')
        self.assertTrue(check_material_registers(row, True))
        self.assertFalse(check_material_registers(row, False))
        for bad in ('declined=0', 'mismatch=0', 'groupChecked=3'):
            self.assertFalse(check_material_registers(row.replace(bad, bad[:-1] + '1'), True))

    def test_constant_inventory(self):
        from fo2_abi_inventory import constant_calls
        from graphics_sites import Site
        lines = ['eax = MEM32(0x8DA788);', 'PUSH32(esp, 4);', 'PUSH32(esp, edx);',
                 'PUSH32(esp, 0x50u);', 'PUSH32(esp, eax);',
                 'RECOMP_ICALL(FO2_SLOT(ecx,0x178)); /* 0x004CDA62: call dword ptr [ecx + 0x178] */']
        self.assertEqual(list(constant_calls('x', lines, {}))[0][3:], ('VIRTUAL', 'VS', '0x50u', '4', 'edx'))
        sites = {('x', 0x4CDA62, 'DEVICE_DIRECT'): Site('DEVICE_DIRECT', '94')}
        self.assertEqual(list(constant_calls('x', lines, sites))[0][3], 'DEVICE_DIRECT')
        with self.assertRaises(ValueError):
            list(constant_calls('x', lines[1:], sites))
        with self.assertRaises(ValueError):
            list(constant_calls('x', lines[:-1], sites))

    def test_sdk_slots(self):
        slots = names()
        self.assertEqual(slots[2, 44], 'Device.SetTransform')
        self.assertEqual(slots[2, 109], 'Device.SetPixelShaderConstantF')
        self.assertEqual(slots[3, 19], 'Texture.LockRect')
        self.assertEqual(slots[5, 2], 'Surface.Release')
        self.assertEqual(slots[2, 118], 'Device.CreateQuery')

    def test_counts(self):
        frames, calls, active = summarize([
            'other message',
            '[FO2 D3D9] frame=1 frontend factory/0/0=2',
            '[FO2 D3D9] frame=2 race deferred/2/44=10 shortcut/2/44=7',
            '[FO2 D3D9] frame=3 race shortcut/2/44=3',
            '[FO2 D3D9] frame=4 race',
        ])
        self.assertEqual(frames, {'frontend': 1, 'race': 3})
        self.assertEqual(calls['race', 'shortcut', 2, 44], 10)
        self.assertEqual(active['race', 'shortcut', 2, 44], 2)
        self.assertEqual(active['race', 'deferred', 2, 44], 1)
        self.assertEqual(sum(calls.values()), 22)

    def test_producer_windows_exclude_transitions_and_partial_frames(self):
        rows = []
        for n in range(1, 368):
            if n % 120 == 0:
                rows.extend([f'[FO2 STATE] direct={n} blocks=10', '[FO2 MATERIAL PASS] packets=20',
                             '[FO2 RESOURCES] locks=30 unlocks=30', '[FO2 SURFACES] targets=40'])
            phase = 'frontend' if n <= 130 else 'race'
            rows.append(f'[FO2 D3D9] frame={n} {phase}')
        rows.extend(f'[FO2 D3D9] frame={n} race' for n in range(368, 480))
        rows.append('[FO2 STATE] direct=480 blocks=10')
        frames, totals = race_windows('\n'.join(rows))
        self.assertEqual(frames, 120)
        self.assertEqual(totals, dict(direct=360, blocks=10, packets=20, locks=30, targets=40))
        native = '\n'.join(rows).replace('packets=20', 'packets=20 captures=8 restores=8 binds=10')
        _, counts = race_windows(native)
        self.assertEqual((counts['captures'], counts['restores'], counts['binds']), (8, 8, 10))
        scoped = native.replace('captures=8 restores=8', 'captures=0 restores=0 local=8 ended=8 localDraws=50 rawLocal=0')
        _, counts = race_windows(scoped)
        self.assertEqual((counts['local'], counts['ended'], counts['localDraws'], counts['rawLocal']), (8, 8, 50, 0))
        with self.assertRaisesRegex(ValueError, 'MATERIAL PASS'):
            race_windows(native.replace(' restores=8', '', 1))
        with self.assertRaisesRegex(ValueError, 'STATE'):
            race_windows('\n'.join(rows).replace('[FO2 STATE] direct=240', 'missing'))

    def test_missing_frame(self):
        with self.assertRaises(ValueError):
            summarize(['[FO2 D3D9] frame=2 race'])


if __name__ == '__main__':
    unittest.main()
