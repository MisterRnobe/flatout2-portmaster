from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from scene_producer_audit import node_samples, race, writers


class ProducerAuditTest(unittest.TestCase):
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
