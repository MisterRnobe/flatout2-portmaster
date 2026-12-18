from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from scene_producer_audit import check_instances, check_selection, node_samples, race, selection_samples, writers


class ProducerAuditTest(unittest.TestCase):
    def test_visibility_coverage(self):
        from scene_producer_audit import check_visibility
        base = ('[FO2 VISIBILITY] views=120 invalid=0 mismatches=0 static=10 moving=2 visited=30 masked=0 '
                'sectors=300 missing=180 reused=100 changes=20 decoded=15 '
                'auxiliary=60 indexPlans=180 dirtyViews=85 refitted=98 vacant=4 spheres=133 '
                'dispatched=12 flagged=3 queries=2 hits=1 formats=3 cameras=120 drawDiffs=0 ')
        row = (base + 'native=0 compared=120 completed=0 checked=2 matrices=120 frusta=120 scales=120 '
               'drawChecks=120 packetChecks=310 indexWrites=0 indexChecks=180 sectorChecks=300 sectorNative=0\n'
               '[FO2 AUX] mixed=60 partitions=120 empty=0 checks=180 writes=0 pairs=100 depths=20')
        samples = [dict(views=120, nodes=10, surfaces=2)]
        self.assertTrue(check_visibility(row, samples, False))
        self.assertFalse(check_visibility(row, samples, True))
        native = (base + 'native=120 compared=0 completed=120 checked=2 matrices=0 frusta=0 scales=0 '
                  'drawChecks=0 packetChecks=0 indexWrites=180 indexChecks=0 sectorChecks=0 sectorNative=300\n'
                  '[FO2 AUX] mixed=60 partitions=120 empty=0 checks=0 writes=180 pairs=100 depths=20')
        self.assertFalse(check_visibility(native, samples, True))
        self.assertTrue(check_visibility(native.replace('checked=2', 'checked=0'), samples, True))
        for bad in ('', row.replace('sectorChecks=300', 'sectorChecks=299'), row.replace('checks=180', 'checks=179'),
                    row.replace('partitions=120', 'partitions=119'), row.replace('depths=20', 'depths=101'), row.replace('decoded=15', 'decoded=121'),
                    row.replace('changes=20', 'changes=21'), row.replace('sectorNative=0', 'sectorNative=1'),
                    row.replace('indexChecks=180', 'indexChecks=119'), row.replace('spheres=133', 'spheres=97'),
                    row.replace('frusta=120', 'frusta=119'), row.replace('drawDiffs=0', 'drawDiffs=1'),
                    row.replace('packetChecks=310', 'packetChecks=0'), row.replace('checked=2', 'checked=1'), row.replace('hits=1', 'hits=3'),
                    row.replace('dispatched=12', 'dispatched=11'), row.replace('mismatches=0', 'mismatches=1'), row.replace('compared=120', 'compared=119')):
            self.assertFalse(check_visibility(bad, samples, False))
        self.assertFalse(check_visibility(row, samples * 2, False))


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

    def test_node_samples_are_cumulative(self):
        log = ('[FO2 NODES] visits=4 regular=3 hidden=1 local=0 other=0 invalid=0 empty=0 filtered=1 '
               'full=0 predicted=5 actual=5 mismatches=0 meshes=9 bounded=8 views=1 covered=5 unmatched=7 draws=12 lod=1,2,0')
        rows = node_samples(log + '\n' + log.replace('mismatches=0', 'mismatches=1'))
        self.assertEqual(rows[1]['lod'], (1, 2, 0))
        self.assertEqual(rows[1]['mismatches'], 1)
        self.assertEqual(rows[1]['actual'], 5)
        with self.assertRaises(ValueError):
            node_samples(log.split(' lod=')[0])

    def test_track_records_reconcile_with_preselected_draws(self):
        log = """[FO2 SELECTION] views=120 invalid=0 skipped=3 mismatches=0 wrongKeys=0
[FO2 TRACK VIEW] kind=track surfaces=10 visible=6 queued=5 shared=4 duplicates=1
[FO2 TRACK VIEW] kind=trees surfaces=9 visible=3 queued=4 shared=2 duplicates=0
[FO2 OTHER] slot=15 records=2
[FO2 NODES]"""
        nodes = dict(views=120, unmatched=12)
        self.assertTrue(check_selection(selection_samples(log)[0], nodes))
        for bad in (log.replace('shared=4', 'shared=7'), log.replace('wrongKeys=0', 'wrongKeys=1'),
                    log.replace('records=2', 'records=1'), log.replace('views=120', 'views=119')):
            self.assertFalse(check_selection(selection_samples(bad)[0], nodes))
        with self.assertRaises(ValueError):
            selection_samples(log.split('[FO2 NODES]')[0])

    def test_instances_are_counted_once_and_require_full_slot_coverage(self):
        log = """[FO2 SELECTION] views=120 invalid=0 skipped=3 mismatches=0 wrongKeys=0
[FO2 INSTANCES] views=120 instances=10 empty=1 invalid=0 predicted=12 matched=12 lod=5,4,1
[FO2 INSTANCE SLOT] slot=1 records=9
[FO2 INSTANCE SLOT] slot=6 records=3
[FO2 TRACK VIEW] kind=track surfaces=10 visible=6 queued=5 shared=4 duplicates=0
[FO2 TRACK VIEW] kind=trees surfaces=9 visible=3 queued=4 shared=2 duplicates=0
[FO2 OTHER] slot=15 records=2
[FO2 NODES]"""
        nodes = dict(views=120, unmatched=23)
        sample = selection_samples(log)[0]
        self.assertTrue(check_selection(sample, nodes))
        self.assertTrue(check_instances(sample, 'stunt'))
        for bad in (log.replace('matched=12', 'matched=11'), log.replace('records=9', 'records=8'),
                    log.replace('lod=5', 'lod=6'), log.replace('instances=10', 'instances=11')):
            self.assertFalse(check_selection(selection_samples(bad)[0], nodes))
        for bad in (log.replace('slot=15', 'slot=6'), log.replace('slot=6', 'slot=7')):
            self.assertFalse(check_instances(selection_samples(bad)[0], 'stunt'))
        with self.assertRaises(ValueError):
            selection_samples(log.replace('slot=6', 'slot=1'))

    def test_foliage_reconciles_near_and_distant_passes(self):
        log = """[FO2 SELECTION] views=120 invalid=0 skipped=3 mismatches=0 wrongKeys=0
[FO2 TREE LOD] views=120 invalid=0 near=1 blended=1 far=2 rejected=3
"""
        for i, count in enumerate([2, 1, 1, 2, 0, 1, 2], 10):
            log += f'[FO2 TREE SLOT] slot={i} predicted={count} actual={count} matched={count}\n'
        log += """[FO2 TRACK VIEW] kind=track surfaces=10 visible=6 queued=5 shared=4 duplicates=0
[FO2 TRACK VIEW] kind=trees surfaces=9 visible=3 queued=4 shared=2 duplicates=0
[FO2 NODES]"""
        nodes = dict(views=120, unmatched=14)
        self.assertTrue(check_selection(selection_samples(log)[0], nodes))
        for bad in (log.replace('matched=2', 'matched=1'), log.replace('far=2', 'far=3'),
                    log.replace('queued=4', 'queued=3'), log.replace('actual=1', 'actual=2')):
            self.assertFalse(check_selection(selection_samples(bad)[0], nodes))
        with self.assertRaises(ValueError):
            selection_samples(log.replace('slot=16', 'slot=15'))

    def test_owned_queues_require_all_writers_and_consumers(self):
        from scene_producer_audit import check_producer, producer_samples
        log = ('[FO2 PRODUCER] views=120 invalid=0 nodes=400 surfaces=700 instances=1 trees=2 '
               'projectors=1 produced=19 sorted=12 consumed=12 declined=0 shadowViews=120 '
               'slot10=1 slot11=1 slot12=1 slot13=1 slot14=1 slot15=1 slot16=1')
        self.assertTrue(check_producer(producer_samples(log), 'rocket'))
        for old in ('views=120', 'surfaces=700', 'trees=2', 'consumed=12', 'slot13=1', 'produced=19'):
            self.assertFalse(check_producer(producer_samples(log.replace(old, old.split('=')[0]+'=0')), 'rocket'))
        self.assertFalse(check_producer(producer_samples(log+'\n'+log), 'rocket'))

    def test_primary_queues_reconcile_sorted_and_tree_records(self):
        log = """[FO2 SELECTION] views=2 invalid=0 skipped=0 mismatches=0 wrongKeys=0
[FO2 PRIMARY] views=2 invalid=0 predicted=10 matched=10 sorted=8 declined=0 consumed=8 shadowViews=2
[FO2 TREE LOD] views=2 invalid=0 near=1 blended=0 far=1 rejected=0
[FO2 TRACK VIEW] kind=track surfaces=1 visible=1 queued=1 shared=1 duplicates=0
[FO2 TRACK VIEW] kind=trees surfaces=1 visible=1 queued=1 shared=1 duplicates=0
"""
        for i in range(10, 17):
            n = int(i in (10, 15))
            log += f'[FO2 TREE SLOT] slot={i} predicted={n} actual={n} matched={n}\n'
            log += f'[FO2 TREE INPUT] slot={i} records={n}\n'
        log += '[FO2 NODES]'
        nodes = dict(views=2, unmatched=3, draws=10)
        self.assertTrue(check_selection(selection_samples(log)[0], nodes))
        for old, new in [('sorted=8', 'sorted=7'), ('declined=0', 'declined=1'),
                         ('slot=15 records=1', 'slot=15 records=0'), ('consumed=8', 'consumed=7'), ('shadowViews=2', 'shadowViews=3'),
                         ('matched=10', 'matched=9'), ('predicted=10', 'predicted=9')]:
            self.assertFalse(check_selection(selection_samples(log.replace(old, new))[0], nodes))
        with self.assertRaises(ValueError):
            selection_samples(log.replace('sorted=8', ''))

    def test_vehicle_queues_count_driver_once(self):
        log = """[FO2 SELECTION] views=2 invalid=0 skipped=0 mismatches=0 wrongKeys=0
[FO2 VEHICLES] views=2 invalid=0 sources=2 emptyA=0 emptyB=1 projections=3 actual4=3 matched4=3 drivers=2 actual17=2 matched17=2 bones=22
[FO2 TRACK VIEW] kind=track surfaces=1 visible=1 queued=1 shared=1 duplicates=0
[FO2 TRACK VIEW] kind=trees surfaces=0 visible=0 queued=0 shared=0 duplicates=0
[FO2 NODES]"""
        nodes = dict(views=2, unmatched=4)
        self.assertTrue(check_selection(selection_samples(log)[0], nodes))
        for bad in ('matched4=3', 'matched17=2', 'bones=22', 'sources=2'):
            self.assertFalse(check_selection(selection_samples(log.replace(bad, bad.split('=')[0] + '=0'))[0], nodes))
        with self.assertRaises(ValueError):
            selection_samples(log.replace('actual17=2', ''))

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
        self.assertEqual(data['declined_ranges'], 1)
        for bad in ('', log.replace('mode=native', 'mode=verify'), log.replace('calls=2', 'calls=3')):
            with self.assertRaises(ValueError):
                race(bad)
