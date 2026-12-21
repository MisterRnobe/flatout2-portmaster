#include "../runtime/guest/material_layout.h"
#include <cassert>
#include <string>

int main() {
    using Layout=fo2guest::MaterialLayout;
    for (unsigned mask=0;mask<16;++mask) {
        for (unsigned i=0;i<7;++i) {
            const auto name=Layout::parameterName(i);
            assert(Layout::hasTexture(mask,name)==bool(mask&(1u<<i)));
            assert(!Layout::hasTexture(mask,name+1));
        }
    }
    assert(!Layout::hasTexture(15,0));
    assert(!Layout::hasTexture(15,UINT32_MAX));
    const std::string prefix="const string inputStreamFormat = \"";
    assert(Layout::streamFormat(prefix+"PosNormTex1\";")=="PosNormTex1");
    assert(Layout::streamFormat(prefix+std::string(31,'a')+"\"").size()==31);
    assert(Layout::streamFormat(prefix+std::string(32,'a')+"\"").empty());
    assert(Layout::streamFormat(prefix+"Pos").empty());
    assert(Layout::streamFormat(prefix+"\"").empty());
    assert(Layout::streamFormat(prefix+std::string("Pos\0Tex",7)+"\"").empty());
    assert(Layout::streamFormat("no layout").empty());
    assert(!fo2guest::knownEffectLayout(std::string(64,'0')));
    assert(!fo2guest::knownEffectLayout(""));
}
