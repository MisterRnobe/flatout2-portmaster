"""Exercise both lifted screenshot paths without game data."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import readback_calls as lift


class ReadbackCallsTest(unittest.TestCase):
    def test_repeat_and_drift(self):
        for unit, ranges in lift._RANGES.items():
            source = ''.join(f'{head}\n{body}\n\n{end}\n' for head, end, body in ranges)
            self.assertEqual(lift.readback_calls(source, unit), source)
            for head, end, body in ranges:
                with self.assertRaises(ValueError):
                    lift.readback_calls(source.replace(body, 'changed'), unit)

    def test_crop_and_stack(self):
        code = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[512], calls;
#define MEM32(p) mem[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
#define POP32_VAL(sp) (mem[((sp)+=4)/4-1])
uint32_t fo2_save_frame(uint32_t name,uint32_t crop) {
    assert(name==77);
    if (!calls++) assert(!crop);
    else {
        assert(crop && MEM32(crop)==12 && MEM32(crop+4)==20);
        assert(MEM32(crop+8)==70 && MEM32(crop+12)==90);
    }
    return 0;
}
static void capture(int windowed) {
    uint32_t esp=1024, esi=23, edi=24, ebx=25, ecx=123, eax, edx;
    MEM32(esp+4)=77;
    @start
    assert(esi==123);
    if (!windowed) goto L_005AB064;
    PUSH32(esp,ebx);
    PUSH32(esp,edi);
    esi=10; edi=2; ebx=5; eax=95; edx=70;
    MEM32(esp+0x14)=20;
    @save
L_005AB083:
    esi=POP32_VAL(esp);
    assert(esp+0x50==1024 && esi==23 && edi==24 && ebx==25);
}
int main(void) { capture(0); capture(1); assert(calls==2); }
'''
        start, save = lift._RANGES['recomp_0023.c']
        code = code.replace('@start', start[2]).replace('@save', save[2])
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'capture'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)
