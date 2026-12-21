from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from scene_producer_audit import race, writers


class ProducerAuditTest(unittest.TestCase):
    def test_hdr_handoff(self):
        from scene_producer_audit import check_hdr_handoff
        frame = ('[FO2 HDR FRAME] frame=119 race=1 scheduled=1 bypassed=1 seeded=1 '
                 'candidate=2 seed=3 lit=1 target=0x1000 size=960x540 camera=1,2,3\n')
        window = '[FO2 HDR WINDOW] frame=120 scheduled=1 claims=1 seeds=1 misses=0\n'
        log = frame + window + frame.replace('frame=119', 'frame=121')
        self.assertTrue(check_hdr_handoff(log))
        for before, after in [('seeded=1', 'seeded=0'), ('seed=3', 'seed=0'), ('lit=1', 'lit=0'),
                              ('frame=121', 'frame=119'), ('candidate=2', 'candidate=4'),
                              ('claims=1', 'claims=0'), ('race=1', 'race=0'), ('bypassed=1', 'bypassed=0')]:
            with self.subTest(before=before):
                self.assertFalse(check_hdr_handoff(log.replace(before, after, 1)))
        self.assertFalse(check_hdr_handoff(window))
        self.assertFalse(check_hdr_handoff(log + '[FO2 POST] calls=120 bypassed=119 retained=1'))
        self.assertFalse(check_hdr_handoff(log + frame.replace('119', '122').replace('seeded=1', 'seeded=0')))

    def test_recovery_pack(self):
        from tempfile import TemporaryDirectory
        from check_native_races import recovery_pack
        from prepare_content import HEADER, ENTRY, HOT_DDS, MODEL_TABLES, digest, read_directory
        payload = b'model'
        sha = digest(payload)
        directory = b''.join(ENTRY.pack(kind, 0, 0, 0, sha, sha, 48, len(payload))
                             for kind in (HOT_DDS, MODEL_TABLES))
        original = HEADER.pack(b'FAC1', 2, digest(directory)).ljust(48, b'\0') + payload + directory
        with TemporaryDirectory() as root:
            source, copy = Path(root)/'original', Path(root)/'recovery'
            source.write_bytes(original)
            recovery_pack(source, copy)
            self.assertEqual(source.read_bytes(), original)
            with copy.open('rb') as f:
                self.assertEqual(read_directory(f), {(MODEL_TABLES, 0, 0, 0, sha): (48, len(payload), sha)})
                f.seek(48)
                self.assertEqual(f.read(len(payload)), payload)
            self.assertRaises(ValueError, recovery_pack, copy, source)

    def test_frame_memory(self):
        from scene_producer_audit import frame_memory
        log = """[FO2 PASS SIZES] object=112 group=208
[FO2 FRAME MEMORY] frame=1 arena=800 pair=800 reserved=1000 rollovers=1 packets=0 objects=0 payload=0 meshes=0 passes=0
[FO2 FRAME MEMORY] frame=2 arena=200 pair=950 reserved=2000 rollovers=0 packets=1 objects=2 payload=432 meshes=4 passes=3
[FO2 D3D9] frame=2 race
"""
        data = frame_memory(log)
        self.assertEqual(data['all']['peak']['arena'], 800)
        self.assertEqual(data['race']['peak']['arena'], 200)
        self.assertEqual(data['all']['rollovers'], 1)
        self.assertEqual(data['race']['frames'], 1)
        for key in ('pair=950', 'payload=432', 'frame=2'):
            with self.assertRaises(ValueError):
                frame_memory(log.replace(key, key.split('=')[0] + '=0'))
        self.assertRaises(ValueError, frame_memory, log.replace('passes=3', 'passes=5'))

    def test_pool_graph(self):
        from check_native_races import check_pool_graph, POOL_EDGES, POOL_PASSES
        tags = dict.fromkeys(POOL_PASSES, 2)
        tags.update({'graph-pool': 2, 'graph-water-copy': 4})
        edges = dict.fromkeys(POOL_EDGES, 2)
        self.assertTrue(check_pool_graph(tags, edges))
        self.assertFalse(check_pool_graph({}, {}))
        for key in tags:
            self.assertFalse(check_pool_graph({**tags, key: tags[key] - 1}, edges))
        for key in edges:
            self.assertFalse(check_pool_graph(tags, {**edges, key: 1}))

    def test_pass_inputs(self):
        from scene_producer_audit import pass_inputs
        fields = 'textures=16 clears=0 programs=0 layout=0 geometry=0 raster=1 sampling=2 noSlices=0 unbinds=0'
        log = f"""[FO2 PASS ENTRY] frame=120 meshes=9
[FO2 PASS INPUTS] frame=120 route=group draws=2 {fields}
[FO2 PASS INPUTS] frame=120 route=single draws=1 {fields}
[FO2 SCENE FIFO] meshes=9 objects=2 singles=1 inheritedGeometry=0
[FO2 HDR WINDOW] frame=120 scheduled=120 claims=120 seeds=120 misses=0
"""
        data = pass_inputs(log + '[FO2 PASS ENTRY] frame=240 meshes=1')
        self.assertEqual(data['windows'], 1)
        self.assertEqual(data['group']['draws'], 2)
        self.assertEqual(data['single']['raster'], 1)
        groups = log + ('[FO2 GROUP FIFO] groups=1 groupPackets=3\n'
                        '[FO2 GROUP CHECK] frame=120 checked=2 fallback=1 published=3 rasterKeys=4 samplerKeys=5\n')
        counts = pass_inputs(groups)
        self.assertEqual([counts[k] for k in ('groupChecks', 'groupFallbacks', 'publications',
                                              'rasterKeys', 'samplerKeys')], [2, 1, 3, 4, 5])
        for bad in ('checked=2', 'fallback=1', 'published=3', 'samplerKeys=5', 'GROUP FIFO'):
            with self.assertRaises(ValueError):
                pass_inputs(groups.replace(bad, 'missing'))
        audited = log + '[FO2 MESH PASS] frame=120 checked=9\n[FO2 MESH SYNC] frame=120 queries=1\n'
        self.assertEqual(pass_inputs(audited)['checked'], 9)
        self.assertEqual(pass_inputs(audited)['queries'], 1)
        for key, bad in [('checked=9', 'checked=8'), ('MESH SYNC', 'missing'), ('MESH PASS', 'missing')]:
            with self.assertRaises(ValueError):
                pass_inputs(audited.replace(key, bad))
        projected = audited + '[FO2 PROJECTION ENTRY] frame=120 shadow=1 modulate=1\n'
        complete = projected + '[FO2 PROJECTION PASS] frame=120 shadow=1 modulate=1\n'
        self.assertEqual(pass_inputs(complete)['shadow'], 1)
        self.assertEqual(pass_inputs(complete)['modulate'], 1)
        for bad in (projected, complete.replace('shadow=1', 'shadow=0', 1),
                    complete.replace('modulate=1', 'modulate=2')):
            with self.assertRaises(ValueError):
                pass_inputs(bad)
        pairs = audited + '[FO2 TWO PASS ENTRY] frame=120 reverse=1 forward=1\n'
        draws = pairs + '[FO2 TWO PASS CHECK] frame=120 reverse=1 forward=1\n'
        self.assertEqual(pass_inputs(draws)['pairs'], 1)
        for bad in (pairs, draws.replace('forward=1', 'forward=0', 1),
                    draws.replace('reverse=1', 'reverse=0'), draws.replace('TWO PASS ENTRY', 'missing')):
            with self.assertRaises(ValueError):
                pass_inputs(bad)
        single = audited + '[FO2 SINGLE CHECK] frame=120 checked=1 fallback=0\n'
        self.assertEqual(pass_inputs(single)['singleChecks'], 1)
        self.assertEqual(pass_inputs(single)['singleFallbacks'], 0)
        fallback = single.replace('fallback=0', 'fallback=1')
        self.assertEqual(pass_inputs(fallback)['raceSingleFallbacks'], 1)
        transition = pass_inputs(fallback.replace('claims=120', 'claims=119'))
        self.assertEqual(transition['singleFallbacks'], 1)
        self.assertNotIn('raceSingleFallbacks', transition)
        for bad in ('frame=120 checked=0 fallback=0', 'frame=120 checked=1 fallback=2',
                    'frame=240 checked=1 fallback=0', 'frame=120 checked=1'):
            with self.assertRaises(ValueError):
                pass_inputs(audited + f'[FO2 SINGLE CHECK] {bad}\n')
        screen = '[FO2 SCREEN CHECK] frame=120 frontend=0 hud=1 overlays=0 visibility=0\n'
        self.assertEqual(pass_inputs(single + screen)['hud'], 1)
        for bad in (audited + screen, fallback + screen, single + screen.replace('120', '240'),
                    single + screen.replace('visibility=0', ''), single + screen.replace('frontend=0', 'frontend=1')):
            with self.assertRaises(ValueError):
                pass_inputs(bad)
        candidates = audited + '[FO2 SPRITE ENTRY] frame=120 candidates=3\n'
        sprites = candidates + '[FO2 SPRITE CHECK] frame=120 candidates=3 sprites=2 additive=1 alpha=1 strips=1\n'
        self.assertEqual(pass_inputs(sprites)['sprites'], 2)
        for bad in (candidates, sprites.replace('candidates=3', 'candidates=2', 1),
                    sprites.replace('alpha=1', 'alpha=2'), sprites.replace('strips=1', 'strips=3'),
                    sprites.replace('sprites=2', 'sprites=4'), sprites.replace('SPRITE ENTRY', 'missing')):
            with self.assertRaises(ValueError):
                pass_inputs(bad)
        water = audited + '[FO2 WATER ENTRY] frame=120 requested=2\n'
        pool = water + '[FO2 WATER CHECK] frame=120 checked=2 pools=2 bases=2\n'
        self.assertEqual(pass_inputs(pool)['pools'], 2)
        self.assertEqual(pass_inputs(pool.replace('bases=2', 'bases=0'))['bases'], 0)
        for bad in (water, pool.replace('requested=2', 'requested=1'), pool.replace('bases=2', 'bases=3'),
                    pool.replace('pools=2', 'pools=1'), pool.replace('WATER ENTRY', 'missing')):
            with self.assertRaises(ValueError):
                pass_inputs(bad)
        driver = 'frame=120 drivers=1 masks=1 poses=1 bones=54'
        entry = audited + f'[FO2 DRIVER ENTRY] {driver}\n'
        checked = entry + f'[FO2 DRIVER CHECK] {driver}\n'
        self.assertEqual(pass_inputs(checked)['bones'], 54)
        for bad in (entry, checked.replace('bones=54', 'bones=55'),
                    checked.replace('poses=1', 'poses=0', 1), checked.replace('drivers=1', 'drivers=0', 1)):
            with self.assertRaises(ValueError):
                pass_inputs(bad)
        partial = pass_inputs(log.replace('claims=120', 'claims=119'))
        self.assertEqual(partial['windows'], 0)
        self.assertEqual(partial['claims'], 119)
        miss = pass_inputs(log.replace('seeds=120 misses=0', 'seeds=119 misses=1'))
        self.assertEqual(miss['misses'], 1)
        for bad in ('objects=1', 'singles=2', 'clears=1', 'route=group', 'seeds=119'):
            old = dict(objects='2', singles='1', clears='0', route='single', seeds='120')
            key = bad.split('=')[0]
            with self.assertRaises(ValueError):
                pass_inputs(log.replace(key+'='+old[key], bad))

    def test_visibility_coverage(self):
        from scene_producer_audit import check_visibility
        base = ('[FO2 VISIBILITY] views=120 static=10 moving=2 visited=30 masked=0 '
                'sectors=300 missing=180 reused=100 changes=20 decoded=15 '
                'auxiliary=60 indexPlans=180 dirtyViews=85 refitted=98 vacant=4 spheres=133 '
                'dispatched=12 flagged=3 queries=2 hits=1 formats=3 cameras=120 ')
        row = (base + 'native=120 completed=120 indexWrites=180 sectorNative=300\n'
               '[FO2 AUX] mixed=60 partitions=120 empty=0 completed=180 pairs=100 depths=20 objects=80 records=45')
        samples = [dict(views=120, nodes=10, surfaces=2)]
        self.assertTrue(check_visibility(row, samples))
        self.assertTrue(check_visibility(row+' attempted=46 dropped=1', samples))
        self.assertFalse(check_visibility(row+' attempted=46 dropped=0', samples))
        for bad in ('', row.replace('sectorNative=300', 'sectorNative=299'), row.replace('completed=180', 'completed=179'),
                    row.replace('partitions=120', 'partitions=119'), row.replace('depths=20', 'depths=101'),
                    row.replace('objects=80', 'objects=79'), row.replace(' records=45', ''),
                    row.replace('decoded=15', 'decoded=21'), row.replace('changes=20', 'changes=21'),
                    row.replace('indexWrites=180', 'indexWrites=119'), row.replace('spheres=133', 'spheres=97'),
                    row.replace('native=120', 'native=119'), row.replace('hits=1', 'hits=3'),
                    row.replace('dispatched=12', 'dispatched=11'), row.replace('completed=120', 'completed=119')):
            self.assertFalse(check_visibility(bad, samples))
        self.assertFalse(check_visibility(row, samples * 2))

    def test_writer_tracks_base_and_increment_across_duplicate_instructions(self):
        source = b"""void sub_005538E0(void) {
/* 0x005539FB: mov ebx, dword ptr [eax + 4] */
/* 0x00553A07: cmp ebx, dword ptr [eax + 8] */
/* 0x00553A07: cmp ebx, dword ptr [eax + 8] */
/* 0x00553A29: add esi, 0x10 */
/* 0x00553A2C: mov dword ptr [eax + 4], esi */
}
"""
        self.assertEqual(list(writers(source)), [
            dict(function='005538E0', capacity='00553A07', publish='00553A2C')])
        for bad in (source.replace(b'add esi', b'add ecx'),
                    source.replace(b'eax + 8', b'ecx + 8'),
                    source.replace(b'0x10', b'0x20'),
                    source.replace(b'/* 0x00553A29', b'}\nvoid sub_00000000(void) {\n/* 0x00553A29')):
            self.assertEqual(list(writers(bad)), [])

    def test_owned_queues_require_all_writers_and_consumers(self):
        from scene_producer_audit import check_producer, producer_samples
        log = ('[FO2 PRODUCER] views=120 invalid=0 nodes=400 surfaces=700 instances=1 trees=2 '
               'projectors=1 produced=19 sorted=12 consumed=12 declined=0 shadowViews=120 '
               'slot10=1 slot11=1 slot12=1 slot13=1 slot14=1 slot15=1 slot16=1')
        self.assertTrue(check_producer(producer_samples(log), 'rocket'))
        for old in ('views=120', 'surfaces=700', 'trees=2', 'consumed=12', 'slot13=1', 'produced=19'):
            self.assertFalse(check_producer(producer_samples(log.replace(old, old.split('=')[0]+'=0')), 'rocket'))
        self.assertFalse(check_producer(producer_samples(log+'\n'+log), 'rocket'))

    def test_native_groups(self):
        from scene_producer_audit import native_sorts
        row = '[FO2 SORT] mode=native queues=2 records=11 groups=5 direct=5\n'
        self.assertEqual(native_sorts(row), [(2, 11, 5, 5)])
        for bad in ('direct=4', 'mode=verify', 'records=4', 'queues=6'):
            key, value = bad.split('=')
            old = next(field for field in row.split() if field.startswith(key + '='))
            self.assertFalse(native_sorts(row.replace(old, bad) + row))

    def test_independent_ticks_and_fallback(self):
        log = """[FO2 VIEWS] primary=240 secondary=1 multi=0 invalid=0 views=1
[FO2 SORT] mode=native queues=2 records=11 declined=0 direct=3 fallback=0
[FO2 LOOP] va=00557060 slot=4 shader=15 family=0 blend=5 result=context count=2
[FO2 RANGE] scope=21 program=6 accepted=1 count=3
[FO2 RANGE] scope=21 program=6 accepted=0 count=1
[FO2 LOOP WINDOW] id=1 frames=120 calls=2 ranges=4
[FO2 SORT] mode=native queues=4 records=21 declined=0 direct=5 fallback=2
"""
        data = race(log)
        self.assertEqual(data['frames'], 120)
        self.assertEqual(data['last_views']['primary'], 240)
        self.assertEqual(data['last_sort']['records'], 21)
        self.assertEqual(data['last_sort']['fallback'], 2)
        self.assertEqual(data['guest'], 2)
        self.assertEqual(data['outside'], 3)
        split = race(log.replace('scope=21 program=6 accepted=1 count=3',
            'scope=21 program=6 accepted=1 count=1\n'
            '[FO2 RANGE] scope=22 program=10 accepted=1 count=1\n'
            '[FO2 RANGE] scope=23 program=26 accepted=1 count=1'))
        self.assertEqual(split['outside'], 3)
        self.assertEqual((split['other'], split['overlays'], split['standalone_meshes']), (1, 1, 1))
        self.assertEqual(data['declined_ranges'], 1)
        for bad in ('', log.replace('mode=native', 'mode=verify'), log.replace('calls=2', 'calls=3')):
            with self.assertRaises(ValueError):
                race(bad)
