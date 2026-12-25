#ifdef FO2_RUST_PHYSICS
extern "C" int fo2RustMode;
#endif
#import <UIKit/UIKit.h>
#ifdef FO2_GLES2
extern "C" int fo2WheelLiftFace, fo2WheelMode, fo2ClipMode, fo2DecodeMode, fo2TreeMode, fo2ReaderMode, fo2QuadMode, fo2Effect6Mode;
#endif
#import <AVFoundation/AVFoundation.h>
#import <GameController/GameController.h>
#if !defined(FO2_GLES2) && !defined(__arm__)
#import <Metal/Metal.h>
#define FO2_IOS_METAL_DEVICE 1
#endif
#import <TargetConditionals.h>
#if defined(FO2_IOS_METAL_DEVICE) && !TARGET_OS_SIMULATOR && __has_include(<MetalFX/MetalFX.h>) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ >= 160000
#define FO2_HAS_METALFX 1
#import <MetalFX/MetalFX.h>
#endif
#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>
#include "ios_host.h"
#include "ios_bindings.h"
#include "ios_touch_layout.h"
#include "../render/backend_controls.h"
#include <unistd.h>
#if defined(FO2_COMPACT_GUEST_MEMORY) || defined(FO2_GLES2)
#include <mach/mach.h>
#endif
#include "../guest/guest_runtime.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <string_view>
#include <cstdio>
#include "../platform/files.h"
#include <fstream>
#include <sys/stat.h>
#if __has_include(<os/proc.h>)
#include <os/proc.h>
#endif
#include <pthread.h>
#include <map>
#include <string>
#include <vector>

// Set once before the guest starts, exclusively for an isolated race.
static bool raceAutopilot = false;
#ifdef FO2_GLES2
static bool noOverlays = false;
bool fo2IOSNoOverlays() { return noOverlays; }
#endif
extern "C" int fo2IosAutopilot(void) { return raceAutopilot; }
int fo2HostMain(int argc, char** argv);
extern "C" void nfsInstallCrashHandler();
namespace {
UIWindow* launcher;
#if __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ >= 130000
#define FO2_WINDOW_SCENE 1
UIWindowScene* windowScene;
#endif
UILayoutGuide* layoutGuide(UIView* view) {
    if (@available(iOS 11.0,*)) return view.safeAreaLayoutGuide;
    return view.layoutMarginsGuide;
}
bool lifecycleReady=false;
UILabel* statusLabel;
UIStackView* launcherOptions;
UISegmentedControl* renderControl;
UISegmentedControl* fpsControl;
UISwitch* ssrControl;
UISegmentedControl* aaControl;
#ifdef FO2_COMPACT_GUEST_MEMORY
constexpr std::array<std::string_view,3> aaModes{"SMAA","TAA","Lite"};
void applyLegacyProfile(const std::string& profile) {
    const bool full=profile.empty() || profile=="full";
    const bool aa=profile=="smaa";
    const bool hdr=aa || profile=="hdr";
    const bool direct=profile=="base" || profile=="lit";
    if (!full && !hdr && !direct && profile!="legacy-base" && profile!="legacy-lit")
        throw std::runtime_error("Invalid test profile");
    if (!full) {
        for (auto key:{"FO2_SCENE_AO","FO2_SCENE_BOUNCE","FO2_SCENE_BLOOM",
                      "FO2_SCENE_AUTO_EXPOSURE","FO2_SCENE_ATMOSPHERE","FO2_SCENE_SKY",
                      "FO2_SCENE_HAZE","FO2_SCENE_ENVIRONMENT","FO2_SCENE_PUDDLES",
                      "FO2_SCENE_CUBE","FO2_SCENE_FAR_TREES","FO2_SCENE_MOTION"})
            setenv(key,"0",1);
        setenv("FO2_SCENE_DIRECT_LDR",direct ? "1" : "0",1);
        setenv("FO2_TEST_DIFFUSE_ONLY",profile=="base" || profile=="legacy-base" ? "1" : "0",1);
        setenv("FO2_SCENE_HDR",hdr ? "1" : "0",1);
        setenv("FO2_SCENE_SMAA",aa ? "1" : "0",1);
    }
}
#else
constexpr std::array<std::string_view,3> aaModes{"SMAA","TAA","MetalFX"};
#endif
NSString* const aaPreference = @"FO2SceneAA";
constexpr std::array<std::string_view, 3> renderSizes{"960x540", "1280x720", "1920x1080"};
constexpr std::array<std::string_view, 2> fpsLimits{"30", "60"};
NSString* const renderPreference = @"FO2RenderSize";
NSString* const fpsPreference = @"FO2FrameLimit";
NSString* const ssrPreference = @"FO2SSR";

void configureGameLanguage() {
    NSString* locale = NSBundle.mainBundle.preferredLocalizations.firstObject ?: @"en";
    // FlatOut 2 masks the LANGID to its primary language and uses version.ini
    // from the game archives. The Zoom PC table assigns its own Chinese IDs.
    NSDictionary<NSString*, NSNumber*>* identifiers = @{
        @"en": @0x0409, @"fr": @0x040c, @"de": @0x0407, @"it": @0x0410,
        @"es": @0x0c0a, @"cs": @0x0405, @"hu": @0x040e, @"pl": @0x0415,
        @"ru": @0x0419, @"zh-Hans": @0x041e, @"zh-Hant": @0x041f
    };
    const auto languageID = [(identifiers[locale] ?: identifiers[@"en"]) unsignedShortValue];
    setGuestUserLanguageID(languageID);
    std::printf("[FO2 IOS] Preferred game language %s (LANGID=%04x)\n", locale.UTF8String, unsigned(languageID));
}

template <size_t Size>
size_t optionIndex(const std::array<std::string_view, Size>& options, std::string_view value) {
    return std::find(options.begin(), options.end(), value) - options.begin();
}

template <size_t Size>
NSInteger savedOption(const std::array<std::string_view, Size>& options, NSString* key) {
    NSString* saved = [NSUserDefaults.standardUserDefaults stringForKey:key];
    const auto index = optionIndex(options, saved.UTF8String ?: "");
    return index < Size ? index : 0;
}
bool playSelected = false;
std::atomic<bool> inactive{false};
bool audioInterrupted = false;
std::map<unsigned,unsigned> touchKeys,padKeys;
std::array<bool,256> keyboardKeys{};
std::array<bool,256> sentKeys{};
fo2ios::KeyboardBindings bindings;
UIView* controlsView;
NSMutableArray<UIButton*>* touchButtons;
UIButton* stuntSkipButton;
UIButton* lobbyChatButton;
UIView* lobbyChatComposer;
UITextField* lobbyChatField;
using ControlsMode = fo2ios::TouchMode;
ControlsMode controlsMode = ControlsMode::Menu;
bool controlsDirty = true;
bool autoHideTouch = false;
bool touchHidden = false;
bool keyboardConnected = false;
UIView* layoutEditor;
CGSize controlsSize{};
UIEdgeInsets controlsInsets{};
std::string gamePath, sessionPath;
fo2fs::path savePath;
std::string resultPath,runID;
namespace fs = fo2fs;
NSString* const missingGameFiles = @"The app is missing its bundled game files. Install a full build.";

std::vector<std::string> gameFileNames(const fs::path& directory) {
    std::ifstream manifest(directory / "filesystem");
    std::vector<std::string> names{"FlatOut2.exe", "fo2-materials.bin", "filesystem"};
    std::string line;
    bool first = true;
    while (std::getline(manifest, line)) {
        if (first && line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
        first = false;
        const auto start = line.find_first_not_of(" \t\r");
        if (start == std::string::npos) continue;
        std::string name = line.substr(start, line.find_last_not_of(" \t\r") - start + 1);
        if (name.find_first_of("/\\:") != std::string::npos || name.find('\0') != std::string::npos)
            return {};
        std::string extension = fs::path(name).extension().string();
        for (char& c : extension) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (extension != ".bfs") return {};
        if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    }
    if (manifest.bad() || names.size() == 3) return {};
    return names;
}

bool hasGameFiles(const fs::path& directory, const std::vector<std::string>& names) {
    if (names.empty()) return false;
    return std::all_of(names.begin(), names.end(), [&](const std::string& name) {
        std::error_code error;
        return fs::is_regular_file(fs::symlink_status(directory / name, error)) &&
               fs::file_size(directory / name, error) > 0 && !error;
    });
}

fs::path prepareSaveDirectory(const fs::path& documents) {
    const fs::path saves = documents / "Savegame";
    const fs::path legacy = documents / "gamedata" / "Savegame";
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    NSString* const migrationKey = @"FO2DocumentsSavegameMigrated";
    if (fs::is_symlink(fs::symlink_status(saves))) throw std::runtime_error("Savegame must be a folder");
    if (![defaults boolForKey:migrationKey] && fs::is_directory(fs::symlink_status(legacy))) {
        if (!fs::exists(saves)) fs::rename(legacy, saves);
        else {
            // Preserve a profile the player already imported, and leave conflicting older files in place.
            fs::copy(legacy, saves, fs::copy_options::recursive | fs::copy_options::skip_existing |
                                   fs::copy_options::skip_symlinks);
        }
    }
    fs::create_directories(saves);
    [defaults setBool:YES forKey:migrationKey];
    return saves;
}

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
    std::ifstream file(savePath / "am00000000000000000000000000000000.dat", std::ios::binary);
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
    auto desired = keyboardKeys;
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
void releaseControls() {
    touchKeys.clear();
    padKeys.clear();
    keyboardKeys.fill(false);
    publishKeys();
}
void closeLobbyChat() {
    [lobbyChatField resignFirstResponder];
    [lobbyChatComposer removeFromSuperview];
    lobbyChatField = nil;
    lobbyChatComposer = nil;
}
void updateAudioSuspension() {
    fo2SuspendGuestAudio(inactive || audioInterrupted);
}
void suspendHost(bool pause) {
    if(inactive.exchange(pause)==pause)return;
    // iOS may omit an interruption-ended notification while we're backgrounded.
    // Returning to the app requests output again; SDL retries if the OS is still busy.
    if (!pause) audioInterrupted = false;
    updateAudioSuspension();
    if(pause) {
        closeLobbyChat();
        setGuestPaused(true);
        fo2render::backendControls().setAppActive(false);
        releaseControls();
        for(unsigned scan=0;scan<256;++scan)setGuestKey(scan,false);
        // Never wait for a user-level save to finish during UIKit suspension.
        flushGuestFiles();
    } else {
        fo2render::backendControls().setAppActive(true);
        setGuestPaused(false);
    }
    std::printf("[FO2 IOS] app %s\n",pause?"inactive":"active");
}
void pump() { CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.01,true); }
}

