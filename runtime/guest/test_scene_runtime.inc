#ifndef FO2_IOS
extern "C" int fo2_scene_ai_hook_version __attribute__((weak));
#endif
// Isolated scene scripts and read-only verification of the real car transforms.
static bool fo2SceneMode(){
#ifdef FO2_IOS
    return false;
#else
    static const bool on=[]{const char* scene=std::getenv("FO2_TEST_SCENE"),*level=std::getenv("FO2_TEST_LEVEL");
      return scene&&std::string(scene)=="derby-puddle"&&level&&std::string(level)=="water-derby";}();return on;
#endif
}
static bool fo2StuntSceneMode(){
    static const bool enabled=[]{
        const char *scene=std::getenv("FO2_TEST_SCENE"), *level=std::getenv("FO2_TEST_LEVEL");
        return scene && level && std::string_view(scene)=="stone-skipping" && std::string_view(level)=="stone-skipping";
    }();
    return enabled;
}
// Use the same profile callback and single-stunt car selection as the frontend.
// main.bed is read again when returning from an event; inject only on first boot.
static fo2test::SceneScript& fo2StuntFrontend(){
    static fo2test::SceneScript script(R"lua(
if CommandLine and ProfileLoad and Levels and Levels[74] and Levels[74].StuntType==STUNT_STONESKIPPING and Levels[74].Rules==GR_STUNT then
    CommandLine["-profilenr"]="1"
    local loadProfile=ProfileLoad
    ProfileLoad=function(slot,onLoaded,onFailed)
        ProfileLoad=loadProfile
        return loadProfile(slot,function()
            local cars=CarlistStuntCars()
            if not cars or not cars[1] or not cars[1].index then
                LOG("FO2_SCENE: no stunt car available")
                return onLoaded()
            end
            GameFlow.ClearRace()
            db.GameFlow.PreRace.Mode=GM_SINGLE_RACE
            db.GameFlow.PreRace.Car=cars[1].index
            db.GameFlow.PreRace.CarSkin=1
            db.GameFlow.PreRace.Level=74
            Event:PostEvent(event(EVENT_RACE_BEGIN))
        end,onFailed)
    end
end
)lua");
    return script;
}
static bool fo2SceneParkRequested=false,fo2SceneAiSelfTest=false;
static std::unordered_set<uint32_t> fo2SceneParkedPlayers;
static std::unique_ptr<fo2test::SceneScript> fo2SceneScript;
static std::array<fo2test::ScenePoint,8> fo2SceneExpected{};
static std::atomic<bool> fo2SceneVerified{false},fo2SceneCurtain{false},fo2SceneChecked{false};
void setGuestSceneCurtain(bool on){fo2SceneCurtain.store(on,std::memory_order_release);}
bool fo2TestSceneCurtain(){return fo2SceneCurtain.load(std::memory_order_acquire);}
bool fo2TestSceneChecked(){return fo2SceneChecked.load(std::memory_order_acquire);}
bool fo2TestSceneReady(){return fo2SceneVerified.load(std::memory_order_acquire);}
static void fo2SceneLoad(){
#ifndef FO2_IOS
    if(fo2SceneScript||!fo2SceneMode())return;
    auto load=[](const char* name){auto path=fo2fs::path(hostGameRoot)/name;
      auto n=fo2fs::file_size(path);if(!n||n>16384)throw GuestStop("Invalid isolated scene script size");
      std::ifstream file(path,std::ios::binary);std::string text((std::istreambuf_iterator<char>(file)),{});
      if(text.size()!=n)throw GuestStop("Isolated scene script read failed");return text;};
    std::ifstream positions(fo2fs::path(hostGameRoot)/"fo2-scene-expected.txt");unsigned count=0;
    if(!(positions>>count)||count!=8)throw GuestStop("Invalid isolated scene position count");
    for(auto& p:fo2SceneExpected)for(auto& v:p)if(!(positions>>v)||!std::isfinite(v)||std::abs(v)>10000)throw GuestStop("Invalid isolated scene position");
    positions>>std::ws;if(!positions.eof())throw GuestStop("Unexpected isolated scene position data");
    std::ifstream marker(fo2fs::path(hostGameRoot)/"fo2-scene-grid-installed.txt");std::string magic;unsigned index=0;
    if(!std::getline(marker,magic)||magic!="FO2_SCENE_GRID_V2"||!(marker>>index)||index!=3071)throw GuestStop("Isolated compiled scene grid was not installed in the archive");
    std::ifstream ai(fo2fs::path(hostGameRoot)/"fo2-scene-ai.txt");int park=-1;
    if(!(ai>>park)||(park!=0&&park!=1))throw GuestStop("Invalid scene AI parking option");fo2SceneParkRequested=park==1;
    if(fo2SceneParkRequested&&(!&fo2_scene_ai_hook_version||fo2_scene_ai_hook_version!=1))throw GuestStop("Scene AI hook missing: refresh_scene_ai_hook.py and rebuild guest objects");
    fo2SceneScript=std::make_unique<fo2test::SceneScript>(load("fo2-scene-frontend.lua"),load("fo2-scene-grid.lua"),true);
#endif
}
#ifdef FO2_IOS
// Runs on the guest physics thread at the stock bot input method. Sample
// the previous controls and car transform without writing to either.
static void traceLocalPilot(uint32_t player) {
    if (!fo2IosAutopilot() || !player || read32(player+0x36c)!=1) return;
    static unsigned calls=0;
    if (++calls % 200 != 1) return;
    const auto car=read32(player+0x33c);
    if (!car || car>UINT32_MAX-0x1e08 || !memory->readable(car+0x338,4) ||
        !memory->readable(car+0x1df4,20)) return;
    const auto root=read32(car+0x338);
    if (!root || root>UINT32_MAX-0xbc || !memory->readable(root+0xb0,12)) return;
    float xyz[3],inputs[5];
    std::memcpy(xyz,ptr(root+0xb0,sizeof xyz),sizeof xyz);
    std::memcpy(inputs,ptr(car+0x1df4,sizeof inputs),sizeof inputs);
    std::printf("[FO2 PILOT] local=%u calls=%u xyz=%.2f,%.2f,%.2f gas=%.2f brake=%.2f steer=%.3f\n",
        read32(player+0x368),calls,xyz[0],xyz[1],xyz[2],inputs[0],inputs[1],inputs[4]);
}
#endif
static bool fo2SceneParkAi(uint32_t player){
#ifdef FO2_IOS
#ifdef FO2_SIMULATION_ONLY
    if (player) {
        if (read32(player+0x36c)==1) ++simPilot;
        else ++simAI;
    }
#endif
    traceLocalPilot(player);
#endif
    const bool enabled=fo2SceneAiSelfTest||(fo2SceneMode()&&fo2SceneParkRequested&&fo2SceneScript&&fo2SceneScript->injected());
    auto reader=[](uint32_t p,void* out,size_t n){if(!memory||!memory->readable(p,n))return false;std::memcpy(out,ptr(p,n),n);return true;};
    bool parked=fo2test::parkSceneAi(player,enabled,reader,[](uint32_t p,size_t n){return memory&&memory->writable(p,n);},[](uint32_t p,uint32_t v){write32(p,v);});
    if(parked&&!fo2SceneAiSelfTest&&fo2SceneParkedPlayers.size()<7&&fo2SceneParkedPlayers.insert(player).second)
      std::printf("[FO2 SCENE AI] parked %zu/7 AI controllers; player=%08x\n",fo2SceneParkedPlayers.size(),player);
    return parked;
}
#ifndef FO2_IOS
static void testSceneAiLifted(){
    if(!&fo2_scene_ai_hook_version||fo2_scene_ai_hook_version!=1)
      throw GuestStop("Scene AI fixture needs refreshed guest objects");
    State saved;saved.save();const auto raceBefore=read32(0x696dc8),skipBefore=g_recomp_skip_function;
    const bool selfBefore=fo2SceneAiSelfTest;uint32_t arena=allocate(0x3000);
    auto restore=[&]{write32(0x696dc8,raceBefore);fo2SceneAiSelfTest=selfBefore;g_recomp_skip_function=skipBefore;saved.load();heaps->free(GuestHeaps::process,arena);};
    try{
      std::memset(ptr(arena,0x3000),0xa5,0x3000);
      const uint32_t race=arena,list=arena+0x40,player=arena+0x100,car=arena+0x800;
      write32(0x696dc8,race);write32(race+0x14,list);write32(race+0x18,list+32);
      for(unsigned i=0;i<8;++i)write32(list+i*4,i?0:player);
      write32(player+0x36c,4);write32(player+0x33c,car);
      std::array<uint8_t,0x3000> expected;std::memcpy(expected.data(),ptr(arena,0x3000),0x3000);
      const uint32_t inputs[5]={0,0x3f800000,0,0x3f800000,0};
      std::memcpy(expected.data()+0x800+0x1df4,inputs,sizeof inputs);
      fo2SceneAiSelfTest=true;g_recomp_skip_function=0;g_ecx=player;
      callGuest(0x00409520u,{0x3c23d70a});
      if(g_recomp_skip_function||std::memcmp(expected.data(),ptr(arena,0x3000),0x3000))
        throw GuestStop("Scene AI lifted controls/guard fixture failed");
      write32(player+0x36c,1);
      if(fo2SceneParkAi(player))throw GuestStop("Scene AI parking captured a human player");
      write32(player+0x36c,4);write32(list,0);
      if(fo2SceneParkAi(player))throw GuestStop("Scene AI parking captured a nonmember");
      const uint32_t human=arena+0x480;write32(human+0x36c,1);write32(human+0x33c,car);write32(list,player);write32(list+4,human);
      if(fo2SceneParkAi(player))throw GuestStop("Scene AI parking captured a human's shared car");write32(list+4,0);
      write32(list,player);const auto began=std::chrono::steady_clock::now();
      for(unsigned i=0;i<10000;++i)if(!fo2SceneParkAi(player))throw GuestStop("Scene AI repeated parking failed");
      const double us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-began).count()/10000;
      std::printf("[FO2 SCENE AI CHECK] guarded parking %.3f us/call (10000 calls)\n",us);
      // Real derby AI standing-still predicate: one minute stationary triggers
      // the ordinary 10s threshold but not the scene's maximum signed delay.
      for(unsigned offset:{0x428u,0x42cu,0x430u,0x6f4u,0x6f8u,0x6fcu})write32(player+offset,0);
      write32(player+0x700,60000);g_ecx=player;
      if(callGuest(0x0040b200u,{10000})!=1||callGuest(0x0040b200u,{0x7fffffffu})!=0)
        throw GuestStop("Lifted derby idle reset threshold fixture failed");
      write32(player+0x428,0x40000000u);
      if(callGuest(0x0040b200u,{10000})||read32(player+0x700))throw GuestStop("Lifted derby movement did not clear idle time");
      std::puts("[FO2 SCENE AI CHECK] real standing-still predicate: 60s idle triggers 10s rule, scene delay suppresses it; movement still clears idle time");
      restore();std::puts("[FO2 SCENE AI CHECK] lifted AI hook, ret4 stack cleanup, five inputs, unchanged physics/guards, human/shared-car and membership exclusion passed");
    }catch(...){restore();throw;}
}
#endif
static void fo2SceneInputTick(){
    if(!fo2SceneMode())return;
    static const bool damage=std::getenv("FO2_SCENE_DAMAGE")!=nullptr;
    static unsigned ticks=0;
    if(++ticks>6000)return;
    auto field=[](uint32_t p,uint32_t offset){return p&&p<=UINT32_MAX-offset-4&&memory->readable(p+offset,4)?read32(p+offset):0u;};
    const auto race=field(0x696dc8,0),begin=field(race,0x14),end=field(race,0x18);
    if(!begin||end<begin||end-begin!=32)return;
    if(damage && ticks%25==0){
      // Sample the physics owner and parent pointer on the game thread.
      // No RT pass or extra draw submissions are needed.
      unsigned loose=0,released=0;
      for(unsigned i=0;i<8;++i){
        const auto car=field(field(begin,i*4),0x33c);
        const auto first=field(car,0x1bec),last=field(car,0x1bf0);
        if(!first||last<first||last-first>128*4||(last-first)%4)continue;
        for(auto at=first;at<last;at+=4){
          const auto part=field(at,0),node=field(part,0x2b0);
          if(!node||field(part,0xfc)!=car||node>UINT32_MAX-0xc4||
             !memory->readable(node+0xc0,4)||field(node,0xc0))continue;
          const auto state=field(part,0x10);
          loose+=state==1;
          released+=state==2;
        }
      }
      std::printf("[FO2 SCENE DAMAGE] tick=%u loose=%u released=%u\n",ticks,loose,released);
    }
    // A short drive can fit entirely between two periodic telemetry samples.
    // Check the human controls on every physics tick, logging only transitions.
    uint32_t player=0;
    unsigned humans=0;
    for(unsigned i=0;i<8;++i){
        const auto candidate=field(begin,i*4);
        if(field(candidate,0x36c)!=1)continue;
        ++humans;
        player=candidate;
    }
    if(humans!=1){
        if(ticks%500==0)std::printf("[FO2 SCENE INPUT] expected one human, found %u\n",humans);
        return;
    }
    const auto car=field(player,0x33c);
    float controls[5]{};
    if(!car||car>UINT32_MAX-0x1e08||!memory->readable(car+0x1df4,sizeof controls))return;
    std::memcpy(controls,ptr(car+0x1df4,sizeof controls),sizeof controls);
#if defined(FO2_RENDER_HOST)
    static bool full=false;
    const bool now=controls[0]==1.0f;
    if(now!=full){
        full=now;
        std::fprintf(stderr,"[FO2 THROTTLE INPUT] frame=%u tick=%u human=%08x car=%08x full=%u\n",
                     fo2render::presentedFrames(),ticks,player,car,unsigned(full));
    }
#endif
    if(ticks%500==0)
        std::printf("[FO2 SCENE INPUT] tick=%u human=%08x car=%08x gas=%.3f brake=%.3f nitro=%.3f handbrake=%.3f steer=%.3f\n",
                    ticks,player,car,controls[0],controls[1],controls[2],controls[3],controls[4]);
}
static void fo2ScenePlacementTick(){
    if(!fo2SceneMode()||!fo2SceneScript)return;
    // Race initialization can reload GlobalRules after the frontend callback.
    // Keep the verified native setting applied only in this isolated scene.
    if(fo2SceneParkRequested&&fo2SceneScript->injected()&&read32(0x69c260)!=0x7fffffffu){
      const auto previous=read32(0x69c260);write32(0x69c260,0x7fffffffu);
      static unsigned logged=0;if(logged++<4)std::printf("[FO2 SCENE] idle rule applied after initialization: %u -> 2147483647 ms\n",previous);
    }
    static unsigned ticks=0;static bool done=false;if(done||++ticks<32)return;
    unsigned matched=0;std::array<fo2test::ScenePoint,8> actual{};bool complete=false;
    try{
      auto field=[](uint32_t base,uint32_t offset){uint64_t address=uint64_t(base)+offset;if(!base||address>UINT32_MAX||!memory->readable(uint32_t(address),4))throw GuestStop("Scene player data pending");return read32(uint32_t(address));};
      auto race=field(0x696dc8,0),begin=field(race,0x14),end=field(race,0x18);
      if(!begin||end<begin||end-begin!=32)throw GuestStop("Scene needs eight initialized cars");
      for(unsigned i=0;i<8;++i){auto player=field(begin,i*4),car=field(player,0x33c),root=field(car,0x338);
        if(root>UINT32_MAX-0xbc||!memory->readable(root+0xb0,12))throw GuestStop("Scene transform pending");
        std::memcpy(actual[i].data(),ptr(root+0xb0,12),12);for(float v:actual[i])if(!std::isfinite(v)||std::abs(v)>100000)throw GuestStop("Scene transform invalid");}
      complete=true;matched=fo2test::matchedScenePoints(fo2SceneExpected,actual);
    }catch(const std::exception&){}
    // Registered by 451b70: GlobalRules base 69c128 +138, consumed by
    // derby AI at 40ae71 and car inactivity logic at 43b7b7.
    const uint32_t idleResetMs=read32(0x69c260);
    const bool rulesReady=!fo2SceneParkRequested||idleResetMs==0x7fffffffu;
    const bool verified=matched==8&&fo2SceneScript->injected()&&rulesReady;
    if(!verified&&ticks<200)return;done=true;fo2SceneVerified.store(verified,std::memory_order_release);fo2SceneChecked.store(true,std::memory_order_release);
    std::printf("[FO2 SCENE] placement %s: %u/8 cars within 3m of distinct authored slots\n",verified?"verified":"unverified",matched);
    std::printf("[FO2 SCENE] derby standing-still reset delay: %u ms; parked-scene rule %s\n",idleResetMs,rulesReady?"verified":"unverified");
    if(const char* session=std::getenv("FO2_METAL_SESSION_DIR")){
      std::ofstream report(fo2fs::path(session)/"scene-placement.json");
      report<<"{\"verified\":"<<(verified?"true":"false")<<",\"idle_reset_ms\":"<<idleResetMs<<",\"idle_rule_verified\":"<<(rulesReady?"true":"false")<<",\"parked_ai_controllers\":"<<fo2SceneParkedPlayers.size()<<",\"scripts_injected\":"<<(fo2SceneScript->injected()?"true":"false")<<",\"matched\":"<<matched<<",\"complete\":"<<(complete?"true":"false")<<",\"physics_ticks\":"<<ticks<<",\"actual\":[";
      if(complete)for(unsigned i=0;i<8;++i){if(i)report<<',';report<<'['<<actual[i][0]<<','<<actual[i][1]<<','<<actual[i][2]<<']';}report<<"]}\n";
    }
}
