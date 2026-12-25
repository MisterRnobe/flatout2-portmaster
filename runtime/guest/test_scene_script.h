#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <stdexcept>
namespace fo2test {
// Appended in memory only for the iPad Forest benchmark. Use the existing
// profile callback so car unlocks are available before starting the event.
#ifdef FO2_GLES2
inline constexpr char forestBoot[]=R"lua(
if CommandLine and ProfileLoad and Levels and Levels[1] and Levels[1].StagePath=="data/Tracks/Forest/Forest1/A/" then
    CommandLine["-profilenr"]="1"
    local loadProfile=ProfileLoad
    ProfileLoad=function(slot,onLoaded,onFailed)
        ProfileLoad=loadProfile
        return loadProfile(slot,function()
            local cars=CarlistAllUnlocked()
            if not cars or not cars[1] or not cars[1].index then
                LOG("FO2_FOREST: no unlocked car")
                return onLoaded()
            end
            GameFlow.ClearRace()
            db.GameFlow.PreRace.Mode=GM_SINGLE_RACE
            db.GameFlow.PreRace.Car=cars[1].index
            db.GameFlow.PreRace.CarSkin=1
            db.GameFlow.PreRace.Level=1
            Event:PostEvent(event(EVENT_RACE_BEGIN))
        end,onFailed)
    end
end
)lua";
#endif
class SceneScript {
  std::string front_,grid_;uint32_t buffer_=0;size_t offset_=0;unsigned kind_=0;
  bool frontDone_=false,gridDone_=false;uint64_t originalHash_=0,gridHash_=0;
public:
  explicit SceneScript(std::string front):SceneScript(std::move(front),{},true){}
  SceneScript(std::string front,std::string grid,bool gridInArchive=false):front_(std::move(front)),grid_(std::move(grid)),gridDone_(gridInArchive){
    if(front_.empty()||(!gridInArchive&&grid_.empty())||front_.size()>16384||grid_.size()>16384)throw std::runtime_error("Scene script size invalid");
  }
  bool injected()const{return frontDone_&&gridDone_;}
  std::string read(uint32_t buffer,std::string_view chunk){
    if(!chunk.empty()){
      unsigned kind=0;
      if(!frontDone_&&chunk.find("--// main.bed")<128)kind=1;
      if(frontDone_&&!grid_.empty()&&chunk.find("Count = 8")<4&&chunk.find("Startpoints = {")<64)kind=2;
      if(kind){buffer_=buffer;offset_=0;kind_=kind;originalHash_=14695981039346656037ull;}
      if(buffer_==buffer&&kind_==2)for(unsigned char c:chunk){originalHash_^=c;originalHash_*=1099511628211ull;}
      return {};
    }
    if(!buffer_||buffer_!=buffer)return {};
    if(kind_==2){
      if(gridDone_&&originalHash_!=gridHash_){buffer_=0;return {};}
      if(!gridDone_)gridHash_=originalHash_;
    }
    const auto& text=kind_==1?front_:grid_;auto out=text.substr(offset_,512);offset_+=out.size();
    if(offset_==text.size()){if(kind_==1)frontDone_=true;else gridDone_=true;buffer_=0;}
    return out;
  }
};
using ScenePoint=std::array<float,3>;
inline unsigned matchedScenePoints(const std::array<ScenePoint,8>& expected,const std::array<ScenePoint,8>& actual){
  // Small bipartite matching, independent of the game's player/start-slot order.
  std::array<int,8> owner{};owner.fill(-1);
  auto match=[&](auto&& self,unsigned car,std::array<bool,8>& seen)->bool{
    for(unsigned slot=0;slot<8;++slot){double d2=0;
      for(unsigned k:{0u,2u}){if(!std::isfinite(actual[car][k])||!std::isfinite(expected[slot][k]))return false;double d=actual[car][k]-expected[slot][k];d2+=d*d;}
      if(d2>9||seen[slot])continue;seen[slot]=true;
      if(owner[slot]<0||self(self,unsigned(owner[slot]),seen)){owner[slot]=int(car);return true;}
    }return false;
  };
  unsigned n=0;for(unsigned i=0;i<8;++i){std::array<bool,8> seen{};n+=match(match,i,seen);}return n;
}
}
