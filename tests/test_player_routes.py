"""Keep game method dispatch independent of the offline compiler's token space."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from check_renderer_dependencies import OFFLINE_ROUTES, RETIRED_IMPORTS, check_guest_routes
from refresh_guest_hooks import retire_graphics_imports


class PlayerRoutesTest(unittest.TestCase):
    def test_links(self):
        player = 'fo2_session_open fo2_session_close fo2_session_probe recomp_lookup_import'
        compiler = 'd3dx_recomp_dispatch_table fo2_submit_state recomp_lookup_cacheable'
        self.assertFalse(check_guest_routes(player, offline=False))
        self.assertTrue(check_guest_routes(compiler, offline=True))
        for route in OFFLINE_ROUTES + RETIRED_IMPORTS:
            with self.assertRaises(ValueError):
                check_guest_routes(player + ' ' + route, offline=False)
        with self.assertRaises(ValueError):
            check_guest_routes(player, offline=True)
        with self.assertRaises(ValueError):
            check_guest_routes(compiler + ' sub_005FFA80', offline=True)

    def test_remove_only_graphics_imports(self):
        dispatch = """const recomp_dispatch_entry_t recomp_dispatch_table[] = {
    { 0x005FFA70u, sub_005FFA70 },
    { 0x005FFA80u, sub_005FFA80 },
    { 0x005FFA86u, sub_005FFA86 },
    { 0x005FFA8Cu, sub_005FFA8C },
    { 0x005FFA92u, sub_005FFA92 },
    { 0x005FFA98u, sub_005FFA98 },
};
const uint32_t recomp_dispatch_count = 6;
"""
        imports = ('    { 0x006523BCu, "d3d9.dll!Direct3DCreate9" },\n'
                   '    { 0x006523C0u, "gdi32.dll!DeleteObject" },\n'
                   '    { 0x006523C4u, "d3dx9_30.dll!D3DXLoadSurfaceFromMemory" },\n'
                   '    { 0x006523C8u, "d3dx9_30.dll!D3DXSaveSurfaceToFileA" },\n'
                   '    { 0x006523CCu, "d3dx9_30.dll!D3DXCreateEffect" },\n')
        for unit, original, removed, kept in (
            ('recomp_dispatch.c', dispatch, 'sub_005FFA80', 'sub_005FFA98'),
            ('recomp_imports.c', imports, 'Direct3DCreate9', 'DeleteObject'),
        ):
            updated = retire_graphics_imports(original, unit)
            self.assertNotIn(removed, updated)
            self.assertNotRegex(updated, r'sub_005FFA(86|8C|92)|D3DX')
            self.assertIn(kept, updated)
            self.assertEqual(updated, retire_graphics_imports(updated, unit))
            self.assertEqual(original, retire_graphics_imports(original, 'd3dx_' + unit))
            with self.assertRaises(ValueError):
                retire_graphics_imports(original.replace(removed, 'other'), unit)
        self.assertIn('sizeof(recomp_dispatch_table)', retire_graphics_imports(dispatch, 'recomp_dispatch.c'))

    def test_ordinary_slots_and_imports(self):
        code = r"""
#include <assert.h>
#include "arm64_guest.h"
static uint32_t table[4];
ptrdiff_t g_mem_base;
static void manual(void) {}
static void engine(void) {}
static void imported(void) {}
recomp_func_t recomp_lookup_manual(uint32_t va){return va==4 ? manual : 0;}
recomp_func_t recomp_lookup(uint32_t va){return va==8 ? engine : 0;}
recomp_func_t recomp_lookup_import(uint32_t va){return va==12 ? imported : 0;}
// No cacheable graphics resolver is linked into this fixture.
int main(void) {
    uint32_t receiver=0x7e200001u;
    g_mem_base=(ptrdiff_t)table-receiver;
    table[2]=8;
    assert(FO2_SLOT(receiver,8)==8);
    recomp_func_t cases[]={manual,engine,imported,0};
    for (unsigned i=0;i<4;i++) {
        const uint32_t target=i==3 ? 0x7e002390u : 4*(i+1);
        recomp_func_t fn;
        NFS_ICALL_RESOLVE(target,fn);
        assert(fn==cases[i]);
    }
}
"""
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'dispatch'
            subprocess.run(['cc', '-std=gnu11', '-O2', '-DFO2_STATE_HOOKS',
                            '-I', ROOT / 'runtime/guest', '-I', ROOT / 'work/macos/include',
                            '-x', 'c', '-', '-o', exe], input=code, text=True, check=True)
            subprocess.run([exe], check=True)
