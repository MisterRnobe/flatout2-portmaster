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
        self.assertEqual(result.count('fo2_load_material(ebx,edi)'), 3)
        self.assertEqual(result.count('fo2_release_material(MEM32(esp + 0x10))'), 4)
        self.assertEqual(result.count('fo2_release_material(eax)'), 1)
        self.assertEqual(result.count('fo2_suspend_material(ecx)'), 1)
        self.assertEqual(result.count('fo2_describe_material(edi,esi)'), 1)
        for pc in ('005AC497', '005AC4AE', '005AC4BF', '005AC4CC', '005AC4E3', '005AC501',
                   '005ACAFE', '005ACB4E', '005ACC55', '005ACCC5', '005ACD33', '005ACE17',
                   '005AD3BF', '005AD3E0', '005AD3FA'):
            self.assertNotIn('0x' + pc + ': call', result)
        self.assertNotIn('MEM32(0x8DA788)', result)
        self.assertNotIn('FO2_RESOURCE_REF(', result)
        with self.assertRaisesRegex(ValueError, 'Changed material loader'):
            direct_material_calls(source.replace('0x005AC501: call', '0x005AC501: changed', 1))
        # A device call with the same offset as End must remain intact.
        self.assertIn('0x005AF2BE: call dword ptr [edx + 0x10c]', result)
        with self.assertRaisesRegex(ValueError, 'Changed material'):
            direct_material_calls(source.replace('0x005B1674: call', '0x005B1674: changed'))


if __name__ == '__main__':
    unittest.main()
