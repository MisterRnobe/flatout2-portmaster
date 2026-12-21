"""Display discovery without an adapter, device, graphics SDK or window."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from display_calls import display_calls
from fo2_abi_inventory import display_queries

GEN = ROOT / 'work/gen'
TYPES = ROOT / 'work/pcrecomp/runtime/recomp32'
GUEST = ROOT / 'runtime/guest'


class DisplayCallsTest(unittest.TestCase):
    def run_check(self, windows=None):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'display'
            flags = []
            if windows:
                flags = ['-DCHECK_LIFT', '-I', TYPES, '-I', folder]
                (Path(folder) / 'queries.inc').write_text(windows)
            subprocess.run(['c++', '-std=c++17', '-I', GUEST, *flags,
                            Path(__file__).with_name('display_queries_check.cpp'), '-o', exe], check=True)
            subprocess.run([exe], check=True)

    def test_records(self):
        self.run_check()

    @unittest.skipUnless((GEN / 'recomp_0023.c').exists() and (TYPES / 'recomp_types.h').exists(),
                         'Needs local game lift')
    def test_live_windows(self):
        def unit(name, copies):
            result = display_calls((GEN / name).read_text(), name)
            self.assertEqual(display_calls(result, name), result)
            self.assertEqual(result.count('fo2_display_'), copies)
            queries = list(display_queries(name, result.splitlines()))
            self.assertEqual(len(queries), copies)
            self.assertEqual(len({row[2] for row in queries}), 13 if copies == 13 else 15)
            with self.assertRaises(ValueError):
                display_calls(result.replace('fo2_display_', 'changed_', 1), name)
            return result
        probe = unit('recomp_0023.c', 13)
        modes = unit('recomp_0024.c', 35)
        self.assertNotIn('0x8DA784', modes)
        self.assertNotIn('FO2_SETUP_STACK', modes)

        def block(source, first, last):
            start = source.rindex('\n', 0, source.index('/* 0x' + first + ':'))
            end = source.index('    RECOMP_FLAGS_IN();', source.index('/* 0x' + last + ': display */'))
            return source[start:end]

        # Execute the real bit test and both successors, preserving the two
        # interleaved stores and the original stack address for the mode.
        self.run_check('''
    for (uint32_t flag : {0u,4u,0x24u}) {
        ecx=flag;
        edi=0;
        esi=0x200;
        ebp=0x800;
        MEM32(ebp+0x20)=99;
        MEM32(esp+0x20)=77;
''' + block(probe,'005A5A81','005A5B47') + '''
L_005A5BCA:
        assert(esp==0x1000 && MEM32(esi+0x228)==bool(flag&4));
        assert(MEM32(ebp+0x20)==(flag&4 ? 0u : 99u));
        assert(MEM32(esp+0x20)==(flag&4 ? 960u : 77u));
        if (flag&4) assert(!eax && MEM32(esp+0x2C)==22);
    }
    ebp=123;
    edi=456;
    ebx=789;
''' + block(probe,'005A587C','005A5887') + '''
    assert(eax==1 && esp==0xff8 && MEM32(esp)==456 && MEM32(esp+4)==123);
    assert(MEM32(0x8DA784)==0);
    esp=0x1000;
    MEM32(esp+0x20)=0x500;
''' + block(modes,'005B06A7','005B06B9') + '''
    assert(esp==0xffc && MEM32(esp)==123 && ebp==0x500 && eax==1);
    ecx=0;
    MEM32(esp+0x34)=23;
''' + block(modes,'005B06E3','005B06F7') + '''
    assert(!eax && esi==esp+0x1C && MEM32(esi+12)==23 && MEM32(esi)==960);
    eax=42;
''' + block(modes,'005B0AD8','005B0AEE') + '''
    assert(!eax && esp==0xffc && MEM32(ebp+0x50)==42);
    assert(!std::strcmp((char*)ptr(esp+0x234,12),"Test driver"));
''')
