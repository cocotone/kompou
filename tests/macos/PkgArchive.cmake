# A .pkg built twice is the same file, and a xar reader of its own (bsdtar, libarchive) reads it: the
# product archive, then the Payload and Scripts (cpio, gzip) of its packages, with the files' modes.
#   cmake -DKOMPOU=<kompou> -DENTRY=<installer.ts> -DCHECKS=keys|plugin|peruser -DWORK=<folder> [-DBSDTAR=<bsdtar>]
#         -P PkgArchive.cmake
# CHECKS says what to look for: keys (tests/integration/keys-macos.ts), plugin (tests/macos/audio-plugin.ts)
# or peruser (tests/macos/per-user.ts).
# The time in the packages comes from SOURCE_DATE_EPOCH, which this script sets.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(ENV{SOURCE_DATE_EPOCH} 1700000000)
foreach(_n 1 2)
  execute_process(COMMAND "${KOMPOU}" build "${ENTRY}" --target pkg -o "${WORK}/${_n}.pkg"
                  RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "kompou build --target pkg failed:\n${_out}")
  endif()
endforeach()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${WORK}/1.pkg" "${WORK}/2.pkg" RESULT_VARIABLE _same)
if(NOT _same EQUAL 0)
  message(FATAL_ERROR "two builds of ${ENTRY} gave different packages")
endif()

if(NOT BSDTAR)
  message(STATUS "no bsdtar: the archive was not read back")
  return()
endif()

function(list_archive archive out)
  execute_process(COMMAND "${BSDTAR}" -tvf "${archive}" RESULT_VARIABLE _rc OUTPUT_VARIABLE _list ERROR_VARIABLE _err)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "bsdtar cannot read ${archive}:\n${_err}")
  endif()
  set(${out} "${_list}" PARENT_SCOPE)
endfunction()

function(expect text regex what)
  if(NOT text MATCHES "${regex}")
    message(FATAL_ERROR "${what}: no match for ${regex} in\n${text}")
  endif()
endfunction()

list_archive("${WORK}/1.pkg" _toc)
file(MAKE_DIRECTORY "${WORK}/x")
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/1.pkg" -C "${WORK}/x" RESULT_VARIABLE _rc ERROR_VARIABLE _err)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "bsdtar cannot extract the package (a checksum of the archive?):\n${_err}")
endif()
file(READ "${WORK}/x/Distribution" _distribution)

if(CHECKS STREQUAL "keys")
  foreach(_entry Distribution Resources/welcome.txt Resources/license.txt Main.pkg/Bom Main.pkg/Payload Main.pkg/PackageInfo
                 preinstall.pkg/Scripts postinstall.pkg/Scripts)
    expect("${_toc}" " ${_entry}\n" "the product archive")
  endforeach()
  expect("${_distribution}" "<pkg-ref id=\"com.example.kompou.keys.main\" version=\"1.2.3\"[^>]*>#Main.pkg</pkg-ref>" "Distribution")
  file(READ "${WORK}/x/Main.pkg/PackageInfo" _info)
  expect("${_info}" "<payload numberOfFiles=\"5\"" "PackageInfo")
  list_archive("${WORK}/x/Main.pkg/Payload" _payload)
  expect("${_payload}" "drwxr-xr-x +[^\n]* \\./Library/Application Support/Keys macOS\n" "the Payload")
  expect("${_payload}" "-rw-r--r-- +[^\n]* \\./Library/Application Support/Keys macOS/hello.txt\n" "the Payload")
  list_archive("${WORK}/x/preinstall.pkg/Scripts" _scripts)
  expect("${_scripts}" "-rwxr-xr-x +[^\n]* \\./preinstall\n" "the Scripts")
elseif(CHECKS STREQUAL "plugin")
  # A package and a choice per format; CLAP is not selected (level 2).
  expect("${_distribution}" "customize=\"allow\"" "Distribution")
  expect("${_distribution}" "<choice id=\"com.example.kompou.unitsynth.clap\"[^>]*start_selected=\"false\"" "Distribution")
  foreach(_format VST3:VST3/Unit.vst3 AU:Components/Unit.component CLAP:CLAP/Unit.clap)
    string(REPLACE ":" ";" _parts "${_format}")
    list(GET _parts 0 _feature)
    list(GET _parts 1 _bundle)
    list_archive("${WORK}/x/${_feature}.pkg/Payload" _payload)
    expect("${_payload}" "drwxr-xr-x +[^\n]* \\./Library/Audio/Plug-Ins/${_bundle}/Contents/MacOS\n" "${_feature}")
    expect("${_payload}" "-rwxr-xr-x +[^\n]* \\./Library/Audio/Plug-Ins/${_bundle}/Contents/MacOS/Unit\n" "${_feature}")
    expect("${_payload}" "-rw-r--r-- +[^\n]* \\./Library/Audio/Plug-Ins/${_bundle}/Contents/Info.plist\n" "${_feature}")
  endforeach()
elseif(CHECKS STREQUAL "peruser")
  # The home folder only, installed without root.
  expect("${_distribution}" "<domains enable_anywhere=\"false\" enable_currentUserHome=\"true\" enable_localSystem=\"false\"/>"
         "Distribution")
  file(READ "${WORK}/x/Main.pkg/PackageInfo" _info)
  expect("${_info}" " auth=\"none\"" "PackageInfo")
  list_archive("${WORK}/x/Main.pkg/Payload" _payload)
  expect("${_payload}" "-rw-r--r-- +[^\n]* \\./Library/Application Support/Kompou Per User/hello.txt\n" "the Payload")
else()
  message(FATAL_ERROR "CHECKS must be keys, plugin or peruser")
endif()
