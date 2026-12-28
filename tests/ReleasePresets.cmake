# The releases are built with the macOS targets (docs/macos.md) and without what is experimental, the import of .pkg and .dmg files and the
# Linux targets (docs/linux.md): the option KOMPOU_MACOS_TARGETS is ON, and KOMPOU_MACOS_IMPORT and KOMPOU_LINUX_TARGETS are OFF, in the release presets (*-all-hosts), and by default in the root's
# CMakeLists.txt and in porting/ (the release builds for macOS and Linux). The tests macos.* and linux.* cannot tell: they follow
# the options of their build.
#   cmake -DROOT=<the repository> -P ReleasePresets.cmake
cmake_minimum_required(VERSION 3.25)

set(_KOMPOU_MACOS_TARGETS ON)
set(_KOMPOU_MACOS_IMPORT OFF)
set(_KOMPOU_LINUX_TARGETS OFF)

file(READ "${ROOT}/CMakePresets.json" _json)
string(JSON _count LENGTH "${_json}" configurePresets)
math(EXPR _last "${_count} - 1")
set(_checked "")
foreach(_i RANGE ${_last})
  string(JSON _name GET "${_json}" configurePresets ${_i} name)
  if(NOT _name MATCHES "-all-hosts$")
    continue()
  endif()
  foreach(_option KOMPOU_MACOS_TARGETS KOMPOU_MACOS_IMPORT KOMPOU_LINUX_TARGETS)
    string(JSON _value ERROR_VARIABLE _error GET "${_json}" configurePresets ${_i} cacheVariables ${_option})
    if(NOT _value STREQUAL "${_${_option}}")
      message(SEND_ERROR "CMakePresets.json: the release preset ${_name} must set ${_option} to ${_${_option}}, not ${_value}")
    endif()
  endforeach()
  list(APPEND _checked "${_name}")
endforeach()
if(NOT "${_checked}" STREQUAL "x64-all-hosts;x86-all-hosts;arm64-all-hosts")
  message(SEND_ERROR "CMakePresets.json: expected the release presets of x64, x86 and arm64, found '${_checked}'")
endif()

foreach(_file CMakeLists.txt porting/common/cmake/Porting.cmake)
  file(READ "${ROOT}/${_file}" _text)
  foreach(_option KOMPOU_MACOS_TARGETS KOMPOU_MACOS_IMPORT KOMPOU_LINUX_TARGETS)
    if(NOT _text MATCHES "\noption\\(${_option} \"[^\"]*\" ${_${_option}}\\)")
      message(SEND_ERROR "${_file}: the option ${_option} must be ${_${_option}} by default")
    endif()
  endforeach()
endforeach()
