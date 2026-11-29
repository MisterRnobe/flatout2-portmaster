#pragma once
struct SDL_Window;
void fo2IOSAttachControls(SDL_Window* window);
void fo2IOSTick();
void fo2IOSPadKey(unsigned scan,bool down);
bool fo2IOSEditingTouchLayout();
