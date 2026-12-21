import csv
import io
from contextlib import redirect_stdout
from unittest.mock import patch
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from check_host_ownership import check_storage_units, check_fixture_links, fixture_edges, LEDGER, PAIR, baseline, main, step_edges, check_command_exports, COMMAND_STEPS


class HostOwnership(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with LEDGER.open(newline='') as source:
            cls.rows = list(csv.DictReader(source))

    def test_legacy_fixtures_have_no_production_callers(self):
        edges = fixture_edges(self.rows)
        self.assertEqual(len(edges), 20)
        symbols = {}
        for target, caller, provider, name in edges:
            if target == 'macos':
                symbols.setdefault((caller, '-guj'), set()).add(name)
                symbols.setdefault((provider, '-gUj'), set()).add(name)
        objects = {o for o, _ in symbols} | {'metal_presentation'}
        def verify():
            with redirect_stdout(io.StringIO()):
                check_fixture_links('macos', self.rows, objects, lambda *key: symbols.get(key, set()))
        verify()
        symbols['command_stream', '-guj'] = set(symbols['main', '-guj'])
        with self.assertRaises(ValueError):
            verify()
        symbols['command_stream', '-guj'] = {next(r['symbol'] for r in self.rows if r['name'] == 'backendRetain')}
        with self.assertRaises(ValueError):
            verify()
        symbols['command_stream', '-guj'].clear()
        symbols['metal_fixtures', '-guj'].pop()
        with self.assertRaises(ValueError):
            verify()

    def test_pixel_fixture_scope(self):
        previous = fixture_edges(self.rows)
        extra = fixture_edges(self.rows, pixels=True) - previous
        self.assertEqual(len(extra), 10)
        self.assertEqual({(caller, provider) for _, caller, provider, _ in extra},
                         {('command_stream', 'metal_fixtures')})

    def test_native_snapshot_signature(self):
        rows = [r for r in self.rows if r['name'] == 'backendAllocateSnapshot']
        steps = ['23.7.2.6.4', '23.7.2.7']
        exports = {'metal_state': {'__Z23backendAllocateSnapshotPN9fo2render14CommandContextE'}}
        check_command_exports('macos', rows, steps, exports)
        exports['metal_state'].add(rows[0]['symbol'])
        with self.assertRaises(ValueError):
            check_command_exports('macos', rows, steps, exports)

    def test_storage_evidence(self):
        names = {'__Z23backendAllocateGeometryjjb', '__Z26backendAllocateDeclarationN9fo2render12VertexLayoutE'}
        def verify(headers, imports, exports=names):
            with redirect_stdout(io.StringIO()):
                check_storage_units('macos', ['23.7.2.8.2'], headers, {'metal_geometry'},
                                    lambda _, option: exports if option == '-gUj' else imports)
        clean = {'metal_geometry': []}
        verify(clean, set())
        for headers in ({}, {'metal_geometry': ['runtime/guest/graphics_abi.h']}):
            with self.assertRaises(ValueError):
                verify(headers, set())
        with self.assertRaises(ValueError):
            verify(clean, set(), set())
        with self.assertRaises(ValueError):
            verify(clean, {'__Z26backendAllocateDeclarationPKN8fo2guest3gfx17D3DVERTEXELEMENT9E'})

    def test_state_and_presentation_evidence(self):
        exports = {
            'metal_state': {'__Z17backendApplyState', '__Z16backendReadState', '__Z23backendAllocateSnapshot'},
            'metal_scene': {'__Z13backendSubmit', '__Z12fo2DrawScene'},
            'metal_presentation': {'__ZN9fo2render11openSession', '__ZN9fo2render21backendDisplayProfile'},
        }
        def verify(headers, imports):
            with redirect_stdout(io.StringIO()):
                check_storage_units('macos', ['4.1'], headers, set(exports),
                                    lambda unit, flag: exports[unit] if flag == '-gUj' else imports.get(unit, set()))
        clean = {unit: [] for unit in exports}
        verify(clean, {})
        for unit in exports:
            with self.subTest(unit=unit):
                with self.assertRaisesRegex(ValueError, 'legacy headers'):
                    verify({**clean, unit: ['runtime/guest/graphics_abi.h']}, {})
                with self.assertRaisesRegex(ValueError, 'guest ABI symbols'):
                    verify(clean, {unit: {'__Z8setStateP12DeviceHandle'}})

    def test_consumer_requires_native_worker(self):
        run = '__ZN9fo2render4fifo8Consumer3runEPFvPKcE'
        methods = {run, '__ZN9fo2render4fifo8Consumer4execERKNS0_3CmdEPKN8fo2scene16PreparedGeometryE'}
        def verify(worker, producer):
            def symbols(unit, flag):
                if unit == 'command_stream':
                    return producer
                return methods if flag == '-gUj' else worker
            with redirect_stdout(io.StringIO()):
                check_storage_units('macos', ['4.2'], {'command_consumer': []},
                                    {'command_consumer', 'command_stream'}, symbols)
        verify(set(), {run})
        with self.assertRaisesRegex(ValueError, 'does not start'):
            verify(set(), set())
        for symbol in ('__ZN2rt12cachedObjectEj', '_requestGuestRuntimeStop'):
            with self.assertRaisesRegex(ValueError, 'guest ABI'):
                verify({symbol}, {run})

    def test_external_and_internal(self):
        edges = baseline(self.rows)
        self.assertEqual(len(self.rows), 154)
        for target, count in [('macos', 91), ('iphone15', 92)]:
            outside = {s for t, c, _, s in edges if t == target and c not in PAIR}
            inside = {s for t, c, _, s in edges if t == target and c in PAIR}
            self.assertEqual(len(outside), count)
            self.assertEqual(len(inside), 63)
            self.assertEqual(inside & outside, {'_nfsWaitAdd'})
            self.assertEqual(any('QueueCarProbeCamera' in s for s in outside), target == 'iphone15')
            self.assertEqual(sum('backendRetain' in s for s in inside), 3)

    def test_reject_ambiguous_ownership(self):
        row = self.rows[0]
        with self.assertRaises(ValueError):
            baseline([row, row])
        for bad in (dict(owner=''), dict(internal=row['provider']), dict(macos=PAIR[0]),
                    dict(macos='', iphone15='', internal='')):
            with self.assertRaises(ValueError):
                baseline([{**row, **bad}])

    def test_require_exact_step(self):
        step = '23.7.2.2'
        before = baseline(self.rows)
        remaining = baseline(row for row in self.rows if row['step'] != step)
        self.assertEqual(len(before - remaining), 22)

        def check(edges):
            def current(target, directory, complete):
                return {edge for edge in edges if edge[0] == target}
            with patch('check_host_ownership.current', current), redirect_stdout(io.StringIO()), \
                    patch.object(sys, 'argv', ['audit', '--through', step, 'mac', 'ios']):
                main()

        check(remaining)
        for wrong in (before, remaining - {next(iter(remaining))},
                      remaining | {('macos', 'main', PAIR[0], '_unexpected')}):
            with self.assertRaises(SystemExit):
                check(wrong)

    def test_ray_scope_replaces_backend_setter(self):
        rows = [r for r in self.rows if r['name'] == 'fo2MetalSetRayOnly']
        self.assertEqual(len(rows), 1)
        scope = '__ZN9fo2render12RayOnlyScope7currentE'
        exports = {'metal_scene': {scope}, 'command_consumer': {scope},
                   'renderer': {'__ZN9fo2render15backendControlsEv'}}
        steps = ['23.7.2.6.5', '5.4']
        check_command_exports('macos', rows, steps, exports)
        for owner in exports:
            with self.assertRaises(ValueError):
                check_command_exports('macos', rows, steps, {**exports, owner: set()})
        exports['metal_scene'].add(rows[0]['symbol'])
        with self.assertRaises(ValueError):
            check_command_exports('macos', rows, steps, exports)
        check_command_exports('macos', rows, steps[:-1], exports)

    def test_command_exports(self):
        step = '23.7.2.6.3'
        names = {r['symbol'] for r in self.rows if r['name'] in COMMAND_STEPS[step] and r['macos']}
        self.assertEqual(len(names), 25)
        exports = {'command_stream': names}
        check_command_exports('macos', self.rows, [step], exports)
        with self.assertRaises(ValueError):
            check_command_exports('iphone15', self.rows, [step], exports)
        names.add('__Z19queueCarProbeCameraRKN9fo2render14CarProbeCameraE')
        check_command_exports('iphone15', self.rows, [step], exports)
        with self.assertRaises(ValueError):
            check_command_exports('macos', self.rows, [step], {'metal_state': names})

    def test_temporary_session_dependencies(self):
        def at(step):
            return step_edges(self.rows, [f'23.7.2.{i}' for i in range(2, step + 1)])

        self.assertFalse(at(2)[1])
        original, active = at(3)
        self.assertEqual(len(baseline(self.rows) - original), 58)
        self.assertEqual(len(active), 4)
        self.assertEqual({caller for _, caller, _, _ in active}, {'session', 'metal_presentation'})
        remaining, bindings = at(4)
        retired = original - remaining
        self.assertEqual(len({s for _, _, _, s in retired}), 44)
        self.assertEqual(bindings - active, {
            (target, 'images', 'd3d9_bridge', name)
            for target in ('macos', 'iphone15')
            for name in ('__ZN8fo2guest10imageQueueE', '__ZN8fo2guest12sessionQueueE')
        })
        after_geometry, queues = at(5)
        self.assertEqual(len({s for _, _, _, s in remaining - after_geometry}), 15)
        self.assertEqual({caller for _, caller, _, _ in queues - bindings}, {'geometry'})
        complete = [f'23.7.2.{i}' for i in range(2, 6)]
        previous = after_geometry
        for part in ('23.7.2.6.1', '23.7.2.6.2'):
            complete.append(part)
            current, active = step_edges(self.rows, complete)
            self.assertEqual(len({s for _, _, _, s in previous - current}), 6)
            previous = current
        self.assertEqual({caller for _, caller, _, _ in active - queues}, {'registers'})
        for part, count in [('23.7.2.6.3', 26), ('23.7.2.6.4', 9), ('23.7.2.6.5', 6)]:
            complete.append(part)
            current, active = step_edges(self.rows, complete)
            self.assertEqual(len({e[-1] for e in previous} - {e[-1] for e in current}), count)
            self.assertEqual({e[1] for e in active}, {'metal_presentation'})
            self.assertFalse(any('d3d9_bridge' in e[1:3] for e in current))
            previous = current
        self.assertEqual((current, active), at(6))
        self.assertEqual(sum(e[1] == 'command_stream' for e in current), 14)
        self.assertEqual(sum(e[2] == 'command_stream' for e in current), 10)
        self.assertEqual({caller for _, caller, _, _ in at(6)[1]}, {'metal_presentation'})
        self.assertEqual(at(7), (set(), set()))
