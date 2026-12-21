#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ < 130000
#include <cerrno>
#include <string>
#include <sys/stat.h>
#else
#include <filesystem>
#include <fstream>
#endif
namespace fo2render {
inline uint64_t shaderHash(const void *data, size_t length) {
  uint64_t h = 14695981039346656037ull;
  for (size_t i = 0; i < length; ++i)
    h = (h ^ static_cast<const uint8_t *>(data)[i]) * 1099511628211ull;
  return h;
}
inline void captureShader(const void *bytes, size_t length) {
  const char *directory = std::getenv("FO2_SHADER_CAPTURE");
  if (!directory || !*directory)
    return;
  char name[40];
  std::snprintf(name, sizeof name, "%016llx.bin",
                static_cast<unsigned long long>(shaderHash(bytes, length)));
#if defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ < 130000
  // Older iOS runtimes lack the C++ filesystem library.
  std::string path(directory);
  if (path.back() != '/') path += '/';
  for (size_t i = 1; i < path.size(); ++i) {
    if (path[i] == '/' && mkdir(path.substr(0, i).c_str(), 0755) && errno != EEXIST)
      return;
  }
  path += name;
  if (auto* file = std::fopen(path.c_str(), "wbx")) {
    const bool complete = std::fwrite(bytes, 1, length, file) == length;
    if (std::fclose(file) || !complete) std::remove(path.c_str());
  }
#else
  std::error_code error;
  std::filesystem::create_directories(directory, error);
  auto path = std::filesystem::path(directory) / name;
  if (std::filesystem::exists(path))
    return;
  std::ofstream f(path, std::ios::binary);
  f.write(static_cast<const char *>(bytes), length);
#endif
}
} // namespace fo2render
