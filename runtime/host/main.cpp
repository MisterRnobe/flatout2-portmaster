#include "fo2_version.h"   // FO2_PORT_VERSION
#include "../host/macos_compat.h"
#include <SDL2/SDL.h>
#include "keyboard_physical.h"
#ifndef FO2_METAL
#include <SDL2/SDL_opengles2.h>
#endif

#include <cstdio>
#include <unistd.h>
#ifdef __APPLE__
static constexpr void (*fo2GcovDump)(void) = nullptr;
static constexpr int (*fo2ProfileWrite)(void) = nullptr;
#else
extern "C" void __gcov_dump(void) FO2_WEAK_IMPORT;  // libgcov, -fprofile-generate builds only
extern "C" int __llvm_profile_write_file(void) FO2_WEAK_IMPORT;  // clang profile runtime (pgo_clang_vm.sh gen)
#define fo2GcovDump __gcov_dump
#define fo2ProfileWrite __llvm_profile_write_file
#endif
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <fstream>
#include "test_scenario.h"

#include "guest_runtime.h"
#ifdef FO2_IOS
#include "ios_host.h"
#include "../d3d9_metal/app_activity.h"
#endif
#include "guest_memory.h"
#include "d3d9_bridge.h"
#ifdef FO2_METAL
#include "../render/commands.h"
#include "../render/reflection_mode.h"
extern "C" uint32_t getD3D9PresentCount();
extern void fo2MetalDestroyWindow();
extern void fo2MetalSetRaceActive(bool);
extern bool fo2MetalDebugReady();
extern void fo2MetalStartDerbyBenchmark();
extern bool fo2MetalWaterReady();
extern bool fo2TestLevelInjected();
extern void fo2MetalToggleSSR();
extern void fo2MetalToggleWaterTrace();
extern void requestMetalDiagnosticMark();
#else
#include "d3d9_gles.h"
#endif
#include "guest_boot_worker.h"
#include "nfs_widescreen.h"
#include "runtime_log.h"
#include "vkbd.h"
#include "sdl_gamepad.h"

#if defined(__linux__)
#include <sched.h>
#endif

#include <csignal>
#include <unistd.h>

extern uint32_t g_nfsScreenRotation;  // d3d9_gles.cpp
bool toggleD3D9FpsCounter();          // d3d9_gles.cpp
void requestD3D9Screenshot();         // d3d9_gles.cpp

