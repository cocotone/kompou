# The tests of building macOS packages (--target pkg and dmg, docs/macos.md) from the command line, for tests/CMakeLists.txt
# and porting/common/tests/CMakeLists.txt (include()), so that they run on Windows, macOS and Linux.
#   _mac_out           the folder for what they write
#   _mac_typescript    whether kompou finds an esbuild: without one, only the tests of definitions in JavaScript
#   _mac_env           optional: environment variables of kompou (KOMPOU_ESBUILD, where it does not find esbuild itself)
#   _practice_tsc      optional: -DNODE= and -DTSC= for PracticeMacos.cmake
#   KOMPOU_BSDTAR, KOMPOU_7ZIP    optional: the programs that read the packages and the disk images back
get_filename_component(_mac_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

# `kompou init --practice audio-plugin-macos`: a definition for the macOS targets, built as a .pkg and read back
# (PracticeMacos.cmake).
add_test(NAME init.practice-macos
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPRACTICE=${_mac_root}/practices/audio-plugin-macos.json"
                 "-DPLUGIN=${CMAKE_CURRENT_LIST_DIR}/plugin" "-DWORK=${_mac_out}/init-practice-macos" ${_practice_tsc}
                 "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_LIST_DIR}/PracticeMacos.cmake")
# Symbolic links below a folder of importDirectory: in the package, or KOMPOU1711.
add_test(NAME macos.import-symlink
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPLUGIN=${CMAKE_CURRENT_LIST_DIR}/plugin"
                 "-DWORK=${_mac_out}/import-symlink" "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_LIST_DIR}/ImportSymlink.cmake")
if(NOT _mac_typescript)
  return()
endif()

set(_mac_tests macos.keys-pkg macos.keys-dmg macos.dmg-long-name macos.dmg-image macos.dmg-plugin macos.dmg-no-uninstaller macos.pkg-archive
               macos.audio-plugin macos.per-user macos.example-pkg macos.example-dmg macos.example-hello-pkg
               macos.example-hello-dmg macos.example-desktop-pkg macos.example-desktop-dmg macos.example-localized-pkg
               macos.example-localized-dmg macos.source-date-epoch)
# keys-macos builds as a .pkg and as a .dmg with no error. --target=dmg: the ports pass both spellings on to the root's
# `kompou build` (porting/common/src/cli/PosixMain.cpp).
add_test(NAME macos.keys-pkg
         COMMAND kompou build "${_mac_root}/tests/integration/keys-macos.ts" --target pkg -o "${_mac_out}/keys-macos.pkg")
set_tests_properties(macos.keys-pkg PROPERTIES PASS_REGULAR_EXPRESSION "built [^\n]*keys-macos\\.pkg \\(5 packages, 1 files\\)"
                                               FAIL_REGULAR_EXPRESSION "(error|warning) KOMPOU")
add_test(NAME macos.keys-dmg
         COMMAND kompou build "${_mac_root}/tests/integration/keys-macos.ts" --target=dmg -o "${_mac_out}/keys-macos.dmg")
set_tests_properties(macos.keys-dmg PROPERTIES
                     PASS_REGULAR_EXPRESSION "built [^\n]*keys-macos\\.dmg \\(the volume \"Keys macOS\" with Keys macOS\\.pkg and Uninstall Keys macOS\\.pkg\\)"
                     FAIL_REGULAR_EXPRESSION "(error|warning) KOMPOU")
# A volume name longer than HFS+ names can be (KOMPOU4106).
add_test(NAME macos.dmg-long-name
         COMMAND kompou build "${CMAKE_CURRENT_LIST_DIR}/dmg-long-name.ts" --target dmg -o "${_mac_out}/dmg-long-name.dmg")
set_tests_properties(macos.dmg-long-name PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU4106 at macos\\.dmg\\.volumeName")
# The disk images of keys-macos (a picture in the window) and of the audio plug-in (none) built twice, with the
# .pkg and its uninstaller inside; read back by 7-Zip, where KOMPOU_7ZIP is set, or on macOS by hdiutil.
add_test(NAME macos.dmg-image
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_mac_root}/tests/integration/keys-macos.ts"
                 "-DNAME=Keys macOS" -DBACKGROUND=kompou-icon.png "-DWORK=${_mac_out}/dmg-image" "-DSEVENZIP=${KOMPOU_7ZIP}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/DmgImage.cmake")
add_test(NAME macos.dmg-plugin
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_LIST_DIR}/audio-plugin.ts"
                 "-DNAME=Kompou Unit Synth" "-DWORK=${_mac_out}/dmg-plugin" "-DSEVENZIP=${KOMPOU_7ZIP}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/DmgImage.cmake")