@interface FO2Actions : NSObject <UITextFieldDelegate>
@end
@implementation FO2Actions
#ifdef FO2_COMPACT_GUEST_MEMORY
- (void)qualityChanged {
    static BOOL previousSSR;
    BOOL lite = aaControl.selectedSegmentIndex == 2;
    if (lite && ssrControl.enabled) { previousSSR=ssrControl.on; ssrControl.on=NO; }
    if (!lite && !ssrControl.enabled) ssrControl.on=previousSSR;
    ssrControl.enabled = !lite;
}
#endif
- (void)play { playSelected = true; }
- (void)openLobbyChat {
    if (inactive || !fo2LobbyChatAvailable() || !controlsView.window || lobbyChatComposer) return;
    releaseControls();
    lobbyChatComposer = [[UIView alloc] initWithFrame:controlsView.bounds];
    lobbyChatComposer.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    lobbyChatComposer.backgroundColor = [UIColor colorWithWhite:0 alpha:0.38];
    if (@available(iOS 13.0,*)) lobbyChatComposer.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    lobbyChatComposer.accessibilityViewIsModal = YES;
    lobbyChatField = [UITextField new];
    lobbyChatField.borderStyle = UITextBorderStyleRoundedRect;
    lobbyChatField.accessibilityIdentifier = @"lobby-chat-message";
    lobbyChatField.accessibilityLabel = NSLocalizedString(@"Chat", nil);
    lobbyChatField.returnKeyType = UIReturnKeySend;
    lobbyChatField.delegate = self;
    UIButton* cancel = [UIButton buttonWithType:UIButtonTypeSystem];
    [cancel setTitle:NSLocalizedString(@"Cancel", nil) forState:UIControlStateNormal];
    [cancel setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [cancel addTarget:self action:@selector(cancelLobbyChat) forControlEvents:UIControlEventTouchUpInside];
    UIButton* send = [UIButton buttonWithType:UIButtonTypeSystem];
    [send setTitle:NSLocalizedString(@"Send", nil) forState:UIControlStateNormal];
    [send setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [send addTarget:self action:@selector(sendLobbyChat) forControlEvents:UIControlEventTouchUpInside];
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[cancel, lobbyChatField, send]];
    row.spacing = 12;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    [lobbyChatComposer addSubview:row];
    [controlsView addSubview:lobbyChatComposer];
    UILayoutGuide* safe = layoutGuide(lobbyChatComposer);
    NSLayoutConstraint* preferredWidth = [row.widthAnchor constraintEqualToConstant:500];
    preferredWidth.priority = UILayoutPriorityDefaultHigh;
    [NSLayoutConstraint activateConstraints:@[
        [row.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [row.topAnchor constraintEqualToAnchor:safe.topAnchor constant:12],
        [row.leadingAnchor constraintGreaterThanOrEqualToAnchor:safe.leadingAnchor constant:12],
        [row.trailingAnchor constraintLessThanOrEqualToAnchor:safe.trailingAnchor constant:-12],
        [row.heightAnchor constraintEqualToConstant:44],
        preferredWidth,
    ]];
    [lobbyChatField becomeFirstResponder];
}
- (void)cancelLobbyChat { closeLobbyChat(); }
- (void)sendLobbyChat {
    NSString* line = [lobbyChatField.text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    std::vector<uint32_t> characters;
    // The guest editor accepts 79 UTF-16 units and no line breaks.
    for (NSUInteger i = 0; i < line.length && characters.size() < 79; ++i) {
        const unichar c = [line characterAtIndex:i];
        if (CFStringIsSurrogateHighCharacter(c)) {
            if (i + 1 == line.length || characters.size() > 77) break;
            const unichar low = [line characterAtIndex:i + 1];
            if (!CFStringIsSurrogateLowCharacter(low)) continue;
            characters.push_back(c);
            characters.push_back(low);
            ++i;
        } else if (c >= 32 && c != 127 && !CFStringIsSurrogateLowCharacter(c)) {
            characters.push_back(c);
        }
    }
    closeLobbyChat();
    if (!characters.empty()) fo2SubmitLobbyChat(std::move(characters));
}
- (BOOL)textFieldShouldReturn:(UITextField*)field { [self sendLobbyChat]; return NO; }
- (void)press:(UIButton*)sender { if(!inactive && !touchHidden && !layoutEditor && !lobbyChatComposer){unsigned scan=unsigned(sender.tag);inputKey(touchKeys,scan,true);std::printf("[FO2 IOS TOUCH] down logical=%02x mapped=%02x race=%d\n",scan,mappedScan(scan,fo2InRace()),int(fo2InRace()));} }
- (void)release:(UIButton*)sender { inputKey(touchKeys,unsigned(sender.tag),false); }
@end
static FO2Actions* actions;

#ifdef FO2_WINDOW_SCENE
@interface FO2SceneDelegate : UIResponder <UIWindowSceneDelegate>
@end
@implementation FO2SceneDelegate
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options {
    windowScene=(UIWindowScene*)scene;
}
- (void)sceneWillResignActive:(UIScene*)scene { if(lifecycleReady)suspendHost(true); }
- (void)sceneDidBecomeActive:(UIScene*)scene { if(lifecycleReady)suspendHost(false); }
@end
#endif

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
    }else [b addTarget:actions action:@selector(play) forControlEvents:UIControlEventTouchUpInside];
    return b;
}
UIStackView* launcherSetting(NSString* name, UISegmentedControl* picker) {
    UILabel* label = [UILabel new];
    label.text = name;
    label.textColor = UIColor.whiteColor;
    label.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[label, picker]];
    row.axis = UILayoutConstraintAxisVertical;
    row.spacing = 6;
    return row;
}

