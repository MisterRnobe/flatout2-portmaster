#include "../runtime/host/test_scenario.h"
#include <cassert>
#include <cstdio>
using namespace fo2test;
int main() {
  RaceScenario race(true);
  assert(race.tick(0,0,false).press == -1);
  assert(race.tick(1,60,false).press == -1);
  for (unsigned i=0;i<8;++i) {
    const double t=2+i*4;
    assert(race.tick(t,120+i*120,false).press == (i==6?1:0));
    auto up=race.tick(t+.3,130+i*120,false);
    assert(up.release==(i==6?1:0) && up.capture);
  }
  assert(race.tick(35,1200,false).press==-1);
  assert(!race.tick(36,1300,true).ready);
  assert(race.tick(36.6,1304,true).ready);
  assert(race.state()==ScenarioState::Ready);
  assert(!race.tick(500,2000,true).failed);
  RaceScenario ipad(true,false,false,18,true);
  ipad.tick(0,0,false);ipad.tick(1,60,false);
  assert(ipad.tick(2,120,false).press==0);
  assert(ipad.tick(2.4,120,false).release==-1);
  assert(ipad.tick(2.6,121,false).release==0);
  RaceScenario stalled(true);
  stalled.tick(0,0,false);stalled.tick(1,60,false);
  assert(stalled.tick(2,120,false).press==0);
  assert(stalled.tick(2.3,120,false).release==0);
  assert(stalled.tick(10,120,false).press==-1);
  assert(stalled.tick(180,120,false).failed);
  RaceScenario cancelled(true);
  cancelled.tick(0,0,false);cancelled.tick(1,60,false);cancelled.tick(2,120,false);
  cancelled.cancel();auto stop=cancelled.tick(2.1,120,false);
  assert(stop.cancelled && stop.release==0);
  assert(cancelled.tick(50,1000,false).press==-1);
  RaceScenario early(true);
  early.tick(0,0,false);early.tick(1,60,false);early.tick(2,120,false);
  assert(early.tick(2.1,121,true).release==0);
  assert(early.tick(2.7,125,true).ready);
  RaceScenario debug(true);
  debug.tick(0,1,true,false);
  assert(!debug.tick(1,100,true,false).ready);
  assert(debug.tick(1.1,101,true,true).ready);
  RaceScenario slowProfile(true,true);
  slowProfile.tick(0,1,false);
  assert(slowProfile.tick(1,60,false).press==0);
  assert(slowProfile.tick(5,62,false).release==0);
  assert(slowProfile.tick(5.1,68,false).press==0);
  assert(slowProfile.tick(5.4,70,false).release==0);
  assert(slowProfile.tick(10,111,false).press==-1);
  assert(slowProfile.tick(12,188,false).press==0);
  assert(slowProfile.tick(12.3,200,false).release==0);
  assert(slowProfile.tick(17,277,false).press==-1);
  assert(slowProfile.tick(18,308,false).press==0);
  RaceScenario direct(true,true);assert(direct.steps()==5);
  direct.tick(0,0,false);direct.tick(1,60,false);
  for(unsigned i=0;i<4;++i){double t=2+i*4;assert(direct.tick(t,120+i*120,false).press==0);assert(direct.tick(t+.3,130+i*120,false).release==0);}
  // Once Single Player is open, send no fifth confirm into its Career item.
  assert(direct.tick(20,1500,false).press==-1&&direct.step()==4);
  assert(direct.tick(21,1600,false,false,true).press==0&&direct.step()==5);
  assert(direct.tick(21.3,1618,false,false,true).release==0);
  assert(direct.tick(25,1840,false,false,true).press==-1);
  assert(!direct.tick(26,1900,true,false,true).ready);
  assert(direct.tick(27,1960,true,true,true).ready);
  RaceScenario scene(true,true,true);assert(scene.steps()==1);
  scene.tick(0,0,false);scene.tick(1,60,false);
  assert(scene.tick(5,300,false).press==-1&&scene.step()==0); // no frontend input
  assert(scene.tick(10,600,false,false,true).press==0&&scene.step()==1);
  assert(scene.tick(10.3,620,false,false,true).release==0);
  assert(scene.tick(15,900,false,false,true).press==-1); // never repeatedly confirm
  assert(!scene.tick(16,960,true,false,true).ready); // wait for placement audit
  assert(scene.tick(17,1020,true,true,true).ready);
  RaceScenario cold(true,true,true);
  cold.tick(0,0,false);
  auto waiting=cold.tick(181,0,false);
  assert(!waiting.failed && waiting.press==-1 && !waiting.capture);
  assert(cold.tick(185,1,false).press==-1);
  assert(cold.tick(187,60,false,false,true).press==0);
  assert(cold.tick(187.3,61,false,false,true).release==0);
  assert(!cold.tick(188,64,true,true,true).ready);
  assert(cold.tick(189,68,true,true,true).ready);
  RaceScenario frozen(true,true,true);
  frozen.tick(0,0,false);frozen.tick(190,1,false);
  assert(!frozen.tick(369,1,false).failed);
  assert(frozen.tick(370,1,false).failed);
  std::puts("Scenario checks passed: finite route, physics-confirmed readiness, frame stalls, timeout, cancellation and input release");
}
