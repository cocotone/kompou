# kompou for linux with the rust backend. Build from the repository root:
#
#   cmake --preset linux-rust -S porting/linux/rust
#   cmake --build build/linux-rust
#   ctest --test-dir build/linux-rust --output-on-failure
#
# See porting/README.md.
cmake_minimum_required(VERSION 3.25)

include("${CMAKE_CURRENT_LIST_DIR}/../../common/cmake/Porting.cmake")
kompou_porting_root_version(kompou_version)

project(kompou
    VERSION ${kompou_version}
    DESCRIPTION "Build Windows and macOS installers from TypeScript (linux, rust backend)"
    LANGUAGES C CXX)

kompou_porting_build(OS linux BACKEND rust)