void showLauncher() {
#ifdef FO2_WINDOW_SCENE
    while(!windowScene)pump();
    launcher = [[UIWindow alloc] initWithWindowScene:windowScene];
#else
    launcher = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
#endif
    UIViewController* controller = [UIViewController new];
    launcher.rootViewController = controller;
    if (@available(iOS 13.0,*)) launcher.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    UIView* view = controller.view;
    view.backgroundColor = [UIColor colorWithWhite:0.06 alpha:1];

    statusLabel = [UILabel new];
    statusLabel.textColor = UIColor.whiteColor;
    statusLabel.numberOfLines = 0;
    statusLabel.text = @"FlatOut 2";
    statusLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleTitle2];
    statusLabel.textAlignment = NSTextAlignmentCenter;

    renderControl = [[UISegmentedControl alloc] initWithItems:@[@"960×540", @"1280×720", @"1920×1080"]];
    renderControl.selectedSegmentIndex = savedOption(renderSizes, renderPreference);
    renderControl.accessibilityIdentifier = @"launcher-resolution";
    fpsControl = [[UISegmentedControl alloc] initWithItems:@[@"30", @"60"]];
    fpsControl.selectedSegmentIndex = savedOption(fpsLimits, fpsPreference);
    fpsControl.accessibilityIdentifier = @"launcher-fps";

#ifndef FO2_GLES2
    ssrControl = [UISwitch new];
    ssrControl.on = [NSUserDefaults.standardUserDefaults boolForKey:ssrPreference];
    ssrControl.accessibilityLabel = NSLocalizedString(@"Reflections (SSR)", nil);
    ssrControl.accessibilityIdentifier = @"launcher-ssr";
    UILabel* ssrLabel = [UILabel new];
    ssrLabel.text = ssrControl.accessibilityLabel;
    if (@available(iOS 13.0,*)) ssrLabel.textColor = UIColor.labelColor;
    else ssrLabel.textColor = UIColor.whiteColor;
    ssrLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    ssrLabel.isAccessibilityElement = NO;
    UIView* spacer = [UIView new];
    UIStackView* reflections = [[UIStackView alloc] initWithArrangedSubviews:@[ssrLabel, spacer, ssrControl]];
    reflections.alignment = UIStackViewAlignmentCenter;
    reflections.spacing = 8;
#endif

    UIButton* play = button(NSLocalizedString(@"Play", nil), 0, CGRectZero, false);
    play.accessibilityIdentifier = @"launcher-play";
    [play.heightAnchor constraintEqualToConstant:46].active = YES;

    UIStackView* rate = launcherSetting(NSLocalizedString(@"FPS limit", nil), fpsControl);
#ifdef FO2_GLES2
    launcherOptions = [[UIStackView alloc] initWithArrangedSubviews:@[
        launcherSetting(NSLocalizedString(@"Resolution", nil), renderControl), rate, play]];
#else
    NSMutableArray* modes=[NSMutableArray array];
    for (auto name:aaModes) [modes addObject:[NSString stringWithUTF8String:name.data()]];
    aaControl = [[UISegmentedControl alloc] initWithItems:modes];
    aaControl.accessibilityIdentifier = @"launcher-aa";
