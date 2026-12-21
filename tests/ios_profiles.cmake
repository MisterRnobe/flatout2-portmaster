cmake_minimum_required(VERSION 3.24)
set(RT "${CMAKE_CURRENT_LIST_DIR}/../runtime")
set(FO2_GUEST_BASE "0x7000000000")
set(CMAKE_OSX_ARCHITECTURES armv7)
set(CMAKE_OSX_DEPLOYMENT_TARGET 10.0)
set(CMAKE_OSX_SYSROOT iphoneos)
include("${CMAKE_CURRENT_LIST_DIR}/../ios/Renderer.cmake")
if(FO2_MEMORY_DEFINES OR FO2_SDL_METAL OR NOT FO2_SDL_GLES OR
   NOT "FO2_GLES2" IN_LIST FO2_BACKEND_DEFINES OR
   NOT "FO2_NO_CAR_PROBE" IN_LIST FO2_BACKEND_DEFINES OR
   NOT "${RT}/gles2/frontend.cpp" IN_LIST FO2_BACKEND_SOURCES OR
   NOT "${RT}/gles2/pixels.cpp" IN_LIST FO2_BACKEND_SOURCES OR
   NOT "${RT}/gles2/programs.cpp" IN_LIST FO2_BACKEND_SOURCES OR
   NOT "${RT}/gles2/drawable.mm" IN_LIST FO2_GLES2_PRESENTATION_SOURCES OR
   NOT "${RT}/gles2/storage.cpp" IN_LIST FO2_GLES2_PRESENTATION_SOURCES OR
   NOT "${RT}/gles2/gles_session.cpp" IN_LIST FO2_BACKEND_SOURCES OR
   NOT FO2_BACKEND_LIBS STREQUAL "-framework OpenGLES" OR
   "${FO2_BACKEND_LIBS};${FO2_BACKEND_SOURCES}" MATCHES "[Mm]etal")
  message(FATAL_ERROR "Wrong ARMv7 dependencies")
endif()
set(CMAKE_OSX_ARCHITECTURES arm64)
foreach(version 12.0 17.0)
  set(CMAKE_OSX_DEPLOYMENT_TARGET ${version})
  include("${CMAKE_CURRENT_LIST_DIR}/../ios/Renderer.cmake")
  if(version VERSION_LESS 13)
    set(expected_memory FO2_COMPACT_GUEST_MEMORY)
  else()
    set(expected_memory NFS_FIXED_GUEST_BASE=0x7000000000ULL)
  endif()
  if(NOT FO2_MEMORY_DEFINES STREQUAL expected_memory OR
     NOT FO2_SDL_METAL OR FO2_SDL_GLES OR FO2_GLES2_PRESENTATION_SOURCES OR
     NOT FO2_BACKEND_SOURCES MATCHES "renderer.mm")
    message(FATAL_ERROR "Wrong ARM64 dependencies")
  endif()
  if(version VERSION_LESS 16 AND FO2_BACKEND_LIBS MATCHES MetalFX)
    message(FATAL_ERROR "Legacy target links MetalFX")
  elseif(version VERSION_GREATER_EQUAL 16 AND NOT FO2_BACKEND_LIBS MATCHES MetalFX)
    message(FATAL_ERROR "Missing modern MetalFX")
  endif()
endforeach()
