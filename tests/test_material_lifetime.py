"""Run the player's material registry and packed callbacks against a small CPU fixture."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import material_calls as lift


class MaterialLifetimeTest(unittest.TestCase):
    def test_suspend_rebind_release_and_reuse(self):
        code = r'''
#include <array>
#include <cassert>
#include <cstring>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include "frame_submission.h"
#include "material_layout.h"
#define NFS_RUNTIME_LOG(...) ((void)0)
using GuestStop=std::runtime_error;
std::string hex(unsigned n) { return std::to_string(n); }
namespace fo2guest {
struct PackedPrograms { unsigned textures=2, vertex=1, pixel=2; };
struct MaterialRecord { std::string format; uint8_t mask,technique; PackedPrograms programs; };
}
namespace fo2render {
struct MaterialBindings {};
using MaterialTextures=std::array<unsigned,4>;
}
static uint32_t mem[128], created, released, captures, restores, frees;
static void* ptr(unsigned addr,unsigned bytes) {
    assert(addr+bytes<=sizeof mem);
    return reinterpret_cast<char*>(mem)+addr;
}
static void write32(unsigned addr,unsigned value) { mem[addr/4]=value; }
static unsigned allocate(unsigned bytes) { assert(bytes<=36); return 16; }
struct GuestHeaps {
    enum {process};
    void free(int,unsigned key) { assert(key==16); ++frees; }
} heap,*heaps=&heap;
auto* backendCreateMaterialBindings(unsigned,unsigned,unsigned) {
    ++created;
    return new fo2render::MaterialBindings;
}
void fo2ReleaseMaterialBindings(fo2render::MaterialBindings* p) { ++released; delete p; }
bool backendVerifyMaterialPrograms(fo2render::MaterialBindings*,unsigned,unsigned) { return true; }
void fo2SetMaterialTexture(unsigned& slot,unsigned key) { slot=key; }
void fo2MaterialBindings(fo2render::MaterialBindings*,unsigned,bool restore) {
    ++(restore ? restores : captures);
}
void fo2BindPackedMaterial(const fo2guest::PackedPrograms&,const fo2render::MaterialTextures& slots,
                           fo2render::MaterialBindings*) {
    assert(slots[0]==11 && !slots[1] && slots[2]==33 && !slots[3]);
}
#include "deferred_effect.inc"
int main() {
    constexpr unsigned wrapper=128;
    for (unsigned pass=0;pass<2;++pass) {
        const auto program=pass ? fo2scene::GroupProgram::Unknown : fo2scene::GroupProgram::PostLuma;
        const auto key=installGameMaterial(program,{"PNT",5,0,{}});
        assert(key==16 && !mem[key/4] && !gameMaterials.at(key).bindings);
        const auto format=fo2_describe_material(key,wrapper);
        assert(!std::strcmp(static_cast<char*>(ptr(format,4)),"PNT"));
        assert(mem[(wrapper+0x50)/4]==5);
        for(unsigned i=0;i<7;++i)
            assert(mem[(wrapper+0x68)/4+i]==((i==0 || i==2)?0x67d960-8*i:0));
        fo2_material_textures(key,11,22,33,44);
        fo2_capture_material(key);
        fo2_bind_material(key,0);
        assert(boundPostMaterial==(pass ? 0 : key));
        fo2_suspend_material(key);
        assert(!boundPostMaterial);
        auto& m=gameMaterials.at(key);
        assert(!m.active && !m.bindings && !m.bound[0] && !m.bound[2]);
        fo2_capture_material(key);
        fo2_restore_material(key);
        fo2_release_material(key);
        assert(gameMaterials.empty());
    }
    fo2_release_material(0);
    assert(created==4 && released==4 && captures==4 && restores==4 && frees==2);
}
'''
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'lifetime'
            subprocess.run(['c++', '-std=c++17', '-I', ROOT / 'runtime/guest', '-x', 'c++', '-', '-o', exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)

    def test_source_and_wrapper_cleanup(self):
        code = r'''
#include <assert.h>
#include "frame_submission.h"
static uint32_t mem[512], key, released, freed, logged;
#define MEM32(p) mem[(p)/4]
#define RECOMP_REGS_OUT()
#define RECOMP_FLAGS_IN()
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
#define RECOMP_CALL(f) f(MEM32(esp))
static void sub_006023ED(uint32_t source) { assert(source==91); ++freed; }
uint32_t fo2_load_material(uint32_t text,uint32_t length) {
    assert(text==91 && length==42); return key;
}
void fo2_release_material(uint32_t k) { assert(k==key); if (k) ++released; }
static void load(int allocated,int file) {
    uint32_t eax,ecx,esp=1024,ebx=91,edi=42;
    MEM32(esp+0x34)=file;
    @load
    ++logged;
L_005AC4F6:
    @free
    assert(esp==1020 && key && MEM32(esp+0x14)==key);
    esp+=4;
    if (allocated) return;
L_005AC683:
    @failed
L_005AC70D:
    assert(ecx && file);
L_005AC728:
    assert(esp==1024 && !ebx && !edi && ecx==file);
}
int main(void) {
    load(0,0);
    load(0,1);
    key=77;
    load(0,1);
    load(1,1);
    assert(released==1 && freed==4 && logged==2);
}
'''
        code = code.replace('@load', lift._LOAD).replace('@free', lift._FREE_SOURCE).replace('@failed', lift._FAILED)
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'cleanup'
            subprocess.run(['cc', '-std=c11', '-I', ROOT / 'runtime/guest', '-x', 'c', '-', '-o', exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)
