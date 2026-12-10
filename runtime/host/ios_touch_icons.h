#pragma once
#import <UIKit/UIKit.h>

namespace fo2ios {
enum class TouchIcon { Left, Right, Up, Down, Enter, Escape, Nitro, Reset, Pause, Ragdoll, Count };
void loadTouchIcons(const char* archivePath);
void applyTouchIcon(UIButton* button, TouchIcon icon, NSString* title);
}
