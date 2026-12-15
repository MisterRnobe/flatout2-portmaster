import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from graphics_sites import inventory, observations, scan

UNIT = 'recomp_0023.c'


def parse(source, events):
    sites = {}
    scan(UNIT, source.splitlines(), {(UNIT, k): v for k, v in events.items()}, sites)
    return sites


class SiteTest(unittest.TestCase):
    def test_multiline_macro(self):
        source = """if ((edx = FO2_DRAW_RANGE(eax, 1, MEM32(esi + 0x14),
        MEM32(esp + 0xC), 1, 0, 0, 4)) != 0) {
    eax = 0;
} else {
    RECOMP_ICALL(MEM32(edx + 0x148)); /* 0x005AD64E: call dword ptr [edx + 0x148] */
}
"""
        site, = parse(source, {2: {1}, 5: {0x7e002520}}).values()
        self.assertTrue(site.accepted)
        self.assertEqual(site.targets, {(2, 82)})

    def test_table_overwrite_requires_all_copies(self):
        block = """    if ((edx = FO2_DEVICE_DIRECT(57, 3, eax, 1, 0)) != 0) {
        eax = 0;
    } else {
        RECOMP_ICALL(MEM32(edx + 0xE4)); /* 0x005A5F6B: call dword ptr [edx + 0xe4] */
    }
    RECOMP_FLAGS_IN();
    edx = MEM32(esi); /* 0x005A5F70: mov edx, dword ptr [esi] */
"""
        first, = parse(block, {}).values()
        self.assertTrue(first.discards_table())
        for variant in [block.replace('MEM32(esi)', 'MEM32(edx)'),
                        block.replace('    RECOMP_FLAGS_IN();', 'L_005A5F70:')]:
            combined, = parse(block + variant, {}).values()
            self.assertFalse(combined.discards_table())

    def test_duplicates_and_fallback(self):
        block = """if (FO2_DEVICE_DIRECT(57, 3, eax, 1, 0)) {
} else {
    RECOMP_ICALL(MEM32(ecx + 0xE4)); /* 0x005A5F6B: call dword ptr [ecx + 0xe4] */
}
"""
        sites = parse(block * 2, {1: {1}, 5: {0}, 7: {0x7e002390}})
        site, = sites.values()
        self.assertEqual(site.copies, {1, 5})
        self.assertEqual(site.slot, '57')
        self.assertTrue(site.accepted and site.declined)
        self.assertEqual(site.targets, {(2, 57)})

    def test_shared_slots(self):
        source = """if (FO2_STATE_ARGS(MEM32(ecx + 0x10), 4, 1, eax)) {
} else {
    FO2_SETUP_STACK(ecx, 4); /* 0x00AFF551: call dword ptr [ecx + 0x10] */
}
"""
        sites = parse(source, {1: {0}, 3: {1, 0x7e008040, 0x7e009040}})
        state, setup = sites.values()
        self.assertFalse(state.accepted or state.targets)
        self.assertTrue(setup.accepted)
        self.assertEqual(setup.targets, {(8, 4), (9, 4)})

    def test_unhooked_and_cache(self):
        source = """ecx = FO2_DEVICE_LOAD(eax); /* 0x00590001: mov ecx, dword ptr [eax] */
    RECOMP_ITAIL(MEM32(ecx + 0x50)); /* 0x00590002: jmp dword ptr [ecx + 0x50] */
"""
        load, call = parse(source, {1: {0, 1}, 2: {0x7e003140}}).values()
        self.assertTrue(load.accepted and load.declined)
        self.assertEqual(call.hook, 'INDIRECT')
        self.assertEqual(call.targets, {(3, 20)})
        with self.assertRaisesRegex(ValueError, 'Slot mismatch'):
            parse(source, {2: {0x7e003130}})

    def test_missing_and_stale(self):
        for source in ['FO2_BIND_BUFFER(eax, 1, edx, 0)', 'FO2_CLEAR_FRAME(eax,0,0,0)\nFO2_OPEN_ADAPTER()']:
            with self.assertRaisesRegex(ValueError, 'Cannot locate'):
                parse(source, {})
        with self.assertRaisesRegex(ValueError, 'Stale'):
            parse('x = 0;', {1: {0x7e002390}})

    def test_compiled_variant_uses_its_own_lines_and_shared_site_key(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / UNIT).write_text('unmodified lift')
            log = root / 'run.log'
            log.write_text('[FO2 SITE] recomp_0023_models.c:2 00000001\n')
            with self.assertRaisesRegex(ValueError, 'Missing lift'):
                inventory(root, [log], root)
            (root / 'models').mkdir()
            (root / 'models/recomp_0023_models.c').write_text(
                '\necx = FO2_DEVICE_LOAD(eax); /* 0x00590001: mov ecx, dword ptr [eax] */')
            sites = inventory(root, [log], root)
            self.assertTrue(sites[UNIT, 0x590001, 'DEVICE_LOAD'].accepted)
            with log.open('a') as out:
                out.write(f'[FO2 SITE] {UNIT}:1 00000001\n')
            with self.assertRaisesRegex(ValueError, 'Mixed variants'):
                inventory(root, [log], root)

    def test_logs(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            a, b = root / 'a', root / 'b'
            a.write_text(f'[FO2 SITE] {UNIT}:1 00000001\n')
            b.write_text(f'[FO2 SITE] {UNIT}:1 00000000\n')
            self.assertEqual(observations([a, b]), {(UNIT, 1): {0, 1}})
            with self.assertRaisesRegex(ValueError, 'Missing lift'):
                inventory(root, [a])
            b.write_text('ordinary build')
            with self.assertRaisesRegex(ValueError, 'No FO2 SITE'):
                observations([a, b])


if __name__ == '__main__':
    unittest.main()
