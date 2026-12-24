cmake_minimum_required(VERSION 3.24)
project(BoatsAndFloes VERSION 0.6.10 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- CommonLibSSE-NG (git submodule, the same commit as Hearthshatter): one DLL for SE 1.5.97, AE 1.6.x and 1.7.x;
# with -DBOATS_VR=ON, a separate one for Skyrim VR 1.4.15 (.github/workflows/build-vr.yml)
option(BOATS_VR "Build the Skyrim VR DLL instead of the SE/AE one" OFF)
if (BOATS_VR)
    set(ENABLE_SKYRIM_SE OFF CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_AE OFF CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_VR ON CACHE BOOL "" FORCE)
else()
    set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
    set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)
endif()
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(extern/CommonLibSSE-NG EXCLUDE_FROM_ALL)
include(extern/CommonLibSSE-NG/cmake/CommonLibSSE.cmake)

add_commonlibsse_plugin(${PROJECT_NAME}
    AUTHOR "evodube"
    USE_ADDRESS_LIBRARY
    SOURCES src/plugin/main.cpp src/plugin/Settings.cpp src/plugin/Floaters.cpp src/plugin/Split.cpp src/plugin/Menu.cpp
            src/sim/Float.cpp src/nif/Nif.cpp src/nif/Hull.cpp)

target_include_directories(${PROJECT_NAME} PRIVATE src/plugin extern/SKSEMenuFramework)
target_precompile_headers(${PROJECT_NAME} PRIVATE src/plugin/PCH.h)
# the float physics and the mesh splitter are plain C++ shared with tests/: they skip the game's precompiled header
set_source_files_properties(src/sim/Float.cpp src/nif/Nif.cpp src/nif/Hull.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

if (MSVC)
    target_compile_options(${PROJECT_NAME} PRIVATE /utf-8 /permissive- /Zc:preprocessor)
    target_link_options(${PROJECT_NAME} PRIVATE "$<$<CONFIG:Release>:/DEBUG:FULL;/OPT:REF;/OPT:ICF>")
endif()
