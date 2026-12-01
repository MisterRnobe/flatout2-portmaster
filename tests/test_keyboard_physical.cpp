#include "../runtime/host/keyboard_physical.h"
#include <cassert>
#include <cstdio>
int main(){
    SDL_Keysym key{};key.scancode=SDL_SCANCODE_W;key.sym=0x0446;
    assert(physicalGameKey(key)==SDLK_w);
    key.sym=SDLK_w;assert(physicalGameKey(key)==SDLK_w);
    key.scancode=SDL_SCANCODE_A;key.sym=0x0444;assert(physicalGameKey(key)==SDLK_a);
    key.scancode=SDL_SCANCODE_2;key.sym='@';assert(physicalGameKey(key)==SDLK_2);
    key.scancode=SDL_SCANCODE_0;key.sym=')';assert(physicalGameKey(key)==SDLK_0);
    key.scancode=SDL_SCANCODE_UP;key.sym=SDLK_UP;assert(physicalGameKey(key)==SDLK_UP);
    key.scancode=SDL_SCANCODE_UNKNOWN;key.sym=SDLK_RETURN;assert(physicalGameKey(key)==SDLK_RETURN);
    std::puts("Physical game keyboard layout checks passed");
}
