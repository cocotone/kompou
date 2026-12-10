# The gnome backend: msi.h / msiquery.h, fci.h / fdi.h and the code page
# conversion of the Win32 compatibility layer (src/), implemented over libmsi (msitools), libgcab and iconv. The
# libraries and their dependencies (GLib, libgsf, libxml2, ...) are built from pinned source archives with the patches of
# deps/patches (deps/build-deps.sh) and linked as shared libraries (LGPL: they must stay replaceable).
#
# - The dependencies are built at configure time, once for each version of build-deps.sh and the patches, into
#   <build>/_deps/gnome-<key> (a few minutes; it needs meson, ninja and pkg-config on PATH: `pip install meson ninja
#   pkgconf`, plus a C compiler, make, perl and m4). KOMPOU_GNOME_DEPS_PREFIX points at a prefix built elsewhere
#   instead (the CI caches it): it is used when it holds the same key, and built there otherwise.
# - pkg-config finds them in that prefix only (PKG_CONFIG_LIBDIR), never the system's or Homebrew's.
# - The build tree runs them from the prefix (rpath; DT_RPATH on Linux). `cmake --install` puts the ones kompou loads
#   in <dir>/lib, with kompou in <dir>/bin finding them there (deps/bundle.sh: @rpath install names on macOS, $ORIGIN
#   on Linux): kompou_backend_install below.
# - The prefix's share/kompou-third-party/ lists them with their license texts and source archives: the SBOM
#   (ThirdParty.cmake, DYNAMIC_LINK) and the LGPL source offer (target kompou_gnome_sources) come from there.
set(KOMPOU_GNOME_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(KOMPOU_GNOME_DEPS_PREFIX "" CACHE PATH "A prefix of the gnome backend's dependencies (built there when missing)")

# The key: the script, the patches and the platform.
file(GLOB _gnome_patches CONFIGURE_DEPENDS "${KOMPOU_GNOME_DIR}/deps/patches/*.patch")
list(SORT _gnome_patches)
set(_gnome_key "${CMAKE_SYSTEM_NAME};${CMAKE_SYSTEM_PROCESSOR};${CMAKE_OSX_ARCHITECTURES}")
foreach(f "${KOMPOU_GNOME_DIR}/deps/build-deps.sh" ${_gnome_patches})
    file(SHA256 "${f}" h)
    string(APPEND _gnome_key ";${h}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${f}")
endforeach()
string(SHA256 _gnome_key "${_gnome_key}")
string(SUBSTRING "${_gnome_key}" 0 16 _gnome_key)
if(KOMPOU_GNOME_DEPS_PREFIX)
    get_filename_component(_gnome_prefix "${KOMPOU_GNOME_DEPS_PREFIX}" ABSOLUTE)
else()
    set(_gnome_prefix "${CMAKE_BINARY_DIR}/_deps/gnome-${_gnome_key}")
endif()
set(_gnome_stamp "${_gnome_prefix}/.kompou-deps")
set(_gnome_have "")
if(EXISTS "${_gnome_stamp}")
    file(READ "${_gnome_stamp}" _gnome_have)
    string(STRIP "${_gnome_have}" _gnome_have)
endif()
if(NOT _gnome_have STREQUAL _gnome_key)
    foreach(tool meson ninja pkg-config)
        find_program(_gnome_tool_${tool} ${tool})
        if(NOT _gnome_tool_${tool})
            message(FATAL_ERROR "porting: building the gnome backend's dependencies needs ${tool} on PATH "
                "(pip install meson ninja pkgconf), or -DKOMPOU_GNOME_DEPS_PREFIX=<a prefix built before>")
        endif()
    endforeach()
    message(STATUS "porting: building libmsi, libgcab and their dependencies into ${_gnome_prefix} (a few minutes)")
    file(REMOVE_RECURSE "${_gnome_prefix}")
    set(_gnome_work "${CMAKE_BINARY_DIR}/_deps/gnome-work")
    file(REMOVE_RECURSE "${_gnome_work}")
    set(_gnome_env "")
    if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
        list(APPEND _gnome_env "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env --unset=MAKEFLAGS --unset=MFLAGS ${_gnome_env}
                sh "${KOMPOU_GNOME_DIR}/deps/build-deps.sh" "${_gnome_prefix}" "${_gnome_work}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "porting: building the gnome backend's dependencies failed (exit ${rc}):\n${out}\n${err}")
    endif()
    file(REMOVE_RECURSE "${_gnome_work}")
    file(WRITE "${_gnome_stamp}" "${_gnome_key}\n")
endif()
message(STATUS "porting: the gnome backend's dependencies: ${_gnome_prefix}")
# The prefixes of earlier keys go (in the default location only).
if(NOT KOMPOU_GNOME_DEPS_PREFIX)
    file(GLOB _gnome_old LIST_DIRECTORIES true "${CMAKE_BINARY_DIR}/_deps/gnome-*")
    foreach(o IN LISTS _gnome_old)
        if(IS_DIRECTORY "${o}" AND NOT o STREQUAL _gnome_prefix AND NOT o MATCHES "/gnome-work$")
            file(REMOVE_RECURSE "${o}")
        endif()
    endforeach()
endif()
# pkg_check_modules keeps its result and the path of each library in the cache: it must look again when the prefix
# or its key changed. (Not KOMPOU_GNOME_PREFIX: pkg_check_modules(KOMPOU_GNOME) sets that one.)
if(NOT "${KOMPOU_GNOME_DEPS_DIR};${KOMPOU_GNOME_DEPS_KEY}" STREQUAL "${_gnome_prefix};${_gnome_key}")
    unset(__pkg_config_checked_KOMPOU_GNOME CACHE)
    get_cmake_property(_cached CACHE_VARIABLES)
    foreach(v IN LISTS _cached)
        if(v MATCHES "^pkgcfg_lib_KOMPOU_GNOME_")
            unset(${v} CACHE)
        endif()
    endforeach()
endif()
set(KOMPOU_GNOME_DEPS_DIR "${_gnome_prefix}" CACHE INTERNAL "")
set(KOMPOU_GNOME_DEPS_KEY "${_gnome_key}" CACHE INTERNAL "")

find_package(PkgConfig REQUIRED)
set(ENV{PKG_CONFIG_LIBDIR} "${_gnome_prefix}/lib/pkgconfig")
set(ENV{PKG_CONFIG_PATH} "")
pkg_check_modules(KOMPOU_GNOME REQUIRED IMPORTED_TARGET libmsi-1.0 libgcab-1.0 gio-2.0 gobject-2.0 glib-2.0)

add_library(kompou_backend STATIC
    "${KOMPOU_GNOME_DIR}/src/Cabinet.cpp"
    "${KOMPOU_GNOME_DIR}/src/CodePage.cpp"
    "${KOMPOU_GNOME_DIR}/src/Database.cpp"
    "${KOMPOU_PORTING_DIR}/common/backend/Records.cpp"
    "${KOMPOU_PORTING_DIR}/common/backend/Sql.cpp")
target_include_directories(kompou_backend PRIVATE "${KOMPOU_PORTING_DIR}/common/winapi/src" "${KOMPOU_PORTING_DIR}/common/backend")
target_link_libraries(kompou_backend PUBLIC kompou_winapi PkgConfig::KOMPOU_GNOME)
if(APPLE)
    target_link_libraries(kompou_backend PUBLIC iconv)  # the system's libiconv
else()
    # DT_RPATH, not DT_RUNPATH: the rpath also applies to the libraries' own dependencies (libmsi -> libgsf -> GLib),
    # so they come from the prefix and not from the system's GLib.
    target_link_options(kompou_backend INTERFACE "LINKER:--disable-new-dtags")
endif()
kompou_porting_own_warnings(kompou_backend)

# The LGPL source offer of the libraries above (deps/source-offer.sh): <build>/kompou-gnome-sources.tar.gz.
add_custom_target(kompou_gnome_sources
    COMMAND sh "${KOMPOU_GNOME_DIR}/deps/source-offer.sh" "${_gnome_prefix}" "${CMAKE_BINARY_DIR}/kompou-gnome-sources.tar.gz"
    COMMENT "Writing the source offer of the gnome backend's libraries"
    VERBATIM)

# Installing (Porting.cmake calls it after kompou is installed, macos/common/Gui.cmake after kompou-gui.app):
#   kompou_backend_install(<target> <binary under the prefix> <library folder under the prefix> <install rpath>)
# The target's install rpath, then deps/bundle.sh copies the libraries it loads to the folder and takes the prefix
# out of every reference.
function(kompou_backend_install target binary libdir rpath)
    set_target_properties(${target} PROPERTIES INSTALL_RPATH "${rpath}")
    install(CODE "
        execute_process(COMMAND sh \"${KOMPOU_GNOME_DIR}/deps/bundle.sh\" \"${KOMPOU_GNOME_DEPS_DIR}\"
            \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${binary}\"
            \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${libdir}\"
            COMMAND_ERROR_IS_FATAL ANY)")
endfunction()