#if !defined(FO2_HAS_METALFX)
    constexpr bool supported = false;
#else
    bool supported = [MTLFXTemporalScalerDescriptor supportsDevice:MTLCreateSystemDefaultDevice()];
#endif
#ifdef FO2_COMPACT_GUEST_MEMORY
    (void)supported;
    aaControl.selectedSegmentIndex = savedOption(aaModes,aaPreference);
    [aaControl addTarget:actions action:@selector(qualityChanged) forControlEvents:UIControlEventValueChanged];
    [actions qualityChanged];
#else
    [aaControl setEnabled:supported forSegmentAtIndex:2];
    NSInteger saved = savedOption(aaModes, aaPreference);
    aaControl.selectedSegmentIndex = saved==2 && !supported ? 0 : saved;
#endif
    UIStackView* quality = launcherSetting(NSLocalizedString(@"Anti-aliasing", nil), aaControl);
    rate = [[UIStackView alloc] initWithArrangedSubviews:@[rate, quality]];
    rate.spacing = 12;
    rate.distribution = UIStackViewDistributionFillProportionally;
    launcherOptions = [[UIStackView alloc] initWithArrangedSubviews:@[
        launcherSetting(NSLocalizedString(@"Resolution", nil), renderControl), rate, reflections, play]];
#endif
    launcherOptions.axis = UILayoutConstraintAxisVertical;
    launcherOptions.spacing = 12;
    UIStackView* layout = [[UIStackView alloc] initWithArrangedSubviews:@[statusLabel, launcherOptions]];
    layout.axis = UILayoutConstraintAxisVertical;
    layout.spacing = 14;
    layout.translatesAutoresizingMaskIntoConstraints = NO;
    [view addSubview:layout];
    UILayoutGuide* safe = layoutGuide(view);
    NSLayoutConstraint* preferredWidth = [layout.widthAnchor constraintEqualToConstant:490];
    preferredWidth.priority = UILayoutPriorityDefaultHigh;
    [NSLayoutConstraint activateConstraints:@[
        [layout.leadingAnchor constraintGreaterThanOrEqualToAnchor:safe.leadingAnchor constant:16],
        [layout.trailingAnchor constraintLessThanOrEqualToAnchor:safe.trailingAnchor constant:-16],
        [layout.centerXAnchor constraintEqualToAnchor:safe.centerXAnchor],
        [layout.centerYAnchor constraintEqualToAnchor:safe.centerYAnchor],
        preferredWidth
    ]];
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

void fo2IOSAttachControls(SDL_Window* window, bool gamepadConnected) {
    SDL_SysWMinfo info{};SDL_VERSION(&info.version);
    if(!SDL_GetWindowWMInfo(window,&info))return;
    UIWindow* nativeWindow=info.info.uikit.window;
#ifdef FO2_WINDOW_SCENE
    nativeWindow.windowScene=windowScene;
    nativeWindow.frame=windowScene.coordinateSpace.bounds;
#endif
    [nativeWindow makeKeyAndVisible];
    [nativeWindow.rootViewController.view layoutIfNeeded];
#ifdef FO2_GLES2
    if (noOverlays) {
        std::puts("[FO2 IOS] UIKit controls disabled");
        return;
    }
#endif
    UIView* view=nativeWindow.rootViewController.view;
    controlsView=view;
    touchButtons=[NSMutableArray new];
    lobbyChatButton = button(NSLocalizedString(@"Chat", nil), 0, CGRectZero, false);
    [lobbyChatButton removeTarget:actions action:@selector(play) forControlEvents:UIControlEventTouchUpInside];
    [lobbyChatButton addTarget:actions action:@selector(openLobbyChat) forControlEvents:UIControlEventTouchUpInside];
    lobbyChatButton.accessibilityIdentifier = @"lobby-chat";
    lobbyChatButton.translatesAutoresizingMaskIntoConstraints = NO;
    lobbyChatButton.hidden = YES;
    [view addSubview:lobbyChatButton];
    [NSLayoutConstraint activateConstraints:@[
        [lobbyChatButton.trailingAnchor constraintEqualToAnchor:layoutGuide(view).trailingAnchor constant:-12],
        [lobbyChatButton.topAnchor constraintEqualToAnchor:layoutGuide(view).topAnchor constant:8],
        [lobbyChatButton.widthAnchor constraintEqualToConstant:94],
        [lobbyChatButton.heightAnchor constraintEqualToConstant:42],
    ]];
    autoHideTouch = fo2ios::autoHideTouchControls();
    controlsDirty=true;
    fo2IOSTick(gamepadConnected);
}
bool fo2IOSEditingTouchLayout() { return layoutEditor != nil; }
void fo2IOSPadKey(unsigned scan,bool down){
    if (!layoutEditor && !lobbyChatComposer) inputKey(padKeys,scan,down);
}
void fo2IOSKeyboardKey(unsigned scan, bool down) {
    if (scan < keyboardKeys.size() && !inactive && !layoutEditor && !lobbyChatComposer) {
        keyboardKeys[scan] = down;
        publishKeys();
    }
}
void fo2IOSTick(bool gamepadConnected) {
    if (!inactive && UIApplication.sharedApplication.applicationState == UIApplicationStateActive)
        fo2ServiceGuestAudio();
#ifdef FO2_GLES2
    if (noOverlays) {
        if (inactive.load()) SDL_Delay(20);
        return;
    }
#endif
    bool hasKeyboard=false;
    if (@available(iOS 14.0,*)) hasKeyboard = GCKeyboard.coalescedKeyboard != nil;
    if (keyboardConnected && !hasKeyboard) {
        keyboardKeys.fill(false);
        publishKeys();
    }
    keyboardConnected = hasKeyboard;
    const bool driving=fo2InRace();
    const bool stunt = driving && fo2StuntEvent();
    const bool flight = stunt && fo2StuntFlightControlsVisible();
    if (controlsView && !inactive && fo2TakeTouchLayoutRequest() && !layoutEditor) {
        releaseControls();
        clearGuestInput();
        layoutEditor = fo2ios::touchLayoutEditor(controlsView.bounds, ^(bool saved) {
            [layoutEditor removeFromSuperview];
            layoutEditor = nil;
            autoHideTouch = fo2ios::autoHideTouchControls();
            controlsDirty = true;
            std::printf("[FO2 IOS OPTIONS] Touch Layout %s\n", saved ? "saved" : "cancelled");
        });
        [controlsView addSubview:layoutEditor];
        std::printf("[FO2 IOS OPTIONS] Touch Layout opened\n");
    }
    auto mode = fo2PauseMenuOpen() ? ControlsMode::Pause : ControlsMode::Menu;
    if (flight) mode = ControlsMode::StuntFlight;
    else if (stunt) mode = ControlsMode::StuntDriving;
    else if (driving) mode = ControlsMode::Race;
    const bool hideTouch = autoHideTouch && (keyboardConnected || gamepadConnected);
    if (touchHidden != hideTouch) {
        touchHidden = hideTouch;
        touchKeys.clear();
        publishKeys();
        for (UIButton* control in touchButtons)
            if (control != stuntSkipButton) control.hidden = touchHidden;
        std::printf("[FO2 IOS CONTROLS] touch hidden=%d keyboard=%d gamepad=%d\n",
                    int(touchHidden), int(keyboardConnected), int(gamepadConnected));
    }
    const CGSize size=controlsView.bounds.size;
    UIEdgeInsets safe=UIEdgeInsetsZero;
    if (@available(iOS 11.0,*)) safe=controlsView.safeAreaInsets;
    if(controlsView&&!layoutEditor&&(controlsDirty||mode!=controlsMode||!CGSizeEqualToSize(size,controlsSize)||!UIEdgeInsetsEqualToEdgeInsets(safe,controlsInsets))){
        // Release old touches before hiding their views: UIKit may no longer
        // deliver their touch-up. Never carry throttle into menu confirmation.
        touchKeys.clear();
        loadBindings();
        for(auto& entry:padKeys)entry.second=mappedScan(entry.first,driving);
        publishKeys();
        for(UIButton* old in touchButtons)[old removeFromSuperview];
        [touchButtons removeAllObjects];
        stuntSkipButton = nil;
        controlsMode=mode;controlsSize=size;controlsInsets=safe;controlsDirty=false;
        const CGRect area = fo2ios::touchArea(controlsView.bounds, safe);
        if (!CGRectIsEmpty(area)) {
            for (const auto& spec : fo2ios::touchControls(mode, area)) {
                const CGRect frame = fo2ios::touchFrame(mode, spec, area);
                UIButton* control=button(spec.title,spec.scan,frame,true);
                control.hidden = touchHidden;
                fo2ios::applyTouchIcon(control, spec.icon, spec.title);
                [controlsView addSubview:control];
                [touchButtons addObject:control];
                if (stunt && spec.scan == 0x1c) {
                    stuntSkipButton = control;
                    stuntSkipButton.hidden = YES;
                }
            }
        }
        std::printf("[FO2 IOS CONTROLS] layout=%s size=%.0fx%.0f\n",
                    fo2ios::touchModeKey(mode),size.width,size.height);
    }
    const bool showSkip = !touchHidden && stunt && fo2StuntSkipPromptVisible();
    if (stuntSkipButton && stuntSkipButton.hidden == showSkip) {
        stuntSkipButton.hidden = !showSkip;
        if (!showSkip) inputKey(touchKeys, 0x1c, false);
        std::printf("[FO2 IOS CONTROLS] stunt skip prompt=%d\n", int(showSkip));
    }
    const bool lobbyChatVisible = !inactive && !layoutEditor && !driving && fo2LobbyChatAvailable();
    lobbyChatButton.hidden = !lobbyChatVisible;
    if (!lobbyChatVisible && lobbyChatComposer) closeLobbyChat();
    // SDL pumps UIKit on this thread. Guest scheduler cooperatively pauses its workers.
    if(inactive.load())SDL_Delay(20);
}

