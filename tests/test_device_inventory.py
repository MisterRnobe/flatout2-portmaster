"""Device lifetime inventory for lifted code and host-side guest readers."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from fo2_abi_inventory import direct_virtuals, global_accesses, renderer_fields


class DeviceInventoryTest(unittest.TestCase):
    def test_renderer_field_copies_and_barriers(self):
        lines = ['eax = MEM32(0x008DA788u);', 'MEM32(esi + 0x4) = eax; /* 0x005A6BA5: mov */',
                 'ecx = MEM32(0x8DA718);', 'ebx = ecx;', 'ecx = 0;',
                 'eax = MEM32(ebx + 0x4);', 'eax = MEM32(ecx + 0x4);',
                 'RECOMP_CALL(sub_005A6000);', 'eax = MEM32(ebx + 0x4);',
                 'edx = MEM32(0x8DA798);', 'edx = MEM32(edx + 0x4);',
                 'eax = MEM32(edx + 0x4);']
        self.assertEqual([(n, key, op) for _, n, _, key, op, _ in renderer_fields('lift', lines)],
                         [(2, '8da788', 'store'), (6, '8da718', 'load'), (11, '8da798', 'load')])

    def test_address_argument_and_storage(self):
        lines = [
            'void sub_005A6A50(void) {',
            '    PUSH32(esp, 0x008DA788u); /* 0x005A6B7D: push 0x8da788 */',
            '    eax = MEM32(0x8DA788); /* 0x005A6B9D: mov eax, dword ptr [0x8da788] */',
            '    MEM32(0x8da784UL) = edi;',
            '    // MEM32(0x8da788)',
            '    eax = MEM32(0x8DA7880); /* 0x8da788 */',
        ]
        self.assertEqual(list(global_accesses('lift', lines)), [
            ('lift', 2, '0x005A6B7D', '8da788', 'sub_005A6A50', 'push-address'),
            ('lift', 3, '0x005A6B9D', '8da788', 'sub_005A6A50', 'load'),
            ('lift', 4, '', '8da784', 'sub_005A6A50', 'store')])
        self.assertEqual(list(global_accesses('host', ['group.device=read32(0x8da788);'])),
                         [('host', 1, '', '8da788', '', 'load')])

    def test_display_mode_with_interleaved_fields(self):
        before = ['ecx = MEM32(0x8DA784);', 'edx = MEM32(ecx);',
                  'PUSH32(esp, ebx);', 'PUSH32(esp, eax);', 'PUSH32(esp, ecx);']
        fields = ['MEM32(ebp + 0x20) = edi; /* 0x005A5B3A: mov */',
                  'MEM32(esi + 0x228) = 1;']
        call = ['RECOMP_ICALL(FO2_SLOT(edx,0x20)); /* 0x005A5B47: call */']
        self.assertEqual(list(direct_virtuals('lift', before + fields + call, {})),
                         [('lift', 8, '0x005A5B47', '8da784', 8)])
        for barrier in ('MEM32(esp + 0x0) = edi;', 'ecx = 0;', 'edx = 0;', 'PUSH32(esp, eax);',
                        'RECOMP_CALL(sub_005A6000);'):
            self.assertFalse(list(direct_virtuals('lift', before + [barrier] + fields + call, {})))

    def test_reset_and_hook_fallback(self):
        lines = ['eax = MEM32(0x008DA788u);', 'ecx = MEM32(eax);',
                 'PUSH32(esp, 0x008DA410u);', 'PUSH32(esp, eax);',
                 'RECOMP_ICALL(FO2_SLOT(ecx,0x40)); /* 0x005A622F: call */']
        self.assertEqual(list(direct_virtuals('lift', lines, {})),
                         [('lift', 5, '0x005A622F', '8da788', 16)])
        self.assertFalse(list(direct_virtuals('lift', lines, {('lift', 0x5A622F, 'RESET'): None})))
