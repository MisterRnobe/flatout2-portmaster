import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import sampler_calls as sc


class SamplerCallsTest(unittest.TestCase):
    def test_stack_cache_store_and_drift(self):
        store = '    MEM32(0x8E5694) = eax;\n'
        source = '    PUSH32(arg);\n' * 4 + store + '    FO2_DEVICE_STACK(ecx, 69, 4); /* 0x005AAB30: call */\n'
        call = '    fo2_set_sampler(0, FO2_SAMPLER_MAX_ANISOTROPY, eax); /* sampler 005AAB30 */'
        spec = (1, hashlib.sha256(source.encode()).hexdigest(), hashlib.sha256(call.encode()).hexdigest())
        with patch.dict(sc._UNITS, {'sample': spec}):
            result = sc.sampler_calls(source, 'sample')
            self.assertEqual(result, store + call + '\n    eax = 0;\n')
            with self.assertRaises(ValueError):
                sc.sampler_calls(result.replace('eax', 'ebx'), 'sample')
            self.assertEqual(sc.sampler_calls(result, 'sample'), result)
            with self.assertRaises(ValueError):
                sc.sampler_calls(source.replace('arg', 'ebx'), 'sample')
            with self.assertRaises(ValueError):
                sc.sampler_calls(result * 2, 'sample')

    def test_generated_units(self):
        addresses = set()
        keys = set()
        for unit in sc._UNITS:
            path = ROOT / 'work/gen' / unit
            if not path.exists():
                self.skipTest('requires local game lift')
            source = path.read_text()
            self.assertEqual(sc.sampler_calls(source, unit), source)
            self.assertNotRegex(source, sc._SETTER)
            addresses.update(re.findall(r'/\* sampler (\w+) \*/', source))
            keys.update(re.findall(r'fo2_set_sampler\(\w+, FO2_SAMPLER_(\w+),', source))
            if unit == 'recomp_0024.c':
                self.assertIn('RECOMP_ICALL(MEM32(ecx + 0x114u)); /* 0x005ACAFE:', source)
        self.assertEqual(len(addresses), 52)
        self.assertEqual(keys, set(sc._KEYS.values()))

    def test_player_and_offline_state_methods(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'state'
            for flags in ([], ['-DFO2_D3DX_LIFTED']):
                subprocess.run(['c++', '-std=c++17', *flags, ROOT / 'tests/scene_state_update_check.cpp',
                                '-o', exe], check=True)
                subprocess.run([exe], check=True)
