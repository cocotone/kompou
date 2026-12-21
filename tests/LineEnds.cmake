# The files cmd.exe runs (*.bat, *.cmd) have CR LF line ends in this checkout, whatever its core.eol and core.autocrlf:
# .gitattributes must give each of them eol=crlf. A checkout setting alone must not decide them: the CI checks out with
# LF line ends (.github/workflows/test.yml), and a clone on macOS or Linux has them too, and
# extras/vcredist/scripts/New-VcRuntimeTemplate.ps1 copies its .cmd templates as they are into a user's setup folder.
#   cmake -DROOT=<the repository> -DGIT=<git> -P LineEnds.cmake
#
# Left out: the payloads of examples/, which their packages install as test data (the cross test compares those
# bytes between the OSes, which only needs them the same everywhere).
cmake_minimum_required(VERSION 3.25)

execute_process(COMMAND "${GIT}" -C "${ROOT}" ls-files -- "*.bat" "*.cmd"
                OUTPUT_VARIABLE _listed RESULT_VARIABLE _code ERROR_VARIABLE _error)
if(NOT _code EQUAL 0)
  message(FATAL_ERROR "git ls-files failed (${_code}): ${_error}")
endif()
string(REGEX REPLACE "\n$" "" _listed "${_listed}")
string(REPLACE "\n" ";" _files "${_listed}")

set(_checked 0)
foreach(_file IN LISTS _files)
  if(_file MATCHES "^examples/[^/]+/payload/")
    continue()
  endif()
  # In hex, one byte after another (" 0d 0a"): file(READ) as text leaves out the CRs.
  file(READ "${ROOT}/${_file}" _hex HEX)
  string(REGEX REPLACE "(..)" " \\1" _bytes "${_hex}")
  string(REPLACE " 0d 0a" "" _rest "${_bytes}")
  string(FIND "${_rest}" " 0a" _lf)
  if(NOT _lf EQUAL -1 OR _bytes STREQUAL _rest)
    message(SEND_ERROR "${_file}: not CR LF line ends in this checkout; give it eol=crlf in .gitattributes")
  endif()
  math(EXPR _checked "${_checked} + 1")
endforeach()
# The scripts of scripts/ are always there: an empty list would mean git listed nothing.
if(NOT "scripts/test.bat" IN_LIST _files)
  message(SEND_ERROR "git ls-files did not list scripts/test.bat: '${_listed}'")
endif()
message(STATUS "line ends: ${_checked} files checked")
