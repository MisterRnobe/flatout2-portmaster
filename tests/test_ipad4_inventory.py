import re
import unittest

from scripts import ipad4_inventory as inventory


class InventoryTest(unittest.TestCase):
    def test_stack_branches(self):
        names = {'1': 'sub_00570040', '2': 'sub_00571080', '3': 'native'}
        text = """  7 root [1]
    3 leaf [2]
      3 kernel (running)
    4 host [3]
      4 kernel (running)
  2 other (waiting)"""
        rows = list(inventory.stack_rows(text, re.compile(r'\[(\d+)\]'), names))
        self.assertEqual(rows, [(3, [names['1'], names['2']], ''),
                                (4, [names['1'], 'native'], '')])

    def test_shared_recursive_and_unresolved(self):
        rows = [(2, ['sub_00570040', '_sub_00562BB0', 'sub_00562BB0'], ''),
                (3, ['sub_0042BCC0', 'sub_00562BB0', 'native'], ''),
                (4, [], ''), (5, ['sub_00570040', 'sub_00573780'], '')]
        s = inventory.summarize(rows, set(inventory.RUST) | {inventory.WHEEL, inventory.SOLVER})
        self.assertEqual(s['inc']['00562BB0'], 5)
        self.assertEqual(s['shared']['00562BB0'], 3)
        self.assertEqual(s['inner']['00562BB0'], 2)
        self.assertEqual(s['inner'][None], 7)
        self.assertEqual(s['other_symbols'], {'native': 3, '—': 4})
        self.assertEqual(sorted(s['branches'].values()), [3, 4, 7])

    def test_hypothesis_and_sessions(self):
        rows = {a: dict(graphics=[], hooks=[], tags=[], api=[], calls=[])
                for a in ('00401010', '00401020', inventory.WHEEL)}
        frames = ['sub_0042BCC0', 'sub_00401010']
        reports = {key: dict(rows=[(1, frames, '')]) for key in ('one/a', 'one/b', 'two/c')}
        inventory.collect(rows, reports)
        self.assertEqual(rows['00401010']['sessions'], 2)
        self.assertEqual(rows['00401010']['group'], inventory.WHEELS)
        self.assertTrue(rows['00401010']['source'].startswith('Гипотеза'))
        self.assertEqual(rows['00401020']['group'], inventory.UNKNOWN)

    def test_ports(self):
        inventory.verify_ports()
        self.assertEqual(inventory.RUST['005692B0'], ('box_pair', 'process_vehicle_contacts'))
        self.assertEqual(inventory.RUST['005691C0'], ('box_pair', 'collide_vehicle_pair'))
        self.assertEqual(inventory.RUST['00566840'], ('box_pair', 'select_face_contacts'))
        self.assertEqual(inventory.RUST['00566260'], ('box_pair', 'clip_box_face'))
        self.assertEqual(inventory.RUST['00566C40'], ('box_pair', 'collide_oriented_boxes'))
        self.assertNotIn('006042B0', inventory.RUST)
        self.assertEqual(inventory.RUST['0044E0F0'], ('tire', 'update_tire_forces'))
        self.assertEqual(inventory.MANUAL['0044E0F0'], inventory.WHEELS)
        self.assertEqual(inventory.RUST['0042BCC0'], ('suspension', 'update_wheel_suspension'))
        self.assertEqual(inventory.RUST['005639E0'], ('sweep', 'sweep_wheel_sphere'))
        self.assertEqual(inventory.MANUAL['00529300'], inventory.WHEELS)
        self.assertEqual(inventory.RUST['00573780'], ('solver', 'step_rigid_bodies'))
        self.assertEqual(inventory.MANUAL['0052A170'], inventory.PHYS)
        self.assertEqual(inventory.RUST['00574A50'], ('solver', 'solve_contact_lcp'))
        self.assertNotIn('00575420', inventory.RUST)
