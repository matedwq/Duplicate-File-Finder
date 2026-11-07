cmake_minimum_required(VERSION 3.20)
project(DublicateFileFinder VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(dff_core STATIC src/core/duplicate_engine.cpp)
target_include_directories(dff_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/core)
if(MSVC)
  target_compile_options(dff_core PRIVATE /W4 /EHsc /utf-8)
endif()

if(WIN32)
  add_executable(DublicateFileFinder WIN32
    src/win32/main.cpp
    src/win32/app.rc
  )
  set_target_properties(DublicateFileFinder PROPERTIES OUTPUT_NAME "Dublicate File Finder")
  target_compile_definitions(DublicateFileFinder PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(DublicateFileFinder PRIVATE dff_core comctl32 shell32 shlwapi ole32 uuid comdlg32 gdiplus msimg32)
  target_compile_options(DublicateFileFinder PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/W4> $<$<CXX_COMPILER_ID:MSVC>:/EHsc> $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
  if(MSVC)
    set_property(TARGET DublicateFileFinder PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET dff_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # app.rc embeds the custom Windows 10/11 manifest; suppress the linker-generated one.
    target_link_options(DublicateFileFinder PRIVATE /MANIFEST:NO)
  endif()
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(dff_core_tests tests/core_tests.cpp)
  target_link_libraries(dff_core_tests PRIVATE dff_core)
  add_test(NAME duplicate_engine COMMAND dff_core_tests)
endif()
