# A .deb built twice is the same file, on every system the same one, and a reader of its own (bsdtar, libarchive) reads it.
#   cmake -DKOMPOU=<kompou> -DENTRY=<tests/integration/keys-linux.ts> -DWORK=<folder> [-DBSDTAR=<bsdtar>] -P DebArchive.cmake
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
set(ENV{SOURCE_DATE_EPOCH} 1700000000)
unset(ENV{KEYS_LINUX_VERSION})
unset(ENV{KEYS_LINUX_PLATFORM})
foreach(_n 1 2)
  # The build makes the folder of the package.
  execute_process(COMMAND "${KOMPOU}" build "${ENTRY}" --target deb -o "${WORK}/${_n}.deb"
                  RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0 OR _out MATCHES "(error|warning) KOMPOU")
    message(FATAL_ERROR "kompou build --target deb failed:\n${_out}")
  endif()
endforeach()
file(SHA256 "${WORK}/1.deb" _one)
file(SHA256 "${WORK}/2.deb" _two)
if(NOT _one STREQUAL _two)
  message(FATAL_ERROR "two builds of ${ENTRY} gave different packages")
endif()
# The bytes do not depend on the system. After an intended change of the package, put the new hash here.
set(_expected 574105fe56c05b670c5caf30fe69218df5dc5c6a8dd1e496d1f16cea4fc0be2b)
if(NOT _one STREQUAL _expected)
  message(FATAL_ERROR "the package has other bytes than on the other systems: ${_one}, not ${_expected}")
endif()

if(NOT BSDTAR)
  message(STATUS "no bsdtar: the archive was not read back")
  return()
endif()
function(tar out)
  execute_process(COMMAND "${BSDTAR}" ${ARGN} RESULT_VARIABLE _rc OUTPUT_VARIABLE _text ERROR_VARIABLE _err)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "bsdtar ${ARGN}:\n${_err}")
  endif()
  set(${out} "${_text}" PARENT_SCOPE)
endfunction()
tar(_members -tf "${WORK}/1.deb")
if(NOT _members MATCHES "^debian-binary\r?\ncontrol\\.tar\\.gz\r?\ndata\\.tar\\.gz\r?\n$")
  message(FATAL_ERROR "unexpected members:\n${_members}")
endif()
tar(_ignored -xf "${WORK}/1.deb" -C "${WORK}")
tar(_control -tf "${WORK}/control.tar.gz")
string(REGEX REPLACE "\r?\n" " " _control "${_control}")
if(NOT _control STREQUAL "./ ./conffiles ./control ./postinst ./postrm ./preinst ./prerm ")
  message(FATAL_ERROR "unexpected control files: ${_control}")
endif()
tar(_data -tvf "${WORK}/data.tar.gz")
foreach(_line
    "drwxr-xr-x +0 root +root +0 [^\n]* \\./opt/kompou-keys/state/"
    "-rwxr-xr-x +0 root +root +[0-9]+ [^\n]* \\./opt/kompou-keys/kompou-keys\r?\n"
    "-rw-r--r-- +0 root +root +[0-9]+ [^\n]* \\./etc/kompou-keys/keys\\.conf"
    "lrwxrwxrwx +0 root +root +0 [^\n]* \\./usr/bin/kompou-keys -> /opt/kompou-keys/kompou-keys")
  if(NOT _data MATCHES "${_line}")
    message(FATAL_ERROR "no entry ${_line} in\n${_data}")
  endif()
endforeach()
message(STATUS "deb-archive: ok")