# `uninstaller: false`: the package alone.
add_test(NAME macos.dmg-no-uninstaller
         COMMAND kompou build "${CMAKE_CURRENT_LIST_DIR}/jobs.ts" --target dmg -o "${_mac_out}/dmg-no-uninstaller.dmg")
set_tests_properties(macos.dmg-no-uninstaller PROPERTIES PASS_REGULAR_EXPRESSION "\\(the volume \"[^\"\n]*\" with [^\n]*\\.pkg\\)"
                                                        FAIL_REGULAR_EXPRESSION "Uninstall ")
# The same .pkg from two builds, read back by bsdtar, where KOMPOU_BSDTAR is set.
add_test(NAME macos.pkg-archive
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_mac_root}/tests/integration/keys-macos.ts"
                 -DCHECKS=keys "-DWORK=${_mac_out}/pkg-archive" "-DBSDTAR=${KOMPOU_BSDTAR}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/PkgArchive.cmake")
# An audio plug-in in three formats (tests/macos/audio-plugin.ts): bundles, executables, a choice per format.
add_test(NAME macos.audio-plugin
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_LIST_DIR}/audio-plugin.ts"
                 -DCHECKS=plugin "-DWORK=${_mac_out}/audio-plugin" "-DBSDTAR=${KOMPOU_BSDTAR}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/PkgArchive.cmake")
# A package for one user (tests/macos/per-user.ts): the home folder only, no root.
add_test(NAME macos.per-user
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_LIST_DIR}/per-user.ts"
                 -DCHECKS=peruser "-DWORK=${_mac_out}/per-user" "-DBSDTAR=${KOMPOU_BSDTAR}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/PkgArchive.cmake")
# examples/audio-plugin for macOS: the package (per format, one with the files and one that removes them when the user
# clears the format) and the disk image (build.audio-plugin is the .msi).
add_test(NAME macos.example-pkg
         COMMAND kompou build "${_mac_root}/examples/audio-plugin/installer.ts" --target pkg -o "${_mac_out}/example-audio-plugin.pkg")
set_tests_properties(macos.example-pkg PROPERTIES PASS_REGULAR_EXPRESSION "built [^\n]*example-audio-plugin\\.pkg \\(6 packages, 8 files\\)")
add_test(NAME macos.example-dmg
         COMMAND kompou build "${_mac_root}/examples/audio-plugin/installer.ts" --target dmg -o "${_mac_out}/example-audio-plugin.dmg")
set_tests_properties(macos.example-dmg PROPERTIES PASS_REGULAR_EXPRESSION "the volume \"Example Synth\" with Example Synth\\.pkg and Uninstall Example Synth\\.pkg\\)")
# examples/hello for macOS (build.hello is the .msi).
add_test(NAME macos.example-hello-pkg
         COMMAND kompou build "${_mac_root}/examples/hello/installer.ts" --target pkg -o "${_mac_out}/example-hello.pkg")
set_tests_properties(macos.example-hello-pkg PROPERTIES PASS_REGULAR_EXPRESSION "built [^\n]*example-hello\\.pkg \\(1 packages, 1 files\\)")
add_test(NAME macos.example-hello-dmg
         COMMAND kompou build "${_mac_root}/examples/hello/installer.ts" --target dmg -o "${_mac_out}/example-hello.dmg")
set_tests_properties(macos.example-hello-dmg PROPERTIES PASS_REGULAR_EXPRESSION "the volume \"Kompou Hello\" with Kompou Hello\\.pkg and Uninstall Kompou Hello\\.pkg\\)")
# examples/desktop-app for macOS: an .app (build.desktop-app-example is the .msi).
add_test(NAME macos.example-desktop-pkg
         COMMAND kompou build "${_mac_root}/examples/desktop-app/installer.ts" --target pkg -o "${_mac_out}/example-desktop.pkg")
set_tests_properties(macos.example-desktop-pkg PROPERTIES PASS_REGULAR_EXPRESSION "built [^\n]*example-desktop\\.pkg \\(1 packages, 2 files\\)")
add_test(NAME macos.example-desktop-dmg
         COMMAND kompou build "${_mac_root}/examples/desktop-app/installer.ts" --target dmg -o "${_mac_out}/example-desktop.dmg")