namespace {

constexpr uint32_t R36S_SCREEN_WIDTH = 640;   // fallback when the display mode can't be read
constexpr uint32_t R36S_SCREEN_HEIGHT = 480;

struct R36SHostConfig {
    std::string gameDir;
    std::string language = "Spanish";
    uint32_t targetWidth = R36S_SCREEN_WIDTH;
    uint32_t targetHeight = R36S_SCREEN_HEIGHT;
    uint32_t frameLimit = 0;  // 0 = uncapped (no frame-pacing sleep); --cap30 / --cap60 still limit the frame rate
    uint32_t screenWidth = R36S_SCREEN_WIDTH;   // the panel (window) size
    uint32_t screenHeight = R36S_SCREEN_HEIGHT;
    uint32_t rotation = 0;                       // 0, 90, 270 (NFSU2_ROTATE)
    bool fullscreen = true;
    bool widescreen = false;
    bool autoAdvance = false;
};

// ---------------------------------------------------------------------------
// -----------------------------------------------------------------------------
// Gamepad (see sdl_gamepad.h; same model as the Android port)
// -----------------------------------------------------------------------------
static SdlGamepad g_gamepad;
static void padSetKey(unsigned scan, bool down) {
#ifdef FO2_IOS
    fo2IOSPadKey(scan,down);
#else
    setGuestKey(scan,down);
#endif
}
static void publishGamepad() {
    float axes[6];
    uint32_t buttons;
    int hatX, hatY;
    g_gamepad.padState(axes, buttons, hatX, hatY);
    setGuestPad(axes, buttons, hatX, hatY);
}

// The R36S built-in pad ("GO-Super Gamepad", odroidgo3-joypad driver; buttons from the device tree
// BOOT/rk3326-r36s-linux.dtb). SDL numbers evdev buttons by code: b0 BTN_SOUTH (physical B), b1 BTN_EAST
// (A), b2 BTN_NORTH (X), b3 BTN_WEST (Y), b4/b5 L1/R1, b6/b7 L2/R2, b8-b11 d-pad up/down/left/right,
// b12-b16 TRIGGER_HAPPY1-5 = SELECT, START, L3, R3, FN (ArkOS/dArkOS es_input ids 12-16); sticks a0-a3.
static const char* kR36SPadMapping =
    "a:b0,b:b1,y:b2,x:b3,leftshoulder:b4,rightshoulder:b5,lefttrigger:b6,righttrigger:b7,"
    "dpup:b8,dpdown:b9,dpleft:b10,dpright:b11,back:b12,start:b13,leftstick:b14,rightstick:b15,guide:b16,"
    "leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,";

// The RG34XX-SP pad under Knulli (no SDL mapping shipped for its GUID; ids from es_input.cfg, where
// Batocera's "a"/"b"/"x"/"y" are the east/south/north/west buttons): b3 A, b4 B, b5 Y, b6 X, b7/b8 L1/R1,
// b9 SELECT, b10 START, b11 MENU, b12 L3, b13/b14 L2/R2, b15 R3, d-pad hat 0, sticks a0-a3.
static const char* kRG34XXSPPadMapping =
    "a:b4,b:b3,x:b5,y:b6,leftshoulder:b7,rightshoulder:b8,back:b9,start:b10,guide:b11,leftstick:b12,"
    "lefttrigger:b13,righttrigger:b14,rightstick:b15,dpup:h0.1,dpdown:h0.4,dpleft:h0.8,dpright:h0.2,"
    "leftx:a0,lefty:a1,rightx:a2,righty:a3,platform:Linux,";

// Log the mapping SDL will use and, for the R36S pad, add the full mapping when the one supplied by the
// system/PortMaster lacks the stick buttons (then R3 never reaches the game as RIGHTSTICK).
static void preparePadMapping(int index) {
    const char* name = SDL_JoystickNameForIndex(index);
    char guid[64] = {};
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof(guid));
    char* mapping = SDL_GameControllerMappingForDeviceIndex(index);
    std::printf("[NFSU2 PAD] device %d '%s' guid=%s mapping=%s\n", index, name ? name : "?", guid,
                mapping ? mapping : "(none)");
    const bool r36s = name && std::strstr(name, "GO-Super Gamepad");
    const bool hasSticks = mapping && std::strstr(mapping, "rightstick:") && std::strstr(mapping, "leftstick:");
    if (r36s && (!hasSticks || std::getenv("NFSU2_FORCE_PAD_MAPPING"))) {
        std::string m = std::string(guid) + "," + name + "," + kR36SPadMapping;
        const int r = SDL_GameControllerAddMapping(m.c_str());
        std::printf("[NFSU2 PAD] installed R36S mapping (%d): %s\n", r, m.c_str());
    }
    // Always: gamecontrollerdb.txt files the shared Anbernic GUID as the ODROID Go 2, whose layout differs.
    if (name && std::strstr(name, "RG34XX-SP") && !std::getenv("FO2_KEEP_PAD_MAPPING")) {
        std::string m = std::string(guid) + "," + name + "," + kRG34XXSPPadMapping;
        const int r = SDL_GameControllerAddMapping(m.c_str());
        std::printf("[NFSU2 PAD] installed RG34XX-SP mapping (%d): %s\n", r, m.c_str());
    }
    if (mapping) SDL_free(mapping);
}

