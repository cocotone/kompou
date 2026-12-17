# A .dmg built twice is the same file, ends with the UDIF trailer ("koly"), and carries the .pkg that
# --target pkg writes, byte for byte. With 7-Zip (it reads UDIF images and HFS+ volumes) the image is tested
# (its checksums), listed and unpacked.
#   cmake -DKOMPOU=<kompou> -DENTRY=<installer.ts> -DNAME=<product name> -DWORK=<folder> [-DBACKGROUND=<file name>]
#         [-DSEVENZIP=<7z>] -P DmgImage.cmake
# (7-Zip of Windows writes '\' between names, and CR LF.)
# NAME is the volume's name and the package's (Keys macOS: tests/integration/keys-macos.ts); BACKGROUND the
# picture of the Finder window, when the definition has one.
# The time in the image comes from SOURCE_DATE_EPOCH, which this script sets.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(ENV{SOURCE_DATE_EPOCH} 1700000000)

function(run what)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "${what} failed:\n${_out}")
  endif()
  set(_out "${_out}" PARENT_SCOPE)
endfunction()

function(expect text regex what)
  if(NOT text MATCHES "${regex}")
    message(FATAL_ERROR "${what}: no match for ${regex} in\n${text}")
  endif()
endfunction()

foreach(_n 1 2)
  run("kompou build --target dmg" "${KOMPOU}" build "${ENTRY}" --target dmg -o "${WORK}/${_n}.dmg")
endforeach()
expect("${_out}" "built [^\n]*2\\.dmg \\(the volume \"${NAME}\" with ${NAME}\\.pkg\\)" "kompou build --target dmg")
if(_out MATCHES "(error|warning) KOMPOU")
  message(FATAL_ERROR "kompou build --target dmg reported a problem:\n${_out}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${WORK}/1.dmg" "${WORK}/2.dmg" RESULT_VARIABLE _same)
if(NOT _same EQUAL 0)
  message(FATAL_ERROR "two builds of ${ENTRY} gave different disk images")
endif()
file(SIZE "${WORK}/1.dmg" _size)
math(EXPR _trailer "${_size} - 512")
file(READ "${WORK}/1.dmg" _koly OFFSET ${_trailer} LIMIT 4 HEX)
if(NOT _koly STREQUAL "6b6f6c79")
  message(FATAL_ERROR "the disk image does not end with the koly trailer (${_koly})")
endif()
run("kompou build --target pkg" "${KOMPOU}" build "${ENTRY}" --target pkg -o "${WORK}/alone.pkg")
# The uninstaller next to the disk image is the one next to the package.
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${WORK}/Uninstall 1.pkg" "${WORK}/Uninstall alone.pkg" RESULT_VARIABLE _same)
if(NOT _same EQUAL 0)
  message(FATAL_ERROR "the uninstaller next to the disk image is missing, or not the one next to the package")
endif()

if(NOT SEVENZIP)
  message(STATUS "no 7-Zip: the disk image was not read back")
  return()
endif()
# The image as UDIF (the checksums of its data and its partition), then the volume inside.
run("7z t -tdmg" "${SEVENZIP}" t -tdmg "${WORK}/1.dmg")
expect("${_out}" "Everything is Ok" "7z t -tdmg")
run("7z l" "${SEVENZIP}" l "${WORK}/1.dmg")
expect("${_out}" "Type = HFS" "7z l")
expect("${_out}" " ${NAME}[/\\\\]${NAME}\\.pkg\r?\n" "7z l")
expect("${_out}" " ${NAME}[/\\\\]\\.DS_Store\r?\n" "7z l")
if(BACKGROUND)
  expect("${_out}" " ${NAME}[/\\\\]\\.background[/\\\\]${BACKGROUND}\r?\n" "7z l")
elseif(_out MATCHES "\\.background")
  message(FATAL_ERROR "a picture that the definition does not have:\n${_out}")
endif()
run("7z x" "${SEVENZIP}" x -y "-o${WORK}/x" "${WORK}/1.dmg")
execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files "${WORK}/x/${NAME}/${NAME}.pkg" "${WORK}/alone.pkg" RESULT_VARIABLE _same)
if(NOT _same EQUAL 0)
  message(FATAL_ERROR "the .pkg in the disk image is not the .pkg of --target pkg")
endif()
