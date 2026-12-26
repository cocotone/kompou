# Runs the script of an uninstaller that kompou wrote, in a folder that stands for the disk, with a pkgutil that reads its
# receipts from another folder (nothing is installed, no root): what it deletes, what it keeps, and the receipts.
# The same for the script with which an upgrade removes a feature of an earlier release (macos.pkg.previousFeatures).
# tests/macos/ci/uninstall-check.sh and install-check.sh run them with Apple's installer and pkgutil, on a Mac that may be
# changed.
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
  components: { Main: { directory: \"INSTALLFOLDER\", feature: \"Main\", files: [
    { source: \"file.txt\", name: \"own.txt\", keyPath: true }, { source: \"file.txt\", name: \"moved.txt\" }, { source: \"file.txt\", name: \"Banks.txt\" }] },
    Agent: { directory: \"MacLaunchAgentsFolder\", feature: \"Main\", files: [{ source: \"file.txt\", name: \"kept.plist\", keyPath: true }] } },
  macos: { pkg: { identifier: \"com.example.kompou.receipts\", previousFeatures: { Old: [] } } },
});
")
execute_process(COMMAND "${KOMPOU}" build "${WORK}/installer.js" --target pkg -o "${WORK}/r.pkg"
                RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "kompou build failed:\n${_out}")
endif()
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/Uninstall r.pkg" -C "${WORK}/x" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/x/uninstaller.pkg/Scripts" -C "${WORK}/scripts" COMMAND_ERROR_IS_FATAL ANY)

file(MAKE_DIRECTORY "${WORK}/p" "${WORK}/previous")
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/r.pkg" -C "${WORK}/p" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/p/Old-previous.pkg/Scripts" -C "${WORK}/previous" COMMAND_ERROR_IS_FATAL ANY)

# The scripts set PATH themselves: put the programs below before those of the system.
function(patch from to)
  file(READ "${from}" _script)
  string(REPLACE " PATH=/usr/bin:" " PATH='${WORK}/bin':/usr/bin:" _patched "${_script}")
  if(_patched STREQUAL _script)
    message(FATAL_ERROR "the script does not set PATH as expected:\n${_script}")
  endif()
  file(WRITE "${to}" "${_patched}")
endfunction()
patch("${WORK}/scripts/postinstall" "${WORK}/uninstall.sh")
patch("${WORK}/previous/postinstall" "${WORK}/upgrade.sh")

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
# With ROOT=yes the scripts take the user for root, who deletes with more care where a user could lead the way elsewhere.
# RACE is a command that runs between the look at a folder and the step into it, as a user could time it. The programs of the
# system are in other folders on each (stat of Alpine Linux is /bin/stat).
file(WRITE "${WORK}/bin/id" [=[#!/bin/sh
if [ "$1" = -u ] && [ -n "$ROOT" ]; then echo 0; else PATH=$SYSTEM_PATH exec id "$@"; fi
]=])
file(WRITE "${WORK}/bin/stat" [=[#!/bin/sh
PATH=$SYSTEM_PATH stat "$@" || exit
for last; do :; done
if [ -n "$RACE" ] && [ "$last" = . ] && [ "$1" != -c -o "$2" != %i ]; then eval "$RACE"; fi
]=])
# A job that is loaded is a file $JOBS/<domain>/<label>, with what launchctl prints about it.
file(WRITE "${WORK}/bin/launchctl" [=[#!/bin/sh
case $1 in
  print) cat "$JOBS/$2" 2> /dev/null ;;
  bootout) rm "$JOBS/$2" ;;
  *) exit 2 ;;
esac
]=])
file(CHMOD "${WORK}/bin/pkgutil" "${WORK}/bin/launchctl" "${WORK}/bin/id" "${WORK}/bin/stat" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)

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

# <script> <exit code> <regex of the output>
function(run script code regex)
  execute_process(COMMAND "${CMAKE_COMMAND}" -E env "DISK=${disk}" "RECEIPTS=${receipts}" "JOBS=${WORK}/${case}/jobs" "ROOT=${root}" "RACE=${race}"
                          "SYSTEM_PATH=/usr/bin:/bin:/usr/sbin:/sbin"
                          sh "${WORK}/${script}.sh" "${WORK}/r.pkg" "${disk}" "${disk}"
                  RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL code OR NOT _out MATCHES "${regex}")
    message(FATAL_ERROR "${case}: expected exit code ${code} and ${regex}, got ${_rc} and\n${_out}")
  endif()
endfunction()
function(uninstall code regex)
  run(uninstall ${code} "${regex}")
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
set(root "")
set(race "")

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

# An upgrade, whose script removes the feature Old of the release before. The receipt of Main is still the one of that
# release (the installer writes the new ones after the scripts), and the files are those of the new one.
set(old com.example.kompou.receipts.old)
set(folder "${support}/Receipts")

