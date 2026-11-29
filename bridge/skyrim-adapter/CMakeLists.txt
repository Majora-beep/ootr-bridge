cmake_minimum_required(VERSION 3.26)
project(OoTBridgeSkyrim VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if (MSVC)
    get_filename_component(_TRIM_ROOT "${CMAKE_SOURCE_DIR}/.." ABSOLUTE)
    file(TO_NATIVE_PATH "${_TRIM_ROOT}" _TRIM_NATIVE)
    add_compile_options("/d1trimfile:${_TRIM_NATIVE}")
    add_link_options("/PDBALTPATH:%_PDB%")
endif ()

# Skyrim AE only (this machine runs 1.7.104), no VR, no tests.
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_SE OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
add_subdirectory(lib/commonlibsse-ng CommonLibSSE EXCLUDE_FROM_ALL)
include(lib/commonlibsse-ng/cmake/CommonLibSSE.cmake)

add_commonlibsse_plugin(OoTBridgeSkyrim
    NAME "OoTBridgeSkyrim"
    AUTHOR "OoTLinkSkyrim"
    SOURCES src/plugin.cpp
)
target_include_directories(OoTBridgeSkyrim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../protocol/include")
target_compile_features(OoTBridgeSkyrim PRIVATE cxx_std_23)
target_compile_definitions(OoTBridgeSkyrim PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_precompile_headers(OoTBridgeSkyrim PRIVATE src/PCH.h)
# A PDB for the Release DLL: crash_report.inl logs module offsets, tools/symbolize_crash.py names them.
if (MSVC)
    target_compile_options(OoTBridgeSkyrim PRIVATE $<$<CONFIG:Release>:/Zi>)
    target_compile_options(OoTBridgeSkyrim PRIVATE /bigobj)  # plugin.cpp includes every feature: past 2^16 sections (2026-11-29)
    target_link_options(OoTBridgeSkyrim PRIVATE $<$<CONFIG:Release>:/DEBUG:FULL /OPT:REF /OPT:ICF>)
endif ()

# Offline check of the follow-mode mapping (no Skyrim, no CommonLib): build/Release/mapping_test.exe
add_executable(mapping_test tests/mapping_test.cpp)
target_compile_features(mapping_test PRIVATE cxx_std_23)