static SDL_GameController* openPad(int index) {
    preparePadMapping(index);
    if (!SDL_IsGameController(index)) return nullptr;
    SDL_GameController* c = SDL_GameControllerOpen(index);
    if (c) {
        std::printf("Connected GameController: %s\n", SDL_GameControllerName(c));
        if (char* m = SDL_GameControllerMapping(c)) { std::printf("[NFSU2 PAD] active mapping: %s\n", m); SDL_free(m); }
        setGuestPadConnected(true);
    }
    return c;
}

// Virtual keyboard input (overlay drawn by the GLES layer, see d3d9_gles/vkbd.h)
// ---------------------------------------------------------------------------
struct PendingKey { std::chrono::steady_clock::time_point due; unsigned scan; bool down; };
static std::vector<PendingKey> g_vkbdPending;

static void vkbdTap(unsigned scan, bool withShift) {
    const auto now = std::chrono::steady_clock::now();
    // Hold long enough for the game's per-frame keyboard polling to see the press.
    if (withShift) setGuestKey(0x2a, true);
    setGuestKey(scan, true);
    g_vkbdPending.push_back({now + std::chrono::milliseconds(80), scan, false});
    if (withShift) g_vkbdPending.push_back({now + std::chrono::milliseconds(100), 0x2a, false});
}

static void vkbdFlushPending(bool all) {
    const auto now = std::chrono::steady_clock::now();
    for (auto it = g_vkbdPending.begin(); it != g_vkbdPending.end();) {
        if (all || now >= it->due) { setGuestKey(it->scan, it->down); it = g_vkbdPending.erase(it); }
        else ++it;
    }
}

static void vkbdSetVisible(bool visible) {
    vkbd::state().visible = visible;
    std::printf("[NFSU2] Virtual keyboard %s\n", visible ? "opened" : "closed");
}

// Select is also a combo modifier: Select+Start quits, Select+R3 toggles the frame counter. Its own action
// (reset car while driving) reaches the game only once no combo can follow: after it has been held for 200 ms,
// or as a short tap when it is released sooner. A combo cancels it, so the car is not reset.
struct SelectGate {
    bool held = false, sent = false, combo = false;
    std::chrono::steady_clock::time_point since{}, releaseAt{};
    bool releasePending = false;
};
static SelectGate g_select;
static bool g_quitByCombo = false;   // read by the main loop (g_running is defined further down)
static void selectSend(bool down) {
    std::printf("[NFSU2 PAD] select -> game %s\n", down ? "down" : "up");
    g_gamepad.button(SDL_CONTROLLER_BUTTON_BACK, down, fo2InRace(), padSetKey);
    publishGamepad();
}
static void selectTick() {
    const auto now = std::chrono::steady_clock::now();
    if (g_select.held && !g_select.sent && !g_select.combo && now - g_select.since >= std::chrono::milliseconds(200)) {
        selectSend(true);
        g_select.sent = true;
    }
    if (g_select.releasePending && now >= g_select.releaseAt) { selectSend(false); g_select.releasePending = false; }
}
// A/B and X/Y the other way round: FO2_SWAP_ABXY=1 (launcher, per console) until Select + L1 is pressed, which
// swaps them at once and stores the choice next to the game (swap_buttons.txt, "0" or "1").
static const char kSwapFile[] = "swap_buttons.txt";
static bool& swapAbxy() {
    static bool value = [] {
        if (FILE* f = std::fopen(kSwapFile, "r")) { const int c = std::fgetc(f); std::fclose(f); if (c == '0' || c == '1') return c == '1'; }
        const char* e = std::getenv("FO2_SWAP_ABXY");
        return e && e[0] == '1';
    }();
    return value;
}
static void toggleSwapAbxy() {
    swapAbxy() = !swapAbxy();
    g_gamepad.releaseAll(padSetKey);
    publishGamepad();
    if (FILE* f = std::fopen(kSwapFile, "w")) { std::fputc(swapAbxy() ? '1' : '0', f); std::fclose(f); }
    std::printf("[NFSU2] Buttons A/B and X/Y %s\n", swapAbxy() ? "swapped" : "as mapped");
}
// Returns true when the button belongs to the Select gate or a Select combo.
static bool selectHandleButton(uint8_t button, bool down) {
    const auto now = std::chrono::steady_clock::now();
    if (button == SDL_CONTROLLER_BUTTON_BACK) {
        if (down) { g_select.held = true; g_select.sent = false; g_select.combo = false; g_select.since = now; return true; }
        g_select.held = false;
        if (g_select.sent) selectSend(false);
        else if (!g_select.combo) {                    // a short tap: press now, release after 80 ms
            selectSend(true);
            g_select.releasePending = true;
            g_select.releaseAt = now + std::chrono::milliseconds(80);
        }
        g_select.sent = false;
        return true;
    }
    if (!g_select.held || !down) return false;
    if (button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) {  // Select + R3: frame counter (not the keyboard)
        g_select.combo = true;
        if (g_select.sent) { selectSend(false); g_select.sent = false; }
        toggleD3D9FpsCounter();
        return true;
    }
    if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {   // Select + L1: A/B and X/Y swapped, remembered
        g_select.combo = true;
        if (g_select.sent) { selectSend(false); g_select.sent = false; }
        toggleSwapAbxy();
        return true;
    }
    if (button == SDL_CONTROLLER_BUTTON_START) {       // Select + Start: quit
        g_select.combo = true;
        std::printf("[NFSU2] Hotkey Select+Start triggered. Quitting.\n");
        g_quitByCombo = true;
        return true;
    }
    return false;
}

