"""Check the iPad-only 56D44B dispatch with instrumented guest call macros."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root/'scripts'))
from ipad4_clip import adapt_readers, adapt_tree

source = (root/'work/gen/recomp_0022.c').read_text()
site, = (line for line in source.splitlines() if '0x0056D44B:' in line)
for adapt, original, marker in ((adapt_readers, site, '0x69BD28'),
                                (adapt_tree, source, '0x00570691:')):
    try:
        adapt(original.replace(marker, 'changed'))
    except ValueError:
        pass
    else:
        raise AssertionError('Changed layout accepted')

code = r'''
#include <stdint.h>
#include <assert.h>
static unsigned target, direct, fallback, nfs_icall_va, state;
static void event(unsigned n) { assert(state+1==n); state=n; }
#define MEM32(x) target
#define NFS_ICALL_RECORD(x) assert((x)==target)
#define NFS_ICALL_COUNT() event(1)
#define NFS_CALLER_SAVE event(2);
#define PUSH32(s,r) event(3)
#define RECOMP_FLAGS_OUT() event(4)
#define RECOMP_REGS_OUT() event(5)
#define RECOMP_REGS_IN() event(7)
#define NFS_CALLER_RESTORE event(8);
#define RECOMP_ICALL(x) do { assert(target==(x)); fallback++; } while(0)
static void call(unsigned va) {
    assert(va==target && nfs_icall_va==va);
    event(6);
    direct++;
}
static void sub_0056D1C0(void) { call(0x56d1c0); }
static void sub_0056D330(void) { call(0x56d330); }
static void sub_0056CE10(void) { call(0x56ce10); }
static void dispatch(int fo2ReaderMode) {
''' + adapt_readers(site) + r'''
}
int main(void) {
    unsigned addresses[]={0x56d1c0,0x56d330,0x56ce10,0x56d120,0,0xffffffff};
    for (unsigned mode=0;mode<2;mode++) for (unsigned i=0;i<6;i++) {
        state=direct=fallback=nfs_icall_va=0;
        target=addresses[i];
        dispatch(mode);
        unsigned fast=mode && i<3;
        assert(direct==fast && fallback==1-fast && state==8*fast);
    }
}
'''
with tempfile.TemporaryDirectory(dir=root/'work/ios/ipad4') as folder:
    exe = Path(folder)/'check'
    subprocess.run(['clang', '-std=c11', '-O2', '-x', 'c', '-', '-o', exe],
                   input=code, text=True, check=True)
    subprocess.run([exe], check=True)
print('12 dispatch cases passed, changed layouts rejected')
