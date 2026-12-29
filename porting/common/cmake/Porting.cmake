# Builds kompou on macOS / Linux from the root sources, the Win32 compatibility layer (winapi/), a backend
# (gnome or rust) and the OS-specific differences.
#
# An entry (porting/<os>/<backend>/CMakeLists.txt) does:
#
#   include(../../common/cmake/Porting.cmake)
#   kompou_porting_root_version(version)       # before project(): the root's project(... VERSION ...)
#   project(kompou VERSION ${version} LANGUAGES C CXX)
#   kompou_porting_build(OS macos BACKEND rust)
#
# The root's CMakeLists.txt is not added (it stops on anything but Windows and MSVC); its sources, headers,
# cmake/Dependencies.cmake (the pinned choc), cmake/EmbedFileScript.cmake and package.json are read from here.

get_filename_component(KOMPOU_PORTING_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
get_filename_component(KOMPOU_ROOT "${KOMPOU_PORTING_DIR}/.." ABSOLUTE)

include("${CMAKE_CURRENT_LIST_DIR}/RootSources.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckRoot.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ThirdParty.cmake")

# The macOS targets (--target pkg, dmg), as the root's option of the same name: ON by default. With OFF, kompou has no
# writers of .pkg and .dmg files (the MACOS sources of RootSources.cmake).
option(KOMPOU_MACOS_TARGETS "Build the macOS targets (--target pkg, dmg)" ON)
# The Linux targets (--target deb, rpm), the same way (the LINUX sources), but experimental: OFF by default. miniz is there with either
# option.
option(KOMPOU_LINUX_TARGETS "Build the experimental Linux targets (--target deb, rpm), and the import and comparison of their packages" OFF)
# Reading .pkg and .dmg files (kompou import, kompou diff), as the root's option of the same name (the MACOS_IMPORT sources):
# experimental, OFF by default.
option(KOMPOU_MACOS_IMPORT "Build the experimental import and comparison of .pkg and .dmg files" OFF)
if(KOMPOU_MACOS_IMPORT AND NOT KOMPOU_MACOS_TARGETS)
    message(FATAL_ERROR "KOMPOU_MACOS_IMPORT=ON needs KOMPOU_MACOS_TARGETS=ON: the import uses the code of the macOS targets.")
endif()

# The version comes from the root's CMakeLists.txt so that porting/ never has its own.
function(kompou_porting_root_version out)
    file(READ "${KOMPOU_ROOT}/CMakeLists.txt" text)
    if(NOT text MATCHES "project\\(kompou[ \t\r\n]+VERSION[ \t\r\n]+([0-9]+\\.[0-9]+\\.[0-9]+)")
        message(FATAL_ERROR "porting: could not read the version from project(kompou VERSION ...) in ${KOMPOU_ROOT}/CMakeLists.txt")
    endif()
    set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${KOMPOU_ROOT}/CMakeLists.txt")
endfunction()

# kompou_porting_embed_text(<target> <symbol> <file> [WORDS]): the root's kompou_embed_text (cmake/EmbedFile.cmake), which
# calls ${PROJECT_SOURCE_DIR}/cmake/EmbedFileScript.cmake; here the script is the root's.
function(kompou_porting_embed_text target symbol file)
    cmake_parse_arguments(PARSE_ARGV 3 arg "WORDS" "" "")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/embedded/${symbol}.cpp")
    set(script "${KOMPOU_ROOT}/cmake/EmbedFileScript.cmake")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${file} -DOUTPUT=${out} -DSYMBOL=${symbol} -DWORDS=${arg_WORDS} -P "${script}"
        DEPENDS "${file}" "${script}"
        COMMENT "Embedding ${file}"
        VERBATIM)
    target_sources(${target} PRIVATE "${out}")
endfunction()

