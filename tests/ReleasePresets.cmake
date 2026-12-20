# The releases are built with the macOS targets (docs/macos.md): the option KOMPOU_MACOS_TARGETS is ON in the release
# presets (*-all-hosts), and by default in the root's CMakeLists.txt and in porting/ (the release builds for macOS and
# Linux). The tests macos.* cannot tell: a build with the option OFF does not have them.
#   cmake -DROOT=<the repository> -P ReleasePresets.cmake
cmake_minimum_required(VERSION 3.25)

file(READ "${ROOT}/CMakePresets.json" _json)
string(JSON _count LENGTH "${_json}" configurePresets)
math(EXPR _last "${_count} - 1")
set(_checked "")
foreach(_i RANGE ${_last})
  string(JSON _name GET "${_json}" configurePresets ${_i} name)
  if(NOT _name MATCHES "-all-hosts$")
    continue()
  endif()
  string(JSON _value ERROR_VARIABLE _error GET "${_json}" configurePresets ${_i} cacheVariables KOMPOU_MACOS_TARGETS)
  if(NOT _value STREQUAL "ON")
    message(SEND_ERROR "CMakePresets.json: the release preset ${_name} must set KOMPOU_MACOS_TARGETS to ON, not ${_value}")
  endif()
  list(APPEND _checked "${_name}")
endforeach()
if(NOT "${_checked}" STREQUAL "x64-all-hosts;x86-all-hosts;arm64-all-hosts")
  message(SEND_ERROR "CMakePresets.json: expected the release presets of x64, x86 and arm64, found '${_checked}'")
endif()

foreach(_file CMakeLists.txt porting/common/cmake/Porting.cmake)
  file(READ "${ROOT}/${_file}" _text)
  if(NOT _text MATCHES "\noption\\(KOMPOU_MACOS_TARGETS \"[^\"]*\" ON\\)")
    message(SEND_ERROR "${_file}: the option KOMPOU_MACOS_TARGETS must be ON by default")
  endif()
endforeach()