set_tests_properties(macos.example-desktop-dmg PROPERTIES PASS_REGULAR_EXPRESSION "the volume \"Kompou Desktop Example\" with Kompou Desktop Example\\.pkg and Uninstall Kompou Desktop Example\\.pkg\\)")
# examples/localized-pkg for macOS: one package in three languages, with pictures in its pages.
add_test(NAME macos.example-localized-pkg
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_mac_root}/examples/localized-pkg/installer.ts"
                 -DCHECKS=languages "-DWORK=${_mac_out}/example-localized-pkg" "-DBSDTAR=${KOMPOU_BSDTAR}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/PkgArchive.cmake")
add_test(NAME macos.example-localized-dmg
         COMMAND kompou build "${_mac_root}/examples/localized-pkg/installer.ts" --target dmg -o "${_mac_out}/example-localized.dmg")
set_tests_properties(macos.example-localized-dmg PROPERTIES PASS_REGULAR_EXPRESSION "the volume \"Kompou Languages Example\" with Kompou Languages Example\\.pkg and Uninstall Kompou Languages Example\\.pkg\\)")
# SOURCE_DATE_EPOCH that is not a number (KOMPOU4104).
add_test(NAME macos.source-date-epoch
         COMMAND ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=yesterday
                 $<TARGET_FILE:kompou> build "${_mac_root}/tests/integration/keys-macos.ts" --target pkg -o "${_mac_out}/sde.pkg")
set_tests_properties(macos.source-date-epoch PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU4104")
# Reading the packages (KOMPOU_MACOS_IMPORT, experimental; ImportTests.cmake has the tests of a build without it).
if(KOMPOU_MACOS_IMPORT)
  # `kompou import` of a .pkg and a .dmg that Kompou built, built again with the time of the original: the same bytes
  # (ImportRoundtrip.cmake).
  foreach(_import IN ITEMS "pkg-keys|pkg|${_mac_root}/tests/integration/keys-macos.ts"
                           "pkg-audio-plugin|pkg|${CMAKE_CURRENT_LIST_DIR}/audio-plugin.ts"
                           "pkg-features|pkg|${CMAKE_CURRENT_LIST_DIR}/features.ts"
                           "pkg-per-user|pkg|${CMAKE_CURRENT_LIST_DIR}/per-user.ts"
                           "pkg-previous|pkg|${CMAKE_CURRENT_LIST_DIR}/previous.ts"
                           # The second releases: removed and renamed features (previousFeatures, one of them into a
                           # feature with features below it), features below others.
                           "pkg-previous-1.1|pkg|${CMAKE_CURRENT_LIST_DIR}/previous.ts||1.1"
                           "pkg-features-1.1|pkg|${CMAKE_CURRENT_LIST_DIR}/features.ts||1.1"
                           "pkg-jobs-1.1|pkg|${CMAKE_CURRENT_LIST_DIR}/jobs.ts|KOMPOU8007|1.1"
                           # Packages with the identifiers of another tool (packageIdentifiers), one of an earlier feature.
                           "pkg-identifiers|pkg|${CMAKE_CURRENT_LIST_DIR}/identifiers.ts"
                           # Folders named like those of the systems, or like nothing that can be a key.
                           "pkg-folder-names|pkg|${CMAKE_CURRENT_LIST_DIR}/folder-names.ts"
                           # /Applications with the permissions that pkgbuild gives it, and no file right in it.
                           "pkg-applications-folder|pkg|${CMAKE_CURRENT_LIST_DIR}/applications-folder.ts"
                           "pkg-uninstall|pkg|${CMAKE_CURRENT_LIST_DIR}/uninstall.ts"
                           "pkg-upgrade|pkg|${CMAKE_CURRENT_LIST_DIR}/upgrade.ts"
                           "pkg-either|pkg|${CMAKE_CURRENT_LIST_DIR}/either.ts"
                           "pkg-example|pkg|${_mac_root}/examples/audio-plugin/installer.ts"
                           # Several languages, the second definition with what is hard to read back; one of them alone.
                           "pkg-localized|pkg|${_mac_root}/examples/localized-pkg/installer.ts"
                           "pkg-languages|pkg|${CMAKE_CURRENT_LIST_DIR}/languages/installer.ts"
                           "pkg-localized-ja|pkg|${_mac_root}/examples/localized-pkg/installer.ts|||ja-JP"
                           "dmg-localized|dmg|${_mac_root}/examples/localized-pkg/installer.ts"
                           "dmg-keys|dmg|${_mac_root}/tests/integration/keys-macos.ts"
                           "dmg-example|dmg|${_mac_root}/examples/audio-plugin/installer.ts"
                           "dmg-no-uninstaller|dmg|${CMAKE_CURRENT_LIST_DIR}/jobs.ts"
                           # `uninstaller: false`: no uninstaller next to the .pkg (KOMPOU8007); the package is the same.
                           "pkg-no-uninstaller|pkg|${CMAKE_CURRENT_LIST_DIR}/jobs.ts|KOMPOU8007")
    string(REPLACE "|" ";" _parts "${_import}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _target)
    list(GET _parts 2 _entry)
    set(_expect "")
    set(_release "")
    set(_culture "")
    list(LENGTH _parts _n)
    if(_n GREATER 3)
      list(GET _parts 3 _expect)
    endif()
    if(_n GREATER 4)
      list(GET _parts 4 _release)
    endif()
    if(_n GREATER 5)
      list(GET _parts 5 _culture)
    endif()
    add_test(NAME import.${_name}
             COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_entry}" -DKIND=${_target} "-DEXPECT=${_expect}"
                     "-DRELEASE=${_release}" "-DCULTURE=${_culture}"
                     "-DWORK=${_mac_out}/import-${_name}" -P "${CMAKE_CURRENT_LIST_DIR}/ImportRoundtrip.cmake")
    list(APPEND _mac_tests import.${_name})
  endforeach()
  # The same with symbolic links, for the packages of macos.import-symlink.
  add_test(NAME import.pkg-links
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPACKAGES=${_mac_out}/import-symlink" "-DWORK=${_mac_out}/import-links"
                   -P "${CMAKE_CURRENT_LIST_DIR}/ImportLinks.cmake")
  set_tests_properties(import.pkg-links PROPERTIES DEPENDS macos.import-symlink)
  list(APPEND _mac_tests import.pkg-links)
  # Packages that Apple's tools make, on a Mac that has them (ImportOther.cmake).
  if(CMAKE_HOST_APPLE)
    find_program(KOMPOU_PKGBUILD pkgbuild)
    find_program(KOMPOU_PRODUCTBUILD productbuild)
  endif()
  if(KOMPOU_PKGBUILD AND KOMPOU_PRODUCTBUILD)
    add_test(NAME import.pkg-other-tools
             COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPKGBUILD=${KOMPOU_PKGBUILD}" "-DPRODUCTBUILD=${KOMPOU_PRODUCTBUILD}"
                     "-DWORK=${_mac_out}/import-other" -P "${CMAKE_CURRENT_LIST_DIR}/ImportOther.cmake")
    list(APPEND _mac_tests import.pkg-other-tools)
  endif()
  # `kompou diff` of .pkg files, and of files that are not two packages (DiffPkg.cmake).
  add_test(NAME diff.pkg
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_LIST_DIR}/audio-plugin.ts"
                   "-DWORK=${_mac_out}/diff-pkg" -P "${CMAKE_CURRENT_LIST_DIR}/DiffPkg.cmake")
  list(APPEND _mac_tests diff.pkg)
