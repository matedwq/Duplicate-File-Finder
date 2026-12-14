cmake_minimum_required(VERSION 3.20)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(DublicateFileFinder VERSION 0.4.13 LANGUAGES CXX)
find_package(Threads REQUIRED)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(dff_core STATIC src/core/duplicate_engine.cpp)
target_link_libraries(dff_core PUBLIC Threads::Threads)
target_include_directories(dff_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
if(MSVC)
  target_compile_options(dff_core PRIVATE /W4 /EHsc /utf-8)
endif()

if(WIN32)
  include(CheckCXXSourceCompiles)
  check_cxx_source_compiles("
    #if !(defined(_M_ARM64) || defined(__aarch64__)) || defined(_M_ARM64EC)
    #error Not native ARM64
    #endif
    int main() { static_assert(sizeof(void*) == 8); }
  " DFF_ARM64)
  if(DFF_ARM64)
    set(dff_arch_definition DFF_ARM64)
  else()
    check_cxx_source_compiles("
      #if !(defined(_M_X64) || defined(__x86_64__)) || defined(_M_ARM64EC)
      #error Not native x64
      #endif
      int main() { static_assert(sizeof(void*) == 8); }
    " DFF_X64)
    if(NOT DFF_X64)
      message(FATAL_ERROR "Dublicate File Finder requires a native x64 or ARM64 build.")
    endif()
    set(dff_arch_definition DFF_X64)
  endif()
  include(src/win32/embedded_resources.cmake)
  add_executable(DublicateFileFinder WIN32
    src/win32/main.cpp
    "${DFF_RESOURCE_DIR}/app.rc"
  )
  target_include_directories(DublicateFileFinder PRIVATE src/win32)
  set_target_properties(DublicateFileFinder PROPERTIES OUTPUT_NAME "Dublicate File Finder")
  target_compile_definitions(DublicateFileFinder PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX ${dff_arch_definition})
  target_link_libraries(DublicateFileFinder PRIVATE dff_core comctl32 shell32 shlwapi ole32 uuid comdlg32 gdiplus msimg32 gdi32)
  target_compile_options(DublicateFileFinder PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4> $<$<CXX_COMPILER_ID:MSVC>:/EHsc> $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
  if(MINGW)
    target_link_options(DublicateFileFinder PRIVATE -municode -static)
  endif()
  if(MSVC)
    set_property(TARGET DublicateFileFinder PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET dff_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # app.rc embeds the custom Windows 10/11 manifest; suppress the linker-generated one.
    target_compile_options(DublicateFileFinder PRIVATE $<$<CONFIG:Release>:/Gy> $<$<CONFIG:Release>:/Gw>)
    target_compile_options(dff_core PRIVATE $<$<CONFIG:Release>:/Gy> $<$<CONFIG:Release>:/Gw>)
    target_link_options(DublicateFileFinder PRIVATE /MANIFEST:NO $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
  endif()
endif()
