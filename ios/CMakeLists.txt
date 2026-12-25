cmake_minimum_required(VERSION 3.24)
project(FlatOut2IOS LANGUAGES C CXX OBJC OBJCXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  message(FATAL_ERROR "Configure with -DCMAKE_SYSTEM_NAME=iOS; desktop objects are forbidden")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)
set(ROOT "${CMAKE_CURRENT_LIST_DIR}/..")
get_filename_component(ROOT "${ROOT}" ABSOLUTE)
set(RT "${ROOT}/runtime")
set(SDK "${RT}/sdk/include")
set(GEN "${ROOT}/work/gen")
set(FO2_GUEST_BASE "0x7000000000" CACHE STRING "Fixed base shared by every host/guest translation unit")
include("${CMAKE_CURRENT_LIST_DIR}/Renderer.cmake")
option(FO2_IPAD4_RENDERER_ONLY "Build the armv7 GLES2 renderer components without the player" OFF)
if(FO2_IPAD4_RENDERER_ONLY AND NOT FO2_GLES2_PRESENTATION_SOURCES)
  message(FATAL_ERROR "FO2_IPAD4_RENDERER_ONLY requires an armv7 iOS device build")
endif()
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES ${FO2_SDL_GLES} CACHE BOOL "" FORCE)
set(SDL_RENDER_METAL OFF CACHE BOOL "" FORCE)
set(SDL_METAL ${FO2_SDL_METAL} CACHE BOOL "" FORCE)
add_subdirectory("${ROOT}/work/ios/SDL" "sdl")
if(FO2_IPAD4_RENDERER_ONLY)
  if(NOT CMAKE_OSX_DEPLOYMENT_TARGET VERSION_EQUAL 10.0 OR CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    message(FATAL_ERROR "The iPad 4 renderer requires the iOS 10 device profile")
  endif()
  add_library(fo2_ipad4_renderer STATIC ${FO2_GLES2_PRESENTATION_SOURCES}
      "${RT}/host/display.cpp" "${RT}/host/frame_stats.cpp" "${RT}/guest/state_input.cpp"
      "${RT}/guest/session.cpp" "${RT}/guest/command_stream.cpp" "${RT}/render/command_consumer.cpp")
  target_compile_definitions(fo2_ipad4_renderer PRIVATE ${FO2_BACKEND_DEFINES}
      FO2_IOS FO2_NO_GRAPHICS_FIXTURES FO2_NATIVE_ONLY FO2_PRODUCTION FO2_DIRECT_MODELS
      NFS_R36S FO2_RENDER_HOST NFS_PARALLEL_GUEST)
  target_compile_options(fo2_ipad4_renderer PRIVATE
      $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc> -Werror=unguarded-availability-new)
  target_link_libraries(fo2_ipad4_renderer PRIVATE SDL2::SDL2-static
      ${FO2_BACKEND_LIBS} "-framework UIKit" "-framework QuartzCore")
  return()
endif()
option(FO2_EXTENDED_MEMORY "Request extended addressing/increased memory capabilities" OFF)
if(FO2_EXTENDED_MEMORY)
  set(IOS_ENTITLEMENTS "${CMAKE_CURRENT_LIST_DIR}/FlatOut2.entitlements")
else()
  set(IOS_ENTITLEMENTS "${CMAKE_CURRENT_LIST_DIR}/FlatOut2.standard.entitlements")
endif()
set(COMMON_DEFINES FO2_DIRECT_MODELS ${FO2_MEMORY_DEFINES} RECOMP_TLS=__thread
    RECOMP_TLS_STRUCT RECOMP_STRICT_ICALL RECOMP_X87_WINDOW)
file(GLOB GUEST CONFIGURE_DEPENDS "${GEN}/recomp_*.c")
if(NOT GUEST)
  message(FATAL_ERROR "Private generated guest C is missing")
endif()
# Keep the prepared lifted sources intact. Add observers only to the iOS copy.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(GUEST_HOOK_SCRIPT "${ROOT}/scripts/observe_ios_guest.py")
foreach(UNIT recomp_0004.c recomp_0010.c recomp_0012.c recomp_0013.c recomp_0014.c)
  set(INPUT "${GEN}/${UNIT}")
  set(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/observed/${UNIT}")
  add_custom_command(OUTPUT "${OUTPUT}"
    COMMAND "${Python3_EXECUTABLE}" "${GUEST_HOOK_SCRIPT}" "${INPUT}" "${OUTPUT}"
    DEPENDS "${GUEST_HOOK_SCRIPT}" "${INPUT}"
    VERBATIM)
  list(REMOVE_ITEM GUEST "${INPUT}")
  list(APPEND GUEST "${OUTPUT}")
endforeach()
set(MODEL_SCRIPT "${ROOT}/scripts/model_calls.py")
set(MODEL_INPUT "${GEN}/recomp_0023.c")
set(MODEL_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/observed/recomp_0023.c")
set(MODEL_GENERATOR "${MODEL_SCRIPT}")
set(MODEL_DEPS "${MODEL_SCRIPT}")
if(FO2_GLES2_PRESENTATION_SOURCES)
  set(MODEL_GENERATOR "${ROOT}/scripts/ipad4_quad.py")
  list(APPEND MODEL_DEPS "${MODEL_GENERATOR}" "${ROOT}/scripts/ipad4_effect6.py")
  set_source_files_properties("${MODEL_OUTPUT}" PROPERTIES INCLUDE_DIRECTORIES "${RT}/guest")
endif()
add_custom_command(OUTPUT "${MODEL_OUTPUT}"
  COMMAND "${Python3_EXECUTABLE}" "${MODEL_GENERATOR}" "${MODEL_INPUT}" "${MODEL_OUTPUT}"
  DEPENDS ${MODEL_DEPS} "${MODEL_INPUT}"
  VERBATIM)
list(REMOVE_ITEM GUEST "${MODEL_INPUT}")
list(APPEND GUEST "${MODEL_OUTPUT}")
set(MATERIAL_SCRIPT "${ROOT}/scripts/material_calls.py")
set(MATERIAL_INPUT "${GEN}/recomp_0024.c")
set(MATERIAL_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/observed/recomp_0024.c")
add_custom_command(OUTPUT "${MATERIAL_OUTPUT}"
  COMMAND "${Python3_EXECUTABLE}" "${MATERIAL_SCRIPT}" "${MATERIAL_INPUT}" "${MATERIAL_OUTPUT}"
  DEPENDS "${MATERIAL_SCRIPT}" "${MATERIAL_INPUT}"
  VERBATIM)
list(REMOVE_ITEM GUEST "${MATERIAL_INPUT}")
list(APPEND GUEST "${MATERIAL_OUTPUT}")
if(FO2_GLES2_PRESENTATION_SOURCES)
  foreach(UNIT recomp_0001.c recomp_0021.c)
    set(WHEEL_INPUT "${GEN}/${UNIT}")
    set(WHEEL_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/collision/${UNIT}")
    set(WHEEL_SCRIPT "${ROOT}/scripts/ipad4_wheel_lift.py")
    add_custom_command(OUTPUT "${WHEEL_OUTPUT}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/collision"
      COMMAND "${Python3_EXECUTABLE}" "${WHEEL_SCRIPT}" "${WHEEL_INPUT}" "${WHEEL_OUTPUT}"
      DEPENDS "${WHEEL_SCRIPT}" "${WHEEL_INPUT}"
      VERBATIM)
    set_source_files_properties("${WHEEL_OUTPUT}" PROPERTIES COMPILE_OPTIONS "-include;${RT}/guest/wheel_audit.h")
    list(REMOVE_ITEM GUEST "${WHEEL_INPUT}")
    list(APPEND GUEST "${WHEEL_OUTPUT}")
  endforeach()
  set(CLIP_INPUT "${GEN}/recomp_0022.c")
  set(CLIP_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/collision/recomp_0022.c")
  set(CLIP_SCRIPT "${ROOT}/scripts/ipad4_clip.py")
  add_custom_command(OUTPUT "${CLIP_OUTPUT}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/collision"
    COMMAND "${Python3_EXECUTABLE}" "${CLIP_SCRIPT}" "${CLIP_INPUT}" "${CLIP_OUTPUT}"
    DEPENDS "${CLIP_SCRIPT}" "${CLIP_INPUT}"
    VERBATIM)
  set_source_files_properties("${CLIP_OUTPUT}" PROPERTIES COMPILE_OPTIONS "-include;${RT}/guest/triangle_audit.h")
  list(REMOVE_ITEM GUEST "${CLIP_INPUT}")
  list(APPEND GUEST "${CLIP_OUTPUT}")
  # Both sub_004375F0 and sub_004492E0 access packed race records.
  foreach(UNIT recomp_0002.c recomp_0003.c)
    set(PACKED_INPUT "${GEN}/${UNIT}")
    set(PACKED_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/packed/${UNIT}")
    set(PACKED_SCRIPT "${ROOT}/scripts/ipad4_packed.py")
    add_custom_command(OUTPUT "${PACKED_OUTPUT}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/packed"
      COMMAND "${Python3_EXECUTABLE}" "${PACKED_SCRIPT}" "${PACKED_INPUT}" "${PACKED_OUTPUT}"
      DEPENDS "${PACKED_SCRIPT}" "${PACKED_INPUT}"
      VERBATIM)
    list(REMOVE_ITEM GUEST "${PACKED_INPUT}")
    list(APPEND GUEST "${PACKED_OUTPUT}")
  endforeach()
endif()
add_library(fo2_guest STATIC ${GUEST})
target_compile_definitions(fo2_guest PRIVATE ${COMMON_DEFINES} RECOMP_LOCAL_REGS
    RECOMP_MEM_QUAL= NFS_X87_LOCAL FO2_STATE_HOOKS=1)
target_compile_options(fo2_guest PRIVATE -O2 -fno-strict-aliasing -ffp-contract=off
    -fno-math-errno -fno-stack-protector -w -fwrapv -fexceptions -g0
    -fvisibility=hidden -include "${RT}/guest/arm64_guest.h")
foreach(SOURCE IN LISTS GUEST)
  get_filename_component(NAME "${SOURCE}" NAME)
  if(NAME STREQUAL "recomp_0010.c" OR NAME STREQUAL "recomp_0020.c" OR NAME STREQUAL "recomp_0022.c" OR NAME STREQUAL "recomp_0023.c")
    set_source_files_properties("${SOURCE}" PROPERTIES COMPILE_DEFINITIONS "NFS_X87_LW;FO2_RT_SCENE_OBSERVER=1")
  else()
    set_source_files_properties("${SOURCE}" PROPERTIES COMPILE_DEFINITIONS NFS_X87_LW)
  endif()
  if(FO2_SDL_GLES AND NAME MATCHES "^recomp_(0006|0010|0022|0023)[.]c$")
    set_property(SOURCE "${SOURCE}" APPEND PROPERTY COMPILE_OPTIONS "-include" "${RT}/guest/ipad4_pipeline.h")
  endif()
  if(NAME STREQUAL "recomp_0023.c" OR NAME STREQUAL "recomp_0024.c")
    set_property(SOURCE "${SOURCE}" APPEND PROPERTY COMPILE_DEFINITIONS FO2_SPRITE_BATCHES=1)
  endif()
endforeach()
target_include_directories(fo2_guest PRIVATE "${ROOT}/work/ios/include" "${SDK}/recomp32" "${GEN}")
add_executable(FlatOut2 MACOSX_BUNDLE
    "${RT}/host/ios_host.mm" "${RT}/host/ios_touch_layout.mm" "${RT}/host/ios_touch_icons.mm" "${RT}/host/main.cpp"
    "${RT}/host/display.cpp" "${RT}/guest/session.cpp" "${RT}/guest/images.cpp"
    "${RT}/guest/geometry.cpp" "${RT}/guest/registers.cpp" "${RT}/guest/state_input.cpp"
    "${RT}/host/thread_stats.cpp" "${RT}/host/frame_stats.cpp"
    "${RT}/guest/guest_runtime.cpp" "${RT}/guest/command_stream.cpp" "${RT}/render/command_consumer.cpp"
    "${RT}/native/port_native.c" "${RT}/native/fo2_video.c"
    ${FO2_BACKEND_SOURCES})
option(FO2_IPAD4_SWIFT "Target the A6X Swift CPU for iPad 4 only (requires armv7s hardware)" OFF)
if(FO2_IPAD4_SWIFT)
  if(NOT FO2_SDL_GLES OR NOT CMAKE_OSX_ARCHITECTURES STREQUAL "armv7")
    message(FATAL_ERROR "FO2_IPAD4_SWIFT requires the armv7 GLES2 player")
  endif()
  # Keep the armv7 ABI for the existing launcher, SDL and VP3 archives.
  target_compile_options(fo2_guest PRIVATE -mcpu=swift)
  target_compile_options(FlatOut2 PRIVATE -mcpu=swift)
endif()
set_target_properties(FlatOut2 PROPERTIES XCODE_ATTRIBUTE_LD_GENERATE_MAP_FILE YES
    XCODE_ATTRIBUTE_LD_MAP_FILE_PATH "$(TARGET_BUILD_DIR)/FlatOut2.map")
target_compile_definitions(FlatOut2 PRIVATE ${COMMON_DEFINES}
    ${FO2_BACKEND_DEFINES} FO2_IOS FO2_NO_GRAPHICS_FIXTURES FO2_NATIVE_ONLY FO2_PRODUCTION FO2_STATIC_VP3 NFS_PARALLEL_GUEST NFS_R36S FO2_RENDER_HOST NFS_SDL_AUDIO)
target_compile_options(FlatOut2 PRIVATE -O2 -gline-tables-only -fno-strict-aliasing -ffp-contract=off
    -D_DARWIN_C_SOURCE -include "${RT}/host/macos_compat.h")
if(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS 13)
  # Recompilation globals are weak definitions in both the generated code
  # and its host providers. The legacy linker needs identical visibility.
  target_compile_options(FlatOut2 PRIVATE -fvisibility=hidden)
endif()
# Xcode's per-language generator expressions do not reliably emit ARC for .mm
# sources. These explicit source settings are required by the Metal ownership ABI.
set_source_files_properties("${RT}/host/ios_host.mm" "${RT}/host/ios_touch_layout.mm" "${RT}/host/ios_touch_icons.mm"
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
foreach(source IN LISTS FO2_BACKEND_SOURCES)
  if(source MATCHES "[.]mm$")
    set_source_files_properties("${source}" PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  endif()
endforeach()
target_include_directories(FlatOut2 PRIVATE "${RT}/host" "${RT}/guest"
    "${RT}/native" "${ROOT}/work/ios/include"
    "${SDK}/recomp32" "${SDK}/win32hle" "${SDK}" "${GEN}")
# The compatibility SDK also vendors Linux SDL headers. Always select the
# headers/configuration of the SDL library built for this exact iOS SDK.
target_include_directories(FlatOut2 BEFORE PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/sdl/include-config-$<LOWER_CASE:$<CONFIG>>"
    "${CMAKE_CURRENT_BINARY_DIR}/sdl/include-config-$<LOWER_CASE:$<CONFIG>>/SDL2"
    "${CMAKE_CURRENT_BINARY_DIR}/sdl/include"
    "${CMAKE_CURRENT_BINARY_DIR}/sdl/include/SDL2")
target_link_libraries(FlatOut2 PRIVATE fo2_guest SDL2::SDL2main SDL2::SDL2-static
    ${FO2_BACKEND_LIBS} "-framework Foundation" "-framework QuartzCore"
    "-framework UIKit" "-framework AVFoundation" "-framework CoreGraphics" "-framework GameController" z)
set(VIDEO "${CMAKE_CURRENT_BINARY_DIR}/video/install" CACHE PATH "Target VP3 installation")
target_include_directories(FlatOut2 PRIVATE "${VIDEO}/include")
target_link_libraries(FlatOut2 PRIVATE "${VIDEO}/lib/libavcodec.a" "${VIDEO}/lib/libavutil.a")
configure_file("${ROOT}/work/ios/SDL/LICENSE.txt" "${CMAKE_CURRENT_BINARY_DIR}/SDL2-license.txt" COPYONLY)
configure_file("${ROOT}/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/Port-license.txt" COPYONLY)
set(LICENSES "${CMAKE_CURRENT_BINARY_DIR}/SDL2-license.txt"
    "${CMAKE_CURRENT_BINARY_DIR}/Port-license.txt" "${ROOT}/THIRD_PARTY_NOTICES.md")
if(EXISTS "${VIDEO}/FFmpeg-license.txt")
  list(APPEND LICENSES "${VIDEO}/FFmpeg-license.txt")
endif()
set_source_files_properties(${LICENSES} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/licenses")
target_sources(FlatOut2 PRIVATE ${LICENSES})
file(GLOB LOCALIZED_STRINGS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Resources/*.lproj/Localizable.strings")
if(CMAKE_GENERATOR STREQUAL "Xcode")
  set_source_files_properties(${LOCALIZED_STRINGS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
else()
  # Ninja needs a distinct destination for each Localizable.strings file.
  foreach(strings IN LISTS LOCALIZED_STRINGS)
    get_filename_component(locale_dir "${strings}" DIRECTORY)
    get_filename_component(locale "${locale_dir}" NAME)
    set_source_files_properties("${strings}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/${locale}")
  endforeach()
endif()
target_sources(FlatOut2 PRIVATE ${LOCALIZED_STRINGS})
set(FO2_BUNDLE_ID "com.misterrnobe.flatout2.ios" CACHE STRING "Personal bundle identifier")
set(FO2_TEAM "" CACHE STRING "Apple development team")
set_target_properties(FlatOut2 PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/Info.plist"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${FO2_BUNDLE_ID}"
    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${FO2_TEAM}"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED YES
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${IOS_ENTITLEMENTS}"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_ENABLE_BITCODE NO
    XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks"
    XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT dwarf-with-dsym)
set_target_properties(FlatOut2 PROPERTIES XCODE_ATTRIBUTE_GCC_GENERATE_DEBUGGING_SYMBOLS YES)
set(FO2_APP_ICON_CATALOG "" CACHE PATH "Optional local icon catalog generated from the game executable")
if(FO2_APP_ICON_CATALOG AND CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS 13)
  # Xcode 13 actool expects an older CoreSimulator. Compile only the
  # catalog with the host tool, keeping the target deployment floor.
  set(icon_dir "${CMAKE_CURRENT_BINARY_DIR}/LegacyIcons")
  file(MAKE_DIRECTORY "${icon_dir}")
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=DEVELOPER_DIR --unset=SDKROOT
      /usr/bin/xcrun actool "${FO2_APP_ICON_CATALOG}" --compile "${icon_dir}"
      --app-icon AppIcon --output-partial-info-plist "${icon_dir}/partial.plist"
      --platform iphoneos --minimum-deployment-target "${CMAKE_OSX_DEPLOYMENT_TARGET}"
      --target-device iphone --target-device ipad
      COMMAND_ERROR_IS_FATAL ANY)
  set(legacy_info "${CMAKE_CURRENT_BINARY_DIR}/LegacyInfo.plist")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/Info.plist" "${legacy_info}" COPYONLY)
  execute_process(COMMAND /usr/libexec/PlistBuddy -c "Merge partial.plist" "${legacy_info}"
      WORKING_DIRECTORY "${icon_dir}" COMMAND_ERROR_IS_FATAL ANY)
  set_target_properties(FlatOut2 PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${legacy_info}")
  foreach(icon Assets.car AppIcon60x60@2x.png AppIcon76x76@2x~ipad.png)
    set_source_files_properties("${icon_dir}/${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(FlatOut2 PRIVATE "${icon_dir}/${icon}")
  endforeach()
elseif(FO2_APP_ICON_CATALOG)
  set_source_files_properties("${FO2_APP_ICON_CATALOG}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(FlatOut2 PRIVATE "${FO2_APP_ICON_CATALOG}")
  set_target_properties(FlatOut2 PROPERTIES XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon)
endif()
set(FO2_IPA_BUILD_DIR "" CACHE PATH "Product directory for the full IPA")
if(FO2_IPA_BUILD_DIR)
  set_target_properties(FlatOut2 PROPERTIES XCODE_ATTRIBUTE_CONFIGURATION_BUILD_DIR "${FO2_IPA_BUILD_DIR}")
endif()
set(FO2_BUNDLED_GAME_FILES "" CACHE STRING "Private game files bundled with the app")
if(FO2_BUNDLED_GAME_FILES)
  set_source_files_properties(${FO2_BUNDLED_GAME_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/gamedata")
  target_sources(FlatOut2 PRIVATE ${FO2_BUNDLED_GAME_FILES})
endif()

# A small device diagnostic also works with Personal Team provisioning. It
# establishes whether a full fixed guest window can fit without capabilities.
add_executable(FlatOut2MemoryProbe MACOSX_BUNDLE memory_probe.mm)
target_compile_options(FlatOut2MemoryProbe PRIVATE -fobjc-arc)
if(FO2_MEMORY_DEFINES STREQUAL "FO2_COMPACT_GUEST_MEMORY")
  target_compile_definitions(FlatOut2MemoryProbe PRIVATE FO2_COMPACT_GUEST_MEMORY)
endif()
target_link_libraries(FlatOut2MemoryProbe PRIVATE "-framework UIKit" "-framework Foundation" "-framework CoreGraphics")
set_target_properties(FlatOut2MemoryProbe PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_LIST_DIR}/Info.plist"
    # The probe and game deliberately occupy the same slot on Personal Teams.
    # Installing the game after the probe preserves its diagnostic sandbox.
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${FO2_BUNDLE_ID}"
    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${FO2_TEAM}"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED YES
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")