# moved.txt is in Main now. The files and folders that only Old had go, a file of the user and one of another product stay.
start(previous)
install(${old} "" ${own} "${folder}/moved.txt" "${folder}/old.txt" "${folder}/Old/" "${folder}/Old/a.txt" "${folder}/Full/" "${folder}/Full/a.txt")
install(${id} "" "${support}/" "${folder}/" "${folder}/own.txt")
install(com.example.other "" "${folder}/shared.txt")
file(WRITE "${disk}/${folder}/Full/user.txt" "the user's\n")
run(upgrade 0 "upgrade: removed ${old}\n")
expect_gone("${folder}/old.txt" "${folder}/Old" "${folder}/Full/a.txt")
expect_there("${folder}/own.txt" "${folder}/moved.txt" "${folder}/shared.txt" "${folder}/Full/user.txt")
expect_receipts(${id} com.example.other)

# A path of Old that leads to a file of this release: through a folder that is a link now, and, on a disk where they are
# the same, with a name in another case.
start(previous-same-file)
install(${old} "" "${folder}/" "${folder}/Link/" "${folder}/Link/own.txt" "${folder}/old.txt")
install(${id} "" "${folder}/own.txt" "${folder}/Banks.txt")
file(REMOVE_RECURSE "${disk}/${folder}/Link")
file(CREATE_LINK . "${disk}/${folder}/Link" SYMBOLIC)
file(APPEND "${receipts}/${old}/files" "${folder}/BANKS.TXT\n")
file(WRITE "${receipts}/${id}/files" "${folder}/own.txt\n")
run(upgrade 0 "upgrade: removed ${old}\n")
expect_gone("${folder}/old.txt")
expect_there("${folder}/own.txt" "${folder}/Banks.txt")

# Old was not installed.
start(previous-none)
install(${id} "" "${folder}/" "${folder}/own.txt")
run(upgrade 0 "upgrade: not installed: nothing to remove\n")
expect_there("${folder}/own.txt")
expect_receipts(${id})

# A step fails: the installation does not, and the receipt stays for the next upgrade.
start(previous-damaged)
install(${old} "" "${folder}/" "${folder}/old.txt")
install(com.example.other "" "${folder}/shared.txt")
file(REMOVE "${receipts}/com.example.other/files")
run(upgrade 0 "upgrade: error: cannot read the receipt of another package, com\\.example\\.other,[^\n]*nothing was removed\n")
expect_there("${folder}/old.txt")
expect_receipts(${old} com.example.other)

# As root, in a folder that a user may change (Open): what the product installed goes, with its folders, one that has only a
# .DS_Store too. What the user put there stays.
set(root yes)
macro(open_folder)
  file(CHMOD "${disk}/Open" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_WRITE GROUP_EXECUTE
                                        WORLD_READ WORLD_WRITE WORLD_EXECUTE)
endmacro()
set(deep "Open/It's a \"プリセット é\"")
set(in_open ${own} "Open/" "Open/top.txt" "${deep}/" "${deep}/a.txt" "${deep}/Sub/" "${deep}/Sub/b.txt" "${deep}/Sub/c.txt"
            "Open/Kept/" "Open/Kept/d.txt")
start(root)
install(${id} "" ${in_open})
open_folder()
file(WRITE "${disk}/${deep}/Sub/.DS_Store" "Finder's\n")
file(WRITE "${disk}/Open/Kept/user.txt" "the user's\n")
uninstall(0 "uninstall: kept, not empty: [^\n]*/Open/Kept\n.*removed ${id}")
expect_gone("${support}/Receipts" "Open/top.txt" "${deep}" "Open/Kept/d.txt")
expect_there("${support}" "Open/Kept/user.txt")
expect_receipts()

# The user put a symbolic link in place of a folder there: what it leads to stays, also next to it, and the rest goes.
start(root-link)
install(${id} "" ${in_open})
open_folder()
file(RENAME "${disk}/${deep}/Sub" "${disk}/${deep}/Elsewhere")
file(CREATE_LINK Elsewhere "${disk}/${deep}/Sub" SYMBOLIC)
uninstall(0 "uninstall: kept, a user can change where its folder leads \\(a symbolic link\\?\\): [^\n]*/Sub/b\\.txt\n.*removed ${id}")
expect_gone("${support}/Receipts" "${deep}/a.txt" "Open/Kept")
expect_there("${deep}/Elsewhere/b.txt" "${deep}/Elsewhere/c.txt")

# The same while the script runs, after it looked whether the folder is a link.
start(root-race)
install(${id} "" ${in_open})
open_folder()
file(WRITE "${disk}/Elsewhere/Sub/b.txt" "not the product's\n")
set(race "[ ! -d Sub ] || [ -L Sub ] || { mv Sub Moved && ln -s '${disk}/Elsewhere/Sub' Sub; }")
uninstall(0 "uninstall: kept, a user can change where its folder leads [^\n]*/Sub/b\\.txt\n.*removed ${id}")
set(race "")
expect_gone("${support}/Receipts" "${deep}/a.txt")
expect_there("Elsewhere/Sub/b.txt" "${deep}/Moved/b.txt")
set(root "")