# The sources of one target (QUICKJS, LIB, CLI, GUI) as RootSources.cmake classifies them: the root file for AS_IS,
# the porting file for REPLACED (the one for KOMPOU_PORTING_OS, else the one for every OS), the root file for
# MACOS with KOMPOU_MACOS_TARGETS, MACOS_IMPORT with KOMPOU_MACOS_IMPORT, LINUX with
# KOMPOU_LINUX_TARGETS, and those of either. PENDING and EXCLUDED files are left out.
function(kompou_porting_sources target out)
    set(list "")
    foreach(path IN LISTS KOMPOU_ROOT_SOURCES)
        if(NOT KOMPOU_ROOT_SOURCE_TARGET_${path} STREQUAL target)
            continue()
        endif()
        set(disposition "${KOMPOU_ROOT_SOURCE_DISPOSITION_${path}}")
        if(disposition STREQUAL "AS_IS" OR (disposition STREQUAL "MACOS" AND KOMPOU_MACOS_TARGETS)
           OR (disposition STREQUAL "MACOS_IMPORT" AND KOMPOU_MACOS_IMPORT)
           OR (disposition STREQUAL "LINUX" AND KOMPOU_LINUX_TARGETS)
           OR (disposition STREQUAL "ANY_IMPORT" AND (KOMPOU_MACOS_IMPORT OR KOMPOU_LINUX_TARGETS))
           OR (disposition STREQUAL "MACOS_OR_LINUX" AND (KOMPOU_MACOS_TARGETS OR KOMPOU_LINUX_TARGETS)))
            list(APPEND list "${KOMPOU_ROOT}/src/${path}")
        elseif(disposition STREQUAL "REPLACED")
            set(replacements "${KOMPOU_ROOT_SOURCE_ARGS_${path}}")
            list(POP_BACK replacements)  # the hash
            set(replacement "")
            foreach(r IN LISTS replacements)
                if(r MATCHES "^${KOMPOU_PORTING_OS}:(.+)$")
                    set(replacement "${CMAKE_MATCH_1}")
                    break()
                elseif(NOT r MATCHES ":" AND replacement STREQUAL "")
                    set(replacement "${r}")
                endif()
            endforeach()
            if(replacement STREQUAL "")
                message(FATAL_ERROR "porting: RootSources.cmake has no replacement of src/${path} for ${KOMPOU_PORTING_OS}.")
            endif()
            list(APPEND list "${KOMPOU_PORTING_DIR}/${replacement}")
        endif()
    endforeach()
    set(${out} "${list}" PARENT_SCOPE)
endfunction()

# Options for the porting's own sources (winapi/, replacements, backends). The root sources are checked by MSVC
# with /W4 on Windows and get only the flags they need here.
function(kompou_porting_own_warnings target)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter)
endfunction()

# kompou_porting_build(OS <macos|linux> BACKEND <gnome|rust>): everything an entry builds. A macro so that
# enable_testing() runs in the entry's directory scope (inside a function, ctest finds no tests).
macro(kompou_porting_build)
    _kompou_porting_build(${ARGN})
    if(KOMPOU_BUILD_TESTS)
        enable_testing()
        add_subdirectory("${KOMPOU_PORTING_DIR}/common/tests" tests)
    endif()
endmacro()

