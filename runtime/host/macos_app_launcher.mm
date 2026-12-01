#import <AppKit/AppKit.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>
#include <sys/clonefile.h>
#include <unistd.h>

namespace fs = std::filesystem;
static void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
static NSString* pathString(const fs::path& path) {
    return [[NSFileManager defaultManager] stringWithFileSystemRepresentation:path.c_str() length:path.native().size()];
}
static void env(const char* key, const std::string& value) {
    require(setenv(key, value.c_str(), 1) == 0, "Could not set launch environment");
}

struct Language { const char* name; unsigned file, langID; };
static constexpr Language languages[] = {
    {"Russian",5,0x419}, {"English",0,0x409}, {"French",1,0x40c}, {"German",2,0x407},
    {"Italian",3,0x410}, {"Spanish",4,0x40a}, {"Czech",6,0x405}, {"Polish",8,0x415},
    {"Hungarian",9,0x40e}
};

static NSDictionary* settings(const fs::path& file, bool interactive) {
    NSArray* keys = @[@"size", @"display", @"fps", @"mode", @"language"];
    NSArray* titles = @[@"Разрешение", @"Экран", @"Лимит FPS", @"Отражения", @"Язык игры"];
    NSMutableArray* names = [NSMutableArray array];
    for (auto language : languages) [names addObject:@(language.name)];
    NSArray<NSArray*>* values = @[
        @[@"1280x800", @"1280x720", @"1440x900", @"1600x900", @"1920x1080", @"1920x1200",
          @"2560x1440", @"2560x1600", @"3840x2160", @"5120x2880"],
        @[@"windowed", @"fullscreen"], @[@"60", @"30", @"90", @"120", @"144", @"0"],
        @[@"standard", @"ssr"], names
    ];
    NSArray* labels = @[values[0], @[@"В окне", @"На весь экран"],
        @[@"60", @"30", @"90", @"120", @"144", @"Без лимита"], @[@"Обычные", @"SSR"],
        @[@"Русский", @"English", @"Français", @"Deutsch", @"Italiano", @"Español", @"Čeština", @"Polski", @"Magyar"]];
    NSDictionary* previous = [NSDictionary dictionaryWithContentsOfFile:pathString(file)];
    NSMutableDictionary* selected = [NSMutableDictionary dictionary];
    for (NSUInteger i=0; i<keys.count; ++i) {
        id saved = previous[keys[i]];
        selected[keys[i]] = saved && [values[i] containsObject:saved] ? saved : values[i][0];
    }
    if (!interactive) return selected;
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSAlert* dialog = [NSAlert new];
    dialog.messageText = @"FlatOut 2";
    [dialog addButtonWithTitle:@"Играть"];
    [dialog addButtonWithTitle:@"Отмена"];
    NSMutableArray* rows = [NSMutableArray array];
    NSMutableArray<NSPopUpButton*>* controls = [NSMutableArray array];
    for (NSUInteger i=0; i<keys.count; ++i) {
        NSPopUpButton* button = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO];
        [button addItemsWithTitles:labels[i]];
        [button selectItemAtIndex:[values[i] indexOfObject:selected[keys[i]]]];
        [rows addObject:@[[NSTextField labelWithString:titles[i]], button]];
        [controls addObject:button];
    }
    NSGridView* grid = [NSGridView gridViewWithViews:rows];
    grid.rowSpacing = 8;
    grid.columnSpacing = 20;
    grid.frame = NSMakeRect(0,0,320,grid.fittingSize.height);
    dialog.accessoryView = grid;
    [NSApp activateIgnoringOtherApps:YES];
    if ([dialog runModal] != NSAlertFirstButtonReturn) return nil;
    for (NSUInteger i=0; i<keys.count; ++i)
        selected[keys[i]] = values[i][controls[i].indexOfSelectedItem];
    fs::create_directories(file.parent_path());
    require([selected writeToFile:pathString(file) atomically:YES], "Could not save launcher settings");
    return selected;
}

// Zoom 1.2 stores a 172-byte device record. Keep the player's audio and graphics settings.
static void configureDevice(const fs::path& file, NSString* size, unsigned language) {
    NSMutableData* data;
    if (fs::exists(file)) {
        data = [NSMutableData dataWithContentsOfFile:pathString(file)];
        require(data.length == 172, "Unsupported Savegame/device.cfg size");
    } else {
        data = [NSMutableData dataWithLength:172];
        auto* defaults = static_cast<uint32_t*>(data.mutableBytes);
        defaults[0] = 0x20060814;
        defaults[1] = 2;
        std::memcpy(defaults+3, "Primary Sound Driver", 20);
        defaults[23] = 1;
        defaults[25] = 2;
        // The game's enumerated Direct3D adapter GUID, checked before it accepts a saved mode.
        const uint8_t adapter[] = {0xd4,0xcd,0xb2,0xae,0x41,0x6e,0xea,0x43,0x94,0x1c,0x83,0x61,0xcc,0x76,0x07,0x81};
        std::memcpy(defaults+26, adapter, sizeof(adapter));
        defaults[36] = 16;
        defaults[37] = 2;
        defaults[38] = defaults[39] = 1;
    }
    auto* words = static_cast<uint32_t*>(data.mutableBytes);
    require(words[0] == 0x20060814, "Unsupported Savegame/device.cfg version");
    unsigned w, h;
    require(std::sscanf(size.UTF8String,"%ux%u",&w,&h)==2, "Invalid resolution");
    words[30]=w; words[31]=h; words[32]=32; words[41]=language;
    require([data writeToFile:pathString(file) atomically:YES], "Could not update Savegame/device.cfg");
}

