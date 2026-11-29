#import <UIKit/UIKit.h>
#import <AVFoundation/AVFoundation.h>
#import <Metal/Metal.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include "ios_host.h"
#include "ios_bindings.h"
#include "../d3d9_metal/app_activity.h"
#include <unistd.h>
#include "../guest/guest_runtime.h"
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sys/stat.h>
#include <os/proc.h>
#include <pthread.h>
#include <map>
#include <string>
#include <vector>

int fo2HostMain(int argc, char** argv);
extern "C" void nfsInstallCrashHandler();
extern "C" int fo2_rt_scene_enabled;
namespace {
UIWindow* launcher;
UIWindowScene* windowScene;
bool lifecycleReady=false;
UILabel* statusLabel;
std::atomic<int> selection{0};
std::atomic<bool> inactive{false};
std::map<unsigned,unsigned> touchKeys,padKeys;
std::array<bool,256> sentKeys{};
fo2ios::KeyboardBindings bindings;
UIView* controlsView;
NSMutableArray<UIButton*>* touchButtons;
UIButton* stuntSkipButton;
enum class ControlsMode { Uninitialized, Menu, Race, StuntDriving, StuntFlight };
ControlsMode controlsMode = ControlsMode::Uninitialized;
CGSize controlsSize{};
UIEdgeInsets controlsInsets{};
std::string gamePath, sessionPath;
std::string resultPath,runID;
void writeResult(const std::string& mode,const char* state,int result) {
    NSString* path=[NSString stringWithUTF8String:resultPath.c_str()];
    NSDictionary* report=@{@"mode":[NSString stringWithUTF8String:mode.c_str()],
        @"state":[NSString stringWithUTF8String:state],@"exit_code":@(result),
        @"run_id":[NSString stringWithUTF8String:runID.c_str()],
        @"session":[NSString stringWithUTF8String:sessionPath.c_str()],
        @"physical":@(TARGET_OS_SIMULATOR==0)};
    NSData* data=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
    [data writeToFile:path options:NSDataWritingAtomic error:nil];
    [data writeToFile:[NSString stringWithUTF8String:(sessionPath+"/result.json").c_str()] options:NSDataWritingAtomic error:nil];
}
void loadBindings(){
    bindings=fo2ios::KeyboardBindings{};
    std::ifstream file(std::filesystem::path(gamePath)/"Savegame/am00000000000000000000000000000000.dat",std::ios::binary);
    bool loaded=bindings.load(file);
    std::printf("[FO2 IOS INPUT] saved keyboard bindings=%d gas=%02x brake=%02x left=%02x right=%02x\n",
        loaded,bindings.scan(10,0xc8),bindings.scan(11,0xd0),bindings.scan(12,0xcb),bindings.scan(13,0xcd));
}
unsigned mappedScan(unsigned scan,bool driving){
    scan&=0xff; // Separate touch identities can share a key (stunt up / throttle).
    if(!driving)return scan;
    switch(scan){
    case 0xc8:return bindings.scan(10,scan);case 0xd0:return bindings.scan(11,scan);
    case 0xcb:return bindings.scan(12,scan);case 0xcd:return bindings.scan(13,scan);
    case 0x39:return bindings.scan(0,scan);case 0x1d:return bindings.scan(1,scan);
    case 0x13:return bindings.scan(5,scan);case 0x2e:return bindings.scan(3,scan);
    default:return scan;
    }
}
void publishKeys(){
    std::array<bool,256> desired{};
    for(auto* source:{&touchKeys,&padKeys})for(auto entry:*source)if(entry.second<256)desired[entry.second]=true;
    for(unsigned scan=0;scan<256;++scan)if(desired[scan]!=sentKeys[scan]){
        setGuestKey(scan,desired[scan]);sentKeys[scan]=desired[scan];
    }
}
void inputKey(std::map<unsigned,unsigned>& source,unsigned scan,bool down){
    if(!scan)return;
    if(down)source[scan]=mappedScan(scan,fo2InRace());else source.erase(scan);
    publishKeys();
}
void releaseTouch() { touchKeys.clear();padKeys.clear();publishKeys(); }
void audioActive(bool active) {
    NSError* error=nil;
    AVAudioSession* audio=AVAudioSession.sharedInstance;
    if(active)[audio setCategory:AVAudioSessionCategoryPlayback mode:AVAudioSessionModeDefault options:0 error:&error];
    [audio setActive:active withOptions:active?0:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation error:&error];
    if(error)std::fprintf(stderr,"[FO2 IOS AUDIO] %s\n",error.localizedDescription.UTF8String);
}
void suspendHost(bool pause) {
    if(inactive.exchange(pause)==pause)return;
    if(pause) {
        setGuestPaused(true);
        fo2MetalSetAppActive(false);
        releaseTouch();
        for(unsigned scan=0;scan<256;++scan)setGuestKey(scan,false);
        // Never wait for a user-level save to finish during UIKit suspension.
        flushGuestFiles();
    } else {
        fo2MetalSetAppActive(true);
        setGuestPaused(false);
    }
    audioActive(!pause);
    std::printf("[FO2 IOS] app %s\n",pause?"inactive":"active");
}
void pump() { CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.01,true); }
}

