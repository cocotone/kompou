# The readers of .pkg and .dmg files, for the experimental `kompou import` and `kompou diff` of these files (docs/macos.md,
# "Enabling the import"), are apart from the rest of kompou:
#
# - No other source file includes their headers but src/cli/Commands.cpp, and that only inside #if KOMPOU_MACOS_IMPORT. So the
#   option changes nothing of how packages are built and signed, or of the import of a .msi.
# - What they share with the readers of Linux packages (core/CpioReader, core/Inflate, core/OutputFolder, core/PackageDiff) is used
#   by these two alone.
# - A kompou without the import has none of the code of the readers, and one with it has it.
#
#   cmake -DROOT=<the repository> -DKOMPOU=<kompou> -DMACOS_IMPORT=<ON|OFF> -P ImportSeparation.cmake
cmake_minimum_required(VERSION 3.25)

set(_errors 0)
macro(problem)
  message(SEND_ERROR "${ARGV0}")
  math(EXPR _errors "${_errors} + 1")
endmacro()

# KOMPOU_MACOS_IMPORT_SOURCES of src/CMakeLists.txt, without the extension.
set(_readers core/Xml dmg/Read pkg/Compare pkg/Import pkg/LanguagesReader pkg/OtherTools pkg/Read
    pkg/XarReader)
list(JOIN _readers "|" _names)
set(_shared "core/CpioReader|core/Inflate|core/OutputFolder|core/PackageDiff")
set(_caller src/cli/Commands.cpp)
set(_called FALSE)
file(GLOB_RECURSE _sources RELATIVE "${ROOT}" "${ROOT}/src/*.cpp" "${ROOT}/src/*.h" "${ROOT}/porting/common/src/*.cpp"
     "${ROOT}/porting/common/src/*.h" "${ROOT}/porting/common/include/*.h")
foreach(_source IN LISTS _sources)
  if(_source MATCHES "^src/(${_names}|${_shared})\\.(cpp|h)$")
    continue()
  endif()
  file(STRINGS "${ROOT}/${_source}" _lines REGEX "^#include \"(${_shared})\\.h\"")
  if(_lines AND NOT _source MATCHES "^src/linuxpkg/")
    problem("${_source}: ${_lines}: only the readers of packages use this")
  endif()
  file(STRINGS "${ROOT}/${_source}" _lines REGEX "^#(include \"(${_names})\\.h\"|if|el|endif)")
  set(_inside FALSE)
  foreach(_line IN LISTS _lines)
    if(_line MATCHES "^#if KOMPOU_MACOS_IMPORT$")
      set(_inside TRUE)
    elseif(_line MATCHES "^#(if|el|endif)")
      set(_inside FALSE)
    elseif(NOT _source STREQUAL _caller)
      problem("${_source}: ${_line}: only ${_caller} calls the readers of .pkg and .dmg files")
    elseif(NOT _inside)
      problem("${_source}: ${_line}: this include must be inside #if KOMPOU_MACOS_IMPORT")
    else()
      set(_called TRUE)
    endif()
  endforeach()
endforeach()
# The search finds what it is for.
if(NOT _called)
  problem("found no include of the readers in ${_caller}")
endif()

# Texts that only the readers have, of pkg/Read.cpp, dmg/Read.cpp and pkg/Compare.cpp. They are long: a compiler can put a short one
# into the instructions, in pieces that this does not find.
foreach(_text "the archive is compressed with pbzx" "the disk image has no list of its partitions"
        "the same elements, written in another way")
  file(STRINGS "${KOMPOU}" _found LIMIT_COUNT 1 REGEX "${_text}")
  if(MACOS_IMPORT AND NOT _found)
    problem("${KOMPOU} has the import of .pkg and .dmg files, but not the text '${_text}' of the readers: name another one here")
  elseif(NOT MACOS_IMPORT AND _found)
    problem("${KOMPOU} is built without the import of .pkg and .dmg files, but has '${_text}' of the readers")
  endif()
endforeach()
if(_errors EQUAL 0)
  message(STATUS "macos.import-separation: ok")
endif()
