from pathlib import Path
import subprocess
import tempfile
import unittest
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from refresh_guest_hooks import ADAPTER_SITES, direct_adapter, SETUP_SITES, direct_setup, FRAME_BEGIN, FRAME_END, FRAME_CLEAR, FRAME_PRESENT, direct_frame, BUFFER_BINDS, DRAW_RANGES, STATE_WORDS, device_setters, direct_references, direct_resources, direct_state, direct_surfaces, refresh_unit, split_device_loads

SITES = DRAW_RANGES + BUFFER_BINDS


def descriptor_helpers(header):
    include = (Path(__file__).resolve().parents[1] / 'runtime/guest/graphics_descriptor.h')
    return f'#include "{include}"\n' + header[header.index('static inline uint32_t fo2_method('):
                                           header.index('#else\n// Game interfaces')]


class SpriteHooks(unittest.TestCase):
    def test_projector_queries(self):
        from refresh_guest_hooks import projector_queries
        source = """    MEM16(esi + 0x58) = (uint16_t)(LO16(eax)); /* 0x004C1F22: mov word ptr [esi + 0x58], ax */
    RECOMP_CALL(sub_005630D0); /* 0x004C297F: call 0x5630d0 */
    RECOMP_CALL(sub_005624E0); /* 0x004C3613: call 0x5624e0 */
    /* cmp ecx, eax */ /* 0x004C2F3D: cmp ecx, eax */
"""
        hooked = projector_queries(source * 2)
        self.assertEqual(hooked, projector_queries(hooked))
        self.assertEqual(hooked.count('if (fo2_trace_projectors)'), 8)
        with self.assertRaises(ValueError):
            projector_queries(source.replace('004C3613', '00000000'))

    def test_reset_decisions(self):
        from refresh_guest_hooks import reset_decisions
        source = """L_0046C9F2:
L_0046CBC7:
    MEM32(esi + 0x4A8) = 1; /* 0x0046ED51: mov dword ptr [esi + 0x4a8], 1 */
"""
        hooked = reset_decisions(source)
        self.assertEqual(hooked, reset_decisions(hooked))
        self.assertIn('fo2_reset_decision(ebp,"input")', hooked)
        self.assertIn('fo2_reset_decision(esi,"accepted")', hooked)
        for invalid in (source + source, source.splitlines()[0]):
            with self.assertRaises(ValueError):
                reset_decisions(invalid)

    def test_flare_decisions(self):
        from refresh_guest_hooks import flare_decisions
        source = """void sub_00596980(void) {
    RECOMP_ENTER(0x00596980u);
L_00596BFF:
L_00596C0D:
L_00596DBF:
    SET_LO8(eax, MEM8(esp + 0x10)); /* 0x00596E07: mov al, byte ptr [esp + 0x10] */
L_00596E13:
L_00597069:
    return;
L_00597074:
    return;
}
"""
        result = flare_decisions(source)
        self.assertEqual(flare_decisions(result), result)
        old = source.replace('L_00596DBF:', 'L_00596DBF:\n#ifdef FO2_SPRITE_BATCHES\n    flare_stage = 3;\n#endif')
        self.assertEqual(flare_decisions(old), result)
        with self.assertRaises(ValueError):
            flare_decisions(source.replace('00596E07', '00000000'))
        self.assertEqual(result.count('fo2_flare_decision(flare_stage,'), 2)
        self.assertLess(result.index('0x00596E07'), result.index('++flare_count'))
        self.assertLess(result.index('flare_bright +='), result.index('L_00596E13:'))
        for stage in range(5):
            self.assertEqual(result.count(f'flare_stage = {stage}'), 1)
        with self.assertRaises(ValueError):
            flare_decisions(source.replace('L_00596E13:', ''))

    def test_effect_passes(self):
        from refresh_guest_hooks import EFFECT_SITES, effect_passes
        sites = EFFECT_SITES['recomp_0010.c']
        source = """#include <assert.h>
#include <stdint.h>
static int handled, calls, native;
static uint32_t esp, eax, ecx=12, ebx=34, edx;
#define MEM32(x) (x)
#define RECOMP_ICALL(x) (++calls)
#define RECOMP_FLAGS_IN()
int fo2_effect_open(uint32_t r,uint32_t m) { assert(r==12 && m==10); return handled; }
uint32_t fo2_effect_draw(uint32_t o) { assert(o==(handled ? 14 : 10)); return handled ? 99 : 0; }
int fo2_effect_close(void) { return handled; }
int fo2_effect_single(uint32_t r,uint32_t m,uint32_t o,int reset) {
    assert(r==12 && m==10 && o==34 && !reset);
    ++native;
    return handled;
}
void render(void) {
    esp = 10;
"""
        for pc, slot in [('4CDA7A','74'), ('4CDA81','7C'), ('4CDA89','C8'), ('4CDA91','78'),
                         ('4C6FE1','74'), ('4C6FE7','7C'), ('4C7119','C8'), ('4C7121','78')]:
            if pc == '4C6FE1':
                source += '    if (!calls) assert(esp==14);\n    esp = 10;\n'
            source += f'    RECOMP_ICALL(FO2_SLOT(edi,0x{slot})); /* 0x00{pc}: call renderer */\n    RECOMP_FLAGS_IN();\n'
        source += """}
int main(void) {
    render();
    assert(calls==8 && esp==10);
    calls=0;
    handled=1;
    render();
    if (native) assert(native==2 && !calls && esp==22 && edx==99);
    else assert(calls==8 && esp==10);
}
"""
        patched = effect_passes(source, sites)
        self.assertEqual(patched, effect_passes(patched, sites))
        with self.assertRaises(ValueError):
            effect_passes(source.replace('0x7C', '0x70'), sites)
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'effects'
            for flags in ([], ['-DFO2_RT_SCENE_OBSERVER'], ['-DFO2_RT_SCENE_OBSERVER','-DFO2_GRAPHICS_SITES']):
                subprocess.run(['cc', *flags, '-x', 'c', '-', '-o', exe], input=patched, text=True, check=True)
                subprocess.run([exe], check=True)

    def test_standalone_draws(self):
        from refresh_guest_hooks import standalone_draws
        source = """#include <stdint.h>
#include <assert.h>
static uint32_t eax,ecx,edx,esi=77,esp=10,_flag_a,_flag_b,_flag_k,_cf;
static unsigned handled,original,flushes,appends;
#define MEM32(x) (x)
#define RECOMP_CALL(x) (++original)
#define RECOMP_ENTER(x)
#define RECOMP_RETURN() return
#define RECOMP_FLAGS_OUT()
#define FK_INC 1
void fo2_overlay_flush(void) { ++flushes; }
uint32_t fo2_overlay_append(uint32_t renderer,uint32_t input,uint32_t rect) {
    assert(renderer==77 && input==14);
    assert(rect==appends%2);
    ++appends;
    return handled ? 2 : 0;
}
uint32_t fo2_mesh_begin(uint32_t renderer,uint32_t material) {
    assert(renderer==77 && material==14);
    return handled;
}
int fo2_mesh_pass(uint32_t pass) { assert(pass==14); return handled; }
int fo2_mesh_end(void) { return handled; }
uint32_t fo2_scene_mesh(uint32_t wrapper,uint32_t object) {
    assert(wrapper==77 && object==14);
    return handled ? 123 : 0;
}
void sub_005ACF00(void) {
    RECOMP_ENTER(0x005ACF00u);
    RECOMP_CALL(sub_005AD450); /* 0x005ACF5F: call 0x5ad450 */
    RECOMP_FLAGS_OUT(); esp += 12; RECOMP_RETURN(); /* 0x005ACF66: ret 8 */
}
"""
        for pc in ('005AB480','005AB780','005AB5D0','005AB4C0','005AB510'):
            source += f"""void sub_{pc}(void) {{
    RECOMP_ENTER(0x{pc}u);
    eax = MEM32(0x8DA44C);
    ++original;
}}
"""
        for pc, end, size in (('005AB710','005AB72F',8), ('005AB760','005AB76F',8), ('005AB740','005AB75F',4)):
            source += f"""void sub_{pc}(void) {{
    RECOMP_ENTER(0x{pc}u);
    ++original;
    RECOMP_FLAGS_OUT(); esp += {size}; RECOMP_RETURN(); /* 0x{end}: return */
}}
"""
        source += """int main(void) {
    ecx=77;
    sub_005AB4C0();
    sub_005AB510();
    sub_005ACF00();
    assert(original==3 && esp==22);
    esp=10;
    handled=1;
    sub_005AB4C0();
#ifdef FO2_SPRITE_BATCHES
    assert(eax==2 && ecx==0x8DA450+192 && esp==18 && _flag_k==FK_INC);
#endif
    ecx=77; esp=10;
    sub_005AB510();
#ifdef FO2_SPRITE_BATCHES
    assert(eax==2 && ecx==42 && edx==30 && esp==18);
#endif
    ecx=77; esp=10;
    sub_005ACF00();
    assert(esp==22);
#ifdef FO2_SPRITE_BATCHES
    assert(original==3 && !eax && edx==123);
#else
    assert(original==6);
#endif
    sub_005AB480();
    sub_005AB780();
    sub_005AB5D0();
#ifdef FO2_SPRITE_BATCHES
    assert(flushes==3 && original==6);
#else
    assert(!flushes && original==9);
#endif
    original=0;
    for (handled=0; handled<=1; ++handled) {
        esp=10; ecx=77;
        sub_005AB710();
        assert(esp==18);
#ifdef FO2_SPRITE_BATCHES
        if (handled) assert(eax==1);
#endif
        esp=10;
        sub_005AB760();
        assert(esp==18);
        sub_005AB740();
        assert(esp==22);
    }
#ifdef FO2_SPRITE_BATCHES
    assert(original==3);
#else
    assert(original==6);
#endif
}
"""
        result = standalone_draws(source)
        self.assertEqual(result, standalone_draws(result))
        legacy = """#ifdef FO2_SPRITE_BATCHES
    extern int fo2_scene_overlay(uint32_t);
    if (fo2_scene_overlay(esi)) {
        eax = 0;
        goto L_005AB6F3;
    }
#endif
"""
        self.assertEqual(standalone_draws(source + legacy), result)
        older = legacy.replace('uint32_t);', 'uint32_t,uint32_t);').replace('overlay(esi)', 'overlay(ebp,MEM32(esp + 0x10))')
        self.assertEqual(standalone_draws(source + older), result)
        previous = """#ifdef FO2_SPRITE_BATCHES
    extern uint32_t fo2_scene_mesh(uint32_t);
    uint32_t fo2_table = fo2_scene_mesh(esi);
    if (fo2_table) {
        edx = fo2_table;
        eax = 0;
    } else
#endif
"""
        old = source.replace('    RECOMP_CALL(sub_005AD450);', previous + '    RECOMP_CALL(sub_005AD450);')
        self.assertEqual(standalone_draws(old), result)
        for key in ('005AB510u', '005ACF66', '005AB72F', '005AB75F', '005AB76F', 'MEM32(0x8DA44C)'):
            with self.assertRaises(ValueError):
                standalone_draws(source.replace(key, 'changed'))
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'standalone'
            for flags in ([], ['-DFO2_SPRITE_BATCHES']):
                subprocess.run(['cc', '-std=c11', *flags, '-x', 'c', '-', '-o', exe],
                               input=result, text=True, check=True)
                subprocess.run([exe], check=True)

    def test_camera_hooks(self):
        from refresh_guest_hooks import camera_entry
        tail = """    ecx = MEM32(0x8DA718); /* 0x004C9D3A: mov ecx, dword ptr [0x8da718] */
L_004C9DB4:
"""
        patched = camera_entry(tail * 5)
        self.assertEqual(patched, camera_entry(patched))
        self.assertEqual(patched.count('    ; /* lifted label */'), 5)
        self.assertEqual(patched, camera_entry(patched.replace('    ; /* lifted label */\n', '')))
        self.assertEqual(patched.count('goto L_004C9DB4'), 5)
        self.assertNotIn('sub_0058AEA0', patched)
        self.assertLess(patched.index('fo2_camera_fixed();'), patched.index('fo2_camera_moving();'))
        self.assertNotIn('sub_0059E240', patched)
        previous = patched.replace('        fo2_camera_fixed();', '''        edi = MEM32(ebp + 0x1A4);
        eax = MEM32(esp + 0x28);
        PUSH32(esp, edi);
        RECOMP_CALL(sub_0058AEA0);
        RECOMP_FLAGS_IN();
        fo2_camera_fixed();''')
        self.assertEqual(camera_entry(previous), patched)
        legacy = previous.replace('        fo2_camera_moving();', '''        eax = edi + 0x10;
        PUSH32(esp, eax);
        RECOMP_CALL(sub_0059E240);
        RECOMP_FLAGS_IN();
        fo2_camera_moving();''')
        self.assertEqual(camera_entry(legacy), patched)
        with self.assertRaises(ValueError):
            camera_entry(tail.replace('004C9DB4', '004C9DB5'))

    from refresh_guest_hooks import AUX_READS
    AUX_CALLS = """void sub_00595000(void) {
    RECOMP_CALL(sub_0058B290); /* 0x00595031: call 0x58b290 */
    RECOMP_FLAGS_IN();
void sub_00596110(void) {
    RECOMP_CALL(sub_0058AF10); /* 0x00596335: call 0x58af10 */
    RECOMP_FLAGS_IN();""" + ''.join(
        f'\n{line} /* 0x{pc}: load */' for pc, line, _ in AUX_READS)

    def test_auxiliary_views(self):
        from refresh_guest_hooks import auxiliary_views
        calls = self.AUX_CALLS
        patched = auxiliary_views(calls)
        self.assertEqual(patched, auxiliary_views(patched))
        self.assertIn('fo2_aux_begin(MEM32(esp),eax,esi,MEM32(esp + 8),1,&aux_data,&aux_count)', patched)
        self.assertIn('fo2_aux_begin(edi,esi,eax,MEM32(esp),0,&aux_data,&aux_count)', patched)
        self.assertNotIn('fo2_aux_end', patched)
        self.assertEqual(patched.count('esp += 12;'), 1)
        self.assertEqual(patched.count('esp += 8;'), 1)
        self.assertIn('goto FO2_AUX_SORTED;', patched)
        self.assertNotIn('aux_pair', patched)
        self.assertIn('fo2_aux_queues(ebp + 0x1C0,eax);', patched)
        self.assertLess(patched.index('goto L_00596428;'), patched.index('RECOMP_CALL(sub_00553C80)'))
        old = '''    uint32_t aux_pair[2];
#ifdef FO2_RT_SCENE_OBSERVER
    if (aux_native) eax = aux_pair[1]; else
#endif
    eax = MEM32(esi + 0x4); /* 0x00596403: mov eax, dword ptr [esi + 4] */'''
        self.assertNotIn('aux_pair', auxiliary_views(calls + '\n' + old))
        self.assertEqual(patched.count('fo2_aux_complete(aux_used);'), 2)
        for invalid in (calls + calls, calls.replace('00596335', '00596336'),
                        calls.replace('00595332', '00595333'), calls.replace('005963C9', '005963CA')):
            with self.assertRaises(ValueError):
                auxiliary_views(invalid)

    def test_remove_old_checks(self):
        from refresh_guest_hooks import strip_scene_checks
        legacy = """#ifdef FO2_RT_SCENE_OBSERVER
    extern int fo2_sector_begin(uint32_t,uint32_t);
    extern void fo2_sector_end(void);
    if (fo2_mirror_nodes && fo2_sector_begin(MEM32(esp),eax)) {
        esp += 4; /* callee pops world */
    } else
#endif
    {
    RECOMP_CALL(sub_0058AEA0); /* 0x0058B041: call 0x58aea0 */
    RECOMP_FLAGS_IN();
#ifdef FO2_RT_SCENE_OBSERVER
        if (fo2_mirror_nodes) fo2_sector_end();
#endif
    }
#ifdef FO2_RT_SCENE_OBSERVER
    extern void fo2_visibility_finish(void);
    if (fo2_mirror_nodes) fo2_visibility_finish();
#endif
"""
        clean = strip_scene_checks(legacy)
        self.assertEqual(clean, strip_scene_checks(clean))
        self.assertEqual(clean.count('RECOMP_CALL(sub_0058AEA0)'), 1)
        self.assertNotIn('fo2_', clean)

    def test_primary_writer_dispatch_preserves_control_path(self):
        from refresh_guest_hooks import primary_writers
        original = """    RECOMP_ICALL_LW(0, FO2_SLOT(eax,0x4)); /* 0x004CA26A: call dword ptr [eax + 4] */
    RECOMP_FLAGS_IN();
L_004CA343:
    esi = MEM32(0x8DC890); /* 0x004CA343: mov esi, dword ptr [0x8dc890] */
    RECOMP_ICALL_LW(0, FO2_SLOT(eax,0)); /* 0x004CA359: call dword ptr [eax] */
    RECOMP_FLAGS_IN();
L_004CA367:"""
        result = primary_writers(original)
        self.assertEqual(primary_writers(result), result)
        self.assertIn('L_004CA343:\n#ifdef FO2_RT_SCENE_OBSERVER\n    ;', result)
        self.assertEqual(primary_writers(result.replace('    ; /* lifted label */\n', '')), result)
        self.assertLess(result.index('fo2_native_projectors(ebx,edi)'), result.index('0x004CA343:'))
        self.assertIn('goto L_004CA367;', result)
        self.assertNotIn('fo2_skip_writer', result)
        from refresh_guest_hooks import primary_dispatch
        sites = '''    edi = MEM32(ecx + 0x1AC); /* 0x004CA1F3: mov edi, dword ptr [ecx + 0x1ac] */
    RECOMP_CALL(sub_0058A870); /* 0x004CA242: call 0x58a870 */
    RECOMP_FLAGS_IN();
    ecx = MEM32(esp + 0x38); /* 0x004CA258: mov ecx, dword ptr [esp + 0x38] */'''
        hooked = primary_dispatch(sites)
        self.assertEqual(primary_dispatch(hooked), hooked)
        self.assertIn('goto L_004CA27B', hooked)
        self.assertEqual(hooked.count('RECOMP_CALL(sub_0058A870)'), 1)
        self.assertLess(hooked.index('fo2_dispatch_visible'), hooked.index('sub_0058A870'))
        self.assertNotIn('fo2_verify_', hooked)
        with self.assertRaises(ValueError):
            primary_dispatch(sites.replace('004CA1F3', '004CA1F4'))
        with self.assertRaises(ValueError):
            primary_dispatch(sites + sites)
        self.assertEqual(result.count('RECOMP_ICALL_LW'), 2)
        with self.assertRaises(ValueError):
            primary_writers(original.replace('004CA26A', '004CA26B'))

    def test_native_tree_entry_and_incremental_migration(self):
        from refresh_guest_hooks import tree_passes
        source = """    RECOMP_ENTER(0x005548A0u);
    ecx = MEM32(eax + edi + 0x4);
    RECOMP_ENTER(0x00554FA0u);
    edi = MEM32(ebx + 0x4);
"""
        result = tree_passes(source)
        self.assertEqual(tree_passes(result), result)
        self.assertEqual(result.count('if (fo2_tree_pass(MEM32(esp + 4),eax,MEM32(esp + 8)))'), 2)
        self.assertEqual(result.count('esp += 12; RECOMP_RETURN();'), 2)
        legacy = source.replace('MEM32(ebx + 0x4)', 'FO2_TREE_LIMIT(ebx)') + """    FO2_TREE_BIND(ebx);
#ifdef FO2_RT_SCENE_OBSERVER
    if (tree_input) {
        fo2_submit_billboards(tree_input,edi,MEM32(ebp + 0x7C));
        goto FO2_DETAIL_DONE;
    }
#endif
    FO2_TREE_DONE();
"""
        self.assertEqual(tree_passes(legacy), result)
        for invalid in (source + source, source.replace('005548A0', '005548A1')):
            with self.assertRaises(ValueError):
                tree_passes(invalid)

    def test_mip_writes(self):
        from refresh_guest_hooks import direct_mip_writes
        source = """#include <assert.h>
#include <stdint.h>
#define MEM32(x) mem[(x)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while(0)
#define RECOMP_FLAGS_OUT() (++flags)
#define RECOMP_RETURN() return
#define FO2_RESOURCE_STACK(t,m) do { \\
    assert(!accept && (t)==42 && MEM32(esp)==7 && MEM32(esp+4)==3); \\
    if ((m)==19) { assert(MEM32(esp+8)==128 && MEM32(esp+12)==(esp==108?99:0) && MEM32(esp+16)==(esp==108?11:0)); } \\
    esp+=(m)==19?20:8; ++calls; eax=0; } while(0)
#define FO2_RESOURCE_TAIL(t,m) do { assert(!accept && (t)==42 && MEM32(esp+4)==7 && MEM32(esp+8)==3); \\
    esp+=12; ++calls; eax=0; RECOMP_FLAGS_OUT(); } while(0)
static uint32_t mem[128],accept,calls,flags,esp,eax,ecx,edx;
uint64_t fo2_begin_mip(uint32_t h,uint32_t d,uint32_t l,uint32_t out,uint32_t rect,uint32_t mode) {
    assert(h==7 && d==42 && l==3 && out==128 && rect==(esp==128?99:0) && mode==(esp==128?11:0));
    return accept ? ((uint64_t)1<<32)|5 : 0;
}
uint64_t fo2_end_mip(uint32_t h,uint32_t d,uint32_t l) {
    assert(h==7 && d==42 && l==3);
    return (uint64_t)accept<<32;
}
static void finish(void) {
    MEM32(esp + 0x4) = ecx;
    FO2_RESOURCE_TAIL(eax, 20); RECOMP_RETURN(); /* 0x005AEA8D: jmp */
}
static void full(void) {
    uint32_t esi=7,ebp=7;
    esp=44; eax=42; edx=3; calls=0;
    PUSH32(esp, 0);
    PUSH32(esp, 0);
    ecx = esp + 0x5C;
    PUSH32(esp, ecx);
    PUSH32(esp, edx);
    PUSH32(esp, esi);
    FO2_RESOURCE_STACK(eax, 19); /* 0x005AE1DA: call */
    assert(esp==44 && ecx==128 && eax==(accept?5:0));
    ecx=42;
    PUSH32(esp, edx);
    PUSH32(esp, esi);
    FO2_RESOURCE_STACK(ecx, 20); /* 0x005AE248: call */
    assert(esp==44 && eax==0);
    esp=48; eax=42;
    PUSH32(esp, 0);
    PUSH32(esp, 0);
    ecx = esp + 0x58;
    PUSH32(esp, ecx);
    PUSH32(esp, edx);
    PUSH32(esp, ebp);
    FO2_RESOURCE_STACK(eax, 19); /* 0x005AE76E: call */
    assert(esp==48 && ecx==128 && eax==(accept?5:0));
    eax=42; ecx=3;
    PUSH32(esp, ecx);
    PUSH32(esp, ebp);
    FO2_RESOURCE_STACK(eax, 20); /* 0x005AE80B: call */
    assert(esp==48 && eax==0 && calls==(accept?0:4));
}
static void run(void) {
    esp=128; eax=42; ecx=7; edx=11; calls=flags=0;
    MEM32(esp+16)=3; MEM32(esp+24)=99;
    PUSH32(esp, edx);
    edx = MEM32(esp + 0x1C);
    PUSH32(esp, edx);
    edx = esp + 0x8;
    PUSH32(esp, edx);
    edx = MEM32(esp + 0x1C);
    PUSH32(esp, edx);
    PUSH32(esp, ecx);
    FO2_RESOURCE_STACK(eax, 19); /* 0x005AEA1F: call */
    assert(esp==128 && edx==3 && eax==(accept?5:0));
    eax=42; MEM32(esp+8)=3; finish();
    assert(esp==140 && !eax && flags==1 && calls==(accept?0:2));
}
int main(void) {
    full(); run();
#if defined(FO2_STATE_HOOKS) && !defined(FO2_GRAPHICS_SITES)
    accept=1; full(); run();
#endif
}
"""
        result = direct_mip_writes(source)
        self.assertEqual(direct_mip_writes(result), result)
        for marker in ('esp + 0x1C', 'esp + 0x4', 'STACK(eax, 19)'):
            with self.assertRaises(ValueError):
                direct_mip_writes(source.replace(marker, marker+'x' if 'STACK' not in marker else 'STACK(edx, 19)'))
        cube = '    FO2_RESOURCE_STACK(eax, 19); /* 0x005AEA00: call */'
        self.assertEqual(direct_mip_writes(cube), cube)
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'mip'
            for flags in ([], ['-DFO2_STATE_HOOKS'], ['-DFO2_STATE_HOOKS', '-DFO2_GRAPHICS_SITES']):
                subprocess.run(['cc', '-std=c11', *flags, '-x', 'c', '-', '-o', str(exe)],
                               input=result, text=True, check=True)
                subprocess.run([str(exe)], check=True)

    def test_texture_ops(self):
        source = """#include <assert.h>
#include <stdint.h>
#define RECOMP_REGS_LOCALS
#define MEM32(x) mem[(x)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while(0)
#define FO2_SURFACE_STACK(reg,method,fallback) do { \\
    assert(!accept && (reg)==55); ++calls; \\
    if (method==13) { assert(MEM32(esp)==7); esp+=4; eax=3; } \\
    else { assert(MEM32(esp)==7 && MEM32(esp+4)==2 && MEM32(esp+8)==(method==17?236:36)); \\
           if(method==17) { MEM32(260)=64; MEM32(264)=8; } esp+=12; eax=0; } \\
} while(0)
static uint32_t mem[128],accept,calls;
uint32_t fo2_texture_levels(uint32_t h,uint32_t d) {
    assert(h==7 && d==55); return accept ? 3 : 0;
}
uint64_t fo2_texture_extent(uint32_t h,uint32_t d,uint32_t level) {
    assert(h==7 && d==55 && level==2);
    return accept ? ((uint64_t)8<<32)|64 : 0;
}
int fo2_copy_texture(uint32_t h,uint32_t d,uint32_t src,uint32_t dst) {
    assert(h==7 && d==55 && src==2 && dst==36); return accept;
}
void sub_check(void) {
    RECOMP_REGS_LOCALS
    uint32_t esp=128,eax=7,edx=55,ecx=2,esi=7,ebp=7,_flag_b;
    PUSH32(esp, eax);
    FO2_SURFACE_STACK(edx, 13, fallback); /* 0x005AD9AE: call */
    assert(esp==128 && eax==3);
    OUTPUT=236; TABLE=55; LEVEL=2; MEM32(260)=MEM32(264)=0;
    PUSH32(esp, OUTPUT);
    PUSH32(esp, LEVEL);
    PUSH32(esp, TEXTURE);
    FO2_SURFACE_STACK(TABLE, 17, fallback); /* 0xSITE: call */
    assert(esp==128 && eax==0);
    /* 0xWIDTH: cmp width */
    _flag_b = (uint32_t)(MEM32(esp + 0x84));
    assert(_flag_b==64);
    /* 0xHEIGHT: cmp height */
    _flag_b = (uint32_t)(MEM32(esp + 0x88));
    assert(_flag_b==8);
    assert(!accept || (!MEM32(260) && !MEM32(264)));
    eax=7; edx=55; ecx=36; MEM32(esp+4)=200; MEM32(280)=2;
    PUSH32(esp, ecx);
    ecx = MEM32(esp + 0x8);
    ecx = MEM32(ecx + 0x50);
    PUSH32(esp, ecx);
    PUSH32(esp, eax);
    FO2_SURFACE_STACK(edx, 31, fallback); /* 0x005AEAB4: call */
    assert(esp==128 && !eax && ecx==2);
}
int main(void) {
    sub_check(); assert(calls==3);
#ifdef FO2_STATE_HOOKS
    accept=1; sub_check(); assert(calls==3);
#endif
}
"""
        keys = ('SITE', 'TEXTURE', 'TABLE', 'LEVEL', 'OUTPUT', 'WIDTH', 'HEIGHT')
        for variant in (
            ('005AE157', 'esi', 'edx', 'ecx', 'eax', '005AE17E', '005AE18F'),
            ('005AE173', 'esi', 'eax', 'edx', 'ecx', '005AE17E', '005AE18F'),
            ('005AE6E8', 'ebp', 'edx', 'ecx', 'eax', '005AE710', '005AE721'),
            ('005AE705', 'ebp', 'eax', 'edx', 'ecx', '005AE710', '005AE721'),
        ):
            with self.subTest(site=variant[0]):
                program = source
                for key, value in zip(keys, variant):
                    program = program.replace(key, value)
                self.check_texture_program(program, variant[1], variant[-1])

    def check_texture_program(self, source, texture, height):
        from refresh_guest_hooks import direct_texture_ops
        result = direct_texture_ops(source)
        self.assertEqual(direct_texture_ops(result), result)
        for marker in (height, f'PUSH32(esp, {texture})', 'ecx = MEM32(esp + 0x8)'):
            with self.assertRaises(ValueError):
                direct_texture_ops(source.replace(marker, 'changed'))
        for flags in ([], ['-DFO2_STATE_HOOKS']):
            with tempfile.TemporaryDirectory() as directory:
                exe = Path(directory) / 'texture'
                subprocess.run(['cc', '-std=c11', *flags, '-x', 'c', '-', '-o', str(exe)],
                               input=result, text=True, check=True)
                subprocess.run([str(exe)], check=True)

    def test_direct_mip_upload(self):
        from refresh_guest_hooks import direct_mip_uploads
        source = """#include <assert.h>
#include <stdint.h>
#define FO2_STATE_HOOKS 1
#define __APPLE__ 1
#define RECOMP_REGS_LOCALS
static int accept, cube, releases, imports, uploads;
#define FO2_SURFACE_STACK(reg,method,fallback) do { assert(!accept); esp+=cube?16:12; eax=0; } while(0)
#define RECOMP_CALL(fn) do { assert(!accept); ++imports; esp+=40; eax=0; } while(0)
#define FO2_RESOURCE_REF(obj,release) (++releases)
int fo2_locate_upload(uint32_t table,uint32_t stack,uint32_t words,uint32_t* local) {
    assert(stack==(cube?84:88) && words==(cube?4:3) && table==20);
    if (!accept) return 0;
    local[0]=33; local[1]=cube?5:0; local[2]=2;
    return 1;
}
uint32_t fo2_upload_mip(uint32_t stack,const uint32_t* local) {
    assert(accept && stack==60 && local[0]==33 && local[1]==(cube?5:0) && local[2]==2);
    ++uploads; return 0;
}
void sub_test(void) {
    RECOMP_REGS_LOCALS
    uint32_t eax=20,esp=cube?84:88;
    if(cube) {
    FO2_SURFACE_STACK(eax, 18, fallback); /* 0x005ADDF0: call */
    } else {
    FO2_SURFACE_STACK(eax, 18, fallback); /* 0x005ADE0C: call */
    }
    assert(!eax && esp==100);
    esp-=40;
    RECOMP_CALL(sub_005FFA86); /* 0x005ADE51: call */
    assert(esp==100 && !eax);
    eax=42; /* 0x005ADE69: mov */
    {
        const uint64_t ref_result = FO2_RESOURCE_REF(eax, 1);
        assert(ref_result);
    }
}
int main(void) {
    for(cube=0;cube<2;cube++) for(accept=0;accept<2;accept++) sub_test();
    assert(uploads==2 && imports==2 && releases==2);
}
"""
        result = direct_mip_uploads(source)
        self.assertEqual(direct_mip_uploads(result), result)
        for marker in ('005ADE0C', '005ADE51', '005ADE69', 'sub_005FFA86', 'FO2_RESOURCE_REF'):
            with self.assertRaises(ValueError):
                direct_mip_uploads(source.replace(marker, 'changed'))
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'upload'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)], input=result, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_direct_mip_target(self):
        from refresh_guest_hooks import direct_mip_target
        code = """#include <assert.h>
#include <stdint.h>
#define FO2_STATE_HOOKS 1
static uint32_t mem[128], device=77, active, expected, accept;
#define MEM32(x) (*((x)==0x8DA788 ? &device : (x)==0x8DA790 ? &active : &mem[(x)/4]))
int fo2_bind_mip_target(uint32_t d,uint32_t t,uint32_t cube,uint32_t face) {
    assert(d==77 && t==53 && cube==(expected!=0) && face==expected);
    return accept;
}
static void run(uint32_t ecx,uint32_t depth) {
    uint32_t eax=53,esp=64,edi=0,esi=99,edx=0;
    MEM32(esp+8)=42; MEM32(esp+20)=depth; MEM32(esp+24)=5;
    MEM32(esp+28)=12; active=9;
L_005AAE60:
    edx = esp + 0x8; /* 0x005AAE6F: lea */
    /* 0x005AAE90: cube */
    /* 0x005AAE96: 2D */
    /* 0x005AAEB3: bind */
    assert(!accept && MEM32(edx)==42 && active==9 && esi==99 && edi==0);
    return;
    eax = MEM32(esp + 0x1C); /* 0x005AAEB9: mov */
    assert(accept && eax==12 && esi==depth && edi==(depth ? 33 : 0));
L_005AAEF8:
    if (!MEM32(esp+8)) { assert(active==0 && esp==64); return; }
L_005AAF02:
    assert(0);
}
int main(void) {
    MEM32(128+0x50)=33;
    for(accept=0;accept<2;accept++) {
        expected=0; run(3,0);
        expected=5; run(4,128);
    }
}
"""
        result = direct_mip_target(code)
        self.assertEqual(direct_mip_target(result), result)
        for marker in ('005AAE90', '005AAE96', '005AAEB3', '005AAEB9', '005AAF02'):
            with self.assertRaises(ValueError):
                direct_mip_target(code.replace(marker, 'changed'))
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'mip'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)], input=result, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_target_pair(self):
        from refresh_guest_hooks import direct_target_pair
        source = """L_005AAD40:
    save_original();
    eax = MEM32(0x8DA2CC); /* 0x005AAD68: mov */
L_005AADB0:
    restore_original();
    eax = MEM32(0x8DA78C); /* 0x005AADFD: mov */
L_005AAE1B:
    disable_depth();
"""
        patched = direct_target_pair(source)
        self.assertEqual(direct_target_pair(patched), patched)
        self.assertLess(patched.index('fo2_save_targets'), patched.index('save_original'))
        self.assertLess(patched.index('restore_original'), patched.index('fo2_enable_depth:'))
        self.assertIn('if (attachments == 1) goto L_005AAE1B;', patched)
        for marker in ('005AAD40', '005AADB0', '005AAD68', '005AADFD', '005AAE1B'):
            with self.assertRaises(ValueError):
                direct_target_pair(source.replace(marker, 'changed'))

    def test_model_window_hooks(self):
        from refresh_guest_hooks import model_windows
        source = """    SET_LO8(eax, MEM8(edi + 0x4070)); /* 0x00560720: mov al, byte ptr [edi + 0x4070] */
    PUSH32(esp, esi); /* 0x00560570: push esi */
    RECOMP_CALL(sub_00560720); /* 0x005605EE: call 0x560720 */
L_00560647:
"""
        updated = model_windows(source)
        self.assertEqual(model_windows(updated), updated)
        self.assertEqual(updated.count('fo2_model_window(edi, 0)'), 1)
        self.assertEqual(updated.count('fo2_model_window(ecx, 1)'), 1)
        self.assertEqual(updated.count('fo2_model_scalar(edi, ebp)'), 1)
        previous = updated.replace('#if defined(__APPLE__) && !defined(FO2_DIRECT_MODELS)', '#ifdef __APPLE__')
        self.assertEqual(model_windows(previous), updated)
        for direct in (True, False):
            flags = ['-DFO2_DIRECT_MODELS'] if direct else []
            code = subprocess.check_output(['cc', '-E', '-P', '-D__APPLE__', *flags, '-x', 'c', '-'],
                                           input=updated, text=True)
            for hook in ('fo2_model_window', 'fo2_model_scalar'):
                self.assertEqual(hook in code, not direct)
            for instruction in ('SET_LO8', 'PUSH32', 'RECOMP_CALL'):
                self.assertIn(instruction, code)
        legacy = updated
        for call in ('fo2_model_window(edi, 0)', 'fo2_model_scalar(edi, ebp)'):
            guarded = 'MEM8(edi + 0x4070) && ' + call
            self.assertNotIn(guarded, updated)
            legacy = legacy.replace(call, guarded)
        self.assertEqual(model_windows(legacy), updated)
        for invalid in (source + source, source.replace('00560647', '00560646'),
                        source.replace('0x00560720', '0x00560721')):
            with self.assertRaises(ValueError):
                model_windows(invalid)

    def test_post_init_and_epilogue_are_preserved(self):
        from refresh_guest_hooks import auxiliary_views
        source = self.AUX_CALLS + "\n" + """    RECOMP_CALL(sub_005A7740); /* 0x005AA3B2: call 0x5a7740 */
    RECOMP_FLAGS_IN();
    esi = MEM32(ebx + 0x488); /* 0x005AA3B7: mov esi, dword ptr [ebx + 0x488] */
L_005AA71C:
"""
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'recomp_0023.c'
            path.write_text(source)
            refresh_unit(path)
            refresh_unit(path)
            hook = '    if (FO2_SKIP_POST()) goto L_005AA71C;\n'
            self.assertEqual(path.read_text(), auxiliary_views(source).replace('    esi = MEM32(ebx + 0x488)', hook + '    esi = MEM32(ebx + 0x488)'))
            for changed in (source.replace('005AA3B7', '005AA3B8'), source.replace('L_005AA71C:', '')):
                path.write_text(changed)
                with self.assertRaises(ValueError):
                    refresh_unit(path)
                self.assertEqual(path.read_text(), changed)

    def test_only_verified_calls_and_repeat_builds(self):
        source = '\n'.join(block for block, _, _ in SITES)
        unrelated = '    RECOMP_ICALL(MEM32(edx + 0x148)); /* unrelated */'
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'recomp_0024.c'
            for variant in (source, source.replace('RECOMP_ICALL', 'FO2_SPRITE_CALL')):
                path.write_text(variant + '\n' + unrelated)
                refresh_unit(path)
                once = path.read_text()
                refresh_unit(path)
                self.assertEqual(once, path.read_text())
                self.assertEqual(once.count('FO2_DRAW_RANGE'), 3)
                self.assertEqual(once.count('FO2_BIND_BUFFER'), 5)
                self.assertIn(unrelated, once)
            for changed in (source.replace('005AD569', '005AD568'),
                            source.replace('005AD582', '005AD581'),
                            source.replace('esp + 0x1C', 'esp + 0x18'),
                            source.replace('005AD5F5', '005AD5F4'), source + source):
                path.write_text(changed)
                with self.assertRaises(ValueError):
                    refresh_unit(path)
                self.assertEqual(path.read_text(), changed)

    def test_upgrade_token_hook_in_existing_build(self):
        source = '\n'.join(block for block, _, _ in SITES)
        original = BUFFER_BINDS[1][0]
        load, *setup = original.splitlines()
        previous = '\n'.join([
            load,
            '    if (FO2_BIND_BUFFER(MEM32(ecx + 0x1A0), eax, 1, edi, 0)) {',
            '        eax = 0;',
            '    } else {',
            *('    ' + line for line in setup),
            '    }',
        ])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'recomp_0024.c'
            path.write_text(source)
            refresh_unit(path)
            clean = path.read_text()
            path.write_text(source.replace(original, previous))
            refresh_unit(path)
            self.assertEqual(path.read_text(), clean)

    def test_state_arguments_and_split_calls(self):
        for method, words in STATE_WORDS.items():
            call = f'    RECOMP_ICALL(MEM32(ecx + 0x{method*4:X})); /* 0x005A0000: call dword ptr */\n'
            args = ['edi', 'ebx', 'MEM32(ebp + (-0x4))', '0x10u'][:words]
            pushes = ''.join(f'    PUSH32(esp, {arg}); /* push */\n' for arg in reversed(args))
            direct = direct_state(pushes + call)
            self.assertIn(f', {method}, {words}, ' + ', '.join(args) + '))', direct)
            self.assertEqual(direct_state(direct), direct)
            self.assertIn('    ' + call, direct)
            for split in (pushes + 'L_005A0000:\n', pushes.replace('edi', 'MEM32(esp + 0x4)')):
                fallback = direct_state(split + call)
                self.assertTrue(fallback.startswith(split + '    FO2_STATE_STACK('))
                self.assertEqual(direct_state(fallback), fallback)
        unrelated = '    RECOMP_ICALL(MEM32(ecx + 0x105)); /* 0x005A0000: call dword ptr */\n'
        self.assertEqual(direct_state(unrelated), unrelated)

    def test_shared_shader_load_and_tail_entry(self):
        load = '    ecx = MEM32(ecx); /* mov ecx, [ecx] */\n'
        branch = """    if (flag) goto L_00B08571;
    goto L_00B08569;
L_00B08569:
    FO2_DEVICE_STACK(ecx, 92, 2);
    RECOMP_RETURN();
L_00B08571:
    FO2_DEVICE_STACK(ecx, 107, 2);
"""
        tail = '    RECOMP_ITAIL(0x00B08571u); RECOMP_RETURN();\n'
        for setup in (branch, tail + branch):
            result = split_device_loads(load + setup)
            self.assertEqual(result, load.replace('MEM32', 'FO2_DEVICE_LOAD') + setup)
            self.assertEqual(split_device_loads(result), result)
        for barrier in ('    ecx = edi;\n', '    RECOMP_CALL(other);\n', '    RECOMP_RETURN();\n'):
            source = load + barrier + branch
            self.assertEqual(split_device_loads(source), source)

    def test_adapter_probe_and_device(self):
        code = r"""
#include <stdint.h>
#include <assert.h>
static unsigned native, calls, probes, flags;
#define FO2_OPEN_ADAPTER() (native ? 100u + ++probes : 0u)
#define PUSH32(sp,v) do { assert((v)==32); (sp)-=4; } while(0)
#define RECOMP_CALL(fn) do { assert(esp==508); esp+=4; eax=100u + ++calls; } while(0)
#define RECOMP_FLAGS_IN() (++flags)
int main(void) {
    for (native=0;native<=1;++native) {
        uint32_t eax=0,esp=512;
        probes=calls=flags=0;
"""
        for index, (push, call) in enumerate(ADAPTER_SITES, 1):
            original = (f'    PUSH32(esp, 0x20u); /* 0x{push}: push 0x20 */\n'
                        f'    RECOMP_CALL(sub_005FFA80); /* 0x{call}: call 0x5ffa80 */\n'
                        '    RECOMP_FLAGS_IN();')
            lifted = direct_adapter(original)
            self.assertIn('FO2_OPEN_ADAPTER()', lifted)
            self.assertEqual(direct_adapter(lifted), lifted)
            for changed in (original.replace('0x20u','0x21u'), original.replace('005FFA80','005FFA81'),
                            original.replace('RECOMP_FLAGS_IN();', '')):
                self.assertEqual(direct_adapter(changed), changed)
            code += lifted + f'\n        assert(esp==512 && eax=={100+index});\n'
        code += """
        assert(probes==2*native && calls==2*(1-native) && flags==calls);
    }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'adapter'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)], input=code, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_setup_stack(self):
        for method, sites in SETUP_SITES.items():
            for site in sites:
                raw = f'    RECOMP_ICALL(MEM32(ecx + 0x{method*4:X})); /* 0x{site}: call ptr */\n'
                lifted = direct_setup(direct_state(raw))
                self.assertIn(f'FO2_SETUP_STACK(ecx, {method})', lifted)
                self.assertEqual(direct_setup(direct_state(lifted)), lifted)
                for other in (raw.replace(site, '00000000'), raw.replace(f'0x{method*4:X}', '0x11')):
                    self.assertEqual(direct_setup(other), other)
        header = (Path(__file__).resolve().parents[1] / 'runtime/guest/arm64_guest.h').read_text()
        macros = descriptor_helpers(header) + header[header.index('extern uint64_t fo2_setup_call'):header.index('extern uint64_t fo2_surface_call')]
        code = r"""
