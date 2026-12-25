#include "../runtime/guest/test_scene_script.h"
#include <cassert>
#include <cstdio>
int main(){
  using namespace fo2test;
#ifdef FO2_GLES2
  SceneScript forest(forestBoot);
  forest.read(41,"--// main.bed");
  std::string startup;
  while (!forest.injected()) {
    auto part=forest.read(41,"");
    assert(!part.empty() && part.size()<=512);
    startup+=part;
  }
  assert(startup==forestBoot);
  assert(startup.find("data/Tracks/Forest/Forest1/A/")!=std::string::npos);
  assert(startup.find("PreRace.Level=1")<startup.find("EVENT_RACE_BEGIN"));
  forest.read(42,"--// main.bed");
  assert(forest.read(42,"").empty());
#endif
  SceneScript script(std::string(1200,'f'),std::string(900,'g'));
  script.read(11,"Count = 8\n\nStartpoints = {\n");assert(script.read(11,"").empty());
  assert(script.read(1,"unrelated Lua").empty()&&script.read(1,"").empty());
  script.read(2,"--///////////////////////////////////////////////////////////////////////////\n--// main.bed\n");
  assert(script.read(3,"").empty());std::string front;
  for(;;){auto chunk=script.read(2,"");if(chunk.empty())break;assert(chunk.size()<=512);front+=chunk;}
  assert(front==std::string(1200,'f')&&!script.injected());
  script.read(4,"Count = 8\n\nStartpoints = {\n");std::string grid;
  for(;;){auto chunk=script.read(4,"");if(chunk.empty())break;assert(chunk.size()<=512);grid+=chunk;}
  assert(grid==std::string(900,'g')&&script.injected());
  script.read(5,"--///////////////////////////////////////////////////////////////////////////\n--// main.bed\n");assert(script.read(5,"").empty());
  script.read(6,"Count = 8\n\nStartpoints = {\n[1]={Position={999,0,0}}}");
  assert(script.read(6,"").empty()); // another map's grid must remain untouched
  script.read(7,"Count = 8\n\nStartpoints = {\n");std::string repeated;
  for(;;){auto chunk=script.read(7,"");if(chunk.empty())break;repeated+=chunk;}
  assert(repeated==grid); // same map can reload the authored scene
  SceneScript baked("front", "grid", true);
  baked.read(8,"--///////////////////////////////////////////////////////////////////////////\n--// main.bed\n");
  assert(baked.read(8,"")=="front"&&baked.injected());
  std::array<ScenePoint,8> expected{},actual{};
  for(unsigned i=0;i<8;++i)expected[i]={float(i*6),3,10};
  for(unsigned i=0;i<8;++i)actual[7-i]=expected[i];
  assert(matchedScenePoints(expected,actual)==8); // slot order is not player order
  actual[0]=actual[1];assert(matchedScenePoints(expected,actual)==7); // cannot reuse a slot
  actual[0]={NAN,0,0};assert(matchedScenePoints(expected,actual)==7);
  bool rejected=false;try{SceneScript invalid("", "x");}catch(...){rejected=true;}assert(rejected);
  std::puts("Scene checks passed: bounded EOF injection, exact streams, one-shot frontend and distinct spawn matching");
}