// Returns true when the button was consumed by the virtual keyboard.
static bool vkbdHandleButton(uint8_t button, bool down) {
    vkbd::State& st = vkbd::state();
    // Only R3 toggles the keyboard (L3 is easy to press by accident while steering with the left stick).
    if (button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) {
        if (down) vkbdSetVisible(!st.visible.load());
        return true;
    }
    if (!st.visible.load()) return false;
    if (!down) return true;
    switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: vkbd::move(0, -1); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: vkbd::move(0, 1); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: vkbd::move(-1, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: vkbd::move(1, 0); break;
        case SDL_CONTROLLER_BUTTON_A: {  // South (physical B on R36S): type the selected key
            const vkbd::Key& k = vkbd::current();
            switch (k.special) {
                case vkbd::kShift: st.shift = !st.shift.load(); break;
                case vkbd::kSpace: vkbdTap(0x39, false); break;
                case vkbd::kDelete: vkbdTap(0x0E, false); break;
                case vkbd::kEnter: vkbdTap(0x1C, false); vkbdSetVisible(false); break;
                default: {
                    const bool letter = k.lower >= 'a' && k.lower <= 'z';
                    vkbdTap(k.scan, k.needsShift || (letter && st.shift.load()));
                    break;
                }
            }
            break;
        }
        case SDL_CONTROLLER_BUTTON_X: vkbdTap(0x0E, false); break;            // West: backspace
        case SDL_CONTROLLER_BUTTON_Y: st.shift = !st.shift.load(); break;      // North: shift
        case SDL_CONTROLLER_BUTTON_START: vkbdTap(0x1C, false); vkbdSetVisible(false); break;
        case SDL_CONTROLLER_BUTTON_B: vkbdSetVisible(false); break;            // East: close
        default: break;
    }
    return true;
}

// Left stick drives the keyboard cursor while it is open (edge-triggered).
static bool vkbdHandleAxis(uint8_t axis, float value) {
    if (!vkbd::state().visible.load()) return false;
    static int lastX = 0, lastY = 0;
    if (axis == SDL_CONTROLLER_AXIS_LEFTX) {
        const int d = value < -0.5f ? -1 : (value > 0.5f ? 1 : 0);
        if (d && d != lastX) vkbd::move(d, 0);
        lastX = d;
    } else if (axis == SDL_CONTROLLER_AXIS_LEFTY) {
        const int d = value < -0.5f ? -1 : (value > 0.5f ? 1 : 0);
        if (d && d != lastY) vkbd::move(0, d);
        lastY = d;
    }
    return true;
}

