#include "../runtime/render/scene_post.h"
#include <cassert>
using namespace fo2render;
void check(uint64_t extract,unsigned width=720,unsigned height=720) {
    ScenePost post;
    auto image=[](unsigned w) {
        auto p=std::make_shared<Image>();
        p->width=p->height=w;
        return p;
    };
    auto scene=image(720),copy=image(720),tmp=image(720),a=image(256),b=image(256);
    scene->width=width;
    scene->height=height;
    copy->width=tmp->width=std::min(width,2048u);
    copy->height=tmp->height=std::min(height,2048u);
    Draw d;
    d.vs=std::make_shared<Shader>();
    d.ps=std::make_shared<Shader>();
    d.count=4;
    d.raster.depthWrite=false;
    auto run=[&](auto src,auto dst,uint64_t ps){
        d.textures[0]=src;d.color=dst;d.ps->hash=ps;
        return post.replace(d);
    };
    d.vs->hash=0x5b24c377c9d19ed4ull;
    post.scene=scene;
    assert(!run(copy,tmp,0xd3e818d4b538ef8dull));
    post.copied(scene,image(512));
    assert(!post.copy);
    post.copied(scene,copy);
    assert(!run(scene,tmp,0xd3e818d4b538ef8dull));
    assert(run(copy,tmp,0xd3e818d4b538ef8dull));
    assert(run(tmp,copy,0x99af68edcaa75ccaull));
    assert(run(copy,scene,0x5f633082645a29c5ull));
    d.vs->hash=0xd408058fb2acc3b8ull;
    assert(run(copy,a,extract));
    assert(run(a,b,0x1607217ce5ddbf2eull));
    assert(!run(a,b,0x1607217ce5ddbf2eull));
    d.raster.blendOn=true;
    assert(run(b,scene,0x8dbe047991133486ull));
    d.vs->hash=0x5b24c377c9d19ed4ull;
    assert(run(a,scene,0x5f633082645a29c5ull));
    assert(!run(tmp,scene,0x5f633082645a29c5ull));
    d.vs->hash=0xd408058fb2acc3b8ull;
    d.hudBoundary=true;
    assert(!run(b,scene,0x8dbe047991133486ull));
    assert(!post.scene);
}
int main() {
    check(0x565b4383aa122e79ull);
    check(0x3244aba26dabdcc1ull);
    check(0x565b4383aa122e79ull,3840,2160);
    check(0x565b4383aa122e79ull,2560,1440);
}