#include <stdint.h>
#include <assert.h>
static uint64_t result;
static uint32_t calls, flags;
#define MEM32(p) (p)
#define RECOMP_FLAGS_OUT() (++flags)
#define RECOMP_ICALL(t) do { assert((t)==88); ++calls; esp+=12; eax=99; } while(0)
uint64_t fo2_setup_call(uint32_t table,uint32_t method,uint32_t stack) {
    assert(table==72 && method==4 && stack==128);
    return result;
}
""" + macros + """
int main(void) {
    uint32_t eax=0,esp=128;
    FO2_SETUP_STACK(72,4);
    assert(eax==99 && esp==140 && calls==1 && !flags);
    esp=128; result=4ull<<32;
    FO2_SETUP_STACK(72,4);
    assert(!eax && esp==132 && calls==1 && flags==1);
    esp=128; result=(12ull<<32)|0x80004005u;
    FO2_SETUP_STACK(72,4);
    assert(eax==0x80004005u && esp==140 && calls==1 && flags==2);
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'setup'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)], input=code, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_lw_setter_scope(self):
        for method in (44, 57, 69, 94, 109):
            call = f'    RECOMP_ICALL_LW(0, MEM32(edx + 0x{method*4:X})); /* 0x005A0000: call ptr */\n'
            paired = call + '    RECOMP_FLAGS_IN();\n'
            self.assertIn(f'FO2_DEVICE_STACK_LW(edx, {method}, {STATE_WORDS[method]})', direct_state(paired))
            for skip in (call, paired.replace('LW(0', 'LW(1'), paired.replace('LW(0', 'LW(-1'),
                         paired.replace(f'0x{method*4:X}', '0xB4'), call + 'L_005A0001:\n    RECOMP_FLAGS_IN();\n'):
                self.assertEqual(direct_state(skip), skip)

    def test_device_setters_preserve_stack_and_table_register(self):
        load = '    ecx = MEM32(eax); /* mov ecx, [eax] */\n'
        pushes = ''.join(f'    PUSH32(esp, {arg}); /* push */\n' for arg in ('edi', '2', 'eax'))
        call = '    RECOMP_ICALL(MEM32(ecx + 0x104)); /* 0x005A0000: call dword ptr */\n'
        header = (Path(__file__).resolve().parents[1] / 'runtime/guest/arm64_guest.h').read_text()
        macros = descriptor_helpers(header) + header[header.index('#ifdef FO2_STATE_HOOKS'):header.index('#endif\n// Only the three')]
        code = r"""
#include <stdint.h>
#include <assert.h>
#define FO2_STATE_HOOKS
static uint32_t ram[256], mode, reads, calls, hit, reloads;
#define RECOMP_ICALL_LW(depth,target) do { assert((depth)==0); RECOMP_ICALL(target); } while(0)
#define RECOMP_FLAGS_IN() (++reloads)
uint32_t fo2_cached_device_table(uint32_t handle) {
    assert(handle==24);
    return hit ? 64 : 0;
}
static uint32_t *address(uint32_t p) {
    if (p==24 || p==324 || p==292 || p==240) ++reads;
    return &ram[p/4];
}
#define MEM32(p) (*address(p))
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while(0)
#define RECOMP_ICALL(target) do { assert((target)==77); check(&MEM32(esp)); \
    ++calls; esp+=12; eax=0; } while(0)
static void check(const uint32_t *a) { assert(a[0]==24 && a[1]==2 && a[2]==31); }
uint32_t fo2_submit_device(uint32_t table,uint32_t m,uint32_t n,uint32_t sp,
                           const uint32_t *values,int direct) {
    assert((m==65 || m==57 || m==44) && n==3 && (direct ? table==0 : table==64));
    check(values ? values : &MEM32(sp));
    return mode ? 64 : 0;
}
""" + macros + '\nint main(void) {\n'
        lw = call.replace('ICALL(', 'ICALL_LW(0, ').replace('0x104', '0xE4') + '    RECOMP_FLAGS_IN();\n'
        matrix = lw.replace('0xE4', '0xB0')
        for form, source in [('DIRECT', load + pushes + matrix),
                             ('ARGS', load + '    /* shared */\n' + pushes + matrix),
                             ('DIRECT', load + pushes + lw),
                             ('ARGS', load + '    /* shared */\n' + pushes + lw),
                             ('STACK_LW', load + pushes + '    /* split */\n' + lw),
                             ('DIRECT', load + pushes + call),
                             ('ARGS', load + '    /* shared */\n' + pushes + call),
                             ('STACK', load + pushes + '    /* split */\n' + call)]:
            body = split_device_loads(device_setters(direct_state(source)))
            self.assertIn('FO2_DEVICE_' + form, body)
            self.assertEqual(body, split_device_loads(device_setters(direct_state(body))))
            code += """
    for (hit=0;hit<2;++hit) for (mode=0;mode<2;++mode) {
        uint32_t eax=24, ecx=0, esp=512, edi=31;
        ram[6]=64; ram[81]=ram[73]=ram[60]=77; calls=reads=reloads=0;
""" + body + """
        assert(!eax && ecx==64 && esp==512 && calls==1-mode);
        assert(reloads==""" + ('1-mode' if source.endswith((lw, matrix)) else '0') + """);
        assert(reads==""" + ('(mode ? 0u : 2u)' if form == 'DIRECT' else '2-hit-mode') + """);
    }
"""
        for changed in (load.replace('eax', 'ebx') + pushes, load + pushes.replace('edi', 'ecx')):
            self.assertIn('FO2_DEVICE_ARGS', device_setters(direct_state(changed + call)))
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'device'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)],
                           input=code+'}\n', text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_effect_reference_sites_and_order(self):
        def site(address, slot):
            return ('    ecx = MEM32(eax); /* load */\n'
                    '    PUSH32(esp, eax); /* push */\n'
                    f'    RECOMP_ICALL(MEM32(ecx + 0x{slot})); /* 0x{address}: call ptr */\n')
        unrelated = site('00AFBD44', 4)
        source = (site('00AFBCE4', 4) + site('00AFBCF1', 8) +
                  site('00AFBD26', 4) + site('00AFBD33', 8) + unrelated)
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory) / 'd3dx_recomp_0019.c'
            p.write_text(source)
            refresh_unit(p)
            once = p.read_text()
            refresh_unit(p)
            self.assertEqual(p.read_text(), once)
            self.assertTrue(once.endswith(unrelated))
            self.assertEqual([line.split('eax, ')[1][0] for line in once.splitlines()
                              if 'FO2_RESOURCE_REF' in line], list('0101'))
            changed = source.replace('0x4', '0x8', 1)
            p.write_text(changed)
            with self.assertRaises(ValueError):
                refresh_unit(p)
            self.assertEqual(p.read_text(), changed)

    def test_direct_reference_registers_and_fallback(self):
        code = r"""
#include <stdint.h>
#include <assert.h>
static uint32_t ram[128], calls, pushes, fast, expected;
#define MEM32(p) ram[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); ++pushes; } while(0)
#define RECOMP_ICALL(t) do { assert((t)==77+expected && MEM32(esp)==24); \
    ++calls; esp+=4; eax=3-expected; } while(0)
static uint64_t FO2_RESOURCE_REF(uint32_t handle,uint32_t release) {
    assert(handle==24 && release==expected);
    return fast ? ((uint64_t)64<<32)|(3-release) : 0;
}
int main(void) {
    ram[6]=64; ram[17]=77; ram[18]=78;
"""
        for release in (0, 1):
            for table, obj in [('ecx', 'eax'), ('eax', 'ecx')]:
                src = (f'    {table} = MEM32({obj}); /* load */\n'
                       f'    PUSH32(esp, {obj}); /* push */\n'
                       f'    RECOMP_ICALL(MEM32({table} + 0x{4+4*release})); /* call */\n')
                for other in (src.replace('esp, '+obj, 'esp, edi'), src.replace(table, obj),
                              src.replace('    PUSH', 'L_other:\n    PUSH')):
                    self.assertEqual(direct_references(other), other)
                body = direct_references(src)
                self.assertIn('FO2_RESOURCE_REF', body)
                self.assertEqual(body, direct_references(body))
                code += f"""
    for (fast=0;fast<2;fast++) {{
        uint32_t eax=24, ecx=24, esp=256;
        calls=pushes=0; expected={release};
{body}
        assert(eax==3-expected && ecx=={64 if table=='ecx' else 24} && esp==256);
        assert(calls==1-fast && pushes==1-fast);
    }}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'refs'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)],
                           input=code+'}\n', text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_surface_stack_arity_and_original_call_convention(self):
        normal = '    RECOMP_ICALL(MEM32(ecx + 0x48)); /* 0x005AAE90: call ptr */\n'
        window = '    RECOMP_ICALL_LW(0, MEM32(edx + 0x48)); /* 0x005A9BB0: call ptr */\n'
        for changed in (normal.replace('005AAE90', '005AAE91'), normal.replace('48', '44'),
                        window.replace('LW(0', 'LW(1')):
            self.assertEqual(changed, direct_surfaces(changed))
        header = (Path(__file__).resolve().parents[1] / 'runtime/guest/arm64_guest.h').read_text()
        macros = header[header.index('extern uint64_t fo2_surface_call'):header.index('extern uint64_t fo2_resource_call')]
        code = r"""
