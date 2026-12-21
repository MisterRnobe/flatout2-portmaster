import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import color_copy_calls as lift


class ColorCopyTest(unittest.TestCase):
    def setUp(self):
        old = '    legacy();\n'
        digest = hashlib.sha256(old.encode()).hexdigest()
        sites = [(*site[:-1], digest) for site in lift._COPIES]
        source = ''.join(f'L_{label}:\n{old}{end}\n' for label, end, *_ in sites)
        with patch.object(lift, '_COPIES', sites):
            self.source = lift.color_copies(source)
            with self.assertRaises(ValueError):
                lift.color_copies(source.replace('legacy()', 'changed()', 1))

    def test_refresh(self):
        self.assertEqual(lift.color_copies(self.source), self.source)
        self.assertEqual(self.source.count('fo2_copy_color_to_mip('), 2)
        for token in ('0x478', '0x50', '005A9ED1', '005AA71C', '005AA487'):
            with self.assertRaises(ValueError):
                lift.color_copies(self.source.replace(token, 'changed', 1))

    def test_post_branches(self):
        code = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[1024], calls;
#define MEM32(p) mem[(p)/4]
static Fo2CopyResult result;
Fo2CopyResult fo2_copy_color_to_mip(uint32_t texture, uint32_t w, uint32_t h) {
    ++calls;
    assert(texture==123 && w==480 && h==270);
    return result;
}
'''
        for i, (label, end, *_rest) in enumerate(lift._COPIES):
            body = self.source.split(f'L_{label}:\n')[1].split(end)[0]
            failure = ('005A9ED1', '005AA71C')[i]
            code += f'''
static uint32_t run{i}(uint32_t target) {{
    uint32_t eax=42, esp=80, esi={0 if i else 'target'}, ebx=128;
    MEM32(ebx+0x478)={'target' if i else 0};
    {body}
    assert(esp==80 && eax==0);
    return 7;
L_{failure}:
    assert(esp==80);
    return eax;
}}
'''
        code += r'''
int main(void) {
    MEM32(512+0x50)=123;
    MEM32(512+0x38)=480;
    MEM32(512+0x3c)=270;
    assert(run0(0)==0x8876086cu && run1(0)==0x8876086cu && !calls);
    result=FO2_COPY_READY;
    assert(run0(512)==7 && run1(512)==7);
    result=FO2_COPY_NO_COLOR;
    assert(run0(512)==0x88760866u && run1(512)==0x88760866u);
    result=FO2_COPY_INVALID;
    assert(run0(512)==0x8876086cu && run1(512)==0x8876086cu && calls==6);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'copy'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)