#if defined(FO2_COMPACT_GUEST_MEMORY) || defined(FO2_GLES2)
static void startMemoryLog() {
    static dispatch_source_t memoryTimer;
    memoryTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,
                                        dispatch_get_global_queue(QOS_CLASS_UTILITY,0));
    dispatch_source_set_timer(memoryTimer,DISPATCH_TIME_NOW,NSEC_PER_SEC/4,NSEC_PER_SEC/20);
    dispatch_source_set_event_handler(memoryTimer,^{
        task_vm_info_data_t info{};
        mach_msg_type_number_t count=TASK_VM_INFO_COUNT;
        if (task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&info),&count)==KERN_SUCCESS
            && count>=TASK_VM_INFO_REV1_COUNT) {
            static uint64_t last=0;
            const uint64_t mib=info.phys_footprint>>20;
            if (mib>=last+4 || last>=mib+4) {
                std::printf("[FO2 MEMORY] footprint=%llu MiB\n",(unsigned long long)mib);
                last=mib;
            }
        }
    });
    dispatch_resume(memoryTimer);
}
#endif

extern "C" int SDL_main(int argc,char** argv) { @autoreleasepool { try {
    UIApplication.sharedApplication.idleTimerDisabled=YES;
    actions=[FO2Actions new];
    const fs::path documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory,NSUserDomainMask,YES).firstObject.fileSystemRepresentation;
    NSString* caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory,NSUserDomainMask,YES).firstObject;
    if (caches.length) {
        const auto cache = fs::path(caches.fileSystemRepresentation) / "startup-surfaces-v1";
        setenv("FO2_STARTUP_SURFACE_CACHE_DIR", cache.c_str(), 1);
    }
    gamePath = (fs::path(NSBundle.mainBundle.resourcePath.fileSystemRepresentation) / "gamedata").string();
    setenv("FO2_CONTENT_PACK", (fs::path(gamePath) / "fo2-content.bin").c_str(), 0);
    setenv("FO2_MATERIAL_PACK", (fs::path(gamePath) / "fo2-materials.bin").c_str(), 1);
    resultPath = (documents / "ios-last-result.json").string();
    NSString* stamp=[NSString stringWithFormat:@"%lld-%d",(long long)NSDate.date.timeIntervalSince1970,getpid()];
    sessionPath = (documents / "logs" / stamp.UTF8String).string();
    fo2fs::create_directories(sessionPath);
    if(chdir(sessionPath.c_str()))throw std::runtime_error("Cannot enter sandbox log directory");
    std::freopen((sessionPath+"/session.log").c_str(),"a",stdout);dup2(fileno(stdout),fileno(stderr));
    setvbuf(stdout,nullptr,_IOLBF,0);setvbuf(stderr,nullptr,_IOLBF,0);
#ifdef FO2_GLES2
    const char* gpuName="GLES2";
#else
    const char* gpuName="none";
#endif
#ifdef FO2_IOS_METAL_DEVICE
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    if (gpu) gpuName=gpu.name.UTF8String;
#endif
    std::printf("[FO2 IOS] device=%s OS=%s GPU=%s ",
        UIDevice.currentDevice.model.UTF8String,UIDevice.currentDevice.systemVersion.UTF8String,gpuName);
#ifdef NFS_FIXED_GUEST_BASE
    std::printf("guest-base=0x%llx size=4GiB\n",(unsigned long long)NFS_FIXED_GUEST_BASE);
#elif defined(FO2_COMPACT_GUEST_MEMORY) || defined(__arm__)
    std::printf("guest-base=dynamic size=768MiB\n");
#else
    std::printf("guest-base=dynamic size=%uGiB\n",unsigned(sizeof(void*)==4 ? 1 : 4));
#endif
#if __has_include(<os/proc.h>) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ >= 130000
    std::printf("[FO2 IOS] available process memory=%llu bytes\n",(unsigned long long)os_proc_available_memory());
#endif
    // Explicit initial baseline; desktop launch environment cannot enable experiments.
    for(auto name:{"FO2_RT_WATER","FO2_RT_CAR_SCENE","FO2_SSR_MATERIALS","FO2_RT_UPDATES","FO2_RT_LIVE_DIAGNOSTIC","FO2_RT_GEOMETRY_CAPTURE"})setenv(name,"0",1);
    setenv("FO2_REFLECTION_MODE","standard",1);
    setenv("FO2_SKIP_LOGO","1",1);setenv("FO2_SKIP_INTRO","1",1);
    setenv("NFSU2_SCREEN","960x540",1);
    setenv("FO2_DIRECTINPUT_PAD","0",1);setenv("FO2_METAL_SESSION_DIR",sessionPath.c_str(),1);
    setenv("FO2_SCENARIO_STATUS",(sessionPath+"/scenario.json").c_str(),1);
    lifecycleReady=true;
    NSNotificationCenter* center=NSNotificationCenter.defaultCenter;
    [center addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){suspendHost(true);}];
    [center addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil usingBlock:^(NSNotification*){suspendHost(false);}];
    [center addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:nil usingBlock:^(NSNotification* n){
        NSNumber* type = n.userInfo[AVAudioSessionInterruptionTypeKey];
        if (!type) return;
        const bool began = type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan;
        // Finish delivering the notification to SDL before destroying its queue.
        dispatch_async(dispatch_get_main_queue(), ^{
            audioInterrupted = began;
            updateAudioSuspension();
        });
    }];