static void signalHandler(int sig) {
    std::printf("[NFSU2] Caught signal %d, exiting immediately.\n", sig);
    ::sync();   // killed from the system/PortMaster: get pending writes (saves, logs) onto the card first
    std::_Exit(0);
}

SDL_Window* g_window = nullptr;
std::atomic<bool> g_running{true};
GuestBootWorker g_guestWorker;

// DirectInput 8 gamepad mapping state
struct GamepadState {
    float axes[6]{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    uint32_t buttons = 0;
    int hatX = 0;
    int hatY = 0;
    bool startHeld = false;
    bool selectHeld = false;
} g_pad;

float normalizeAxis(Sint16 value) {
    if (std::abs(value) < 3200) return 0.0f; // Deadzone
    return value < 0 ? static_cast<float>(value) / 32768.0f : static_cast<float>(value) / 32767.0f;
}

void syncPadToGuest() {
    setGuestPad(g_pad.axes, g_pad.buttons, g_pad.hatX, g_pad.hatY);
}

// Convert common keys to PC DirectInput scan codes for keyboard fallback
unsigned scanFromKeycode(SDL_Keycode key) {
    switch (key) {
        case SDLK_UP: return 0xc8;
        case SDLK_DOWN: return 0xd0;
        case SDLK_LEFT: return 0xcb;
        case SDLK_RIGHT: return 0xcd;
        case SDLK_RETURN: case SDLK_KP_ENTER: return 0x1c;
        case SDLK_ESCAPE: return 0x01;
        case SDLK_SPACE: return 0x39;
        case SDLK_BACKSPACE: return 0x0e;
#if defined(__APPLE__) && !defined(FO2_IOS)
        // The PC lobby opens chat with forward Delete, absent on MacBook keyboards.
        case SDLK_F12: case SDLK_DELETE: return 0xd3;
#endif
        case SDLK_LSHIFT: case SDLK_RSHIFT: return 0x2a;
        case SDLK_LCTRL: case SDLK_RCTRL: return 0x1d;
        case SDLK_TAB: return 0x0f;
        default: {
            if (key >= SDLK_a && key <= SDLK_z) {
                static const unsigned letters[] = {
                    0x1e,0x30,0x2e,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,
                    0x32,0x31,0x18,0x19,0x10,0x13,0x1f,0x14,0x16,0x2f,0x11,0x2d,0x15,0x2c
                };
                return letters[key - SDLK_a];
            }
            if (key >= SDLK_0 && key <= SDLK_9) {
                return (key == SDLK_0) ? 0x0b : unsigned(key - SDLK_0) + 1;
            }
            return 0;
        }
    }
}

// The game's exe in a folder (any case: the SD card may hold FlatOut2.exe or FLATOUT2.EXE), or "".
std::string gameExeIn(const std::filesystem::path& dir) {
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        std::string name = e.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
        if (name == "flatout2.exe") return e.path().string();
    }
    return "";
}

std::string findGamePath(int argc, char** argv) {
    // 1. Explicit CLI argument
    if (argc > 1 && argv[1] && argv[1][0] != '-') {
        std::filesystem::path p(argv[1]);
        if (!gameExeIn(p).empty()) return p.string();
        if (std::filesystem::exists(p) && !std::filesystem::is_directory(p)) {
            return p.parent_path().string();
        }
    }
    // 2. Local gamedata folder (PortMaster standard), 3. the current directory
    if (!gameExeIn("gamedata").empty()) return "gamedata";
    if (!gameExeIn(".").empty()) return ".";
    return "gamedata";
}

} // namespace

