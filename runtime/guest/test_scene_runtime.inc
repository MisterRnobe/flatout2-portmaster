extern "C" int fo2_scene_ai_hook_version __attribute__((weak));
// Isolated scene scripts and read-only verification of the real car transforms.
static bool fo2SceneMode(){
    static const bool on=[]{const char* scene=std::getenv("FO2_TEST_SCENE"),*level=std::getenv("FO2_TEST_LEVEL");
      return scene&&std::string(scene)=="derby-puddle"&&level&&std::string(level)=="water-derby";}();return on;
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
    if(fo2SceneScript||!fo2SceneMode())return;
    auto load=[](const char* name){auto path=std::filesystem::path(hostGameRoot)/name;
      auto n=std::filesystem::file_size(path);if(!n||n>16384)throw GuestStop("Invalid isolated scene script size");
      std::ifstream file(path,std::ios::binary);std::string text((std::istreambuf_iterator<char>(file)),{});
      if(text.size()!=n)throw GuestStop("Isolated scene script read failed");return text;};
    std::ifstream positions(std::filesystem::path(hostGameRoot)/"fo2-scene-expected.txt");unsigned count=0;
    if(!(positions>>count)||count!=8)throw GuestStop("Invalid isolated scene position count");
    for(auto& p:fo2SceneExpected)for(auto& v:p)if(!(positions>>v)||!std::isfinite(v)||std::abs(v)>10000)throw GuestStop("Invalid isolated scene position");
    positions>>std::ws;if(!positions.eof())throw GuestStop("Unexpected isolated scene position data");
    std::ifstream marker(std::filesystem::path(hostGameRoot)/"fo2-scene-grid-installed.txt");std::string magic;unsigned index=0;
    if(!std::getline(marker,magic)||magic!="FO2_SCENE_GRID_V2"||!(marker>>index)||index!=3071)throw GuestStop("Isolated compiled scene grid was not installed in the archive");
    std::ifstream ai(std::filesystem::path(hostGameRoot)/"fo2-scene-ai.txt");int park=-1;
    if(!(ai>>park)||(park!=0&&park!=1))throw GuestStop("Invalid scene AI parking option");fo2SceneParkRequested=park==1;
    if(fo2SceneParkRequested&&(!&fo2_scene_ai_hook_version||fo2_scene_ai_hook_version!=1))throw GuestStop("Scene AI hook missing: refresh_scene_ai_hook.py and rebuild guest objects");
    fo2SceneScript=std::make_unique<fo2test::SceneScript>(load("fo2-scene-frontend.lua"),load("fo2-scene-grid.lua"),true);
}
static bool fo2SceneParkAi(uint32_t player){
    const bool enabled=fo2SceneAiSelfTest||(fo2SceneMode()&&fo2SceneParkRequested&&fo2SceneScript&&fo2SceneScript->injected());
    auto reader=[](uint32_t p,void* out,size_t n){if(!memory||!memory->readable(p,n))return false;std::memcpy(out,ptr(p,n),n);return true;};
    bool parked=fo2test::parkSceneAi(player,enabled,reader,[](uint32_t p,size_t n){return memory&&memory->writable(p,n);},[](uint32_t p,uint32_t v){write32(p,v);});
    if(parked&&!fo2SceneAiSelfTest&&fo2SceneParkedPlayers.size()<7&&fo2SceneParkedPlayers.insert(player).second)
      std::printf("[FO2 SCENE AI] parked %zu/7 AI controllers; player=%08x\n",fo2SceneParkedPlayers.size(),player);
    return parked;
}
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
      restore();std::puts("[FO2 SCENE AI CHECK] lifted AI hook, ret4 stack cleanup, five inputs, unchanged physics/guards, human/shared-car and membership exclusion passed");
    }catch(...){restore();throw;}
}
static void fo2SceneInputTick(){
    if(!fo2SceneMode())return;static unsigned ticks=0;if(++ticks%500||ticks>6000)return;
    auto field=[](uint32_t p,uint32_t offset){return p&&p<=UINT32_MAX-offset-4&&memory->readable(p+offset,4)?read32(p+offset):0u;};
    const auto race=field(0x696dc8,0),begin=field(race,0x14),end=field(race,0x18);
    if(!begin||end<begin||end-begin!=32)return;
    unsigned humans=0;for(unsigned i=0;i<8;++i){const auto player=field(begin,i*4);if(field(player,0x36c)!=1)continue;
      ++humans;const auto car=field(player,0x33c);float controls[5]{};
      if(car&&car<=UINT32_MAX-0x1e08&&memory->readable(car+0x1df4,20))std::memcpy(controls,ptr(car+0x1df4,20),20);
      std::printf("[FO2 SCENE INPUT] tick=%u human=%08x car=%08x gas=%.3f brake=%.3f nitro=%.3f handbrake=%.3f steer=%.3f\n",ticks,player,car,controls[0],controls[1],controls[2],controls[3],controls[4]);}
    if(humans!=1)std::printf("[FO2 SCENE INPUT] expected one human, found %u\n",humans);
}
static void fo2ScenePlacementTick(){
    if(!fo2SceneMode()||!fo2SceneScript)return;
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
    const bool verified=matched==8&&fo2SceneScript->injected();
    if(!verified&&ticks<200)return;done=true;fo2SceneVerified.store(verified,std::memory_order_release);fo2SceneChecked.store(true,std::memory_order_release);
    std::printf("[FO2 SCENE] placement %s: %u/8 cars within 3m of distinct authored slots\n",verified?"verified":"unverified",matched);
    if(const char* session=std::getenv("FO2_METAL_SESSION_DIR")){
      std::ofstream report(std::filesystem::path(session)/"scene-placement.json");
      report<<"{\"verified\":"<<(verified?"true":"false")<<",\"parked_ai_controllers\":"<<fo2SceneParkedPlayers.size()<<",\"scripts_injected\":"<<(fo2SceneScript->injected()?"true":"false")<<",\"matched\":"<<matched<<",\"complete\":"<<(complete?"true":"false")<<",\"physics_ticks\":"<<ticks<<",\"actual\":[";
      if(complete)for(unsigned i=0;i<8;++i){if(i)report<<',';report<<'['<<actual[i][0]<<','<<actual[i][1]<<','<<actual[i][2]<<']';}report<<"]}\n";
    }
}
