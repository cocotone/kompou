# kompou for macos with the gnome backend. Build from the repository root:
#
#   cmake --preset macos-gnome -S porting/macos/gnome
#   cmake --build build/macos-gnome
#   ctest --test-dir build/macos-gnome --output-on-failure
#
# See porting/README.md.
cmake_minimum_required(VERSION 3.25)

include("${CMAKE_CURRENT_LIST_DIR}/../../common/cmake/Porting.cmake")
kompou_porting_root_version(kompou_version)

project(kompou
    VERSION ${kompou_version}
    DESCRIPTION "Build Windows and macOS installers from TypeScript (macos, gnome backend)"
    LANGUAGES C CXX OBJCXX)

kompou_porting_build(OS macos BACKEND gnome)