#ifndef FO2_GLES2
    showLauncher();
#endif
    savePath = prepareSaveDirectory(documents);
    std::string mode;
    size_t renderIndex = 0, fpsIndex = 0;
    bool benchmark = false, autopilot = false;
    bool ssr = false;
    std::string benchmarkDrawables;
    bool hasLaunchOptions = false;
    for(int i=1;i<argc;++i){
        const std::string arg=argv[i];
        if(arg.rfind("--ios-mode=",0)==0)mode=arg.substr(11);
        if(arg.rfind("--ios-run-id=",0)==0)runID=arg.substr(13);
        if (arg.rfind("--ios-render=", 0) == 0) {
            renderIndex = optionIndex(renderSizes, std::string_view(arg).substr(13));
            hasLaunchOptions = true;
        }
        if (arg.rfind("--ios-fps=", 0) == 0) {
            fpsIndex = optionIndex(fpsLimits, std::string_view(arg).substr(10));
            hasLaunchOptions = true;
        }
        if (arg == "--ios-autopilot") autopilot = true;
        if (arg == "--ios-benchmark") benchmark = true;
        if (arg == "--ios-ssr") {
            ssr = true;
            hasLaunchOptions = true;
        }
        if (arg.rfind("--ios-drawables=", 0) == 0) benchmarkDrawables = arg.substr(16);
    }