endif()
# Definitions that the macOS targets reject, as tests/fail (`// expect: CODE ...`), built with --target pkg.
file(GLOB _macos_failing "${CMAKE_CURRENT_LIST_DIR}/fail/*.ts")
foreach(_entry IN LISTS _macos_failing)
  get_filename_component(_stem "${_entry}" NAME_WE)
  file(STRINGS "${_entry}" _first LIMIT_COUNT 1)
  string(REGEX REPLACE "^// expect: *" "" _code "${_first}")
  string(REGEX REPLACE " +" ";" _codes "${_code}")
  add_test(NAME macos.fail.${_stem} COMMAND kompou build "${_entry}" --target pkg -o "${_mac_out}/macos-fail-${_stem}.pkg")
  set_tests_properties(macos.fail.${_stem} PROPERTIES WILL_FAIL TRUE)
  list(APPEND _mac_tests macos.fail.${_stem})
  foreach(_one IN LISTS _codes)
    if(_one STREQUAL "")
      continue()
    endif()
    add_test(NAME macos.fail.${_stem}.${_one} COMMAND kompou build "${_entry}" --target pkg -o "${_mac_out}/macos-fail-${_stem}.pkg")
    set_tests_properties(macos.fail.${_stem}.${_one} PROPERTIES PASS_REGULAR_EXPRESSION "error ${_one}")
    list(APPEND _mac_tests macos.fail.${_stem}.${_one})
  endforeach()
endforeach()
if(_mac_env)
  set_tests_properties(${_mac_tests} PROPERTIES ENVIRONMENT "${_mac_env}")
endif()
