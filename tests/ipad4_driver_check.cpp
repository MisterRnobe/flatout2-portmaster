#include "../runtime/scene/pose.h"
#include <cassert>
#include <random>

#if defined(FO2_GLES2) && defined(__ARM_NEON)
using namespace fo2scene;

static bool compare(const Item& input,const Matrix* bones,unsigned count,size_t bytes) {
    Item scalar=input,neon=input;
    size_t left=bytes,other=bytes;
    bool ok=skinDriverScalar(scalar,bones,count,left);
    assert(skinDriverNeon(neon,bones,count,other)==ok);
    assert(left==other && scalar.mesh.world==neon.mesh.world);
    assert(scalar.vertices()==neon.vertices() && scalar.indices()==neon.indices());
    if (!ok) assert(other==bytes && neon.vertices()==input.vertices());
    return ok;
}

int main() {
    std::mt19937 rng(401);
    std::uniform_real_distribution<float> sample(-4,4);
    Matrix bones[54];
    for (auto& m:bones) {
        m=identity;
        for (int c=0;c<4;++c)
            for (int j=0;j<3;++j) m[4*c+j]=sample(rng);
    }
    Item item{};
    auto& m=item.mesh;
    m.vertices=4097;
    m.triangles=1;
    m.stride=36;
    m.uvOffset=28;
    m.updatedIndices={0,0,1,0,2,0};
    m.updatedVertices.resize(m.vertices*36);
    for (unsigned i=0;i<m.vertices;++i) {
        auto* v=m.updatedVertices.data()+36*i;
        float raw[9];
        for (auto& x:raw) x=sample(rng);
        std::memcpy(v,raw,sizeof raw);
        v[24]=rng()%54;
        v[25]=i%256;
        v[26]=rng()%54;
        v[27]=255-v[25];
    }
    auto* v=m.updatedVertices.data();
    v[24]=255; // Zero-weight influence: do not access the palette.
    const size_t budget=m.vertices*32;
    assert(compare(item,bones,54,budget));
    assert(!compare(item,bones,54,budget-1));
    assert(!compare(item,bones,55,budget));
    assert(!compare(item,nullptr,54,budget));
    v[25]=1;
    assert(!compare(item,bones,54,budget));
    v[25]=v[27]=0;
    assert(!compare(item,bones,54,budget));
    v[27]=255;
    std::memset(v+12,0,12);
    assert(!compare(item,bones,54,budget));
}
#else
#error Requires an ARM NEON target with FO2_GLES2
#endif