#include <stdint.h>
#include <assert.h>
static unsigned direct, bytes, fallback;
#define MEM32(p) (p)
#define RECOMP_ICALL(t) do { assert((t)==88); fallback=1; esp+=bytes; eax=3; } while(0)
#define RECOMP_ICALL_LW(n,t) do { assert(!(n) && (t)==96); fallback=2; esp+=bytes; eax=3; } while(0)
uint64_t fo2_surface_call(uint32_t table,uint32_t method,uint32_t sp) {
    assert((table==16 || table==24) && method==18 && sp==512);
    return direct ? ((uint64_t)bytes<<32)|0x88760866u : 0;
}
""" + macros + '\nint main(void) {\n'
        for i, original in enumerate((normal, window), 1):
            body = direct_surfaces(original)
            self.assertIn('FO2_SURFACE_STACK', body)
            self.assertEqual(body, direct_surfaces(body))
            code += """
    for (bytes=12;bytes<=16;bytes+=4) for (direct=0;direct<=1;direct++) {
        uint32_t eax=0, ecx=16, edx=24, esp=512;
        fallback=0;
""" + body + f"""
        assert(esp==512+bytes && eax==(direct ? 0x88760866u : 3));
        assert(fallback==(direct ? 0 : {i}));
    }}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'surface'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)],
                           input=code+'}\n', text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_resource_calls_and_declined_lock(self):
        lock = """    ebp = MEM32(eax); /* 0x005B0F8B: load */
    PUSH32(esp, edx); /* flags */
    edi = esi + 0x30; /* output */
    PUSH32(esp, edi); /* out */
    PUSH32(esp, ebx); /* size */
    PUSH32(esp, ecx); /* offset */
    PUSH32(esp, eax); /* buffer */
    RECOMP_ICALL(MEM32(ebp + 0x2C)); /* 0x005B0F95: call lock */
"""
        split = '    RECOMP_ICALL(MEM32(edx + 0x5C)); /* 0x005AD99A: call create */\n'
        for changed in (lock.replace('esp, ebx', 'esp, eax'), split.replace('5C', '68'),
                        split.replace('005AD99A', '005AD99B')):
            self.assertEqual(direct_resources(changed), changed)
        tail = '    RECOMP_ITAIL(MEM32(eax + 0x50)); RECOMP_RETURN(); /* 0x005AEA8D: jmp dword ptr [eax + 0x50] */'
        self.assertIn('FO2_RESOURCE_TAIL(eax, 20)', direct_resources(tail))
        body = direct_resources(lock)
        self.assertIn('FO2_RESOURCE_ARGS(11, eax, ecx, ebx, esi + 0x30, edx)', body)
        self.assertEqual(direct_resources(body), body)
        self.assertIn('FO2_RESOURCE_STACK(edx, 23)', direct_resources(split))
        header = (Path(__file__).resolve().parents[1] / 'runtime/guest/arm64_guest.h').read_text()
        macros = descriptor_helpers(header) + header[header.index('extern uint64_t fo2_resource_call'):header.index('extern uint64_t fo2_resource_ref')]
        code = r"""
#include <stdint.h>
#include <assert.h>
static uint32_t mem[256], mode, calls;
#define MEM32(p) mem[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while(0)
#define RECOMP_RETURN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define RECOMP_ITAIL(t) do { assert((t)==78); ++calls; esp+=12; eax=0x80000001u; } while(0)
#define RECOMP_ICALL(t) do { assert((t)==77); ++calls; \
    if (esp==492) { check(&MEM32(esp)); esp+=20; } else esp+=36; eax=0x80000001u; } while(0)
static void check(const uint32_t *a) {
    assert(a[0]==24 && a[1]==4 && a[2]==16 && a[3]==112 && a[4]==128);
}
uint64_t fo2_resource_call(uint32_t table,uint32_t m,uint32_t sp,const uint32_t *a,uint32_t n) {
    if (m==11) { assert(!table && !sp && n==5); check(a); }
    else if (m==20) assert(table==64 && sp==516 && !a && !n);
    else assert(m==23 && table==128 && sp==512 && !a && !n);
    return mode ? ((uint64_t)(m==11 ? 64 : m==20 ? 8 : 36)<<32)|0x80000001u : 0;
}
""" + macros + """
int main(void) {
    for (mode=0;mode<2;mode++) {
        uint32_t eax=24, ecx=4, ebx=16, edx=128, esp=512, esi=64, edi=0, ebp=0;
        calls=0; MEM32(24)=64; MEM32(64+44)=77; MEM32(128+92)=77;
""" + body + """
        assert(esp==512 && edi==112 && ebp==64 && eax==0x80000001u && calls==1-mode);
        eax=0;
""" + direct_resources(split) + """
        assert(esp==548 && eax==0x80000001u && calls==2*(1-mode));
        esp=512; eax=64; MEM32(64+80)=78;
""" + direct_resources(tail) + """
        assert(esp==524 && eax==0x80000001u && calls==3*(1-mode));
    }
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'resource'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)],
                           input=code, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_native_scene_markers(self):
        from refresh_guest_hooks import BEGIN_SAVES, descriptor_calls, original_slots, remove_scene_boundaries

        def lift(begin, end):
            return ('    eax = MEM32(0x8DA788); /* 0x005AAC20: mov eax, dword ptr [0x8da788] */\n'
                    + BEGIN_SAVES + begin + '\n    edi = eax; ecx = 17;\n'
                    '    RECOMP_ICALL(MEM32(eax + 0x5C));\n'
                    '    eax = MEM32(0x8DA788); /* 0x005AACB7: mov eax, dword ptr [0x8da788] */\n'
                    + end + '\n    RECOMP_ICALL(MEM32(ecx + 0xA8));')

        def legacy(block):
            return ('    if ((ecx = FO2_SCENE_BOUNDARY(eax)) != 0) {\n'
                    '        eax = 0;\n    } else {\n'
                    + '\n'.join('    ' + line for line in block.splitlines()) + '\n    }')

        source = lift(FRAME_BEGIN, FRAME_END)
        result = remove_scene_boundaries(source)
        old = descriptor_calls(lift(legacy(FRAME_BEGIN), legacy(FRAME_END)))
        self.assertEqual(remove_scene_boundaries(original_slots(old)), result)
        self.assertEqual(remove_scene_boundaries(result), result)
        self.assertNotIn('8DA788', result)
        self.assertNotIn('FO2_SCENE_BOUNDARY', result)
        self.assertEqual(result.count('RECOMP_ICALL'), 2)
        self.assertIn('MEM32(ecx + 0xA8)', result)  # unrelated virtual method
        for bad in (source.replace('005AAC2C', '005AAC2D'), source + source,
                    source.replace(FRAME_END, '')):
            with self.assertRaises(ValueError):
                remove_scene_boundaries(bad)

        # Execute with no mapped device, including a callback that clobbers EAX.
        code = r"""
