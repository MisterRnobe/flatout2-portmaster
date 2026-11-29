// Isolated scene scripts and read-only verification of the real car transforms.
static bool fo2SceneMode(){
    static const bool on=[]{const char* scene=std::getenv("FO2_TEST_SCENE"),*level=std::getenv("FO2_TEST_LEVEL");
      return scene&&std::string(scene)=="derby-puddle"&&level&&std::string(level)=="water-derby";}();return on;
}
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
    fo2SceneScript=std::make_unique<fo2test::SceneScript>(load("fo2-scene-frontend.lua"),load("fo2-scene-grid.lua"));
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
      report<<"{\"verified\":"<<(verified?"true":"false")<<",\"scripts_injected\":"<<(fo2SceneScript->injected()?"true":"false")<<",\"matched\":"<<matched<<",\"complete\":"<<(complete?"true":"false")<<",\"physics_ticks\":"<<ticks<<",\"actual\":[";
      if(complete)for(unsigned i=0;i<8;++i){if(i)report<<',';report<<'['<<actual[i][0]<<','<<actual[i][1]<<','<<actual[i][2]<<']';}report<<"]}\n";
    }
}
