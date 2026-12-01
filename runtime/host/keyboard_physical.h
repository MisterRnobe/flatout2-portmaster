#pragma once
#include <SDL_keyboard.h>
// DirectInput binds physical PC keys. SDL's symbol changes with the active
// layout (for example W becomes Cyrillic ц); its scancode does not.
inline SDL_Keycode physicalGameKey(const SDL_Keysym& key){
    if(key.scancode>=SDL_SCANCODE_A&&key.scancode<=SDL_SCANCODE_Z)
      return SDLK_a+(key.scancode-SDL_SCANCODE_A);
    if(key.scancode>=SDL_SCANCODE_1&&key.scancode<=SDL_SCANCODE_9)
      return SDLK_1+(key.scancode-SDL_SCANCODE_1);
    if(key.scancode==SDL_SCANCODE_0)return SDLK_0;
    return key.sym;
}