static bool parseSize(const char* text, uint32_t& w, uint32_t& h) {
    unsigned a = 0, b = 0;
    if (!text || std::sscanf(text, "%ux%u", &a, &b) != 2 || a < 320 || b < 240 || a > 8192 || b > 8192) return false;
    w = a; h = b;
    return true;
}

// Screen and render size for whatever handheld this runs on (call after SDL_Init(VIDEO)):
//   screen  = the panel's current mode (KMSDRM: the native mode), or NFSU2_SCREEN=WxH.
//   NFSU2_ROTATE=90|270: the panel is mounted rotated; the image is turned to match (auto: 90 for a
//   portrait panel).
//   render  = what the game draws at. NFSU2_ASPECT=auto (default): the screen's own aspect when it is
//   4:3 or wider (widescreen FOV and HUD), 4:3 with bars on narrower screens (e.g. 1:1). NFSU2_ASPECT=4:3:
//   always 4:3 (pillarbox on wide screens). NFSU2_RENDER_SCALE=0.5..1 renders below the panel resolution
//   (scaled up; saves GPU time on big panels). NFSU2_RENDER=WxH sets the render size directly.
static void chooseResolution(R36SHostConfig& config) {
    uint32_t sw = R36S_SCREEN_WIDTH, sh = R36S_SCREEN_HEIGHT;
    SDL_DisplayMode mode{};
    if (parseSize(std::getenv("NFSU2_SCREEN"), sw, sh)) {
    } else if (SDL_GetCurrentDisplayMode(0, &mode) == 0 && mode.w >= 320 && mode.h >= 240) {
        sw = static_cast<uint32_t>(mode.w); sh = static_cast<uint32_t>(mode.h);
    } else if (SDL_GetDesktopDisplayMode(0, &mode) == 0 && mode.w >= 320 && mode.h >= 240) {
        sw = static_cast<uint32_t>(mode.w); sh = static_cast<uint32_t>(mode.h);
    }
    config.screenWidth = sw; config.screenHeight = sh;
    const char* rotEnv = std::getenv("NFSU2_ROTATE");
    config.rotation = rotEnv ? static_cast<uint32_t>(std::atoi(rotEnv)) : (sh > sw ? 90u : 0u);
    if (config.rotation != 90 && config.rotation != 270) config.rotation = 0;
    // The screen as the player holds it.
    // FlatOut 2 renders at any mode the adapter lists: the panel's own 720x480 by default, so nothing is
    // scaled. FO2_RENDER=WxH changes it (e.g. 640x480 for a 4:3 picture with bars).
    uint32_t rw = 720, rh = 480;
    parseSize(std::getenv("FO2_RENDER"), rw, rh);
    config.targetWidth = rw; config.targetHeight = rh;
    config.widescreen = false;   // NFSU2's widescreen fix does not apply to this game
}

