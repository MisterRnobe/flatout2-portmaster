#include "../runtime/scene/strict.h"
#include <cassert>
#include <string>

int main() {
    using namespace fo2scene::strict;
    assert(applies(true,true,false));
    assert(!applies(true,false,false));
    assert(!applies(false,true,false));
    assert(!applies(true,true,true));
    assert(postCandidate(24,0,0x10ded902ac423d66ull));
    assert(postCandidate(24,0,0x3d3117452ea5110eull));
    assert(!postCandidate(24,42,0x10ded902ac423d66ull));
    assert(!postCandidate(48,0,0x10ded902ac423d66ull));
    auto* out=std::tmpfile();
    assert(out);
    Window w;
    auto reject=[&](unsigned vs) { w.reject(7,"unknown-program",0,24,vs,99,3,out); };
    reject(45);
    reject(45);
    assert(w.dropped==2 && w.counts.size()==1);
    w.reject(7,"device-draw",0,24,45,99,3,out);
    assert(w.counts.size()==2);
    for (unsigned i=0;i<64;++i) reject(100+i);
    assert(w.counts.size()==64 && w.overflow==2 && w.dropped==67);
    reject(45);
    assert(w.overflow==2 && w.dropped==68);
    for (unsigned i=1;i<120;++i) w.present(i,true,out);
    assert(w.dropped==68);
    w.present(120,true,out);
    assert(!w.dropped && !w.overflow && w.counts.empty());
    w.present(121,true,out);
    reject(45);
    w.present(122,false,out);
    assert(!w.frames && !w.dropped);
    w.reject(123,"device-draw",0,48,0,0x4391cfcde95e00c0ull,0,out);
    assert(w.post==1 && w.dropped==1);
    w.present(124,false,out);
    assert(!w.post);
    std::rewind(out);
    std::string log;
    char line[512];
    while (std::fgets(line,sizeof line,out)) log+=line;
    std::fclose(out);
    assert(log.find("reason=device-draw")!=std::string::npos);
    assert(log.find("frames=120 dropped=68 signatures=64 overflow=2")!=std::string::npos);
    assert(log.find("frames=1 dropped=1 signatures=1 overflow=0")!=std::string::npos);
}
