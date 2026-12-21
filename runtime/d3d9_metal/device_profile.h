#pragma once
#include "../render/capabilities.h"

namespace fo2metal {
// Use the legacy policy for a player built to run on iOS 12.
#if defined(FO2_IOS) && defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ < 130000
inline constexpr auto profile = fo2render::RenderProfile::LegacyMetal;
#else
inline constexpr auto profile = fo2render::RenderProfile::ModernMetal;
#endif
inline constexpr auto limits = fo2render::profileLimits(profile);
}