extern "C" void nfsInstallCrashHandler();   // guest_runtime.cpp
extern "C" void d3d9AddNotice(const char* text, uint32_t rgba, int seconds);   // d3d9_gles.cpp
#ifdef FO2_METAL
extern int fo2CheckMetalMemoryCPU();
#endif
#ifdef FO2_IOS
#include "ios_host.h"
int fo2HostMain(int argc, char** argv) {
#else
int main(int argc, char** argv) {
#endif
    // The port's version: "--version" prints it (the launcher's update check), and the game shows it for its first
    // seconds, with the update the launcher found (FO2_UPDATE_AVAILABLE=<tag>). FO2_PORT_VERSION_TEST replaces it (tests).
    const char* versionTest = std::getenv("FO2_PORT_VERSION_TEST");
    const std::string version = versionTest && *versionTest ? versionTest : FO2_PORT_VERSION;
    if (argc > 1 && std::string(argv[1]) == "--version") { std::printf("%s\n", version.c_str()); return 0; }
    std::printf("[NFSU2] FlatOut 2 ARM64 port v%s\n", version.c_str());
    d3d9AddNotice(("FlatOut 2 ARM64 port v" + version).c_str(), 0xE8E8E8FFu, 10);
    if (const char* update = std::getenv("FO2_UPDATE_AVAILABLE"); update && *update)
        d3d9AddNotice((std::string("Update available: ") + update + " - github.com/badcats72/flatout2-portmaster/releases").c_str(), 0x70F070FFu, 15);
#ifdef FO2_METAL
    try {
#ifdef FO2_PRODUCTION
        const bool ssr = fo2render::reflectionMode() == fo2render::ReflectionMode::SSR;
        setenv("FO2_DEBUG_VIEW", ssr ? "ssr" : "off", 1);
        setenv("FO2_WATER_LEGACY_CUBE", ssr ? "0" : "1", 1);
        for (const char* key : {"FO2_RT_LIVE_DIAGNOSTIC", "FO2_RT_GEOMETRY_CAPTURE", "FO2_RT_WATER_CAPTURE"})
            unsetenv(key);
        if (argc>1 && std::strncmp(argv[1],"--metal-",8)==0 && std::strstr(argv[1],"raytracing")) {
            std::fprintf(stderr,"Ray tracing requires a developer build.\n");
            return 2;
        }
#elif !defined(FO2_IOS)
        if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-water")==0)return fo2render::checkMetalWaterTrace();
        if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing")==0)return fo2render::checkMetalRayTracing();
        if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-cpu")==0)return fo2render::checkMetalRayTracing(false);
        if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-scene")==0)return fo2render::checkMetalRayTracingScene(argc>2?argv[2]:nullptr);
        if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-scene-cpu")==0)return fo2render::checkMetalRayTracingScene(argc>2?argv[2]:nullptr,false);
        if(argc>1 && std::strcmp(argv[1],"--metal-replay-raytracing")==0)return fo2render::replayTraceMismatch(argc>2?argv[2]:nullptr);
#endif
        if(argc>1 && std::strcmp(argv[1],"--metal-check-memory")==0)return fo2CheckMetalMemoryCPU();
        if(argc>1 && std::strcmp(argv[1],"--metal-check")==0)return fo2render::checkMetalRenderer();
        if(argc>1 && std::strcmp(argv[1],"--metal-check-shaders")==0)return fo2render::checkMetalShaders(argc>2?argv[2]:nullptr,false);
        if(argc>1 && std::strcmp(argv[1],"--metal-compile-shaders")==0)return fo2render::checkMetalShaders(argc>2?argv[2]:nullptr,true);
    }catch(const std::exception& e){std::fprintf(stderr,"[Metal check] %s\n",e.what());return 1;}
#endif
    // Line-buffered logs: the launcher pipes them to log.txt, and a hang must not swallow the last lines.
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IOLBF, 0);
    std::printf("[FO2 HOST] pid=%d; startup timing trace=%s\n",int(getpid()),std::getenv("FO2_STARTUP_TRACE")?std::getenv("FO2_STARTUP_TRACE"):"0");
    R36SHostConfig config;
    config.gameDir = findGamePath(argc, argv);
    if (const char* envLang = std::getenv("NFSU2_LANG")) {
        if (envLang[0]) config.language = envLang;
    }

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--windowed") config.fullscreen = false;
        else if (arg == "--cap30") config.frameLimit = 30;
        else if (arg == "--cap60") config.frameLimit = 60;
        else if (arg.rfind("--cap=", 0) == 0) config.frameLimit = static_cast<uint32_t>(std::atoi(arg.c_str() + 6));
        else if (arg == "--auto-advance") config.autoAdvance = true;
        else if (arg.rfind("--lang=", 0) == 0) config.language = arg.substr(7);
    }

    const std::string scenarioName = std::getenv("FO2_TEST_SCENARIO") ? std::getenv("FO2_TEST_SCENARIO") : "manual";
    if(scenarioName!="manual"&&scenarioName!="auto-race"){
        std::fprintf(stderr,"Unknown test scenario: %s\n",scenarioName.c_str());return 2;
    }