# The agents of launchd, in the session of the user and in the background: those of the files that go are stopped, one
# whose .plist is in this release too is not. The scripts read a .plist with a program that only macOS has.
if(EXISTS /usr/libexec/PlistBuddy)
  execute_process(COMMAND id -u OUTPUT_VARIABLE uid OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
  set(agents "Library/LaunchAgents")
  macro(start_agents)
    foreach(_agent old:gui background:user kept:gui)
      string(REGEX REPLACE ":.*" "" _name "${_agent}")
      string(REGEX REPLACE ".*:" "" _domain "${_agent}")
      file(WRITE "${disk}/${agents}/${_name}.plist" "<plist version=\"1.0\"><dict><key>Label</key><string>com.example.${_name}-job</string></dict></plist>\n")
      file(WRITE "${WORK}/${case}/jobs/${_domain}/${uid}/com.example.${_name}-job" "")
    endforeach()
  endmacro()
  # <domain>/<label>...: the jobs that still run.
  function(expect_jobs)
    file(GLOB_RECURSE _left RELATIVE "${WORK}/${case}/jobs" "${WORK}/${case}/jobs/*")
    if(NOT "${_left}" STREQUAL "${ARGN}")
      message(FATAL_ERROR "${case}: expected the jobs '${ARGN}', got '${_left}'")
    endif()
  endfunction()

  start(agents)
  install(${id} "" "${agents}/old.plist" "${agents}/background.plist" "${agents}/kept.plist")
  start_agents()
  uninstall(0 "uninstall: stopping user/${uid}/com\\.example\\.background-job\n")
  expect_gone("${agents}/old.plist" "${agents}/background.plist" "${agents}/kept.plist")
  expect_jobs()

  start(previous-agents)
  install(${old} "" "${agents}/old.plist" "${agents}/background.plist" "${agents}/kept.plist")
  start_agents()
  run(upgrade 0 "upgrade: stopping user/${uid}/com\\.example\\.background-job\n")
  expect_gone("${agents}/old.plist" "${agents}/background.plist")
  expect_there("${agents}/kept.plist")
  expect_jobs("gui/${uid}/com.example.kept-job")

  # The product in the home folder and for the computer: launchd has one job for a label, from the .plist of one of the two.
  # That of the other destination goes on. One whose .plist is this one, by another name too (a symbolic link), or is gone
  # is stopped.
  foreach(_script uninstall upgrade)
    foreach(_from here link gone elsewhere)
      start(${_script}-job-${_from})
      if(_script STREQUAL "upgrade")
        install(${old} "" "${agents}/old.plist")
      else()
        install(${id} "" "${agents}/old.plist")
      endif()
      set(_other "${WORK}/${case}/other disk")
      file(MAKE_DIRECTORY "${_other}")
      file(WRITE "${disk}/${agents}/old.plist" "<plist version=\"1.0\"><dict><key>Label</key><string>com.example.old-job</string></dict></plist>\n")
      if(_from STREQUAL "here")
        set(_path "${disk}/${agents}/old.plist")
      elseif(_from STREQUAL "link")
        file(CREATE_LINK "${disk}" "${_other}/link" SYMBOLIC)
        set(_path "${_other}/link/${agents}/old.plist")
      else()
        set(_path "${_other}/old.plist")
      endif()
      if(_from STREQUAL "elsewhere")
        file(COPY "${disk}/${agents}/old.plist" DESTINATION "${_other}")
      endif()
      # As launchctl prints it on macOS 26, with other lines that end with a path.
      file(WRITE "${WORK}/${case}/jobs/gui/${uid}/com.example.old-job"
           "gui/${uid}/com.example.old-job = {\n\tactive count = 1\n\tpath = ${_path}\n\ttype = LaunchAgent\n\n\tstdout path = /dev/null\n}\n")
      if(_from STREQUAL "elsewhere")
        set(_message "${_script}: not stopped, gui/${uid}/com\\.example\\.old-job is the job of [^\n]*/other disk/old\\.plist\n")
        set(_left_jobs "gui/${uid}/com.example.old-job")
      else()
        set(_message "${_script}: stopping gui/${uid}/com\\.example\\.old-job\n")
        set(_left_jobs "")
      endif()
      if(_script STREQUAL "upgrade")
        run(upgrade 0 "${_message}")
      else()
        uninstall(0 "${_message}")
      endif()
      expect_gone("${agents}/old.plist")
      expect_jobs(${_left_jobs})
    endforeach()
  endforeach()
endif()
