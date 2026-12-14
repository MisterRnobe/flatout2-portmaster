import sys
import unittest
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'scripts'))
from material_calls import direct_material_calls

unit = root / 'work/gen/recomp_0024.c'


class MaterialCallsTest(unittest.TestCase):
    def test_missing_site(self):
        with self.assertRaises(ValueError):
            direct_material_calls('')

    @unittest.skipUnless(unit.is_file(), 'requires local Zoom lift')
    def test_mac_unit(self):
        source = unit.read_text()
        result = direct_material_calls(source)
        self.assertEqual(result.count('fo2_capture_material(ebx);'), 3)
        for name in ('material_textures', 'bind_material', 'restore_material'):
            self.assertEqual(result.count('fo2_' + name + '(MEM32('), 1)
        for address in ('5ACEED', '5AD31F', '5AD33F', '5AD35F', '5AD37B',
                        '5B1074', '5B10A2', '5B10B8', '5B163A', '5B1663', '5B1674'):
            self.assertNotIn('0x00' + address + ': call', result)
        # A device call with the same offset as End must remain intact.
        self.assertIn('0x005AF2BE: call dword ptr [edx + 0x10c]', result)
        with self.assertRaisesRegex(ValueError, 'Changed material'):
            direct_material_calls(source.replace('0x005B1674: call', '0x005B1674: changed'))


if __name__ == '__main__':
    unittest.main()
