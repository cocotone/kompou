# `kompou import` of a .pkg that Apple's pkgbuild and productbuild made (src/pkg/OtherTools.h), for PkgTests.cmake, on macOS:
# make packages, import each, build the definition, and compare the two with `kompou diff`. The identifiers and versions of the
# packages and the files with their paths, contents and links must be the same; what differs must be what the import listed.
# Nothing is installed.
#   cmake -DKOMPOU=<kompou> -DPKGBUILD=<pkgbuild> -DPRODUCTBUILD=<productbuild> -DWORK=<folder> -P ImportOther.cmake
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

function(_run)
  execute_process(COMMAND ${ARGN} WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${ARGN} failed (${rc}):\n${out}${err}")
  endif()
  set(_out "${out}${err}" PARENT_SCOPE)
endfunction()

# An application, command line tools in a folder of their own, and data.
file(WRITE "${WORK}/app/Demo.app/Contents/Info.plist" [=[<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict><key>CFBundleIdentifier</key><string>com.example.demo.app</string><key>CFBundleVersion</key><string>2.1</string><key>CFBundleShortVersionString</key><string>2.1</string><key>CFBundleExecutable</key><string>Demo</string><key>CFBundlePackageType</key><string>APPL</string></dict></plist>
]=])
configure_file("${KOMPOU}" "${WORK}/app/Demo.app/Contents/MacOS/Demo" COPYONLY)
file(WRITE "${WORK}/app/Demo.app/Contents/Resources/plain.txt" "not a program\n")
file(WRITE "${WORK}/tools/bin/demo" "#!/bin/sh\necho demo\n")
file(WRITE "${WORK}/tools/lib/demo/demo.conf" "x\n")
file(CREATE_LINK ../lib/demo/demo.conf "${WORK}/tools/bin/conf" SYMBOLIC)
file(CREATE_LINK /Applications/Demo.app "${WORK}/tools/lib/demo/app" SYMBOLIC)
file(CREATE_LINK "${WORK}/tools/lib/demo/demo.conf" "${WORK}/tools/lib/demo/hard.conf")
file(WRITE "${WORK}/data/日本語/が.txt" "d\n")
file(MAKE_DIRECTORY "${WORK}/data/empty")
file(WRITE "${WORK}/scripts/postinstall" "#!/bin/sh\nexit 0\n")
file(CHMOD "${WORK}/app/Demo.app/Contents/Resources/plain.txt" "${WORK}/tools/bin/demo" "${WORK}/scripts/postinstall"
     PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
_run("${PKGBUILD}" --quiet --root app --install-location /Applications --identifier com.example.demo.app --version 2.1 "Demo App.pkg")
_run("${PKGBUILD}" --quiet --root tools --install-location /usr/local --scripts scripts --identifier com.example.demo.tools --version 2.1 tools.pkg)
_run("${PKGBUILD}" --quiet --root data --install-location "/Library/Application Support/Demo" --identifier com.example.demo_data --version 2.1 data.pkg)
_run("${PRODUCTBUILD}" --quiet --package "Demo App.pkg" synthesized.pkg)
file(WRITE "${WORK}/resources/en.lproj/Localizable.strings" "/* titles */\n\"APP\" = \"Demo application\";\n")
file(WRITE "${WORK}/resources/ja.lproj/Localizable.strings" "\"APP\" = \"デモ\";\n")
file(WRITE "${WORK}/resources/en.lproj/license.txt" "one\n")
file(WRITE "${WORK}/resources/ja.lproj/license.txt" "two\n")
file(WRITE "${WORK}/distribution.xml" [=[<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="1">
  <title>Demo Suite</title>
  <license file="license.txt"/>
  <options customize="allow" require-scripts="false" hostArchitectures="x86_64,arm64"/>
  <choices-outline><line choice="app"/><line choice="more"/></choices-outline>
  <choice id="app" title="APP" start_enabled="false"><pkg-ref id="com.example.demo.app"/></choice>
  <choice id="more" title="More"><pkg-ref id="com.example.demo.tools"/><pkg-ref id="com.example.demo_data"/></choice>
  <pkg-ref id="com.example.demo.app">Demo%20App.pkg</pkg-ref>
  <pkg-ref id="com.example.demo.tools">tools.pkg</pkg-ref>
  <pkg-ref id="com.example.demo_data">data.pkg</pkg-ref>
  <product id="com.example.demo" version="2.1"/>
</installer-gui-script>
]=])
_run("${PRODUCTBUILD}" --quiet --distribution distribution.xml --resources resources --package-path . suite.pkg)

# Imports `package`, builds the definition and compares. `packages`: how many component packages both must have; `gone`: what
# may be missing from the Payloads.
function(_check package packages gone)
  set(_dir "${WORK}/of ${package}")
  _run("${KOMPOU}" import "${package}.pkg" -o "${_dir}/installer.ts")
  set(_import "${_out}")
  _run("${KOMPOU}" build "${_dir}/installer.ts" --target pkg -o "${_dir}/rebuilt.pkg")
  _run("${KOMPOU}" diff "${package}.pkg" "${_dir}/rebuilt.pkg")
  set(_diff "${_out}")
  string(REPLACE ";" "," _lines "${_diff}")
  string(REPLACE "\n" ";" _lines "${_lines}")
  set(_section)
  set(_found 0)
  set(_versions)
  foreach(_line IN LISTS _lines)
    if(NOT _line MATCHES "^  ")
      set(_section "${_line}")
    elseif(_section MATCHES "PackageInfo$" AND _line MATCHES "^  [-+] <pkg-info ")
      string(REGEX MATCH " identifier=\"[^\"]*\"" _identifier "${_line}")
      string(REGEX MATCH " version=\"[^\"]*\"" _version "${_line}")
      if(_line MATCHES "^  - ")
        set(_before "${_identifier}${_version}")
        math(EXPR _found "${_found} + 1")
      elseif(NOT _before STREQUAL "${_identifier}${_version}")
        message(FATAL_ERROR "${package}: ${_before} became ${_identifier}${_version}")
      endif()
    elseif(_section MATCHES "Payload")
      if(_line MATCHES "^  \\+ [^ ].*  folder 0755 0:0$" OR _line MATCHES "^  ~ .*  (mode 0755 -> 0644|owner [0-9]+:[0-9]+ -> 0:0)$")
        continue()  # the folders above the install-location; what the import lists as modes and owners
      elseif(gone AND _line MATCHES "^  - ${gone}  ")
        continue()
      endif()
      message(FATAL_ERROR "${package}: ${_section}\n${_line}\nin\n${_diff}")
    elseif(_line MATCHES "in its Payload" AND NOT _section MATCHES "-leftout\\.pkg$")
      message(FATAL_ERROR "${package}: ${_section}\n${_line}\nin\n${_diff}")
    endif()
  endforeach()
  if(NOT _found EQUAL packages)
    message(FATAL_ERROR "${package}: ${_found} packages compared, not ${packages}:\n${_diff}")
  endif()
  if(NOT _import MATCHES "modes and owners that Kompou does not write.*plain.txt 0755 0:0 -> 0644 0:0")
    message(FATAL_ERROR "${package}: the import does not list the other mode:\n${_import}")
  endif()
  set(_import "${_import}" PARENT_SCOPE)
  message("${package}.pkg: the same ${packages} package(s) and files")
endfunction()

_check("Demo App" 1 "")
_check(synthesized 1 "")
_check(suite 3 "\\./usr/local/lib/demo/(\\._)?app")
foreach(_expected "KOMPOU8011" "KOMPOU8012" "a link to /Applications/Demo.app" "macos/scripts/tools \\(postinstall\\)")
  if(NOT _import MATCHES "${_expected}")
    message(FATAL_ERROR "the import of suite.pkg does not say ${_expected}:\n${_import}")
  endif()
endforeach()
file(READ "${WORK}/of suite/files/tools/usr/local/lib/demo/hard.conf" _hard)
if(NOT _hard STREQUAL "x\n" OR NOT EXISTS "${WORK}/of suite/macos/scripts/tools/postinstall")
  message(FATAL_ERROR "a hard link or a script is not there")
endif()

# Packages with versions of their own get one, with a warning that programs can read too.
if(_import MATCHES "KOMPOU8014")
  message(FATAL_ERROR "the import warns about versions that are the same:\n${_import}")
endif()
_run("${PKGBUILD}" --quiet --root tools --install-location /usr/local --identifier com.example.demo.tools --version 1.0.3 older.pkg)
_run("${PRODUCTBUILD}" --quiet --package "Demo App.pkg" --package older.pkg versions.pkg)
_run("${KOMPOU}" import versions.pkg -o versions/installer.ts --json-diagnostics)
if(NOT _out MATCHES "\"KOMPOU8014\"[^\n]*older.pkg 1.0.3 -> 2.1")
  message(FATAL_ERROR "the import does not warn about the version of older.pkg:\n${_out}")
endif()

# A Payload that Kompou does not read is refused as a whole.
execute_process(COMMAND "${PKGBUILD}" --quiet --root data --identifier com.example.demo --compression latest --min-os-version 12.0 latest.pkg
                WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
if(rc EQUAL 0)  # an older pkgbuild has no --compression
  execute_process(COMMAND "${KOMPOU}" import latest.pkg -o latest/installer.ts WORKING_DIRECTORY "${WORK}"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(rc EQUAL 0 OR NOT "${out}${err}" MATCHES "KOMPOU8001.*pbzx.*--compression legacy" OR EXISTS "${WORK}/latest")
    message(FATAL_ERROR "a pbzx Payload is not refused (${rc}):\n${out}${err}")
  endif()
endif()
