#include "../runtime/scene/live.h"
#include <cassert>
#include <csignal>
using namespace fo2streamcost;

static void handler(int sig,siginfo_t* info,void*) {
    if (!fault(reinterpret_cast<uintptr_t>(info->si_addr))) _exit(128+sig);
}
int main() {
    auto page=local().page;
    assert(!interior(1,page,page).size);
    assert(!interior(UINTPTR_MAX-2,4,page).size);
    auto r=interior(page+1,3*page,page);
    assert(r.start==2*page && r.size==2*page);
    struct sigaction action{};
    action.sa_flags=SA_SIGINFO;
    action.sa_sigaction=handler;
    sigemptyset(&action.sa_mask);
    assert(!sigaction(SIGBUS,&action,nullptr) && !sigaction(SIGSEGV,&action,nullptr));
    auto mem=mmap(nullptr,3*page,PROT_READ|PROT_WRITE,MAP_ANON|MAP_PRIVATE,-1,0);
    assert(mem!=MAP_FAILED);
    auto p=static_cast<volatile unsigned char*>(mem);
    r=interior(reinterpret_cast<uintptr_t>(mem)+1,3*page-2,page);
    assert(r.size==page);
    assert(arm(r,1,1));
    assert(!fault(r.start-1) && !fault(r.start+r.size));
    p[0]=1; p[2*page]=1;
    assert(!written.load() && p[page]==0);
    p[page]=0;
    assert(written.load());
    finishWatch(2,1);
    assert(arm(r,2,2));
    p[page+1]=1;
    assert(written.load());
    finishWatch(3,2);
    assert(!armed.load() && munmap(mem,3*page)==0);

    fo2scene::Streams streams;
    std::vector<uint8_t> v{1,2,3};
    assert(!streams.resolve(1,false,v));
    assert(!streams.match(1,false,v.data(),v.size()));
    streams.advance();
    assert(streams.match(1,false,v.data(),v.size()));
    v.back()=4;
    assert(!streams.match(1,false,v.data(),v.size()));
    assert(!streams.resolve(1,false,v));
    auto& t=local();
    assert(t.match.calls==3 && t.match.comparisons==2 && t.match.equal==1 && t.match.bytes==6);
    assert(t.resolve.calls==2 && t.resolve.comparisons==1 && t.resolve.equal==0 && t.resolve.bytes==3);
}
