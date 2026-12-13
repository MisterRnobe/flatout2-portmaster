#include "../runtime/guest/state_update.h"
#include <cassert>
#include <cstring>
#include <type_traits>

int main() {
    using namespace fo2render;
    using fo2guest::stateMethod;
    using fo2guest::setupWords;
    static_assert(setupWords(1,4)==1 && setupWords(1,5)==4 && setupWords(1,6)==3);
    static_assert(setupWords(1,7)==5 && setupWords(1,9)==6 && setupWords(1,10)==7);
    static_assert(setupWords(1,11)==7 && setupWords(1,14)==4 && setupWords(1,16)==7);
    static_assert(setupWords(2,4)==1 && setupWords(2,5)==1 && setupWords(2,7)==2);
    static_assert(setupWords(2,60)==1 && !setupWords(2,61));
    static_assert(setupWords(2,70)==2 && setupWords(2,86)==3 && setupWords(2,91)==3 && setupWords(2,106)==3);
    static_assert(setupWords(8,3)==2 && setupWords(9,4)==3);
    static_assert(!setupWords(2,16) && !setupWords(11,4) && !setupWords(3,5) && !setupWords(1,86));
    using fo2guest::surfaceWords;
    static_assert(surfaceWords(3,13)==1 && surfaceWords(4,13)==1);
    static_assert(surfaceWords(3,18)==3 && surfaceWords(4,18)==4);
    static_assert(surfaceWords(3,17)==3 && surfaceWords(4,17)==3);
    static_assert(surfaceWords(5,12)==2 && surfaceWords(5,13)==4 && surfaceWords(5,14)==1);
    static_assert(surfaceWords(2,30)==5 && surfaceWords(2,31)==3 && surfaceWords(2,32)==3);
    static_assert(surfaceWords(2,34)==6 && surfaceWords(2,36)==7);
    static_assert(surfaceWords(2,38)==3 && surfaceWords(2,40)==2);
    static_assert(!surfaceWords(6,12) && !surfaceWords(3,14) && !surfaceWords(5,18));
    static_assert(!surfaceWords(2,17) && !surfaceWords(2,39) && !surfaceWords(0,0));
    using fo2guest::resourceWords;
    static_assert(resourceWords(11)==5 && resourceWords(12)==1);
    static_assert(resourceWords(19)==5 && resourceWords(20)==2);
    static_assert(resourceWords(23)==9 && resourceWords(25)==8 && resourceWords(26)==7 && resourceWords(27)==7);
    static_assert(!resourceWords(18) && !resourceWords(24) && !resourceWords(UINT32_MAX));
    using F=StateField;
    static_assert(std::is_trivially_copyable_v<StateUpdate>);
    static_assert(sizeof(StateUpdate)<=9*sizeof(uint32_t));
    assert(!stateMethod(64).words && !stateMethod(81).words && !stateMethod(82).words);
    assert(!stateMethod(UINT32_MAX).words);
    // A slot alone is ambiguous between the device and other COM objects.
    for (unsigned m=0;m<119;++m) {
        const auto device=0x7e002000u+16*m,block=0x7e00b000u+16*m;
        assert(fo2guest::blockWords(device,m)==(m==59 ? 3u : m==60 ? 1u : m==61 ? 2u : 0u));
        assert(fo2guest::blockWords(block,m)==unsigned(m==4 || m==5));
        assert(!fo2guest::blockWords(device+1,m));
        assert(!fo2guest::blockWords(block,m+1));
        assert(!fo2guest::blockWords(0x7e003000u+16*m,m));
    }
    bool seen[unsigned(F::Indices)+1]{};
    for (unsigned m=0;m<119;++m) {
        auto spec=stateMethod(m);
        if (!spec.words) continue;
        assert(spec.words>=2 && spec.words<=5);
        assert(spec.field!=F::None && !seen[unsigned(spec.field)]);
        seen[unsigned(spec.field)]=true;
    }
    for (unsigned i=1;i<=unsigned(F::Indices);++i) assert(seen[i]);
    assert(stateMethod(65).field==F::Texture && stateMethod(65).words==3);
    assert(stateMethod(57).field==F::Raster && stateMethod(69).field==F::Sampler);
    assert(stateMethod(87).field==F::Declaration && stateMethod(89).field==F::VertexFormat);
    assert(stateMethod(94).field==F::VertexFloat && stateMethod(109).field==F::PixelFloat);
    assert(stateMethod(96).field==F::VertexInt && stateMethod(111).field==F::PixelInt);
    assert(stateMethod(98).field==F::VertexBool && stateMethod(113).field==F::PixelBool);
    assert(stateMethod(100).words==5 && stateMethod(104).words==2);
}