@interface FO2Actions : NSObject
@end
@implementation FO2Actions
- (void)choose:(UIButton*)sender { selection.store(int(sender.tag)); }
- (void)press:(UIButton*)sender { if(!inactive){unsigned scan=unsigned(sender.tag);inputKey(touchKeys,scan,true);std::printf("[FO2 IOS TOUCH] down logical=%02x mapped=%02x race=%d\n",scan,mappedScan(scan,fo2InRace()),int(fo2InRace()));} }
- (void)release:(UIButton*)sender { inputKey(touchKeys,unsigned(sender.tag),false); }
@end
static FO2Actions* actions;

@interface FO2SceneDelegate : UIResponder <UIWindowSceneDelegate>
@end
@implementation FO2SceneDelegate
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options {
    windowScene=(UIWindowScene*)scene;
}
- (void)sceneWillResignActive:(UIScene*)scene { if(lifecycleReady)suspendHost(true); }
- (void)sceneDidBecomeActive:(UIScene*)scene { if(lifecycleReady)suspendHost(false); }
@end

namespace {
UIButton* button(NSString* title, NSInteger tag, CGRect frame, bool touch) {
    UIButton* b=[UIButton buttonWithType:UIButtonTypeSystem];
    b.frame=frame;b.tag=tag;b.layer.cornerRadius=12;
    b.backgroundColor=[UIColor colorWithWhite:0.12 alpha:0.65];
    [b setTitle:title forState:UIControlStateNormal];
    [b setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    b.titleLabel.font=[UIFont systemFontOfSize:18 weight:UIFontWeightSemibold];
    b.titleLabel.adjustsFontSizeToFitWidth=YES;b.titleLabel.minimumScaleFactor=0.65;
    if(touch){
        b.multipleTouchEnabled=YES;
        [b addTarget:actions action:@selector(press:) forControlEvents:UIControlEventTouchDown|UIControlEventTouchDragEnter];
        [b addTarget:actions action:@selector(release:) forControlEvents:UIControlEventTouchUpInside|UIControlEventTouchUpOutside|UIControlEventTouchCancel|UIControlEventTouchDragExit];
    }else [b addTarget:actions action:@selector(choose:) forControlEvents:UIControlEventTouchUpInside];
    return b;
}
void showLauncher() {
    while(!windowScene)pump();
    launcher=[[UIWindow alloc] initWithWindowScene:windowScene];
    UIViewController* controller=[UIViewController new];launcher.rootViewController=controller;
    controller.view.backgroundColor=[UIColor colorWithWhite:0.06 alpha:1];
    statusLabel=[[UILabel alloc] initWithFrame:CGRectInset(controller.view.bounds,36,12)];
    statusLabel.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
    statusLabel.textColor=UIColor.whiteColor;statusLabel.numberOfLines=0;
    statusLabel.text=@"FlatOut 2 · iOS / Metal\nSSR / RT / hidden cars: OFF\nImport files into Documents/gamedata, then run checks in order.";
    statusLabel.textAlignment=NSTextAlignmentCenter;[controller.view addSubview:statusLabel];
    const CGFloat width=controller.view.bounds.size.width;
    NSArray<NSString*>* titles=@[@"1 Runtime",@"2 Metal resources",@"3 Metal GPU",@"4 Play"];
    for(int i=0;i<4;++i){
        UIButton* b=button(titles[i],i+1,CGRectMake(28+i*(width-56)/4,controller.view.bounds.size.height-76,(width-72)/4,48),false);
        b.autoresizingMask=UIViewAutoresizingFlexibleTopMargin|UIViewAutoresizingFlexibleRightMargin;
        [controller.view addSubview:b];
    }
    [launcher makeKeyAndVisible];
}
struct CheckJob {std::vector<std::string> args;std::atomic<bool> done{false};int result=1;};
void* checkWorker(void* context) {
    @autoreleasepool {
        nfsInstallCrashHandler();
        auto& job=*static_cast<CheckJob*>(context);
        std::vector<char*> pointers;for(auto& arg:job.args)pointers.push_back(arg.data());pointers.push_back(nullptr);
        try{job.result=fo2HostMain(int(job.args.size()),pointers.data());}
        catch(const std::exception& error){std::fprintf(stderr,"[FO2 IOS CHECK] %s\n",error.what());}
        job.done=true;return nullptr;
    }
}
}

void fo2IOSAttachControls(SDL_Window* window) {
    SDL_SysWMinfo info{};SDL_VERSION(&info.version);
    if(!SDL_GetWindowWMInfo(window,&info))return;
    UIWindow* nativeWindow=info.info.uikit.window;
    nativeWindow.windowScene=windowScene;
    nativeWindow.frame=windowScene.coordinateSpace.bounds;
    [nativeWindow makeKeyAndVisible];
    [nativeWindow.rootViewController.view layoutIfNeeded];
    UIView* view=nativeWindow.rootViewController.view;
    controlsView=view;
    touchButtons=[NSMutableArray new];
    controlsMode=ControlsMode::Uninitialized;
    fo2IOSTick();
}
void fo2IOSPadKey(unsigned scan,bool down){inputKey(padKeys,scan,down);}
void fo2IOSTick() {
    const bool driving=fo2InRace();
    const bool stunt = driving && fo2StuntEvent();
    const bool flight = stunt && fo2StuntFlightControlsVisible();
    auto mode = ControlsMode::Menu;
    if (flight) mode = ControlsMode::StuntFlight;
    else if (stunt) mode = ControlsMode::StuntDriving;
    else if (driving) mode = ControlsMode::Race;
    const CGSize size=controlsView.bounds.size;
    const UIEdgeInsets safe=controlsView.safeAreaInsets;
    if(controlsView&&(mode!=controlsMode||!CGSizeEqualToSize(size,controlsSize)||!UIEdgeInsetsEqualToEdgeInsets(safe,controlsInsets))){
        // Release old touches before hiding their views: UIKit may no longer
        // deliver their touch-up. Never carry throttle into menu confirmation.
        touchKeys.clear();
        loadBindings();
        for(auto& entry:padKeys)entry.second=mappedScan(entry.first,driving);
        publishKeys();
        for(UIButton* old in touchButtons)[old removeFromSuperview];
        [touchButtons removeAllObjects];
        stuntSkipButton = nil;
        controlsMode=mode;controlsSize=size;controlsInsets=safe;
        const CGFloat left=MAX(20,safe.left+10),right=size.width-MAX(20,safe.right+10);
        const CGFloat bottom=size.height-MAX(18,safe.bottom+8),top=MAX(12,safe.top+8);
        const CGFloat bw=70,bh=56,gap=8;
        auto add=[&](NSString* title,unsigned scan,CGFloat x,CGFloat y){
            UIButton* control=button(title,scan,CGRectMake(x,y,bw,bh),true);
            [controlsView addSubview:control];[touchButtons addObject:control];
            return control;
        };
        add(@"◀",0xcb,left,bottom-bh);
        add(@"▶",0xcd,left+2*(bw+gap),bottom-bh);
        if(!driving || flight){
            add(@"▲",0xc8,left+bw+gap,bottom-2*bh-gap);
            add(@"▼",0xd0,left+bw+gap,bottom-bh);
        }
        if(!driving){
            add(@"ОК",0x1c,right-bw,bottom-bh);
            add(@"Назад",0x01,right-2*bw-gap,bottom-bh);
        }else{
            if (flight) {
                // The guest uses the same bound action for launch and the
                // airborne nudge (or the bounce in Stone Skipping).
                add(@"Толчок", 0x1d, right-bw, bottom-bh);
            } else {
                add(@"Газ", 0xc8, right-bw, bottom-2*bh-gap);
                add(@"Тормоз", 0xd0, right-bw, bottom-bh);
                add(stunt ? @"Вылет" : @"Нитро", 0x1d, right-2*bw-gap, bottom-bh);
            }
            add(@"Вернуть",0x13,left,top);
            add(@"Пауза",0x01,right-bw,top);
            if (stunt) {
                stuntSkipButton = add(@"Пропуск", 0x1c, right-2*bw-gap, top);
                stuntSkipButton.hidden = YES;
            }
        }
        std::printf("[FO2 IOS CONTROLS] layout=%s size=%.0fx%.0f\n",!driving?"menu/pause":!stunt?"race":flight?"stunt-flight":"stunt-driving",size.width,size.height);
    }
    const bool showSkip = stunt && fo2StuntSkipPromptVisible();
    if (stuntSkipButton && stuntSkipButton.hidden == showSkip) {
        stuntSkipButton.hidden = !showSkip;
        if (!showSkip) inputKey(touchKeys, 0x1c, false);
        std::printf("[FO2 IOS CONTROLS] stunt skip prompt=%d\n", int(showSkip));
    }
    // SDL pumps UIKit on this thread. Guest scheduler cooperatively pauses its workers.
    if(inactive.load())SDL_Delay(20);
}

extern "C" int SDL_main(int argc,char** argv) { @autoreleasepool { try {
    UIApplication.sharedApplication.idleTimerDisabled=YES;
    actions=[FO2Actions new];
    NSString* documents=NSSearchPathForDirectoriesInDomains(NSDocumentDirectory,NSUserDomainMask,YES).firstObject;
    gamePath=std::string(documents.fileSystemRepresentation)+"/gamedata";
    resultPath=std::string(documents.fileSystemRepresentation)+"/ios-last-result.json";
    NSString* stamp=[NSString stringWithFormat:@"%lld-%d",(long long)NSDate.date.timeIntervalSince1970,getpid()];
    sessionPath=std::string(documents.fileSystemRepresentation)+"/logs/"+stamp.UTF8String;
    std::filesystem::create_directories(sessionPath);
    if(chdir(sessionPath.c_str()))throw std::runtime_error("Cannot enter sandbox log directory");
    std::filesystem::create_directories(gamePath+"/Savegame");
    for(const auto& entry:std::filesystem::directory_iterator(gamePath)) {
        if(!entry.is_regular_file())continue;
        const std::string name=entry.path().filename().string();
        if(name=="FlatOut2.exe"||name=="d3dx9_30.dll"||name=="filesystem"||entry.path().extension()==".bfs") {
            chmod(entry.path().c_str(),0444);
            NSURL* url=[NSURL fileURLWithPath:[NSString stringWithUTF8String:entry.path().c_str()]];
            [url setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
        }
    }
    std::freopen((sessionPath+"/session.log").c_str(),"a",stdout);dup2(fileno(stdout),fileno(stderr));
    setvbuf(stdout,nullptr,_IOLBF,0);setvbuf(stderr,nullptr,_IOLBF,0);
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    std::printf("[FO2 IOS] device=%s OS=%s GPU=%s RT-supported=%d guest-base=0x%llx size=4GiB\n",
        UIDevice.currentDevice.model.UTF8String,UIDevice.currentDevice.systemVersion.UTF8String,
        gpu?gpu.name.UTF8String:"none",gpu?int(gpu.supportsRaytracing):0,(unsigned long long)NFS_FIXED_GUEST_BASE);
    std::printf("[FO2 IOS] available process memory=%llu bytes\n",(unsigned long long)os_proc_available_memory());
    // Explicit initial baseline; desktop launch environment cannot enable experiments.
    for(auto name:{"FO2_RT_WATER","FO2_RT_CAR_SCENE","FO2_SSR_MATERIALS","FO2_RT_UPDATES","FO2_RT_LIVE_DIAGNOSTIC","FO2_RT_GEOMETRY_CAPTURE"})setenv(name,"0",1);
    fo2_rt_scene_enabled=0;
    setenv("FO2_DEBUG_VIEW","off",1);setenv("FO2_SKIP_LOGO","1",1);setenv("FO2_SKIP_INTRO","1",1);
    setenv("FO2_RENDER","960x540",1);setenv("NFSU2_SCREEN","960x540",1);
    setenv("FO2_DIRECTINPUT_PAD","0",1);setenv("FO2_METAL_SESSION_DIR",sessionPath.c_str(),1);
    setenv("FO2_SCENARIO_STATUS",(sessionPath+"/scenario.json").c_str(),1);
    lifecycleReady=true;
    NSNotificationCenter* center=NSNotificationCenter.defaultCenter;
    [center addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){suspendHost(true);}];
    [center addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){suspendHost(false);}];
    [center addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification* n){
        const auto type=[n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue];
        suspendHost(type==AVAudioSessionInterruptionTypeBegan||UIApplication.sharedApplication.applicationState!=UIApplicationStateActive);
    }];
    showLauncher();
    std::string mode;
    for(int i=1;i<argc;++i){
        const std::string arg=argv[i];
        if(arg.rfind("--ios-mode=",0)==0)mode=arg.substr(11);
        if(arg.rfind("--ios-run-id=",0)==0)runID=arg.substr(13);
    }
    if(mode.empty()){while(!selection.load())pump();const char* modes[]={"","runtime","resources","metal","play"};mode=modes[selection.load()];}
    writeResult(mode,"running",-1);
    CheckJob job;
    if(mode=="runtime")job.args={"FlatOut2",gamePath,"--check-runtime"};
    else if(mode=="resources")job.args={"FlatOut2","--metal-check-memory"};
    else if(mode=="metal")job.args={"FlatOut2","--metal-check"};
    else if(mode=="play"||mode=="race"){
        if(!std::filesystem::exists(gamePath+"/FlatOut2.exe")){statusLabel.text=@"Missing game files. Import your game into Documents/gamedata and relaunch.";writeResult(mode,"failed",2);return 2;}
        if(mode=="race"){
            // Keep automation and its seed completely separate from player saves.
            namespace fs=std::filesystem;
            fs::path seed=fs::path(documents.fileSystemRepresentation)/"scenario-seed";
            if(!fs::is_directory(seed)){statusLabel.text=@"Import a local test profile into Documents/scenario-seed first.";writeResult(mode,"failed",2);return 2;}
            fs::path isolated=fs::path(documents.fileSystemRepresentation)/"scenarios"/stamp.UTF8String/"gamedata";
            fs::create_directories(isolated);
            for(const auto& entry:fs::directory_iterator(gamePath))if(entry.is_regular_file())fs::create_hard_link(entry.path(),isolated/entry.path().filename());
            fs::copy(seed,isolated/"Savegame",fs::copy_options::recursive);
            gamePath=isolated.string();
            setenv("FO2_TEST_SCENARIO","auto-race",1);
        }
        loadBindings();audioActive(true);launcher.hidden=YES;
        std::vector<std::string> args={"FlatOut2",gamePath,"--cap30"};std::vector<char*> pointers;
        for(auto& arg:args)pointers.push_back(arg.data());pointers.push_back(nullptr);
        const int result=fo2HostMain(int(args.size()),pointers.data());writeResult(mode,"finished",result);return result;
    }else{statusLabel.text=@"Unknown --ios-mode. Use runtime, resources, metal, play or race.";return 2;}
    statusLabel.text=[NSString stringWithFormat:@"Running %s…\nLogs: Documents/logs/%@",mode.c_str(),stamp];
    for(UIView* view in launcher.rootViewController.view.subviews)if([view isKindOfClass:UIButton.class])view.hidden=YES;
    pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setstacksize(&attr,64u<<20);
    pthread_t thread;int error=pthread_create(&thread,&attr,checkWorker,&job);pthread_attr_destroy(&attr);
    if(!error){while(!job.done.load())pump();pthread_join(thread,nullptr);}
    int result=error?error:job.result;
    writeResult(mode,"finished",result);
    std::printf("[FO2 IOS RESULT] mode=%s result=%d (77=unavailable)\n",mode.c_str(),result);
    statusLabel.text=[NSString stringWithFormat:@"%s: %@ (%d)\nLogs: Documents/logs/%@\nRelaunch for the next check.",mode.c_str(),result==0?@"PASS":result==77?@"UNAVAILABLE":@"FAIL",result,stamp];
    return result;
}catch(const std::exception& error){
    std::fprintf(stderr,"[FO2 IOS] startup failed: %s\n",error.what());
    if(!resultPath.empty())writeResult("host","failed",1);
    if(statusLabel)statusLabel.text=[NSString stringWithFormat:@"Startup failed: %s",error.what()];
    return 1;
} } }
