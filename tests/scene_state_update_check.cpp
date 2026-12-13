#include "../runtime/guest/state_update.h"
#include <cassert>
#include <cstring>
#include <type_traits>

int main() {
    using namespace fo2render;
    using fo2guest::stateMethod;
    using fo2guest::resourceWords;
    static_assert(resourceWords(11)==5 && resourceWords(12)==1);
    static_assert(resourceWords(19)==5 && resourceWords(20)==2);
    static_assert(resourceWords(23)==9 && resourceWords(26)==7 && resourceWords(27)==7);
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
