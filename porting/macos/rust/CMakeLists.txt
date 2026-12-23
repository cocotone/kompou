# kompou for macos with the rust backend. Build from the repository root:
#
#   cmake --preset macos-rust -S porting/macos/rust
#   cmake --build build/macos-rust
#   ctest --test-dir build/macos-rust --output-on-failure
#
# The preset macos-universal builds for arm64 and x86_64 (cargo for both targets, combined with lipo).
#
# The oldest macOS the build runs on is 11.0 (CMAKE_OSX_DEPLOYMENT_TARGET; cargo gets it as MACOSX_DEPLOYMENT_TARGET):
# the first with Apple silicon, and the first with UniformTypeIdentifiers (kompou-gui's file dialog).
#
# See porting/README.md.
cmake_minimum_required(VERSION 3.25)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "The oldest macOS the build runs on")

include("${CMAKE_CURRENT_LIST_DIR}/../../common/cmake/Porting.cmake")
kompou_porting_root_version(kompou_version)

project(kompou
    VERSION ${kompou_version}
    DESCRIPTION "Build Windows and macOS installers from TypeScript (macos, rust backend)"
    LANGUAGES C CXX OBJCXX)

kompou_porting_build(OS macos BACKEND rust)
