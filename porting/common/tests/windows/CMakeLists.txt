# The comparisons of the Win32 compatibility layer with Windows:
# the layer's portable parts built with MSVC and run against the real API. Windows only; the test workflow's job
# porting-windows builds and runs them (.github/workflows/test.yml, level full), and cahosts.yml builds gen_font_widths
# from here with its input font-tables.
cmake_minimum_required(VERSION 3.25)
project(kompou_porting_windows_compare LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "porting/common/tests/windows: Windows and MSVC only")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
add_compile_options(/utf-8 /permissive- /EHsc /W4)

add_executable(pe_compare pe_compare.cpp ../../winapi/src/Pe.cpp)
target_link_libraries(pe_compare PRIVATE imagehlp version)

add_executable(sddl_compare sddl_compare.cpp ../../winapi/src/Sddl.cpp)
target_link_libraries(sddl_compare PRIVATE advapi32)

# The font width tables: the generator (porting/common/tools/gen-font-widths.cpp) and FontTable.cpp against GDI.
add_executable(gen_font_widths ../../tools/gen-font-widths.cpp)
target_link_libraries(gen_font_widths PRIVATE gdi32)

add_executable(gdi_compare gdi_compare.cpp ../../winapi/src/FontTable.cpp)
target_link_libraries(gdi_compare PRIVATE gdi32)