#ifdef FO2_METAL
    try { fo2render::parseDebugView(std::getenv("FO2_DEBUG_VIEW")); }
    catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 2;}
#endif
    const std::string testLevel=std::getenv("FO2_TEST_LEVEL")?std::getenv("FO2_TEST_LEVEL"):"";
    const bool stuntLevel=testLevel=="stone-skipping";
    if(!testLevel.empty()&&((!stuntLevel&&testLevel!="water-canal"&&testLevel!="water-derby")||scenarioName!="auto-race")){
        std::fprintf(stderr,"Water test level requires the isolated auto-race scenario\n");return 2;
    }
    if(!testLevel.empty()){
#ifdef FO2_METAL
        auto view=fo2render::parseDebugView(std::getenv("FO2_DEBUG_VIEW"));
        bool standardScene=(testLevel=="water-derby"||stuntLevel)&&view==fo2render::DebugView::Off&&
            std::string(std::getenv("FO2_REFLECTION_MODE")?std::getenv("FO2_REFLECTION_MODE"):"")=="standard";
        if(!standardScene&&((view!=fo2render::DebugView::SSR&&view!=fo2render::DebugView::SSRMask)||
            (std::getenv("FO2_SSR_MATERIALS")&&std::string(std::getenv("FO2_SSR_MATERIALS"))=="0"))){
            std::fprintf(stderr,"Water test level requires SSR material capture\n");return 2;
        }
#else
        std::fprintf(stderr,"Water test level requires the Metal renderer\n");return 2;
#endif
        const char* session=std::getenv("FO2_METAL_SESSION_DIR");
        if(!session||std::filesystem::weakly_canonical(std::filesystem::path(session)/"gamedata")!=std::filesystem::weakly_canonical(config.gameDir)){
            std::fprintf(stderr,"Water test level may only run with a per-session copy of gamedata\n");return 2;
        }
    }
    const char* sceneEnv=std::getenv("FO2_TEST_SCENE");const bool sceneMode=sceneEnv&&std::string(sceneEnv)=="derby-puddle";
    const bool stuntScene=sceneEnv&&std::string(sceneEnv)=="stone-skipping";
    if(stuntLevel!=stuntScene||(sceneEnv&&*sceneEnv&&!stuntScene&&(!sceneMode||testLevel!="water-derby"))){
        std::fprintf(stderr,"Test scene and isolated level do not match\n");return 2;
    }
    fo2test::RaceScenario autoScenario(scenarioName=="auto-race",!testLevel.empty(),sceneMode||stuntScene
#ifdef FO2_IOS
        ,14
#endif
    );
    if(autoScenario.enabled())config.autoAdvance=false;
    int scenarioExitCode=0;
    auto writeScenario=[&](const char* state,uint32_t frame,double elapsed){
        std::printf("[FO2 SCENARIO] %s frame=%u elapsed=%.2f steps=%u\n",state,frame,elapsed,autoScenario.step());
        if(const char* path=std::getenv("FO2_SCENARIO_STATUS")){
            std::ofstream file(path);
            file << "{\"state\":\"" << state << "\",\"frame\":" << frame
                 << ",\"elapsed\":" << elapsed << ",\"steps\":" << autoScenario.step()
                 << ",\"test_level\":\"" << (testLevel.empty()?"default":testLevel) << "\",\"water_ready\":"
                 << (testLevel=="water-canal"&&std::strcmp(state,"ready")==0?"true":"false")
                 << ",\"scene_layout_verified\":" << (sceneMode&&fo2TestSceneReady()?"true":"false") << "}\n";
        }
    };

    std::signal(SIGTERM, signalHandler);
    std::signal(SIGINT, signalHandler);

    std::printf("====================================================\n");
    std::printf(" FlatOut 2 - recompiled, ARM64 \n");
