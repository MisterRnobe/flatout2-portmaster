// Exercise the real frame and resume logic with isolated guest memory.
// Record callback order without needing game archives or a GPU.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <vector>

using MachineMutex=std::recursive_mutex;
MachineMutex machine;
std::set<uint32_t> preparedFiles;
uint32_t g_esp,g_ebp,g_edi,g_esi,g_ebx,g_eax,g_ecx,g_edx;
constexpr uint32_t root=128,frame=0x2008,stack=0x2000-0xa50;
static unsigned char ram[0x2100];
static std::string events;
struct Memory {
    bool writable(uint32_t p,uint32_t n) { return p<=sizeof ram && n<=sizeof ram-p; }
} storage,*memory=&storage;
void* ptr(uint32_t p,uint32_t n) { assert(memory->writable(p,n)); return ram+p; }
uint32_t read32(uint32_t p) { uint32_t v; std::memcpy(&v,ptr(p,4),4); return v; }
void write32(uint32_t p,uint32_t v) { std::memcpy(ptr(p,4),&v,4); }
[[noreturn]] void fo2_model_failure(uint32_t site) { throw site; }

uint32_t callGuest(uint32_t target,std::vector<uint32_t> args) {
    assert(g_esp==stack && g_ebp==frame);
    switch (target) {
    case 0x54c3b0:
        assert(g_eax==stack+0x2c && args==std::vector<uint32_t>({42,9,0,0}));
        assert(!read32(root) && read32(root+0x24)==77);
        events+='O'; write32(stack+0x4c,1); break;
    case 0x54c540:
        assert(g_esi==stack+0x2c && read32(stack+0x4c)==1);
        events+='C'; write32(stack+0x4c,0); break;
    case 0x58e420: assert(g_esi==stack+0x130); events+='T'; break;
    case 0x54c410: assert(g_eax==stack+0x2c); events+='D'; break;
    default: assert(false);
    }
    return 0;
}
void fo2_model_word(uint32_t,unsigned slot,uint32_t) { events+=char('0'+slot); }
void fo2_model_version(uint32_t) {}
void fo2_model_build_materials(uint32_t,uint32_t) { events+='M'; }
void fo2_model_build_streams(uint32_t,uint32_t,uint32_t row) {
    assert(!row || row==g_edi || row==g_edi+20); events+='S';
}
uint32_t fo2_model_array(uint32_t,unsigned k,uint32_t count,uint32_t resume) {
    assert(count==1); events+=resume ? 'R' : 'A'; return 800+k;
}
bool fo2_model_surfaces(uint32_t,uint32_t dest,int) { events+='F'; return dest==800; }
void fo2_model_build_nodes(uint32_t,uint32_t,unsigned k) { events+=char('a'+k); }

#include "../runtime/guest/model_constructor.inc"

void check(uint32_t entry,const char* expected,uint32_t left=1) {
    events.clear();
    std::memset(ram,0,sizeof ram);
    write32(frame+8,root); write32(frame+12,42); write32(root+0x24,77);
    for (unsigned offset:{0x5c,0x58,0x64,0x60}) write32(stack+offset,1);
    g_edi=801; g_esi=22; g_ebx=33; g_ebp=44; g_esp=frame+4;
    if (entry!=0x58d1d0) {
        write32(frame,g_ebp); write32(stack,g_edi); write32(stack+4,g_esi); write32(stack+8,g_ebx);
        write32(stack+0x4c,1); write32(stack+0x1c,left);
        write32(root+8,1); write32(root+12,1);
        g_esp=stack; g_ebp=frame; g_eax=800; g_ecx=801; g_edx=1;
    }
    fo2_construct_model(entry);
    assert(events==std::string(expected)+"CTD");
    assert(g_esp==frame+16 && g_ebp==44 && g_edi==801 && g_esi==22 && g_ebx==33);
}

int main() {
    check(0x58d1d0,"O01M2S3AF4Aa5Ab6Ac");
    check(0x58d5e0,"S3AF4Aa5Ab6Ac");
    check(0x58d7d1,"3AF4Aa5Ab6Ac");
    check(0x58d7d1,"S3AF4Aa5Ab6Ac",2);
    check(0x58d86d,"F4Aa5Ab6Ac");
    check(0x58da50,"Ra5Ab6Ac");
    for (unsigned entry:{0x58da74,0x58da94,0x58dbb0,0x58dbf5,0x58dc45}) check(entry,"a5Ab6Ac");
    for (unsigned entry:{0x58dd40,0x58dd4a}) check(entry,"b6Ac");
    check(0x58e058,"c");
    for (unsigned entry:{0x58d890,0x58d940,0x58d9af,0x58d9ee}) {
        try { fo2_construct_model(entry); assert(false); }
        catch (uint32_t site) { assert(site==entry); }
    }
}
