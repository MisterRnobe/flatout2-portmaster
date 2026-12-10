#pragma once
#include "ios_touch_icons.h"
#include <vector>

namespace fo2ios {
enum class TouchMode { Menu, Pause, Race, StuntDriving, StuntFlight };
const char* touchModeKey(TouchMode mode);

struct TouchControl {
    NSString* title;
    TouchIcon icon;
    unsigned scan;
    CGRect defaultFrame;
};
CGRect touchArea(CGRect bounds, UIEdgeInsets insets);
std::vector<TouchControl> touchControls(TouchMode mode, CGRect area);
CGRect touchFrame(TouchMode mode, const TouchControl& control, CGRect area);
bool autoHideTouchControls();
UIView* touchLayoutEditor(CGRect frame, void (^close)(bool saved));
}
