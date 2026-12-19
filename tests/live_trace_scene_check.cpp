#include "../runtime/scene/submission.h"
#include "../runtime/render/live_trace_scene.h"
#include "../runtime/guest/material_parameters.h"
#include <cassert>
#include <cstdio>
using namespace fo2render;
static Draw fixture(){
  Draw d;d.color=std::make_shared<Image>();d.depth=std::make_shared<Image>();
  d.vs=std::make_shared<Shader>();d.vs->hash=11799442587878920358ull;d.vs->inputs={{0,0,0}};
  d.vs->source="oPos.x = dot(v0, c0);oPos.y = dot(v0, c1);oPos.z = dot(v0, c2);oPos.w = dot(v0, c3);";
  // Non-square projection, camera looking along world +X, translated (10,20,30).
  float rows[16]={0,0,2,-60,0,3,0,-60,1.01f,0,0,-10.2f,1,0,0,-10};
  d.vs->uniforms={{0,0,4}};d.vsConstants.resize(sizeof rows);std::memcpy(d.vsConstants.data(),rows,sizeof rows);
  d.debugProjection={{2,3,1.01f,-.1f},true};
  float positions[9]={15,22,31,15,20,30,16,20,31};
  d.streams[0]=std::make_shared<Buffer>();d.streams[0]->bytes.resize(sizeof positions);std::memcpy(d.streams[0]->bytes.data(),positions,sizeof positions);
  d.attributes={{0,0,0,Element::Float3}};d.strides[0]=12;d.count=3;return d;
}
static void checkDriverPose(){
  auto d=fixture();d.vs->driverSkin=true;
  auto camera=d.vsConstants;
  std::array<std::array<float,4>,256> regs{};
  regs[32]={1020,1,1020,1};
  std::memcpy(&regs[33],camera.data(),camera.size());
  for(unsigned k=0;k<4;++k){regs[37+k][k]=1;regs[41+k][k]=1;}
  regs[41][3]=10;
  d.vs->uniforms={{0,0,256}};
  d.vsConstants.resize(sizeof regs);std::memcpy(d.vsConstants.data(),regs.data(),sizeof regs);
  d.attributes.push_back({2,1,0,Element::Color});d.strides[1]=4;
  d.streams[1]=std::make_shared<Buffer>();
  d.streams[1]->bytes={0,51,1,204, 0,255,1,0, 0,0,1,255};
  LiveTraceScene scene(true,1,0,{},1,true);
  auto capture=[&](uint64_t frame){
    scene.beginDisplayFrame(true,frame);scene.record(d);
    auto result=scene.takeDisplayFrame(frame,d.color,d.depth,d.debugProjection.values);
    assert(result);finalizeLiveTraceSnapshot(*result);return *result;
  };
  auto first=capture(1);
  assert(first.driverRanges.size()==1 && first.driverRanges[0][1]==1);
  // The fixture camera looks along world X; 80% of a +10 X bone motion
  // puts vertex zero at view Z -13. The same mesh must follow a new palette.
  assert(std::abs(first.scene.positions[0][2]+13)<.001);
  assert(std::abs(first.scene.positions[1][2]+5)<.001);
  regs[41][3]=5;std::memcpy(d.vsConstants.data(),regs.data(),sizeof regs);
  auto second=capture(2);assert(std::abs(second.scene.positions[0][2]+9)<.001);
  // A verified tile survives camera culling but follows the current
  // camera, while the driver always uses this frame's pose and texture.
  d.physicalWaterAsset=stuntPoolCollision;
  d.ps=std::make_shared<Shader>();d.ps->hash=8836698353132911498ull;
  d.ps->samplerMask=3;d.ps->cubeSamplerMask=2;
  d.textures[0]=std::make_shared<Image>();d.textures[0]->rgba={{1,2,3,255}};
  d.attributes.push_back({3,2,0,Element::Float2});d.strides[2]=8;
  d.streams[2]=std::make_shared<Buffer>();d.streams[2]->bytes.resize(24);
  auto tile=fixture();tile.color=d.color;tile.depth=d.depth;
  tile.physicalWaterAsset=stuntPoolCollision;tile.material.cue=MaterialCue::PoolTile;
  LiveTraceScene pool(true,1,0,{},1,false,true,true);
  auto snap=[&](unsigned frame){return pool.takeDisplayFrame(frame,d.color,d.depth,d.debugProjection.values);};
  pool.beginDisplayFrame(true,11);pool.record(tile);pool.record(d);
  auto wet=snap(11);assert(wet&&wet->tileRanges.size()==1&&wet->driverRanges.size()==1&&wet->props.size()==1);
  ++tile.streams[0]->version;
  pool.beginDisplayFrame(true,12);pool.record(tile,true);pool.record(d);wet=snap(12);
  assert(wet&&wet->tileRanges.size()==1);
  pool.beginDisplayFrame(true,13);pool.record(d);wet=snap(13);
  assert(wet&&wet->tileRanges.size()==1&&wet->driverRanges.size()==1&&wet->props[0].second->image==d.textures[0]);
  pool.beginDisplayFrame(false,14);pool.beginDisplayFrame(true,15);pool.record(d);wet=snap(15);
  assert(wet&&wet->tileRanges.empty());
  d.streams[1]->bytes[0]=255;
  auto rejected=capture(3);assert(rejected.scene.positions.empty() && rejected.invalid==1);
  // Identical pose and projection after the material adapter packs the palette.
  d.streams[1]->bytes[0]=0;
  d.vs->nativeDriverParameters=true;
  d.vs->uniforms={{0,0,4}};
  float constants[256*4];
  std::memcpy(constants,regs.data(),sizeof constants);
  storeParameters(d.vsConstants,fo2guest::driverParameters(constants));
  auto native=capture(4);
  assert(native.scene.positions==second.scene.positions);
  d.vsConstants.pop_back();
  auto truncated=capture(5);
  assert(truncated.scene.positions.empty() && truncated.invalid==1);
}
static void checkPoolProps(){
  auto d=fixture();d.vs->hash=1;d.vs->propDiffuseUV=d.vs->propVertexColor=true;
  d.ps=std::make_shared<Shader>();d.ps->samplerMask=1;d.ps->hash=11867488421325537828ull;
  d.textures[0]=std::make_shared<Image>();d.textures[0]->rgba={{10,20,30,255}};
  d.streams[1]=std::make_shared<Buffer>();d.strides[1]=12;d.streams[1]->bytes.resize(36);
  d.attributes.push_back({2,1,0,Element::Color});d.attributes.push_back({3,1,4,Element::Float2});
  for(unsigned i=0;i<3;++i){
    auto at=d.streams[1]->bytes.data()+12*i;
    uint8_t bgra[4]={1,2,uint8_t(i+3),255};float uv[2]={float(i),.25f};
    std::memcpy(at,bgra,4);std::memcpy(at+4,uv,8);
  }
  d.indices=std::make_shared<Buffer>();d.indexSize=2;uint16_t indices[]={2,0,1};
  d.indices->bytes.resize(6);std::memcpy(d.indices->bytes.data(),indices,6);
  LiveTraceScene live(true,1,0,{},1,false,true);
  auto capture=[&]{
    live.beginDisplayFrame(true,1);live.record(d);
    return live.copyDisplayFrame(1,d.color,d.depth,d.debugProjection.values);
  };
  assert(!capture());
  d.physicalWaterAsset=stuntPoolCollision;
  auto shot=capture();assert(shot&&shot->pool&&shot->props.size()==1);
  auto prop=shot->props.front().second;
  assert(prop->vertices.size()==3&&prop->vertices[0].u==2&&prop->vertices[1].v==.25f);
  assert(prop->vertices[0].color==0x01010205u);
  d.streams[1]->bytes.clear();
  assert(capture()->props.empty()&&prop->vertices[0].u==2);
}
static void checkNativeScene(){
  auto d=fixture();
  fo2scene::Submission packet;
  packet.camera=fo2scene::identity;
  packet.camera[12]=10;
  packet.projection={2,0,0,0, 0,3,0,0, 0,0,-1.01f,-1, 0,0,-.1f,0};
  fo2scene::Item item{};
  auto& m=item.mesh;
  m.world=fo2scene::identity;
  m.world[12]=12;m.world[14]=5;
  m.vertices=4;m.stride=20;m.uvOffset=12;m.minimum=2;m.triangles=2;m.start=1;m.strip=true;
  float vertices[]={0,0,0,0,0, 1,0,0,1,0, 0,1,0,0,1, 1,1,0,1,1};
  uint16_t indices[]={0,2,3,4,5};
  m.updatedVertices.resize(sizeof vertices);m.updatedIndices.resize(sizeof indices);
  std::memcpy(m.updatedVertices.data(),vertices,sizeof vertices);
  std::memcpy(m.updatedIndices.data(),indices,sizeof indices);
  auto image=packet.images.base=std::make_shared<Image>();
  image->faces=1;image->rgba.resize(1);image->rgba[0].resize(4);
  LiveTraceScene trace(true,1,0,{},1,true,true,true);
  trace.beginDisplayFrame(true,9);
  trace.recordScene(packet,item,d.color,d.depth);
  m.updatedIndices[2]=1;
  trace.recordScene(packet,item,d.color,d.depth);
  m.updatedVertices.clear();
  d.nativeTraceClip=true;d.vs->uniforms.clear();d.vs->source.clear();
  trace.record(d);
  auto frame=trace.copyDisplayFrame(9,d.color,d.depth,d.debugProjection.values);
  assert(frame && frame->parts.size()==2 && frame->invalid==1);
  assert(frame->parts.front().mesh->indices==std::vector<uint32_t>({0,1,2,2,1,3}));
  assert(frame->parts.front().prop && frame->parts.front().prop->vertices[3].u==1);
  finalizeLiveTraceSnapshot(*frame);
  assert(frame->scene.positions.size()==7);
  assert((frame->scene.positions[0]==std::array<float,3>{2,0,-5}));
  assert((frame->scene.positions[4]==std::array<float,3>{1,2,-5}));
}
static void checkNativePaint(){
  fo2scene::Submission packet;
  auto& maps=packet.images.body;
  packet.images.base=std::make_shared<Image>();
  for(auto& image:maps)image=std::make_shared<Image>();
  maps[1]->faces=maps[2]->faces=6;
  packet.material.surface.layered=true;
  packet.camera=fo2scene::identity;
  packet.projection={2,0,0,0, 0,3,0,0, 0,0,1.01f,1, 0,0,-.1f,0};
  fo2scene::Item item{};
  auto& m=item.mesh;
  m.world=fo2scene::identity;m.world[14]=4;
  m.vertices=3;m.stride=36;m.uvOffset=28;m.triangles=1;
  m.updatedVertices.resize(108);
  float one=1;
  std::memcpy(&m.updatedVertices[36],&one,4);
  std::memcpy(&m.updatedVertices[76],&one,4);
  m.updatedVertices[27]=255;
  m.updatedIndices={0,0,1,0,2,0};
  auto d=fixture();
  LiveTraceScene trace(true,1,0,{},1,true,true,true);
  trace.beginDisplayFrame(true,1);
  trace.recordScene(packet,item,d.color,d.depth);
  auto frame=trace.copyDisplayFrame(1,d.color,d.depth,d.debugProjection.values);
  assert(frame && frame->parts.size()==1);
  auto car=frame->parts.front().car;
  assert(car && car->nativePaint && car->current() && car->effects[60]==1);
  assert(car->inputs[0][8]==1 && car->inputs[1][8]==0);
  assert(car->textures[1]==maps[1] && car->textures[2]==maps[0]);
  ++maps[0]->version;
  assert(!car->current());
  maps[1]->faces=1;
  assert(!nativeTracePaint(packet,item,1));
}
int main(){
  checkNativeScene();
  checkNativePaint();
  checkDriverPose();
  checkPoolProps();
  for(auto size:{std::array<uint32_t,2>{1280,800},{1920,1080},{16,16},{1,1}}){
    float x=1.f/size[0],y=-1.f/size[1];
    assert(traceRasterShiftMatches(x,y,size[0],size[1]));
    assert(traceRasterShiftMatches(0,0,size[0],size[1]));
    assert(!traceRasterShiftMatches(-x,y,size[0],size[1]));
    assert(!traceRasterShiftMatches(x,-y,size[0],size[1]));
    assert(!traceRasterShiftMatches(x*2,y,size[0],size[1]));
    // Independently project a view-space point, apply the actual shader's
    // clip += shift*w, then reconstruct with debugPosition's subtraction.
    double vx=1.25,vy=-.75,vz=-7,sx=2,sy=3,w=-vz;
    double clipX=sx*vx+x*w,clipY=sy*vy+y*w;
    assert(std::abs((clipX/w-x)*w/sx-vx)<1e-12);
    assert(std::abs((clipY/w-y)*w/sy-vy)<1e-12);
  }
  assert(!traceRasterShiftMatches(0,0,0,800));
  assert(!traceRasterShiftMatches(std::numeric_limits<float>::quiet_NaN(),0,1280,800));
  auto d=fixture();LiveTraceScene off;off.present(true,0);off.record(d);assert(!off.present(true,1));
  LiveTraceScene live(true,2,3);live.record(d);assert(!live.collecting());
  live.present(true,10);live.present(false,11);live.present(true,12);assert(!live.collecting());
  live.present(true,13);assert(live.collecting());live.record(d);
  // Mutating the original buffer/constants after record cannot change a sample.
  d.streams[0]->bytes.assign(d.streams[0]->bytes.size(),0);d.vsConstants.assign(d.vsConstants.size(),0);
  auto first=live.present(true,14);assert(first&&first->scene.positions.size()==3&&first->accepted==1);
  assert(first->frame==14&&first->sample==1);
  const auto p=first->scene.positions[0];assert(std::abs(p[0]-1)<1e-5f&&std::abs(p[1]-2)<1e-5f&&std::abs(p[2]+5)<1e-5f);
  d=fixture();float translated= -62;std::memcpy(d.vsConstants.data()+3*4,&translated,4);
  live.present(true,15);live.present(true,16);live.record(d);auto second=live.present(true,17);
  assert(second&&second->sample==2&&second->scene.positions.size()==3);assert(second->fingerprint!=first->fingerprint);
  assert(std::abs(second->scene.positions[0][0])<1e-5f&&first->scene.positions[0]==p);
  // Reset discards a partially recorded frame, rather than reusing old geometry.
  live.present(true,18);live.present(true,19);live.record(d);live.reset();assert(!live.collecting());
  live.present(true,20);live.present(true,21);d=fixture();d.vs->hash=1;live.record(d);
  auto third=live.present(true,22);assert(third&&third->unknown==1&&third->scene.indices.empty());assert(!live.enabled());
  LiveTraceScene budget(true,0,1,{128,400000,100000,100000});budget.present(true,0);d=fixture();
  for(unsigned i=0;i<130;++i)budget.record(d);
  auto limited=budget.present(true,1);assert(limited&&limited->accepted==128&&limited->limited==2&&limited->scene.positions.size()==384);
  // Largest render-target group wins; meshes from different targets never mix.
  LiveTraceScene targets(true,0,1);targets.present(true,0);d=fixture();targets.record(d);
  d.color=std::make_shared<Image>();targets.record(d);targets.record(d);
  auto selected=targets.present(true,1);assert(selected&&selected->scene.indices.size()==6);
  LiveTraceScene invalid(true,0,1);invalid.present(true,0);d=fixture();d.vsConstants.pop_back();invalid.record(d);
  d=fixture();d.vs->source+="oPos.x = dot(v0, c0);";invalid.record(d);
  d=fixture();d.debugProjection.values[0]=3;invalid.record(d);
  auto rejected=invalid.present(true,1);assert(rejected&&rejected->invalid==1&&rejected->unknown==1&&rejected->otherProjection==1&&rejected->scene.indices.empty());
  LiveTraceScene inputLimit(true,0,1,{128,400000,100000,100000});inputLimit.present(true,0);d=fixture();d.count=400001;inputLimit.record(d);inputLimit.record(fixture());
  auto capped=inputLimit.present(true,1);assert(capped&&capped->limited==2&&capped->scene.indices.empty());
  d=fixture();auto rows=tracePositionMatrix(d);auto original=d.vsConstants;
  d.vs->uniforms={{0,8,1},{1,0,1},{0,0,2},{0,2,2}};d.vsConstants.assign(96,0);
  std::memcpy(d.vsConstants.data()+16,original.data(),64);assert(tracePositionMatrix(d)==rows);
  d.vs->uniforms.push_back({0,0,1});bool caught=false;try{tracePositionMatrix(d);}catch(...){caught=true;}assert(caught);
  live.disable();assert(!live.enabled());
  LiveTraceScene wide(true,1,0,{},2);wide.present(true,0);assert(!wide.collecting());wide.present(true,1);assert(wide.collecting());
  d=fixture();for(unsigned i=0;i<600;++i)wide.record(d);
  auto broad=wide.present(true,2);assert(broad&&broad->accepted==600&&broad->limited==0&&broad->scene.meshIds.back()==599);assert(wide.enabled());
  wide.present(true,3,false);assert(!wide.collecting());wide.present(true,4,true);assert(wide.collecting());wide.record(fixture());
  auto fresh=wide.present(true,5);assert(fresh&&fresh->scene.positions.size()==3&&fresh->sample==2);
  for(unsigned i=0;i<130;++i){wide.present(true,6+i*2);wide.record(fixture());assert(wide.present(true,7+i*2));}
  wide.reset();wide.present(true,300);assert(!wide.collecting());wide.present(true,301);assert(wide.collecting());
  LiveTraceScene deferred(true,0,0,{},0,true);deferred.present(true,0);d=fixture();deferred.record(d);
  auto owned=deferred.present(true,1);assert(owned&&!owned->prepared&&owned->scene.positions.empty()&&owned->parts.size()==1);
  float z=33;std::memcpy(d.streams[0]->bytes.data()+8,&z,4);++d.streams[0]->version;
  float shift=-62;std::memcpy(d.vsConstants.data()+12,&shift,4);
  finalizeLiveTraceSnapshot(*owned);assert(owned->prepared&&owned->scene.positions[0]==p);
  deferred.present(true,2);deferred.record(d);auto updated=deferred.present(true,3);assert(updated&&updated->cacheMisses==1);
  finalizeLiveTraceSnapshot(*updated);assert(std::abs(updated->scene.positions[0][0]-2)<1e-5f);
  shift=-64;std::memcpy(d.vsConstants.data()+12,&shift,4);deferred.present(true,4);deferred.record(d);
  auto moved=deferred.present(true,5);assert(moved&&moved->cacheHits==1&&moved->cacheMisses==0);finalizeLiveTraceSnapshot(*moved);
  assert(std::abs(moved->scene.positions[0][0]-1)<1e-5f&&moved->fingerprint!=updated->fingerprint);
  deferred.reset();deferred.present(true,6);deferred.record(d);auto cold=deferred.present(true,7);assert(cold&&cold->cacheMisses==1&&cold->cacheHits==0);
  // Shading chooses its receiver target, not the diagnostic's largest group.
  LiveTraceScene display(true,1,0,{},1,true);d=fixture();auto receiver=d;
  display.beginDisplayFrame(true,400);display.record(receiver);
  d.color=std::make_shared<Image>();for(unsigned i=0;i<4;++i)display.record(d);
  auto exact=display.takeDisplayFrame(400,receiver.color,receiver.depth,receiver.debugProjection.values);
  assert(exact&&exact->frame==400&&exact->parts.size()==1);finalizeLiveTraceSnapshot(*exact);assert(exact->scene.positions[0]==p);
  assert(!display.takeDisplayFrame(400,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(true,401);display.record(receiver);
  assert(!display.takeDisplayFrame(402,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(true,403);display.record(receiver);display.beginDisplayFrame(true,404);
  assert(!display.takeDisplayFrame(404,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(false,405);display.record(receiver);assert(!display.collecting());
  assert(!display.takeDisplayFrame(405,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(true,406);display.record(receiver);auto wrong=receiver.debugProjection.values;wrong[0]*=2;
  assert(!display.takeDisplayFrame(406,receiver.color,receiver.depth,wrong));
  display.beginDisplayFrame(true,407);display.record(receiver);
  display.discardDisplayTarget({},receiver.depth);assert(!display.takeDisplayFrame(407,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(true,408);display.record(receiver);display.discardDisplayTarget(d.color,{});
  auto retained=display.takeDisplayFrame(408,receiver.color,receiver.depth,receiver.debugProjection.values);assert(retained&&retained->cacheHits==1);
  display.beginDisplayFrame(true,409);display.record(receiver);display.reset();
  assert(!display.takeDisplayFrame(409,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(true,410);receiver=fixture();display.record(receiver);
  auto frozen=display.copyDisplayFrame(410,receiver.color,receiver.depth,receiver.debugProjection.values);
  assert(frozen&&frozen->parts.size()==1&&display.collecting());
  display.discardDisplayTarget(receiver.color,receiver.depth);
  receiver.streams[0]->bytes.assign(receiver.streams[0]->bytes.size(),0);++receiver.streams[0]->version;
  display.beginDisplayFrame(true,411);finalizeLiveTraceSnapshot(*frozen);
  assert(frozen->frame==410&&frozen->scene.positions[0]==p);
  assert(!display.takeDisplayFrame(411,receiver.color,receiver.depth,receiver.debugProjection.values));
  display.beginDisplayFrame(true,412);receiver=fixture();
  for(bool rayOnly:{false,true,false,true}){
    receiver.rayOnly=rayOnly;display.record(receiver);
  }
  auto ranges=display.takeDisplayFrame(412,receiver.color,receiver.depth,receiver.debugProjection.values);
  assert(ranges);finalizeLiveTraceSnapshot(*ranges);
  const std::vector<std::array<uint32_t,2>> expectedRanges={{1,2},{3,4}};
  assert(ranges->rayOnlyRanges==expectedRanges);
  std::puts("PASS: live RT transforms/cache, owned snapshots, budgets; display-frame/receiver/projection identity, single consumption, clears and pause/reset rejection");
}