int main(int argc, char** argv) { @autoreleasepool { try {
    fs::path project;
    bool prepareOnly = false;
    for (int i=1; i<argc; ++i) {
        const std::string arg = argv[i];
        if (arg=="--project" && i+1<argc) project=fs::absolute(argv[++i]);
        else if (arg=="--prepare-only") prepareOnly=true;
        else require(arg.rfind("-psn_",0)==0, "Unknown launcher argument: "+arg);
    }
    NSString* appSupport = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,NSUserDomainMask,YES).firstObject;
    const char* overridePath = std::getenv("FO2_USER_DATA_DIR");
    fs::path home = overridePath ? fs::path(overridePath) : fs::path(appSupport.fileSystemRepresentation)/"FlatOut2Metal";
    require(home.is_absolute(),"FO2_USER_DATA_DIR must be an absolute directory");
    const bool bundled = project.empty();
    fs::path resources = bundled ? fs::path(NSBundle.mainBundle.resourcePath.fileSystemRepresentation) : project/"work/production";
    fs::path engine = bundled ? resources.parent_path()/"MacOS/fo2" : resources/"fo2";
    fs::path game = bundled ? home/"gamedata" : project/"gamedata";
    require(fs::is_regular_file(engine),"Build the production engine first (see MACOS.md).");
    NSDictionary* prefs = settings(home/"launcher.plist", !prepareOnly && !std::getenv("FO2_APP_HEADLESS"));
    if (!prefs) return 0;
    fs::create_directories(game/"Savegame");
    if (bundled) for (const char* name : {"FlatOut2.exe","d3dx9_30.dll","filesystem","data.bfs","zoom_platform.bfs"}) {
        const auto source=resources/"gamedata"/name, target=game/name;
        require(fs::is_regular_file(source),std::string("Missing bundled game file: ")+name);
        if (fs::is_symlink(target)) fs::remove(target);
        if (!fs::exists(target) && clonefile(source.c_str(),target.c_str(),0)!=0) fs::copy_file(source,target);
        require(fs::is_regular_file(target),"Invalid game data path: "+target.string());
    }
    const Language* language = &languages[0];
    for (const auto& entry : languages) if ([prefs[@"language"] isEqual:@(entry.name)]) language=&entry;
    configureDevice(game/"Savegame/device.cfg",prefs[@"size"],language->file);
    bool ssr = [prefs[@"mode"] isEqual:@"ssr"];
    bool windowed = [prefs[@"display"] isEqual:@"windowed"];
    NSDateFormatter* formatter=[NSDateFormatter new];
    formatter.locale=[NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    formatter.timeZone=[NSTimeZone timeZoneForSecondsFromGMT:0];
    formatter.dateFormat=@"yyyyMMdd'T'HHmmss'Z'";
    fs::path session=home/"logs"/(std::string([formatter stringFromDate:[NSDate date]].UTF8String)+"-"+std::to_string(getpid()));
    fs::create_directories(session);
    // Launch from a clean game profile even if the terminal previously ran a developer scenario.
    for (NSString* key in NSProcessInfo.processInfo.environment)
        if ([key hasPrefix:@"FO2_"] || [key hasPrefix:@"NFSU2_"]) unsetenv(key.UTF8String);
    env("FO2_REFLECTION_MODE",ssr?"ssr":"standard");
    env("FO2_DEBUG_VIEW",ssr?"ssr":"off");
    env("FO2_WATER_LEGACY_CUBE",ssr?"0":"1");
    env("FO2_SSR_MATERIALS","1");
    for (const char* key : {"FO2_RT_WATER","FO2_RT_GEOMETRY_CAPTURE","FO2_RT_LIVE_DIAGNOSTIC",
         "FO2_SSR_CAPTURE","MTL_DEBUG_LAYER","MTL_SHADER_VALIDATION"}) env(key,"0");
    if (ssr) env("FO2_WATER_PHYSICS_SIGNATURES",(resources/"catalog/signatures.tsv").string());
    env("FO2_TEST_SCENARIO","manual");
    env("FO2_SKIP_LOGO","1"); env("FO2_SKIP_INTRO","1");
    env("NFSU2_LANG",language->name); env("FO2_GAME_LANGID",std::to_string(language->langID));
    env("NFSU2_SHOW_FPS","1");
    env("NFSU2_SCREEN",[prefs[@"size"] UTF8String]); env("FO2_RENDER",[prefs[@"size"] UTF8String]);
    env("FO2_METAL_SESSION_DIR",session.string());
    require([prefs writeToFile:pathString(session/"settings.plist") atomically:YES],"Could not log launcher settings");
    if (prepareOnly) { std::printf("Prepared %s\n",game.c_str()); return 0; }
    require(std::freopen((session/"play.log").c_str(),"a",stdout)!=nullptr,"Cannot open game log");
    require(dup2(fileno(stdout),fileno(stderr))>=0,"Cannot redirect game errors");
    require(chdir(game.c_str())==0,"Cannot open game data directory");
    std::vector<std::string> arguments={engine.string(),game.string(),"--cap="+std::string([prefs[@"fps"] UTF8String])};
    if (windowed) arguments.emplace_back("--windowed");
    std::vector<char*> pointers;
    for (auto& s : arguments) pointers.push_back(s.data());
    pointers.push_back(nullptr);
    execv(engine.c_str(),pointers.data());
    throw std::runtime_error("Cannot start the game executable");
} catch (const std::exception& e) {
    std::fprintf(stderr,"FlatOut 2: %s\n",e.what());
    if (!std::getenv("FO2_APP_HEADLESS")) {
        [NSApplication sharedApplication];
        NSAlert* alert=[NSAlert new];
        alert.messageText=@"Не удалось запустить FlatOut 2";
        alert.informativeText=[NSString stringWithUTF8String:e.what()];
        [alert runModal];
    }
    return 1;
}}}
