# The writers of the experimental Linux targets, and the readers of `kompou import` and `kompou diff`, are apart from the rest of kompou (docs/linux.md, "Working on the Linux targets"):
#
# - No other source file includes their headers, but the three that call them, and those only inside #if KOMPOU_LINUX_TARGETS.
#   linuxpkg/Check.h and linuxpkg/Folders.h, which every build has (the check of a definition and the names of the folders),
#   are for all.
# - The writers of the other packages (src/msi, src/pkg, src/dmg) use nothing of src/linuxpkg but the names of the folders.
# - A kompou without the targets has none of the code of the writers, and one with them has it.
#
#   cmake -DROOT=<the repository> -DKOMPOU=<kompou> -DLINUX_TARGETS=<ON|OFF> -P Separation.cmake
cmake_minimum_required(VERSION 3.25)

set(_errors 0)
macro(problem)
  message(SEND_ERROR "${ARGV0}")
  math(EXPR _errors "${_errors} + 1")
endmacro()

set(_callers src/cli/Commands.cpp src/cli/SignCommand.cpp src/pipeline/BuildPipeline.cpp)
set(_called "")
file(GLOB_RECURSE _sources RELATIVE "${ROOT}" "${ROOT}/src/*.cpp" "${ROOT}/src/*.h" "${ROOT}/porting/common/src/*.cpp"
     "${ROOT}/porting/common/src/*.h" "${ROOT}/porting/common/include/*.h")
foreach(_source IN LISTS _sources)
  if(_source MATCHES "^src/linuxpkg/|^src/sign/RpmPackage\\.")
    continue()
  endif()
  file(STRINGS "${ROOT}/${_source}" _lines REGEX "^#(include \"(linuxpkg/|sign/RpmPackage)|if|el|endif)")
  set(_inside FALSE)
  foreach(_line IN LISTS _lines)
    if(_line MATCHES "^#if KOMPOU_LINUX_TARGETS$")
      set(_inside TRUE)
    elseif(_line MATCHES "^#(if|el|endif)")
      set(_inside FALSE)
    elseif(_line MATCHES "\"linuxpkg/Folders\\.h\"")
      continue()
    elseif(_line MATCHES "\"linuxpkg/Check\\.h\"" AND NOT _inside)
      if(_source MATCHES "^src/(msi|pkg|dmg)/")
        problem("${_source}: ${_line}: the writers of the other packages use linuxpkg/Folders.h only")
      endif()
    elseif(NOT _source IN_LIST _callers)
      problem("${_source}: ${_line}: only ${_callers} call the writers of the Linux packages")
    elseif(NOT _inside)
      problem("${_source}: ${_line}: this include must be inside #if KOMPOU_LINUX_TARGETS")
    else()
      list(APPEND _called "${_source}")
    endif()
  endforeach()
endforeach()
# The search finds what it is for.
list(REMOVE_DUPLICATES _called)
list(SORT _called)
if(NOT "${_called}" STREQUAL "${_callers}")
  problem("expected includes of the writers in ${_callers}, found them in '${_called}'")
endif()

# Texts that only the writers have, one of the .deb and one of the .rpm, and one of the import and of the comparison each. They are
# inside a long text (Scripts.cpp, Import.cpp, Compare.cpp): a compiler can put a short one into the instructions, in pieces that this does not find (GCC for x86-64 with -O3).
foreach(_text "deb-systemd-helper --quiet was-enabled" "systemctl --quiet is-active" "the definition cannot keep the identity of the package"
        "Give two complete packages, both .deb or both .rpm")
  file(STRINGS "${KOMPOU}" _found LIMIT_COUNT 1 REGEX "${_text}")
  if(LINUX_TARGETS AND NOT _found)
    problem("${KOMPOU} has the Linux targets, but not the text '${_text}' of their writers: name another one here")
  elseif(NOT LINUX_TARGETS AND _found)
    problem("${KOMPOU} is built without the Linux targets, but has '${_text}' of their writers")
  endif()
endforeach()
if(_errors EQUAL 0)
  message(STATUS "linux.separation: ok")
endif()
