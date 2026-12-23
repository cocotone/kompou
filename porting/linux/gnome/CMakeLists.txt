# kompou for linux with the gnome backend. Build from the repository root:
#
#   cmake --preset linux-gnome -S porting/linux/gnome
#   cmake --build build/linux-gnome
#   ctest --test-dir build/linux-gnome --output-on-failure
#
# See porting/README.md.
cmake_minimum_required(VERSION 3.25)

include("${CMAKE_CURRENT_LIST_DIR}/../../common/cmake/Porting.cmake")
kompou_porting_root_version(kompou_version)

project(kompou
    VERSION ${kompou_version}
    DESCRIPTION "Build Windows and macOS installers from TypeScript (linux, gnome backend)"
    LANGUAGES C CXX)

kompou_porting_build(OS linux BACKEND gnome)
