#include <stdint.h>
#include <assert.h>
#include <string.h>
static unsigned reads, inputs, events;
static uint32_t last;
static uint32_t fo2_cached_device_table(uint32_t h){ return h==1 ? 7 : 0; }
static uint64_t fo2_resource_ref(uint32_t h, uint32_t release){return h && release ? 0x8000000000000000ULL : 0;}
#define MEM32(addr) (++reads, 1+(addr))
#include "../runtime/guest/graphics_sites.h"
void fo2_graphics_site(const char* unit,unsigned line,uint32_t value){
    assert(!strcmp(unit,"graphics_sites_check.c") && line);
    ++events;
    last=value;
}
int main(void){
    assert(FO2_DEVICE_LOAD(++inputs)==7 && last==1 && !reads && inputs==1);
    assert(FO2_DEVICE_LOAD(++inputs)==3 && !last && reads==1 && inputs==2);
    assert(fo2_resource_ref(++inputs,1)==0x8000000000000000ULL && last==1 && inputs==3);
    assert(!fo2_resource_ref(1,0) && !last && events==4);
    NFS_ICALL_RECORD(0x7e002390u);
    NFS_ICALL_RECORD(0x7e002391u);
    NFS_ICALL_RECORD(0x00600000u);
    assert(last==0x7e002390u && events==5);
}
