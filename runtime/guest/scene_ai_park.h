#pragma once
#include <cstdint>
namespace fo2test {
// Verified in this Zoom EXE: AI constructor writes type 4 at +36c;
// AI control method 409520 writes the five contiguous car inputs at +1df4.
template<class Read,class Writable,class Write>
bool parkSceneAi(uint32_t player,bool enabled,Read read,Writable writable,Write write){
  if(!enabled||!player||player>UINT32_MAX-0x370)return false;
  auto field=[&](uint32_t p,uint32_t offset,uint32_t& value){return p&&p<=UINT32_MAX-offset&&read(p+offset,&value,4);};
  uint32_t type=0,car=0,race=0,begin=0,end=0;
  if(!field(player,0x36c,type)||type!=4||!field(player,0x33c,car)||!car||car>UINT32_MAX-0x1e08)return false;
  if(!read(0x696dc8,&race,4)||!field(race,0x14,begin)||!field(race,0x18,end)||!begin||end<begin||end-begin!=32)return false;
  bool member=false;for(unsigned i=0;i<8;++i){uint32_t p=0;if(!field(begin,i*4,p))return false;member|=p==player;
    if(p){uint32_t kind=0,otherCar=0;if(!field(p,0x36c,kind))return false;
      if(kind==1&&(!field(p,0x33c,otherCar)||otherCar==car))return false;}}
  const uint32_t controls=car+0x1df4;
  if(!member||!writable(controls,20))return false;
  const uint32_t inputs[5]={0,0x3f800000,0,0x3f800000,0}; // gas, brake, nitro, handbrake, steering
  for(unsigned i=0;i<5;++i)write(controls+i*4,inputs[i]);
  return true;
}
}
