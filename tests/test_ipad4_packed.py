import unittest

from scripts.ipad4_packed import adapt


class PackedGuestTest(unittest.TestCase):
    def test_guest_read_write_alignment(self):
        before = """*(float*)ADDR(edi + 0x84) = _v;
fp_push(*(float*)&MEM32(ecx + 0x38));
_st[0] -= (double)*(float*)ADDR(eax + 0x40);
*(double*)ADDR(esp) = *(double*)&MEM64(esi);
float native = *(float*)ptr;"""
        after = """*(recomp_f32_una*)ADDR(edi + 0x84) = _v;
fp_push(*(recomp_f32_una*)&MEM32(ecx + 0x38));
_st[0] -= (double)*(recomp_f32_una*)ADDR(eax + 0x40);
*(recomp_f64_una*)ADDR(esp) = *(recomp_f64_una*)&MEM64(esi);
float native = *(float*)ptr;"""
        self.assertEqual(adapt(before), after)
        self.assertEqual(adapt(after), after)
