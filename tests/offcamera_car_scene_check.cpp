#include "scene_bucket_fixture.h"
#include "../runtime/guest/offcamera_draws.h"
#include "../runtime/guest/scene_shadows.h"
#include "../runtime/render/ray_only_scope.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace fo2offcamera;
struct Fixture {
  std::vector<uint8_t> bytes=std::vector<uint8_t>(0x700000);
  static constexpr uint32_t context=0x80000,camera=0x81000,car=0x50000;
  void put(uint32_t a,uint32_t v){assert(a+4<=bytes.size());std::memcpy(bytes.data()+a,&v,4);}
  void matrix(uint32_t a,float x=0){float m[16]={1,0,0,0,0,1,0,0,0,0,1,0,x,0,0,1};std::memcpy(bytes.data()+a,m,64);}
  void node(uint32_t a,uint32_t next=0,float x=10){put(a,0x67ae30);put(a+0xc8,next);put(a+0x108,1);matrix(a+0x80,x);}
  bool read(uint32_t a,void* out,size_t n){if(a>bytes.size()||n>bytes.size()-a)return false;std::memcpy(out,bytes.data()+a,n);return true;}
  Selection select(uint32_t buckets=0){return fo2offcamera::select(context,camera,[&](uint32_t a,void* out,size_t n){return read(a,out,n);},buckets);}
  void part(uint32_t state=2){put(car+0x1bec,0xa0000);put(car+0x1bf0,0xa0004);put(0xa0000,0xa1000);
    put(0xa1010,state);put(0xa10fc,car);put(0xa12b0,0xa2000);node(0xa2000);}
  Fixture(){
    put(0x67ae34,0x54cd20);put(context+0x1bc,1);put(context+0x1ac,0x82000);put(context+0x1a8,0x82008);put(0x82000,0x61000);
    matrix(camera+0x80);put(0x696dc8,0x10000);put(0x10014,0x11000);put(0x10018,0x11004);put(0x11000,0x40000);put(0x4033c,car);put(car+0x338,0x60000);
    put(0x600c4,0x61000);node(0x61000,0x62000);node(0x62000,0x63000);put(0x62010,2);
    node(0x63000,0x64000,90);node(0x64000,0x65000);put(0x64118,1);node(0x65000);
  }
};
static void shadowCheck(){
  Fixture f;
  f.put(f.context+0x1b4,0x90000);
  f.put(0x650f0,0x70000);
  f.put(0x70030,0x71000); f.put(0x70034,0x71004); f.put(0x71000,0x72000);
  f.put(0x72000,0x73000); f.put(0x72010,12); f.put(0x72014,4);
  f.put(0x72018,(1<<16)|3); f.put(0x7201c,3);
  f.put(0x7202c,0x74000); f.put(0x72030,0x75000);
  f.put(0x75000,1<<16); f.put(0x75004,2);
  fo2scene::Lighting light;
  light.valid=true; light.toSun={0,1,0};
  auto read=[&](uint32_t a,void* out,size_t n){return f.read(a,out,n);};
  auto gather=[&]{return fo2guest::shadowView(read,0x90000,fo2scene::identity,light,f.context,f.camera);};
  auto before=f.bytes;
  auto view=gather();
  assert(f.bytes==before && view && view->offscreen==1);
  assert(view->draws[0].size()==1 && view->draws[1].empty());
  f.matrix(0x65080,14);
  view=gather();
  assert(view && view->draws[0].size()==1 && view->draws[1].size()==1);
  f.matrix(0x65080,40);
  view=gather();
  assert(view && view->draws[0].empty() && view->draws[1].size()==1);
  f.matrix(0x65080,70);
  assert(!gather());
  f.matrix(0x65080,10);
  f.put(0x72008,0x10000);
  assert(!gather());
  f.put(0x72008,0);
  f.put(0x6510c,UINT32_MAX); f.put(0x65108,2); f.put(0x650fc,0x40a00000);
  uint32_t range[2];
  assert(fo2guest::shadowModel(read,0x65000,5,range));
  assert(!fo2guest::shadowModel(read,0x65000,6,range));
  f.put(0x6510c,2);
  assert(!fo2guest::shadowModel(read,0x65000,1,range));
}
static void rayListCheck(){
  Fixture f;
  f.part();
  f.put(f.context+0x1b4,0x90000);
  f.put(0x650f0,0x70000);
  f.put(0xa20f0,0x70000);
  f.put(0x70030,0x71000);
  f.put(0x70034,0x71008);
  f.put(0x71000,0x72000);
  f.put(0x71004,0x72100);
  f.put(0x72000,0x73000);
  f.put(0x72008,2);
  f.put(0x72100,0x73000);
  f.put(0x72108,0x10002); // hidden mesh
  f.put(0x6500c,0xabcdefff);
  auto read=[&](uint32_t a,void* out,size_t n){return f.read(a,out,n);};
  Draws list;
  struct Sink {
    std::vector<uint32_t> worlds,flags;
    uint32_t groups=0;
    uint32_t begin(uint32_t material){assert(material==0x73000);++groups;return 1;}
    void pass(uint32_t p){assert(!p);}
    void world(uint32_t w){worlds.push_back(w);}
    void draw(uint32_t,const fo2scene::Instance& i){assert(i.object==0x72000);flags.push_back(i.flags);}
    void end(){}
  } sink;
  auto before=f.bytes;
  list.build(f.select(0x90000),f.camera,read);
  assert(list.submit(sink)==2 && sink.groups==1 && f.bytes==before);
  assert(sink.worlds==std::vector<uint32_t>({0x65080,0xa2080}));
  assert(sink.flags==std::vector<uint32_t>({0xabcd0001,0}));
  // An ordinary entry wins. The remaining detached part has a new pose.
  f.put(0x90000,0x91000);f.put(0x90004,0x91010);f.put(0x90008,0x91020);
  f.put(0x91004,0x65080);
  f.matrix(0xa2080,17);
  sink={};
  list.build(f.select(0x90000),f.camera,read);
  assert(list.submit(sink)==1 && sink.worlds.front()==0xa2080);
  assert(list.mirror.view.nodes.front().world[12]==17);
  f.put(0xa1010,0);
  list.build(f.select(0x90000),f.camera,read);
  assert(!list.submit(sink));
}

