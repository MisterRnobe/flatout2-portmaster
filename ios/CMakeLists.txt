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
set(MOJO "${ROOT}/third_party/mojoshader")
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_RENDER_METAL OFF CACHE BOOL "" FORCE)
set(SDL_METAL ON CACHE BOOL "" FORCE)
add_subdirectory("${ROOT}/work/ios/SDL" "sdl")
set(FO2_GUEST_BASE "0x7000000000" CACHE STRING "Fixed base shared by every host/guest translation unit")
option(FO2_EXTENDED_MEMORY "Request extended addressing/increased memory capabilities" OFF)
option(FO2_IOS_SCENE_PREVIEW "Enable native HDR scene on Home Screen launches" OFF)
if(FO2_IOS_SCENE_PREVIEW)
  set_property(SOURCE "${RT}/guest/guest_runtime.cpp" "${RT}/host/ios_host.mm" APPEND PROPERTY COMPILE_DEFINITIONS FO2_IOS_SCENE_PREVIEW)
endif()
if(FO2_EXTENDED_MEMORY)
  set(IOS_ENTITLEMENTS "${CMAKE_CURRENT_LIST_DIR}/FlatOut2.entitlements")
else()
  set(IOS_ENTITLEMENTS "${CMAKE_CURRENT_LIST_DIR}/FlatOut2.standard.entitlements")
