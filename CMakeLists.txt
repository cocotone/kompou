cmake_minimum_required(VERSION 3.25)

project(kompou
    VERSION 1.4.3
    DESCRIPTION "Build Windows and macOS installers from TypeScript"
    LANGUAGES C CXX)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "Kompou targets Windows with MSVC only (it calls msi.dll and cabinet.dll).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: the custom-action host DLL is embedded in generated MSIs and must not
# depend on a VC++ redistributable being present on the target machine.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(KOMPOU_BUILD_TESTS "Build Kompou tests" ON)
option(KOMPOU_BUILD_GUI "Build kompou-gui.exe (Editor and Previewer)" ON)
# The macOS targets (kompou build --target pkg / dmg, docs/macos.md): built by default, also in the releases. OFF leaves
# them out: no miniz, no Unicode data, no writers of .pkg and .dmg files, and kompou refuses those targets (KOMPOU0005).
# Definitions for them, the practice for macOS and the macOS keys of signing.json are still read: they bring no dependency.
option(KOMPOU_MACOS_TARGETS "Build the macOS targets (--target pkg, dmg)" ON)
# The Linux targets (kompou build --target deb / rpm, kompou import and kompou diff of both, docs/linux.md) are experimental: OFF by default
# and in the releases, and kompou then refuses them the same way. Nothing of the other packages depends on their writers and readers
# (tests/linux/Separation.cmake).
option(KOMPOU_LINUX_TARGETS "Build the experimental Linux targets (--target deb, rpm), and the import and comparison of their packages" OFF)
# Reading .pkg and .dmg files (kompou import of both, kompou diff of two .pkg files; docs/macos.md) is experimental too: OFF by default
# and in the releases, and kompou then refuses these files (KOMPOU0005). Nothing else depends on the readers
# (tests/macos/ImportSeparation.cmake).
option(KOMPOU_MACOS_IMPORT "Build the experimental import and comparison of .pkg and .dmg files" OFF)
if(KOMPOU_MACOS_IMPORT AND NOT KOMPOU_MACOS_TARGETS)
    message(FATAL_ERROR "KOMPOU_MACOS_IMPORT=ON needs KOMPOU_MACOS_TARGETS=ON: the import uses the code of the macOS targets.")
endif()

include(cmake/Dependencies.cmake)
include(cmake/EmbedFile.cmake)

# Target architecture of this build tree: x64, x86 or arm64 (MSVC reports x64 / X86 / ARM64).
string(TOLOWER "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" kompou_arch_id)
if(kompou_arch_id STREQUAL "arm64")
    set(KOMPOU_ARCH arm64)
elseif(kompou_arch_id STREQUAL "x86" OR CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(KOMPOU_ARCH x86)
else()
    set(KOMPOU_ARCH x64)
endif()
message(STATUS "Kompou target architecture: ${KOMPOU_ARCH}")

add_compile_definitions(
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    KOMPOU_VERSION="${PROJECT_VERSION}")
# /Zc:char8_t-: keep std::filesystem::path::u8string() returning std::string (UTF-8).
add_compile_options(/utf-8 /permissive- /Zc:__cplusplus /Zc:char8_t- /EHsc /W4 /wd4100 /wd4127)
add_compile_definitions(_SILENCE_CXX20_U8PATH_DEPRECATION_WARNING)
# The Visual Studio generator builds the files of one project one after another unless cl is given /MP: the release and
# test workflows build three architectures, mostly the many files of kompou_lib. It does not change what is compiled.
if(CMAKE_GENERATOR MATCHES "^Visual Studio")
    add_compile_options(/MP)
endif()

# QuickJS (via choc) compiled once into a static library shared by the CLI and the CA host.
add_library(kompou_quickjs STATIC src/js/QuickJS.cpp)
target_link_libraries(kompou_quickjs PUBLIC choc)
target_include_directories(kompou_quickjs PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_compile_options(kompou_quickjs PRIVATE /W0 /bigobj)

add_subdirectory(cahost)
add_subdirectory(src)

if(KOMPOU_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
