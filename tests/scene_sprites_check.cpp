#include "../runtime/scene/material_batch.h"
#include "../runtime/scene/sprites.h"
#include <cassert>

int main() {
    using namespace fo2scene;
    MaterialBatch batch{};
    assert(materialBatch(true,4,7,4,-2,2,8,batch));
    assert(batch.indexed && !batch.strip && batch.count()==12 && batch.start==7);
    assert(batch.base==-2 && batch.minimum==2 && batch.vertices==8);
    assert(materialBatch(false,5,21,6,9,10,11,batch));
    assert(!batch.indexed && batch.strip && batch.count()==8 && batch.start==21);
    assert(!batch.base && !batch.minimum && !batch.vertices);
    assert(!materialBatch(false,5,UINT32_MAX-6,6,0,0,0,batch) && batch.start==21);
    assert(!materialBatch(true,4,7,UINT32_MAX,-2,2,8,batch));
    assert(!materialBatch(true,4,7,0,-2,2,8,batch));
    assert(!materialBatch(false,6,0,6,0,0,0,batch));
    float clip[16]={};
    clip[14]=1;
    auto classify=[&](bool bright,bool write,bool blend,bool test,bool dynamic,bool target=false) {
        return spriteProgram(0xe539ac0c9672e9baull,84,
            bright ? 0x1b4eadc83a994796ull : 0x12ac2783e5b09938ull,bright ? 48 : 32,
            clip,24,true,write,blend,test,dynamic,target);
    };
    assert(classify(true,true,false,true,false)==Sprite::Static2x);
    assert(classify(true,false,true,true,true)==Sprite::Static2x);
    assert(classify(true,true,false,false,false)==Sprite::Static2x);
    assert(spriteProgram(0x119ca7f6d682b2aaull,88,0x1b4eadc83a994796ull,48,
                         clip,24,true,false,true,true,false,false)==Sprite::Tinted2x);
    assert(spriteProgram(0x119ca7f6d682b2aaull,88,0x12ac2783e5b09938ull,32,
                         clip,24,true,false,true,true,true,false)==Sprite::None);
    assert(classify(false,false,true,false,true)==Sprite::Modulate);
    assert(classify(false,false,true,true,true)==Sprite::Modulate);
    assert(classify(false,false,true,true,false)==Sprite::Modulate);
    assert(classify(false,false,false,false,false)==Sprite::Modulate);
    assert(classify(false,true,false,false,false)==Sprite::None);
    assert(classify(false,false,false,true,false)==Sprite::None);
    assert(classify(false,false,true,true,true,true)==Sprite::None);
    clip[14]=0;clip[15]=1;
    assert(classify(false,false,true,true,true)==Sprite::None);
    assert(classify(true,true,false,true,true)==Sprite::None);
    clip[14]=NAN;
    assert(classify(false,false,true,true,true)==Sprite::None);
}
