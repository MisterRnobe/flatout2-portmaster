#include "../runtime/render/hud_boundary.h"
#include <cassert>
#include <cstdio>
#include <limits>
int main(){
  using namespace fo2render;
  constexpr uint64_t v=0xfe37aa54ab7706feull,p=0x12ac2783e5b09938ull;
  constexpr size_t vsBytes=84,psBytes=32;
  float w[4]={0,0,0,1};
  assert(knownHudBoundary(v,vsBytes,p,psBytes,w,false,true,false,true));
  assert(knownHudBoundary(0xe539ac0c9672e9baull,vsBytes,p,psBytes,w,false,true,false,true));
  assert(knownHudVertex(0x119ca7f6d682b2aaull,88)&&knownHudVertex(0x891cfe0449e3e459ull,88)&&knownHudVertex(0xa98a38246889657eull,96));
  assert(!knownHudVertex(0xe539ac0c9672e9baull,88));
  assert(!knownHudBoundary(v+1,vsBytes,p,psBytes,w,false,true,false,true));
  assert(!knownHudBoundary(v,vsBytes,p+1,psBytes,w,false,true,false,true));
  assert(!knownHudBoundary(v,80,p,psBytes,w,false,true,false,true));
  assert(!knownHudBoundary(v,vsBytes,p,28,w,false,true,false,true));
  assert(knownHudBoundary(v,vsBytes,p,psBytes,w,true,true,false,true));
  assert(!knownHudBoundary(v,vsBytes,p,psBytes,w,false,false,false,true));
  assert(!knownHudBoundary(v,vsBytes,p,psBytes,w,false,true,true,true));
  assert(!knownHudBoundary(v,vsBytes,p,psBytes,w,false,true,false,false));
  w[2]=1;assert(!knownHudBoundary(v,vsBytes,p,psBytes,w,false,true,false,true));w[2]=0;
  w[3]=0;assert(!knownHudBoundary(v,vsBytes,p,psBytes,w,false,true,false,true));
  w[3]=std::numeric_limits<float>::quiet_NaN();assert(!knownHudBoundary(v,vsBytes,p,psBytes,w,false,true,false,true));
  std::puts("PASS: exact captured HUD shaders, orthographic matrix, blend/depth and postprocess texture exclusions");
}
