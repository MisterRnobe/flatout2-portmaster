"""Execute the lifted texture factories and both loader stack layouts."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import texture_calls as lift


class TextureCallsTest(unittest.TestCase):
    def test_factories_and_mip_offsets(self):
        program = r'''
#include "frame_submission.h"
#include <assert.h>
static uint32_t mem[0x69c100/4];
#define MEM32(p) mem[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
static unsigned calls;
uint32_t fo2_create_image(uint32_t out,uint32_t w,uint32_t h,uint32_t n,
                          uint32_t faces,uint32_t usage,uint32_t fmt,uint32_t pool) {
    ++calls;
    assert(out==0x450 && w==64 && h==(faces==6 ? 64 : 32));
    assert(n==3 && usage==5 && fmt==23 && pool==2);
    assert(faces==(calls==1 ? 1 : 6));
    MEM32(out)=99;
    return 0;
}
uint32_t fo2_map_image(uint32_t handle,uint32_t face,uint32_t level,uint32_t out,
                       uint32_t rect,uint32_t flags) {
    assert(handle==99 && face==5 && level==2 && !rect && !flags);
    assert(out==0x100+(calls==2 ? 0x54 : 0x50));
    ++calls;
    return 0;
}
uint32_t fo2_select_upload(uint32_t handle,uint32_t face,uint32_t level,
                           uint32_t output,uint32_t* local) {
    assert(handle==99 && face==5 && level==2 && output==0x134);
    ++calls;
    return 0;
}
int main(void) {
    uint32_t esp=0x100,esi=0x400,ebp=64,ebx=32,edi=0,eax,ecx,edx,fo2_upload_local[3];
    MEM32(esi+0x54)=23;
    MEM32(esp+0x14)=3;
    MEM32(esp+0x18)=5;
    MEM32(esp+0x1C)=2;
''' + lift._PREFIX['D977'] + r'''
    assert(esp==0x100 && edi==0x450 && !eax && MEM32(edi)==99);
    esp+=12;
    eax=7; ecx=2; edx=5;
    MEM32(esp+4)=64;
    MEM32(esp+8)=3;
    MEM32(0x69BFE8+7*4)=23;
''' + lift._PREFIX['DAC0'] + r'''
    assert(esp==0x100 && ebx==0x450 && !eax && MEM32(ebx)==99);
    assert(MEM32(esi+8)==4 && MEM32(esi+12)==7 && MEM32(esi+0x40)==3);
    assert(MEM32(esi+0x38)==64 && MEM32(esi+0x3c)==64);
    MEM32(esp+0x90)=MEM32(esp+0x8c)=esi;
    MEM32(esp+0x18)=MEM32(esp+0x14)=2;
    MEM32(esp+0x28)=5;
    esi=ebp=99;
''' + ''.join(lift._PREFIX[k] for k in ('E1AE','E740','E29E','E847')) + r'''
    assert(esp==0x100 && calls==6);
}
'''
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'textures'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=program, text=True, check=True)
            subprocess.run([exe], check=True)

    def test_refresh_rejects_drift(self):
        unit = 'recomp_0023.c'
        body = '    MEM32(esp + 0x10) = esi; /* 0x005A9BA0: mov dword ptr [esp + 0x10], esi */\n' + lift._PREFIX['9B85']
        call = 'sub_005FFA86); /* 0x005A9BEB: call 0x5ffa86 */\n'
        body += lift._CONVERT + '    RECOMP_CALL_LW(0, ' + call
        body += '    RECOMP_CALL(' + call
        body += lift._RETIRE + '    eax = fo2_release_image(eax);\n'
        refreshed = lift.texture_calls(body, unit)
        self.assertEqual(lift.texture_calls(refreshed, unit), refreshed)
        self.assertNotIn('sub_005FFA86', refreshed)
        self.assertIn('fo2_upload_mip(esp,fo2_upload_local); esp+=40;', refreshed)
        self.assertIn('fo2_upload_mip(esp,0); esp+=40;', refreshed)
        with self.assertRaises(ValueError):
            lift.texture_calls(refreshed.replace('esp+=40', 'esp+=36'), unit)
        with self.assertRaises(ValueError):
            lift.texture_calls(body.replace('esp+=40', 'esp+=36'), unit)
        with self.assertRaises(ValueError):
            lift.texture_calls(body.replace('0x50', '0x54'), unit)
        with self.assertRaises(ValueError):
            lift.texture_calls(body + body, unit)