#include <assert.h>
#define PUSH32(sp,v) stack[--(sp)] = (v)
#define RECOMP_ICALL(t) do { assert(!(calls++)); eax = 42; } while (0)
int main(void) {
    unsigned stack[2], esp=2, eax=99, ecx=7, esi=11, edi=13, calls=0;
""" + result.rsplit('    RECOMP_ICALL', 1)[0] + """
    assert(!eax && !edi && esi==7 && ecx==17 && !esp && calls==1);
    assert(stack[0]==13 && stack[1]==11);
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'scene'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)],
                           input=code, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_native_frame_calls(self):
        from refresh_guest_hooks import (CLEAR_LOAD, CLEAR_RESTORE, PRESENT_LOAD,
                                         PRESENT_SAVES, PRESENT_PROBE, _legacy_frame,
                                         descriptor_calls, original_slots)

        source = (CLEAR_LOAD + FRAME_CLEAR + CLEAR_RESTORE + '\n// split\n' +
                  PRESENT_LOAD + PRESENT_SAVES + FRAME_PRESENT + PRESENT_PROBE)
        current = direct_frame(source)
        self.assertEqual(direct_frame(current), current)
        old = descriptor_calls(_legacy_frame(source))
        self.assertEqual(direct_frame(original_slots(old)), current)
        for tag in ('8DA788', 'RECOMP_ICALL', 'frame_table', '88760869'):
            self.assertNotIn(tag, current)
        for address in ('005A5804', '005A6178', '005A6183', '005A6194'):
            with self.assertRaises(ValueError):
                direct_frame(source.replace(address, 'FFFFFFFF'))
        clear, present = current.split('\n// split\n')
        code = r"""
#include "frame_submission.h"
#include <assert.h>
static uint32_t mem[256], clears, calls, saved, reloads;
static Fo2FrameResult outcome;
#define MEM32(p) mem[(p)/4]
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while(0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define RECOMP_FLAGS_IN() (++reloads)
#define RECOMP_REGS_OUT() do { saved=esp; } while(0)
#define RECOMP_REGS_IN() do { esp=saved; } while(0)
#define FK_TEST 1
void fo2_frame_clear(uint32_t flags,uint32_t color,uint32_t depth) {
    assert(flags==7 && color==0xdeadbeef && depth==0x3f800000);
    ++clears;
}
Fo2FrameResult fo2_frame_present(void) {
    assert(saved==500 && MEM32(500)==19 && MEM32(504)==12 && MEM32(508)==23);
    ++calls;
    return outcome;
}
static void check(void) {
    uint32_t eax=7,ecx=37,esi=12,esp=512,ebx=23,edi=19,_cf,_flag_a,_flag_b,_flag_k;
    MEM32(516)=0xdeadbeef; MEM32(520)=0x3f800000;
""" + clear + """
    assert(!eax && esi==12 && esp==512);
""" + present + """
    assert(outcome==FO2_FRAME_RESET && ebx==37 && (int32_t)esi<0);
    goto done;
L_005A61A7:
    assert(outcome==FO2_FRAME_UNAVAILABLE && (int32_t)esi<0);
    goto done;
L_005A61B1:
    assert(outcome==FO2_FRAME_QUEUED && !esi);
done:
    assert(!edi && esp==500 && ebx==37);
}
int main(void) {
    outcome=FO2_FRAME_QUEUED; check();
    outcome=FO2_FRAME_UNAVAILABLE; check();
    outcome=FO2_FRAME_RESET; check();
    assert(clears==3 && calls==3 && reloads==3);
}
"""
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / 'frame'
            include = Path(__file__).resolve().parents[1] / 'runtime/guest'
            subprocess.run(['cc', '-std=c11', '-I', str(include), '-x', 'c', '-', '-o', str(exe)],
                           input=code, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def test_native_ranges_match_original_stack_and_side_effects(self):
        # Execute each original call, successful bypass, and declined bypass.
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / 'recomp_0024.c'
            path.write_text('\n// site\n'.join(block for block, _, _ in SITES))
            refresh_unit(path)
            direct = path.read_text().split('\n// site\n')
            self.assertEqual(len(direct), len(SITES))
            code = r"""
#include <stdint.h>
#include <assert.h>
#include <string.h>
static uint32_t ram[0x900000/4], args[8], expected[8];
enum { device=24, table=2048 };
static unsigned lookups;
static uint32_t *address(uint32_t p) {
    if (p==device || (p>=table && p<table+512)) ++lookups;
    return &ram[p/4];
}
#define MEM32(p) (*address(p))
#define MEM16(p) ((uint16_t)(MEM32(p) >> (((p)&2)*8)))
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); pushes++; } while(0)
#define FO2_DRAW_RANGE(...) (memcpy(args,(uint32_t[]){__VA_ARGS__},sizeof args),mode==1 ? table : 0)
#define FO2_BIND_BUFFER(...) FO2_DRAW_RANGE(__VA_ARGS__,0,0,0,0)
#define RECOMP_ICALL(target) do { \
    (void)(target); \
    uint32_t *a=&MEM32(esp); \
    if (pushes==2 || pushes==5) { \
        int index=pushes==2; \
        assert(index || (a[1]==0 && a[3]==0)); \
        uint32_t values[8]={a[0],index,a[index?1:2],index?0:a[4]}; \
        memcpy(args,values,sizeof args); \
    } else { \
        int i=pushes==7; \
        uint32_t values[]={a[0],i,a[1],a[i?5:2],a[i?6:3],i?a[2]:0,i?a[3]:0,i?a[4]:0}; \
        memcpy(args,values,sizeof args); \
    } \
    esp+=pushes*4; eax=0; \
} while(0)
int main(void) {
"""
            for (original, _, _), body in zip(SITES, direct):
                code += """
    for (int mode=0;mode<3;mode++) {
        uint32_t esp=512, eax=device, ecx=36, edx=52, ebp=59, esi=1024, edi=61, ebx=67;
        int pushes=0;
        for (unsigned j=0;j<400;j++) ram[j]=j*65537+17;
        MEM32(0x8DA7AC)=MEM32(0x8DA7B0)=MEM32(0x8DA7C0)=0;
        ram[device/4]=table;
        lookups=0;
        if (!mode) {
""" + original + """
        } else {
""" + body + """
        }
        static uint32_t saved[6];
        uint32_t state[]={eax,ecx,edx,MEM32(0x8DA7AC),MEM32(0x8DA7B0),MEM32(0x8DA7C0)};
        assert(lookups==(mode==1 ? 0u : 2u));
        assert(esp==512 && (mode==1 ? pushes==0 : pushes>0));
        if (!mode) { memcpy(saved,state,sizeof state); memcpy(expected,args,sizeof args); }
        else { assert(!memcmp(saved,state,sizeof state)); assert(!memcmp(expected,args,sizeof args)); }
    }
"""
            exe = Path(directory) / 'check'
            subprocess.run(['cc', '-std=c11', '-x', 'c', '-', '-o', str(exe)],
                           input=code+'}\n', text=True, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
