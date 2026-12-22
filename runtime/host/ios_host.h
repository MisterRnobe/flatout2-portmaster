#pragma once
struct SDL_Window;
void fo2IOSAttachControls(SDL_Window* window, bool gamepadConnected);
void fo2IOSTick(bool gamepadConnected);
void fo2IOSPadKey(unsigned scan,bool down);
void fo2IOSKeyboardKey(unsigned scan, bool down);
bool fo2IOSEditingTouchLayout();
#ifdef FO2_GLES2
bool fo2IOSNoOverlays();
#endif
