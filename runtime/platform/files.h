#pragma once
#if defined(FO2_POSIX_FILES) || (defined(FO2_IOS) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ < 130000)
#include "posix_files.h"
#else
#include <filesystem>
namespace fo2fs = std::filesystem;
#endif