endif()
set(COMMON_DEFINES NFS_FIXED_GUEST_BASE=${FO2_GUEST_BASE}ULL RECOMP_TLS=__thread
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
add_custom_command(OUTPUT "${MODEL_OUTPUT}"
  COMMAND "${Python3_EXECUTABLE}" "${MODEL_SCRIPT}" "${MODEL_INPUT}" "${MODEL_OUTPUT}"
  DEPENDS "${MODEL_SCRIPT}" "${MODEL_INPUT}"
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
add_library(fo2_guest STATIC ${GUEST})
target_compile_definitions(fo2_guest PRIVATE ${COMMON_DEFINES} RECOMP_LOCAL_REGS
    RECOMP_MEM_QUAL= NFS_X87_LOCAL FO2_STATE_HOOKS=1)
target_compile_options(fo2_guest PRIVATE -O2 -fno-strict-aliasing -ffp-contract=off
    -fno-math-errno -fno-stack-protector -w -fwrapv -fexceptions -g0
    -fvisibility=hidden -include "${RT}/guest/arm64_guest.h")
foreach(SOURCE IN LISTS GUEST)
  get_filename_component(NAME "${SOURCE}" NAME)
  if(NAME STREQUAL "recomp_0010.c" OR NAME STREQUAL "recomp_0020.c" OR NAME STREQUAL "recomp_0023.c")
    set_source_files_properties("${SOURCE}" PROPERTIES COMPILE_DEFINITIONS "NFS_X87_LW;FO2_RT_SCENE_OBSERVER=1")
  else()
    set_source_files_properties("${SOURCE}" PROPERTIES COMPILE_DEFINITIONS NFS_X87_LW)
  endif()
  if(NAME STREQUAL "recomp_0023.c" OR NAME STREQUAL "recomp_0024.c")
    set_property(SOURCE "${SOURCE}" APPEND PROPERTY COMPILE_DEFINITIONS FO2_SPRITE_BATCHES=1)
  endif()
endforeach()
target_include_directories(fo2_guest PRIVATE "${ROOT}/work/ios/include" "${SDK}/recomp32" "${GEN}")
# Only the compatibility profile consumes translated shaders.
if(NOT FO2_IOS_SCENE_PREVIEW)
  set(MOJO_DEFINES SUPPORT_PROFILE_METAL=1 MOJOSHADER_DEPTH_CLIPPING MOJOSHADER_FLIP_RENDERTARGET)
  foreach(PROFILE ARB1 ARB1_NV HLSL D3D BYTECODE SPIRV GLSPIRV GLSL GLSL120 GLSLES GLSLES3)
    list(APPEND MOJO_DEFINES "SUPPORT_PROFILE_${PROFILE}=0")
  endforeach()
  add_library(fo2_mojo STATIC "${MOJO}/mojoshader.c" "${MOJO}/mojoshader_common.c"
      "${MOJO}/profiles/mojoshader_profile_common.c" "${MOJO}/profiles/mojoshader_profile_metal.c")
  target_compile_definitions(fo2_mojo PRIVATE ${MOJO_DEFINES})
  target_include_directories(fo2_mojo PRIVATE "${MOJO}")
endif()
add_executable(FlatOut2 MACOSX_BUNDLE
    "${RT}/host/ios_host.mm" "${RT}/host/ios_touch_layout.mm" "${RT}/host/ios_touch_icons.mm" "${RT}/host/main.cpp"
    "${RT}/guest/guest_runtime.cpp" "${RT}/guest/d3d9_bridge.cpp"
    "${RT}/native/port_native.c" "${RT}/native/fo2_video.c"
    "${RT}/d3d9_metal/adapter.cpp"
    "${RT}/d3d9_metal/renderer.mm" "${RT}/d3d9_metal/checks.cpp")
if(FO2_IOS_SCENE_PREVIEW)
  target_compile_definitions(FlatOut2 PRIVATE FO2_NATIVE_ONLY)
else()
  target_sources(FlatOut2 PRIVATE "${RT}/d3d9_metal/shaders.cpp")
  target_compile_definitions(FlatOut2 PRIVATE ${MOJO_DEFINES})
  target_include_directories(FlatOut2 PRIVATE "${MOJO}")
  target_link_libraries(FlatOut2 PRIVATE fo2_mojo)
endif()
target_compile_definitions(FlatOut2 PRIVATE ${COMMON_DEFINES}
    FO2_IOS FO2_PRODUCTION FO2_STATIC_VP3 FO2_METAL NFS_PARALLEL_GUEST NFS_R36S NFS_D3D9_BACKEND NFS_SDL_AUDIO)
target_compile_options(FlatOut2 PRIVATE -O2 -gline-tables-only -fno-strict-aliasing -ffp-contract=off
    -D_DARWIN_C_SOURCE -include "${RT}/host/macos_compat.h")
# Xcode's per-language generator expressions do not reliably emit ARC for .mm
# sources. These explicit source settings are required by the Metal ownership ABI.
set_source_files_properties("${RT}/host/ios_host.mm" "${RT}/host/ios_touch_layout.mm" "${RT}/host/ios_touch_icons.mm"
    "${RT}/d3d9_metal/renderer.mm"
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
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
    "-framework Metal" "-framework Foundation" "-framework QuartzCore"
    "-framework UIKit" "-framework AVFoundation" "-framework CoreGraphics" "-framework GameController" z)
if(NOT CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
  target_link_libraries(FlatOut2 PRIVATE "-framework MetalFX")
endif()
set(VIDEO "${CMAKE_CURRENT_BINARY_DIR}/video/install")
target_include_directories(FlatOut2 PRIVATE "${VIDEO}/include")
target_link_libraries(FlatOut2 PRIVATE "${VIDEO}/lib/libavcodec.a" "${VIDEO}/lib/libavutil.a")
configure_file("${ROOT}/work/ios/SDL/LICENSE.txt" "${CMAKE_CURRENT_BINARY_DIR}/SDL2-license.txt" COPYONLY)
configure_file("${MOJO}/LICENSE.txt" "${CMAKE_CURRENT_BINARY_DIR}/MojoShader-license.txt" COPYONLY)
configure_file("${ROOT}/LICENSE" "${CMAKE_CURRENT_BINARY_DIR}/Port-license.txt" COPYONLY)
set(LICENSES "${CMAKE_CURRENT_BINARY_DIR}/SDL2-license.txt" "${CMAKE_CURRENT_BINARY_DIR}/MojoShader-license.txt"
    "${CMAKE_CURRENT_BINARY_DIR}/Port-license.txt" "${ROOT}/THIRD_PARTY_NOTICES.md")
if(EXISTS "${VIDEO}/FFmpeg-license.txt")
  list(APPEND LICENSES "${VIDEO}/FFmpeg-license.txt")
endif()
set_source_files_properties(${LICENSES} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/licenses")
target_sources(FlatOut2 PRIVATE ${LICENSES})
file(GLOB LOCALIZED_STRINGS CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/Resources/*.lproj/Localizable.strings")
set_source_files_properties(${LOCALIZED_STRINGS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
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
if(FO2_APP_ICON_CATALOG)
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