int main(){
  {
    Fixture f;
    auto reference=f.select();
    f.put(f.context+0x1ac,0);
    std::vector<fo2scene::ViewTraversal::Pair> primary{{0x61000,63}};
    auto native=fo2offcamera::select(f.context,f.camera,[&](uint32_t a,void* out,size_t n){
      assert(a!=f.context+0x1ac && a!=f.context+0x1a8);
      return f.read(a,out,n);
    },0,nullptr,nullptr,&primary);
    assert(native.visible==reference.visible && native.nodes.size()==reference.nodes.size());
  }
  {
    Fixture ownersFixture;
    ownersFixture.part();
    ownersFixture.put(0x10018,0x11008);
    ownersFixture.put(0x11004,0x41000);
    ownersFixture.put(0x4133c,0x54000);
    ownersFixture.put(0x54338,0x68000);
    ownersFixture.node(0x68000);
    std::unordered_map<uint32_t,uint8_t> owners;
    fo2offcamera::select(ownersFixture.context,ownersFixture.camera,
        [&](uint32_t a,void* out,size_t n){return ownersFixture.read(a,out,n);},0,&owners);
    assert(owners.at(0x61080)==1 && owners.at(0xa2080)==1 && owners.at(0x68080)==2);
    assert(!owners.count(0x62080));
  }
  rayListCheck();
  shadowCheck();
  Fixture f;auto s=f.select();assert(s.cars==1&&s.visited==6&&s.visible==1&&s.hidden==1&&s.distant==1&&s.unsupported==1);
  assert(s.nodes.size()==1&&s.nodes[0].address==0x65000&&s.nodes[0].world==0x65080&&s.nodes[0].car==f.car);
  fo2guest::SceneRecords pending;
  BucketFixture fixture; fixture.add({1,0x65080,0,0}); pending[1]=fixture.view();
  auto native=[&]{return fo2offcamera::select(f.context,f.camera,
      [&](uint32_t a,void* out,size_t n){return f.read(a,out,n);},0,nullptr,&pending);};
  assert(native().nodes.empty());
  pending[1].clear();
  assert(native().nodes.size()==1);
  auto unchanged=f.bytes;s=f.select();assert(f.bytes==unchanged); // Selection never changes original lists/flags.
  f.matrix(0x65080,20);s=f.select();assert(s.nodes.size()==1);f.matrix(0x65080,81);assert(f.select().nodes.empty());
  f=Fixture();f.put(0x60010,2);assert(f.select().nodes.empty()); // Hidden ancestors remain hidden.
  f=Fixture();f.put(0x82000,0x60000);assert(f.select().nodes.empty()); // Visible ancestor may already submit descendants.
  f=Fixture();f.put(f.context+0x1b4,0x90000);f.put(0x90000,0x91000);f.put(0x90004,0x91010);f.put(0x90008,0x91020);f.put(0x91004,0x65080);
  auto queued=fo2offcamera::select(f.context,f.camera,[&](uint32_t a,void* out,size_t n){return f.read(a,out,n);},0x90000);assert(queued.nodes.empty());
  f.put(0x91004,0x66080);queued=fo2offcamera::select(f.context,f.camera,[&](uint32_t a,void* out,size_t n){return f.read(a,out,n);},0x90000);assert(queued.nodes.size()==1);
  f=Fixture();f.put(0x600c4,0xb0000);for(unsigned i=0;i<129;++i)f.node(0xb0000+i*0x200,i==128?0:0xb0000+(i+1)*0x200);
  assert(f.select().nodes.size()==128);
  f=Fixture();f.put(0x650c8,0x65000);bool rejected=false;try{f.select();}catch(...){rejected=true;}assert(rejected);
  f=Fixture();f.put(f.context+0x1bc,2);assert(f.select().nodes.empty());
  f=Fixture();f.put(0x308a0,1);assert(f.select().nodes.empty()); // Restricted presentation is not a full race population.
  for(unsigned bad=0;bad<6;++bad){f=Fixture();switch(bad){case 0:f.put(0x67ae34,1);break;case 1:f.put(f.context+0x1a8,0x82009);break;
    case 2:f.put(0x10018,0x11000+33*4);break;case 3:f.put(0x600c4,0xfffffff0);break;
    case 4:{float nan=std::numeric_limits<float>::quiet_NaN();std::memcpy(f.bytes.data()+0x65080,&nan,4);break;}
    case 5:f.put(f.camera+0x80+15*4,0);break;}
    rejected=false;try{f.select();}catch(...){rejected=true;}assert(rejected);}
  f=Fixture();rejected=false;try{fo2offcamera::select(f.context,0xffffffc0,[&](uint32_t a,void* out,size_t n){return f.read(a,out,n);});}catch(...){rejected=true;}assert(rejected);
  auto has=[](const Selection& s,uint32_t address,uint32_t state){for(auto n:s.nodes)if(n.address==address&&n.partState==state)return true;return false;};
  for(uint32_t state:{1u,2u}){
    f=Fixture();f.part(state);auto before=f.bytes;s=f.select();assert(f.bytes==before);
    assert(has(s,0xa2000,state)&&s.parts==1&&s.partMeshes==1&&s.looseRoots==(state==1)&&s.releasedRoots==(state==2));
    f.put(0xa20c8,0x65000);assert(has(f.select(),0xa2000,state)); // Never traverse root-level world siblings.
    f.matrix(0xa2080,81);assert(!has(f.select(),0xa2000,state));f.matrix(0xa2080,20);assert(has(f.select(),0xa2000,state));
    f.put(0xa1010,0);assert(!has(f.select(),0xa2000,state)); // Reset/reattachment removes the separate population.
  }
  f=Fixture();f.part();f.put(f.car+0x338,0);assert(has(f.select(),0xa2000,2)); // Surviving debris without a car scene root.
  f=Fixture();f.part();f.put(0xa20c4,0xa3000);f.node(0xa3000);s=f.select();assert(has(s,0xa2000,2)&&has(s,0xa3000,2)&&s.partMeshes==2);
  f=Fixture();f.part();f.put(f.car+0x1bf0,0xa0008);f.put(0xa0004,0xa1000);s=f.select();assert(s.parts==1&&s.partMeshes==1&&s.coveredParts==1);
  f=Fixture();f.part();f.put(0xa12b0,0x65000);s=f.select();assert(s.coveredParts==1&&s.partMeshes==0&&has(s,0x65000,0));
  f=Fixture();f.part();f.put(0xa10fc,f.car+4);assert(!has(f.select(),0xa2000,2));
  f=Fixture();f.part(3);assert(f.select().partMeshes==0);
  f=Fixture();f.part();f.put(0xa20c0,0x60000);assert(f.select().partMeshes==0); // Never reparent for reflections.
  f=Fixture();f.part();f.put(0xa2010,2);assert(f.select().partMeshes==0);
  f=Fixture();f.part();f.put(0x82000,0xa2000);assert(f.select().partMeshes==0);
  f=Fixture();f.part();f.put(f.context+0x1b4,0x90000);f.put(0x90000,0x91000);f.put(0x90004,0x91010);f.put(0x90008,0x91020);f.put(0x91004,0xa2080);assert(f.select(0x90000).partMeshes==0);
  for(unsigned bad=0;bad<3;++bad){f=Fixture();f.part();if(bad==0)f.put(f.car+0x1bf0,0xa0000+129*4);
    if(bad==1)f.put(0xa20c4,0xa2000);if(bad==2)f.put(0xa0000,0xfffffff0);
    rejected=false;try{f.select();}catch(...){rejected=true;}assert(rejected);}
  Provenance provenance;provenance.add(0x65080);provenance.setWorld(0x61080);provenance.enter();assert(!provenance.rayOnly());
  provenance.setWorld(0x65080);assert(provenance.rayOnly());provenance.leave();assert(!provenance.rayOnly()); // HUD cannot inherit the last hidden matrix.
  provenance.enter(false);assert(!provenance.rayOnly());provenance.leave(); // Other camera/shadow bucket is ordinary.
  provenance.enter();provenance.enter(false);assert(!provenance.rayOnly());provenance.leave();assert(provenance.rayOnly());provenance.leave();
  for(unsigned i=0;i<65;++i)provenance.enter();assert(!provenance.rayOnly());provenance.leave();assert(provenance.rayOnly());for(unsigned i=0;i<64;++i)provenance.leave();
  provenance.enter();provenance.enter();provenance.leave();assert(provenance.rayOnly());bool queuedTag=provenance.rayOnly();provenance.reset();assert(!provenance.rayOnly());
  {fo2render::RayOnlyScope command(queuedTag);assert(fo2render::RayOnlyScope::active());{fo2render::RayOnlyScope nested(false);assert(!fo2render::RayOnlyScope::active());}assert(fo2render::RayOnlyScope::active());}assert(!fo2render::RayOnlyScope::active());
  try{fo2render::RayOnlyScope command(queuedTag);throw std::runtime_error("test");}catch(...){}assert(!fo2render::RayOnlyScope::active());
  provenance.reset();provenance.add(0xa2080,2);provenance.setWorld(0xa2080);provenance.enter();assert(provenance.kind()==2);
  int partTag=int(provenance.kind());provenance.reset();
  {fo2render::RayOnlyScope command(partTag);assert(fo2render::RayOnlyScope::active()==2);{fo2render::RayOnlyScope carCommand(1);assert(fo2render::RayOnlyScope::active()==1);}assert(fo2render::RayOnlyScope::active()==2);}assert(!fo2render::RayOnlyScope::active());
  std::puts("Offcamera scene: current hierarchy, visible/hidden/range/ABI/bounds/cycle rejection, read-only selection and queued world provenance passed");
}
