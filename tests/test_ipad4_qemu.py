import unittest

from scripts.ipad4_qemu import parse_run, compare, executed_blocks
from scripts.ipad4_calibration import box_reference
from scripts.ipad4_mca import paths


class OfflineBenchmark(unittest.TestCase):
    def test_icount_retry(self):
        block = 'Trace 0: 0x1234 [00000480/000000004001642c/00000420/ff022201] clip'
        stop = 'Stopped execution of TB chain before 0x1234 [000000004001642c] clip'
        self.assertEqual(list(executed_blocks([block, stop, block])), [block])
        self.assertEqual(list(executed_blocks([block, block])), [block, block])
        with self.assertRaises(ValueError):
            list(executed_blocks([block, stop.replace('642c', '6420')]))

    def test_require_complete_and_matching(self):
        cases = ['visible=86','visible=566','visible=0','visible=771','skin=771']
        lines = [case+' scalar_ticks=100 neon_ticks=80 mismatches=0' for case in cases]
        log = '\n'.join(['ticks_16000_nop=1000', *lines, 'output=123', 'PASS'])
        self.assertEqual(parse_run(log)[2], '123')
        for field in ('mismatches=0', 'PASS', 'ticks_16000_nop=1000', 'output=123', 'skin=771'):
            with self.assertRaises(ValueError):
                parse_run(log.replace(field, 'invalid', 1))

    def test_refuse_different_baselines(self):
        report = dict(setup={'flags': ['-O3']}, fingerprint='123', batches=[dict(case='visible=86')])
        for change in (dict(setup={}), dict(fingerprint='456'), dict(batches=[])):
            with self.assertRaises(ValueError):
                compare(report, {**report, **change})

    def test_missing_trace(self):
        with self.assertRaises(ValueError):
            paths('', '')

    def test_hardware_reference(self):
        rows = [f'[BOX4] frame={i} count=771 total={771*i} mismatch=0 packed={n} hits=120 us={100 if n else 400}'
                for i in range(40,481,40) for n in (0,1,1,0)]
        log = '\n'.join(rows)
        self.assertEqual(box_reference(log)['scalar'], 400)
        for field in ('hits=120', 'mismatch=0', 'packed=0', 'total=30840'):
            with self.assertRaises(ValueError):
                box_reference(log.replace(field, field+'1', 1))

class DecodeBenchmark(unittest.TestCase):
    def test_require_exact_results(self):
        from scripts.ipad4_decode import parse
        sample = 'ticks_16000_nop=1000 lifted=84 scalar=65 neon=44 mismatches=0\nPASS\n'
        self.assertEqual(parse(sample), (1000,84,65,44))
        for bad in ('mismatches=1','mismatches=00'):
            with self.assertRaises(ValueError):
                parse(sample.replace('mismatches=0',bad))

    def test_inclusive_collision_stacks(self):
        from scripts.ipad4_decode import collisions
        from pathlib import Path
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)/'stacks.tsv'
            path.write_text('a\tid\t5\tsub_00570040\n'
                            'a\tid\t2\tsub_005692B0\tg_mem_base\tsub_00570040\tsub_00570040\n'
                            'b\tid\t1\tsub_005692B0\tsub_005691C0\n')
            self.assertEqual(collisions(path), {'sub_005692B0':3,'sub_00570040':2,'sub_005691C0':1})
