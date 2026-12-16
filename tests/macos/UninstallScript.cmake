# Runs the script of an uninstaller that kompou wrote, in a folder that stands for the disk, with a pkgutil that reads its
# receipts from another folder (nothing is installed, no root): what it deletes, what it keeps, and the receipts.
# tests/macos/ci/uninstall-check.sh runs the uninstallers with Apple's installer and pkgutil, on a Mac that may be changed.
#   cmake -DKOMPOU=<kompou> -DBSDTAR=<bsdtar> -DWORK=<folder> -P UninstallScript.cmake
# The definition is CommonJS, which kompou reads without esbuild too. For macOS and Linux: it needs sh.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/bin" "${WORK}/x" "${WORK}/scripts")
file(WRITE "${WORK}/file.txt" "a file\n")
file(WRITE "${WORK}/installer.js" "
const { defineProduct } = require(\"kompou\");
module.exports = defineProduct({
  product: { name: \"Receipts\", manufacturer: \"Kompou tests\", version: \"1.0.0\", upgradeCode: \"{6A1E9D52-3C84-4B07-A5F1-92D7C08E4B63}\" },
  directories: { INSTALLFOLDER: { parent: \"MacApplicationSupportFolder\", name: \"Receipts\" } },
  features: { Main: {} },
  components: { Main: { directory: \"INSTALLFOLDER\", feature: \"Main\", files: [{ source: \"file.txt\", keyPath: true }] } },
  macos: { pkg: { identifier: \"com.example.kompou.receipts\" } },
});
")
execute_process(COMMAND "${KOMPOU}" build "${WORK}/installer.js" --target pkg -o "${WORK}/r.pkg"
                RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "kompou build failed:\n${_out}")
endif()
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/Uninstall r.pkg" -C "${WORK}/x" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/x/uninstaller.pkg/Scripts" -C "${WORK}/scripts" COMMAND_ERROR_IS_FATAL ANY)

# The script sets PATH itself: put the programs below before those of the system.
file(READ "${WORK}/scripts/postinstall" _script)
string(REPLACE " PATH=/usr/bin:" " PATH='${WORK}/bin':/usr/bin:" _patched "${_script}")
if(_patched STREQUAL _script)
  message(FATAL_ERROR "the script does not set PATH as expected:\n${_script}")
endif()
file(WRITE "${WORK}/uninstall.sh" "${_patched}")

# A receipt is a folder receipts/<id> with the files "location" and "files". Without "files" it is damaged: like Apple's,
# this pkgutil then writes a message and no paths, and ends with 0 (seen on macOS 26 with an empty or cut off .bom).
file(WRITE "${WORK}/bin/pkgutil" [=[#!/bin/sh
[ "$1" = --volume ] && [ "$2" = "$DISK" ] || { echo "pkgutil: not the volume $DISK: $*" >&2; exit 2; }
shift 2
receipt="$RECEIPTS/${2:-}"
case $1 in
  --pkgs) ls "$RECEIPTS" ;;
  --pkg-info) [ -d "$receipt" ] && echo "package-id: $2" && echo "location: $(cat "$receipt/location")" ;;
  --files) cat "$receipt/files" 2> /dev/null || echo "can't read from $receipt.bom" >&2 ;;
  --forget) rm -r "$receipt" ;;
  *) exit 2 ;;
esac
]=])
file(WRITE "${WORK}/bin/launchctl" "#!/bin/sh\nexit 1\n")
file(CHMOD "${WORK}/bin/pkgutil" "${WORK}/bin/launchctl" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

set(id com.example.kompou.receipts.main)
set(support "Library/Application Support")

macro(start name)
  set(case "${name}")
  set(disk "${WORK}/${name}/disk")
  set(receipts "${WORK}/${name}/receipts")
  file(MAKE_DIRECTORY "${disk}" "${receipts}")
endmacro()

# <id> <location> <path>...: installs a package with these paths, relative to <location>; one that ends with "/" is a folder.
function(install id location)
  file(WRITE "${receipts}/${id}/location" "${location}\n")
  set(_list "")
  foreach(_path ${ARGN})
    if(_path MATCHES "/$")
      string(REGEX REPLACE "/$" "" _path "${_path}")
      file(MAKE_DIRECTORY "${disk}/${location}/${_path}")
    else()
      file(WRITE "${disk}/${location}/${_path}" "${id}\n")
    endif()
    string(APPEND _list "${_path}\n")
  endforeach()
  file(WRITE "${receipts}/${id}/files" "${_list}")
endfunction()

# <exit code> <regex of the output>
function(uninstall code regex)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "DISK=${disk}" "RECEIPTS=${receipts}"
                          sh "${WORK}/uninstall.sh" "${WORK}/Uninstall r.pkg" "${disk}" "${disk}"
                  RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL code OR NOT _out MATCHES "${regex}")
    message(FATAL_ERROR "${case}: expected exit code ${code} and ${regex}, got ${_rc} and\n${_out}")
  endif()
endfunction()

function(expect_there)
  foreach(_path ${ARGN})
    if(NOT EXISTS "${disk}/${_path}")
      message(FATAL_ERROR "${case}: ${_path} is gone")
    endif()
  endforeach()
endfunction()
function(expect_gone)
  foreach(_path ${ARGN})
    if(EXISTS "${disk}/${_path}")
      message(FATAL_ERROR "${case}: ${_path} is left over")
    endif()
  endforeach()
endfunction()
# <id>...: the receipts that are left, in the order of their names.
function(expect_receipts)
  file(GLOB _left RELATIVE "${receipts}" "${receipts}/*")
  if(NOT "${_left}" STREQUAL "${ARGN}")
    message(FATAL_ERROR "${case}: expected the receipts '${ARGN}', got '${_left}'")
  endif()
endfunction()

set(own "Library/" "${support}/" "${support}/Receipts/" "${support}/Receipts/own.txt" "${support}/Receipts/shared.txt")

start(plain)
install(${id} "" ${own})
uninstall(0 "removed ${id}")
expect_gone("${support}/Receipts")
expect_there("${support}")
expect_receipts()

# Symbolic links: the links go, also one that points nowhere, and what they point to stays.
start(links)
install(${id} "" ${own} "${support}/Receipts/folder" "${support}/Receipts/nowhere")
file(WRITE "${disk}/${support}/Other/user.txt" "the user's\n")
file(REMOVE "${disk}/${support}/Receipts/folder" "${disk}/${support}/Receipts/nowhere")
file(CREATE_LINK ../Other "${disk}/${support}/Receipts/folder" SYMBOLIC)
file(CREATE_LINK missing "${disk}/${support}/Receipts/nowhere" SYMBOLIC)
uninstall(0 "removed ${id}")
foreach(_link folder nowhere)
  if(IS_SYMLINK "${disk}/${support}/Receipts/${_link}")
    message(FATAL_ERROR "links: ${_link} is left over")
  endif()
endforeach()
expect_gone("${support}/Receipts")
expect_there("${support}/Other/user.txt")
expect_receipts()

# Another package has shared.txt, with a location of its own and spaces in its id.
start(shared)
install(${id} "" ${own})
install("com.example.other Extra Files" "${support}/Receipts" shared.txt)
uninstall(0 "kept, another package has it: [^\n]*/shared\\.txt\n")
expect_gone("${support}/Receipts/own.txt")
expect_there("${support}/Receipts/shared.txt")
expect_receipts("com.example.other Extra Files")

# Another package has a folder that is empty, too, and the folder above it: they stay until that package is removed. Other
# empty folders go.
start(shared-folder)
install(${id} "" ${own} "${support}/Receipts/Presets/" "${support}/Receipts/Own/")
install(com.example.other "${support}/Receipts" Presets/)
uninstall(0 "removed ${id}")
expect_gone("${support}/Receipts/own.txt" "${support}/Receipts/Own")
expect_there("${support}/Receipts/Presets")
expect_receipts(com.example.other)

# The receipt of the other package cannot be read: nothing is deleted. Once it can be, the uninstaller runs again.
start(damaged)
install(${id} "" ${own})
install(com.example.other "" "${support}/Receipts/shared.txt")
file(RENAME "${receipts}/com.example.other/files" "${WORK}/damaged/files")
uninstall(1 "error: cannot read the receipt of another package, com\\.example\\.other,[^\n]*nothing was removed\n")
expect_there("${support}/Receipts/own.txt" "${support}/Receipts/shared.txt")
expect_receipts(${id} com.example.other)
file(RENAME "${WORK}/damaged/files" "${receipts}/com.example.other/files")
uninstall(0 "removed ${id}")
expect_gone("${support}/Receipts/own.txt")
expect_there("${support}/Receipts/shared.txt")
expect_receipts(com.example.other)

# Its own receipt cannot be read: nothing is deleted.
start(damaged-own)
install(${id} "" ${own})
file(REMOVE "${receipts}/${id}/files")
uninstall(1 "error: cannot read the receipt of ${id}\n")
expect_there("${support}/Receipts/own.txt")
expect_receipts(${id})

# A release that another tool built, with the same id and a location: its files go, with the folder of the location. A file
# at the same path below the root of the disk is not the product's.
start(location)
install(${id} "${support}/Receipts" own.txt sub/ sub/b.txt)
file(WRITE "${disk}/own.txt" "not the product's\n")
uninstall(0 "removed ${id}")
expect_gone("${support}/Receipts")
expect_there("${support}" own.txt)
expect_receipts()

# The location is a folder of macOS, which stays, also when it is empty.
start(location-of-macos)
install(${id} "Library/Audio/Plug-Ins/VST3" R.vst3/ R.vst3/Contents/ R.vst3/Contents/Info.plist)
uninstall(0 "removed ${id}")
expect_gone("Library/Audio/Plug-Ins/VST3/R.vst3")
expect_there("Library/Audio/Plug-Ins/VST3")
expect_receipts()