#ifdef FO2_GLES2
    // iOS 10 uiopen accepts URLs only. Consume a fixed local request
    // before startup, keeping the URL itself free of test parameters.
    const auto playRequest = documents / "fo2-auto-play.once";
    const auto raceRequest = documents / "fo2-auto-race.once";
    if (mode.empty()) {
        const bool race = fs::is_regular_file(fs::symlink_status(raceRequest));
        const auto& request = race ? raceRequest : playRequest;
        if (race || fs::is_regular_file(fs::symlink_status(request))) {
            if (race) {
                std::ifstream input(request);
                std::string preset;
                noOverlays = std::getline(input,preset) && preset == "no-overlays";
#ifdef FO2_RUST_PHYSICS
                fo2RustMode = preset == "physics-rcheck" ? 1 : preset == "physics-rbase" ? 2 :
                              preset == "physics-rust" ? 3 : 0;
                if (fo2RustMode) {
                    fprintf(stderr, "[FO2 RUST] preset=%s\n",preset.c_str());
                    preset = "physics-safe";
                }
#endif
                if (preset == "physics-base" || preset == "physics-safe" || preset == "physics-native" ||
                    preset == "physics-check" || preset == "physics-contacts") {
                    const bool check = preset == "physics-check";
                    fo2WheelLiftFace = preset == "physics-safe";
                    const bool fast = fo2WheelLiftFace || preset == "physics-native" || preset == "physics-contacts";
                    fo2TreeMode = fo2ReaderMode = fast;
                    fo2DecodeMode = check ? 1 : fast ? 2 : 0;
                    fo2ClipMode = check ? 3 : fast ? 4 : 0;
                    fo2WheelMode = check ? 1 : (fo2WheelLiftFace || preset == "physics-native") ? 2 : 0;
                    std::printf("[FO2 PHYSICS] preset=%s tree=%d readers=%d decode=%d contact=%d wheels=%d\n",
                                preset.c_str(),fo2TreeMode,fo2ReaderMode,fo2DecodeMode,fo2ClipMode,fo2WheelMode);
                    preset = "pipeline";
                }
                if (preset == "tree-native" || preset == "readers-native" || preset == "tree-readers") {
                    fo2TreeMode = preset != "readers-native";
                    fo2ReaderMode = preset != "tree-native";
                    std::printf("[FO2 IOS] collision preset=%s\n",preset.c_str());
                    preset = "pipeline";
                }
                if (preset == "decode-check" || preset == "decode-native") {
                    fo2DecodeMode = preset == "decode-check" ? 1 : 2;
                    std::printf("[FO2 IOS] collision preset=%s\n",preset.c_str());
                    preset = "pipeline";
                }
                if (preset == "clip-check") fo2ClipMode=1;
                if (preset == "clip-native") fo2ClipMode=2;
                if (preset == "contact-check") fo2ClipMode=3;
                if (preset == "contact-native") fo2ClipMode=4;
                if (fo2ClipMode) std::printf("[FO2 IOS] collision preset=%s\n",preset.c_str());
                if (preset == "quad-check") fo2QuadMode=1;
                if (preset == "quad-lifted") fo2QuadMode=0;
                const bool quadProfile = preset == "quad-check" || preset == "quad-native" || preset == "quad-lifted";
                if (quadProfile) std::printf("[FO2 IOS] quad preset=%s mode=%d\n",preset.c_str(),fo2QuadMode);
                if (preset == "effect6-check") fo2Effect6Mode=1;
                if (preset == "effect6-lifted") fo2Effect6Mode=0;
                const bool effectProfile = preset == "effect6-check" || preset == "effect6-native" || preset == "effect6-lifted";
                if (effectProfile) std::printf("[FO2 IOS] effect6 preset=%s mode=%d\n",preset.c_str(),fo2Effect6Mode);
                if (preset == "driver-ab") {
                    setenv("FO2_DRIVER_AB","1",1);
                    preset = "pipeline";
                }
                if (preset == "mesh-ab") {
                    setenv("FO2_MESH_AB","1",1);
                    preset = "pipeline";
                }
                if (preset == "surface-ab") {
                    setenv("FO2_SURFACE_AB","1",1);
                    preset = "pipeline";
                }
                if (preset == "scene-repeat") {
                    setenv("FO2_SCENE_REPEAT","1",1);
                    preset = "pipeline";
                }
                if (preset == "pipeline") setenv("FO2_PIPELINE","1",1);
                const bool renderedProfile = preset == "pipeline" || preset == "gles-profile" || quadProfile || effectProfile;
                if (preset == "box-profile") setenv("FO2_BOX_PROFILE","1",1);
                if (preset == "no-gpu-first") setenv("FO2_CPU_FIRST","1",1);
                if (preset == "cpu-profile") setenv("FO2_CPU_PROFILE","1",1);
                if (renderedProfile) setenv("FO2_GLES_PROFILE","1",1);
                if (renderedProfile || preset == "cpu-profile" || preset == "no-gpu" || preset == "no-gpu-first") setenv("FO2_CPU_RACE","1",1);
                if (preset == "scene-cpu") setenv("FO2_SCENE_READ_PROFILE","1",1);
                if (preset == "foliage-ab" || preset == "foliage-first") {
                    if (preset == "foliage-first") setenv("FO2_CPU_FIRST","1",1);
                    setenv("FO2_FOLIAGE_AB","1",1);
                    setenv("FO2_CPU_RACE","1",1);
                }
                if (preset == "shader-ab" || preset == "shader-first") {
                    setenv("FO2_SHADER_AB","1",1);
                    preset = preset == "shader-first" ? "stream-first" : "stream-ab";
                }
                if (preset == "stream-ab" || preset == "stream-first") {
                    if (preset == "stream-first") setenv("FO2_CPU_FIRST","1",1);
                    setenv("FO2_STREAM_AB","1",1);
                    setenv("FO2_CPU_RACE","1",1);
                    preset = "backend-ab";
                }
                if (preset == "backend-ab") {
                    setenv("FO2_BACKEND_AB","1",1);
                    preset = "isolate";
                }
                if (preset == "draw-ab") {
                    setenv("FO2_DRAW_AB","1",1);
                    preset = "raster-ab";
                }
                if (preset == "raster-ab") {
                    setenv("FO2_RASTER_AB","1",1);
                    preset = "isolate";
                }
                if (preset == "isolate") {
                    setenv("FO2_ISOLATE_RENDER","1",1);
                    preset = "replay";
                }
                if (preset == "cache-ab") setenv("FO2_GLES_CACHE_AB","1",1);
                if (preset == "replay" || preset == "cache-ab") setenv("FO2_GLES_REPLAY","1",1);
            }
            if (unlink(request.c_str()) != 0) throw std::runtime_error("Cannot consume test request");
            mode = race ? "race" : "play";
            autopilot = race;
            runID = stamp.UTF8String;
            std::printf("[FO2 IOS] one-shot %s 960x540 30 FPS autopilot=%d\n",mode.c_str(),int(autopilot));
        }
    }
    if (std::getenv("FO2_IPAD4_FOREST_BOOT") && (mode.empty() || mode=="race")) {
        if (mode.empty()) {
            mode="race";
            autopilot=true;
            runID=stamp.UTF8String;
        }
        setenv("FO2_VIDEOS","0",1);
        setenv("FO2_DIRECT_FOREST","1",1);
        std::puts("[FO2 FOREST] isolated profile 1, level 1, videos off");
    }
    if (!noOverlays) showLauncher();
    startMemoryLog();
#endif
#ifdef FO2_COMPACT_GUEST_MEMORY
    // Leave room for race geometry under the A8 process memory limit.
    setenv("FO2_SCENE_SHADOWS","0",1);
    // uiopen does not pass arguments. Consume a single, fixed request
    // before loading the game so a crash cannot trigger a restart loop.
    const auto request=documents/"fo2-auto-race.once";
    if (mode.empty() && fs::is_regular_file(fs::symlink_status(request))) {
        // Only fixed presets can be selected by the one-shot test file.
        NSString* preset=[NSString stringWithContentsOfFile:[NSString stringWithUTF8String:request.c_str()]
                                                  encoding:NSUTF8StringEncoding error:nil];
        if (unlink(request.c_str())!=0) throw std::runtime_error("Cannot consume test request");
        const std::string profile=preset.UTF8String ?: "";
        applyLegacyProfile(profile);
        mode="race";
        runID=stamp.UTF8String;
        autopilot=true;
        setenv("FO2_SCENE_TAA","0",1);
        setenv("FO2_SCENE_METALFX","0",1);
        setenv("FO2_TEXTURE_STATS","1",1);
        std::printf("[FO2 IOS] one-shot race with autopilot, 960x540 30 FPS profile=%s\n",
                    profile.empty() ? "full" : profile.c_str());
        startMemoryLog();
    }