function(_kompou_porting_build)
    cmake_parse_arguments(P "" "OS;BACKEND" "" ${ARGN})
    if(NOT P_OS MATCHES "^(macos|linux)$" OR NOT P_BACKEND MATCHES "^(gnome|rust)$")
        message(FATAL_ERROR "porting: kompou_porting_build(OS macos|linux BACKEND gnome|rust)")
    endif()
    if(WIN32 OR MSVC)
        message(FATAL_ERROR "porting: this entry builds kompou for macOS / Linux. On Windows use the root CMakeLists.txt.")
    endif()
    if((P_OS STREQUAL "macos" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin") OR
       (P_OS STREQUAL "linux" AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        message(FATAL_ERROR "porting: porting/${P_OS}/${P_BACKEND} builds for ${P_OS}, not for ${CMAKE_SYSTEM_NAME}.")
    endif()
    set(KOMPOU_PORTING_OS "${P_OS}" PARENT_SCOPE)
    set(KOMPOU_PORTING_BACKEND "${P_BACKEND}" PARENT_SCOPE)
    set(KOMPOU_PORTING_OS "${P_OS}")
    set(KOMPOU_PORTING_BACKEND "${P_BACKEND}")
    message(STATUS "kompou ${PROJECT_VERSION} for ${P_OS} with the ${P_BACKEND} backend (porting/${P_OS}/${P_BACKEND})")

    option(KOMPOU_PORTING_STRICT "A changed root file behind a replacement is an error (CI)" OFF)
    option(KOMPOU_BUILD_TESTS "Build the porting tests" ON)
    option(KOMPOU_BUILD_GUI "Build kompou-gui (macOS; Linux with the rust backend, which needs GTK 3 and WebKitGTK 4.1)" ON)

    # 1. The root must still match the classification.
    kompou_check_root("${KOMPOU_ROOT}" "${KOMPOU_PORTING_DIR}" "${KOMPOU_PORTING_STRICT}" OFF ok)
    if(NOT ok)
        message(FATAL_ERROR "porting: the root sources and porting/common/cmake/RootSources.cmake do not match (above).")
    endif()
    file(GLOB_RECURSE root_cpp CONFIGURE_DEPENDS "${KOMPOU_ROOT}/src/*.cpp")  # re-run the check when files come and go

    set(CMAKE_CXX_STANDARD 20 PARENT_SCOPE)
    set(CMAKE_CXX_STANDARD_REQUIRED ON PARENT_SCOPE)
    set(CMAKE_CXX_EXTENSIONS OFF PARENT_SCOPE)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)

    # choc (with QuickJS) and, with KOMPOU_MACOS_TARGETS or KOMPOU_LINUX_TARGETS, miniz (with the latter also XZ Embedded and
    # zstd), pinned by the root. Dependencies.cmake only declares the WebView2 SDK; nothing here
    # fetches it.
    include("${KOMPOU_ROOT}/cmake/Dependencies.cmake")

    find_package(Threads REQUIRED)

    # What the root's CMakeLists.txt sets for every target, in clang / gcc terms.
    # -fno-char8_t: the root's /Zc:char8_t- (path::u8string() returns std::string).
    add_compile_definitions(
        UNICODE _UNICODE
        WIN32_LEAN_AND_MEAN NOMINMAX
        _CRT_SECURE_NO_WARNINGS
        _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
        "KOMPOU_VERSION=\"${PROJECT_VERSION}\""
        KOMPOU_PORTING=1
        "KOMPOU_PORTING_OS=\"${P_OS}\""
        "KOMPOU_PORTING_BACKEND=\"${P_BACKEND}\"")
    add_compile_options(
        $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t>
        -finput-charset=UTF-8
        # #pragma comment(lib, ...) in the root sources is for MSVC.
        -Wno-unknown-pragmas
        # std::filesystem::u8path (the root builds with _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING).
        -Wno-deprecated-declarations)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(-Wno-ignored-pragmas)
    endif()

    # Include order: header replacements first, then the root src/, then the Win32 compatibility layer.
    set(include_dirs "${KOMPOU_PORTING_DIR}/common/include")
    if(EXISTS "${KOMPOU_PORTING_DIR}/${P_OS}/common/include")
        list(APPEND include_dirs "${KOMPOU_PORTING_DIR}/${P_OS}/common/include")
    endif()
    list(APPEND include_dirs "${KOMPOU_ROOT}/src")

    # 2. The Win32 compatibility layer.
    add_subdirectory("${KOMPOU_PORTING_DIR}/common/winapi" winapi)

    # 3. The backend: msi.h / msiquery.h, fci.h / fdi.h and the code page conversion. It defines
    #    kompou_backend, which uses the layer and which the layer uses (Text.cpp hands the code pages to it): two static
    #    libraries that depend on each other.
    include("${KOMPOU_PORTING_DIR}/common/${P_BACKEND}/Backend.cmake")
    target_link_libraries(kompou_winapi PUBLIC kompou_backend)
    if(APPLE)
        # CMake repeats the two libraries of the cycle on the link line, which ld (Xcode 15+) warns about.
        include(CheckLinkerFlag)
        check_linker_flag(CXX "-Wl,-no_warn_duplicate_libraries" KOMPOU_LD_NO_WARN_DUPLICATE_LIBRARIES)
        if(KOMPOU_LD_NO_WARN_DUPLICATE_LIBRARIES)
            target_link_options(kompou_winapi INTERFACE "-Wl,-no_warn_duplicate_libraries")
        endif()
    endif()

    # 4. The root's targets.
    kompou_porting_sources(QUICKJS quickjs_sources)
    add_library(kompou_quickjs STATIC ${quickjs_sources})
    target_link_libraries(kompou_quickjs PUBLIC choc)
    target_include_directories(kompou_quickjs PUBLIC ${include_dirs})
    target_compile_options(kompou_quickjs PRIVATE -w)

    kompou_porting_sources(LIB lib_sources)
    add_library(kompou_lib STATIC ${lib_sources})
    # The replacements are the porting's own sources: the porting's warnings (kompou_porting_own_warnings).
    foreach(src IN LISTS lib_sources)
        if(src MATCHES "^${KOMPOU_PORTING_DIR}/")
            set_source_files_properties("${src}" PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wno-unused-parameter")
        endif()
    endforeach()
    target_include_directories(kompou_lib PUBLIC ${include_dirs})
    # msi/Inspect.cpp asks for the folders of 64-bit Windows directly when it is a 64-bit Windows program (_WIN64), and
    # otherwise through WOW64 and the environment (IsWow64Process, ProgramW6432). The porting builds are 64-bit and
    # answer as 64-bit Windows (the target environment profiles, winapi/src/System.cpp).
    set_property(SOURCE "${KOMPOU_ROOT}/src/msi/Inspect.cpp" APPEND PROPERTY COMPILE_DEFINITIONS _WIN64)
    target_link_libraries(kompou_lib PUBLIC kompou_quickjs choc kompou_backend kompou_winapi Threads::Threads)
    if(KOMPOU_MACOS_TARGETS)
        target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_TARGETS=1)
    else()
        target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_TARGETS=0)
    endif()
    if(KOMPOU_MACOS_IMPORT)
        target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_IMPORT=1)
    else()
        target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_IMPORT=0)
    endif()
    if(KOMPOU_LINUX_TARGETS)
        target_compile_definitions(kompou_lib PUBLIC KOMPOU_LINUX_TARGETS=1)
        target_link_libraries(kompou_lib PRIVATE kompou_xz kompou_zstd)  # linuxpkg/Unpack.cpp
    else()
        target_compile_definitions(kompou_lib PUBLIC KOMPOU_LINUX_TARGETS=0)
    endif()
    if(KOMPOU_MACOS_TARGETS OR KOMPOU_LINUX_TARGETS)
        target_link_libraries(kompou_lib PUBLIC kompou_miniz)
    endif()
    kompou_porting_embed_text(kompou_lib kompou_runtime_js "${KOMPOU_ROOT}/src/frontend/runtime.js")
    kompou_porting_embed_text(kompou_lib kompou_types_dts "${KOMPOU_ROOT}/types/msi.d.ts")

    kompou_porting_sources(CLI cli_sources)
    add_executable(kompou ${cli_sources} "${KOMPOU_PORTING_DIR}/common/src/cli/PosixMain.cpp")
    target_link_libraries(kompou PRIVATE kompou_lib)
    set_source_files_properties("${KOMPOU_PORTING_DIR}/common/src/cli/PosixMain.cpp" PROPERTIES
        COMPILE_OPTIONS "-Wall;-Wextra")
    # `kompou init` pins the esbuild version of the root package.json (as the root's src/CMakeLists.txt does).
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${KOMPOU_ROOT}/package.json")
    file(READ "${KOMPOU_ROOT}/package.json" package_json)
    string(JSON KOMPOU_ESBUILD_VERSION GET "${package_json}" devDependencies esbuild)
    string(JSON KOMPOU_TYPESCRIPT_VERSION GET "${package_json}" devDependencies typescript)
    set_source_files_properties("${KOMPOU_ROOT}/src/cli/InitCommand.cpp" PROPERTIES COMPILE_DEFINITIONS
        "KOMPOU_ESBUILD_VERSION=\"${KOMPOU_ESBUILD_VERSION}\";KOMPOU_TYPESCRIPT_VERSION=\"${KOMPOU_TYPESCRIPT_VERSION}\"")
    set(KOMPOU_ESBUILD_VERSION "${KOMPOU_ESBUILD_VERSION}" PARENT_SCOPE)
    set(KOMPOU_TYPESCRIPT_VERSION "${KOMPOU_TYPESCRIPT_VERSION}" PARENT_SCOPE)

    # 5. The license texts and the SBOM of what kompou contains (ThirdParty.cmake).
    kompou_porting_third_party()

    # 6. Installing (`cmake --install <build> --prefix <dir>`): <dir>/bin/kompou, then what the backend ships with it
    #    (kompou_backend_install of Backend.cmake: the gnome backend's shared libraries in <dir>/lib). The packages of
    #    the distribution (Phase 7) are made from that layout.
    install(TARGETS kompou RUNTIME DESTINATION bin)
    if(COMMAND kompou_backend_install)
        if(APPLE)
            kompou_backend_install(kompou "bin/$<TARGET_FILE_NAME:kompou>" lib "@executable_path/../lib")
        else()
            kompou_backend_install(kompou "bin/$<TARGET_FILE_NAME:kompou>" lib "$ORIGIN/../lib")
        endif()
    endif()

    # 7. kompou-gui (Phase 6): macOS (kompou-gui.app), and Linux with the rust backend (WebKitGTK of the
    #    distribution). Not with the gnome backend on Linux: its GLib would meet the system's, which GTK loads.
    if(KOMPOU_BUILD_GUI AND P_OS STREQUAL "linux" AND P_BACKEND STREQUAL "gnome")
        message(STATUS "kompou-gui: not built with the gnome backend on Linux (its own GLib and GTK's would meet)")
    elseif(KOMPOU_BUILD_GUI)
        include("${KOMPOU_PORTING_DIR}/common/cmake/GuiPage.cmake")
        include("${KOMPOU_PORTING_DIR}/${P_OS}/common/Gui.cmake")
        kompou_porting_gui()
    endif()
endfunction()