#endif
    if (renderIndex >= renderSizes.size() || fpsIndex >= fpsLimits.size() ||
        (hasLaunchOptions && mode != "play" && mode != "race") || ((benchmark || autopilot) && mode != "race") ||
        (!benchmarkDrawables.empty() &&
         (!benchmark || (benchmarkDrawables != "2" && benchmarkDrawables != "3")))) {
        std::fprintf(stderr, "[FO2 IOS] Invalid graphics arguments or launch mode\n");
        statusLabel.text = NSLocalizedString(@"Invalid launch options", nil);
        launcherOptions.hidden = YES;
        writeResult(mode, "failed", 2);
        return 2;
    }
    const bool needsGame = mode.empty() || mode == "play" || mode == "race" || mode == "runtime";
    if (needsGame && !hasGameFiles(gamePath, gameFileNames(gamePath))) {
        statusLabel.text = NSLocalizedString(missingGameFiles, nil);
        launcherOptions.hidden = YES;
        writeResult(mode, "failed", 2);
        while (mode.empty()) pump();
        return 2;
    }
    if (mode.empty()) {
        while (!playSelected) pump();
        mode = "play";
        renderIndex = renderControl.selectedSegmentIndex;
        fpsIndex = fpsControl.selectedSegmentIndex;
#ifndef FO2_GLES2
        ssr = ssrControl.isOn;
#endif
        NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
        [defaults setObject:[NSString stringWithUTF8String:renderSizes[renderIndex].data()] forKey:renderPreference];
        [defaults setObject:[NSString stringWithUTF8String:fpsLimits[fpsIndex].data()] forKey:fpsPreference];
#ifndef FO2_GLES2
        if (ssrControl.enabled) [defaults setBool:ssr forKey:ssrPreference];
        auto aa=aaControl.selectedSegmentIndex;
        if (aa>=0 && size_t(aa)<aaModes.size()) {
            [defaults setObject:[NSString stringWithUTF8String:aaModes[aa].data()] forKey:aaPreference];
#ifdef FO2_COMPACT_GUEST_MEMORY
            if (aa==2) applyLegacyProfile("lit");
            setenv("FO2_SCENE_METALFX","0",1);
#else
            setenv("FO2_SCENE_METALFX",aa==2 ? "1" : "0",1);
#endif
            setenv("FO2_SCENE_TAA",aa==1 ? "1" : "0",1);
            std::printf("[FO2 IOS] scene AA: %s\n",aaModes[aa].data());
        }
#endif
    }
#ifdef FO2_GLES2
    ssr = false;
    for (auto key : {"FO2_SCENE_TAA","FO2_SCENE_SMAA","FO2_SCENE_SHADOWS","FO2_SCENE_HDR",
                     "FO2_SCENE_BLOOM","FO2_SCENE_AO","FO2_SCENE_CUBE","FO2_SCENE_MOTION"})
        setenv(key,"0",1);
#endif
    writeResult(mode,"running",-1);
    CheckJob job;
    if(mode=="runtime"){
        setGuestSaveDirectory(savePath.string());
        job.args={"FlatOut2",gamePath,"--check-runtime"};
    }
    else if(mode=="resources")job.args={"FlatOut2","--metal-check-memory"};
    else if(mode=="metal")job.args={"FlatOut2","--metal-check"};
    else if(mode=="play"||mode=="race"){
        if(mode=="race"){
            // Keep automation and its seed completely separate from player saves.
            fs::path seed=documents/"scenario-seed";
            if(!fs::is_directory(seed)){statusLabel.text=@"Import a local test profile into Documents/scenario-seed first.";writeResult(mode,"failed",2);return 2;}
            savePath = documents / "scenarios" / stamp.UTF8String / "Savegame";
            fs::create_directories(savePath.parent_path());
            fs::copy(seed, savePath, fs::copy_options::recursive | fs::copy_options::skip_symlinks);
#if TARGET_OS_SIMULATOR
            // Keep the isolated level copy out of saves and exported logs.
            const char* level=std::getenv("FO2_TEST_LEVEL");
            if (level && std::string_view(level)=="stone-skipping") {
                const auto scenario=fs::path(NSTemporaryDirectory().fileSystemRepresentation)/stamp.UTF8String;
                fs::create_directories(scenario);
                const auto assets=scenario/"gamedata";
                NSError* error=nil;
                if (![NSFileManager.defaultManager copyItemAtPath:[NSString stringWithUTF8String:gamePath.c_str()]
                          toPath:[NSString stringWithUTF8String:assets.c_str()] error:&error])
                    throw std::runtime_error("Cannot copy isolated Stunt data: "+std::string(error.localizedDescription.UTF8String ?: "unknown error"));
                gamePath=assets.string();
                setenv("FO2_METAL_SESSION_DIR",scenario.c_str(),1);
            }
#endif
            raceAutopilot = autopilot;
            setenv("FO2_TEST_SCENARIO","auto-race",1);
        }
        setGuestSaveDirectory(savePath.string());
        setenv("FO2_RENDER", renderSizes[renderIndex].data(), 1);
        setenv("FO2_REFLECTION_MODE", ssr ? "ssr" : "standard", 1);
        setenv("FO2_SSR_MATERIALS", ssr ? "1" : "0", 1);
        std::printf("[FO2 IOS] graphics mode: %s\n", ssr ? "SSR" : "Standard");
        // Two display buffers can stall Present for an extra refresh on iPhone.
        const char* drawables = fpsLimits[fpsIndex] == "60" ? "3" : "2";
        if (!benchmarkDrawables.empty()) drawables = benchmarkDrawables.c_str();
        setenv("FO2_IOS_DRAWABLE_COUNT", drawables, 1);
        if (benchmark) {
            setenv("FO2_IOS_BENCHMARK", "1", 1);
            setenv("FO2_SCREENSHOT_DIR", (sessionPath + "/captures").c_str(), 1);
        }
        else unsetenv("FO2_IOS_BENCHMARK");
        configureGameLanguage();
#ifdef FO2_GLES2
        if (!noOverlays)
#endif
            fo2ios::loadTouchIcons((gamePath + "/data.bfs").c_str());
        loadBindings();launcher.hidden=YES;
        std::vector<std::string> args={"FlatOut2",gamePath,"--cap=" + std::string(fpsLimits[fpsIndex])};std::vector<char*> pointers;
        for(auto& arg:args)pointers.push_back(arg.data());pointers.push_back(nullptr);
        const int result=fo2HostMain(int(args.size()),pointers.data());writeResult(mode,"finished",result);return result;
    }else{statusLabel.text=@"Unknown --ios-mode. Use runtime, resources, metal, play or race.";return 2;}
    statusLabel.text=[NSString stringWithFormat:@"Running %s…\nLogs: Documents/logs/%@",mode.c_str(),stamp];
    launcherOptions.hidden = YES;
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
    if(statusLabel)statusLabel.text=[NSString stringWithFormat:NSLocalizedString(@"Startup failed: %@", nil), [NSString stringWithUTF8String:error.what()]];
    return 1;
} } }
