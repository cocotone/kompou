# The tests of building Linux packages (--target deb and rpm, docs/linux.md) from the command line, for tests/CMakeLists.txt and
# porting/common/tests/CMakeLists.txt (include()), so that they run on Windows, macOS and Linux. They need an esbuild.
#   _linux_out      the folder for what they write
#   _linux_env      optional: environment variables of kompou (KOMPOU_ESBUILD, where it does not find esbuild itself)
#   _practice_tsc   optional: -DNODE= and -DTSC= for PracticeLinux.cmake
#   KOMPOU_BSDTAR   optional: the program that reads the packages back
# Installing the packages, in a throwaway system: tests/linux/install-check.sh (Debian, Ubuntu) and install-check-rpm.sh
# (Fedora, RHEL, openSUSE), which .github/workflows/linux-pkg.yml runs.
get_filename_component(_linux_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(_linux_keys "${_linux_root}/tests/integration/keys-linux.ts")

# The same package from two builds, read back by bsdtar.
set(_linux_tests "")
foreach(_name Deb Rpm)
  string(TOLOWER ${_name} _format)
  add_test(NAME linux.keys-${_format}
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_linux_keys}" "-DWORK=${_linux_out}/keys-${_format}"
                   "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_LIST_DIR}/${_name}Archive.cmake")
  list(APPEND _linux_tests linux.keys-${_format})
endforeach()
# `kompou init --practice audio-plugin-linux`: a definition for the Linux targets, built and read back.
add_test(NAME init.practice-linux
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPRACTICE=${_linux_root}/practices/audio-plugin-linux.json"
                 "-DWORK=${_linux_out}/init-practice-linux" ${_practice_tsc} "-DBSDTAR=${KOMPOU_BSDTAR}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/PracticeLinux.cmake")
list(APPEND _linux_tests init.practice-linux)
# examples/audio-plugin: the bundles of VST3 and LV2, the CLAP file and the presets.
foreach(_format deb rpm)
  add_test(NAME linux.example-audio-plugin-${_format}
           COMMAND kompou build "${_linux_root}/examples/audio-plugin/installer.ts" --target ${_format} -o "${_linux_out}/example-audio-plugin.${_format}")
  set_tests_properties(linux.example-audio-plugin-${_format} PROPERTIES
                       PASS_REGULAR_EXPRESSION "built [^\n]*example-audio-plugin\\.${_format} \\(kompou-example-synth 1\\.0\\.0 for [a-z0-9_]+, 7 files\\)"
                       FAIL_REGULAR_EXPRESSION "warning KOMPOU")
  list(APPEND _linux_tests linux.example-audio-plugin-${_format})
endforeach()
# examples/hello and examples/desktop-app for Linux (build.hello and build.desktop-app-example are the .msi).
foreach(_format deb rpm)
  add_test(NAME linux.example-hello-${_format}
           COMMAND kompou build "${_linux_root}/examples/hello/installer.ts" --target ${_format} -o "${_linux_out}/example-hello.${_format}")
  set_tests_properties(linux.example-hello-${_format} PROPERTIES
                       PASS_REGULAR_EXPRESSION "built [^\n]*example-hello\\.${_format} \\(kompou-hello 1\\.0\\.0 for [a-z0-9_]+, 1 files\\)")
  add_test(NAME linux.example-desktop-${_format}
           COMMAND kompou build "${_linux_root}/examples/desktop-app/installer.ts" --target ${_format} -o "${_linux_out}/example-desktop.${_format}")
  set_tests_properties(linux.example-desktop-${_format} PROPERTIES
                       PASS_REGULAR_EXPRESSION "built [^\n]*example-desktop\\.${_format} \\(kompou-desktop-example 1\\.0\\.0 for [a-z0-9_]+, 3 files\\)"
                       FAIL_REGULAR_EXPRESSION "warning KOMPOU")
  list(APPEND _linux_tests linux.example-hello-${_format} linux.example-desktop-${_format})
endforeach()
# `kompou import`: packages of these definitions, imported and built again with the time of the original, have the same bytes.
set(_import_variables "")
if(WIN32)
  list(APPEND _import_variables "KOMPOU_TEST_WINDOWS=1")
else()  # Windows makes links only for some users
  file(MAKE_DIRECTORY "${_linux_out}/import-links/lib/inner")
  file(WRITE "${_linux_out}/import-links/lib/libexample.so.1.2" "library")
  file(CREATE_LINK libexample.so.1.2 "${_linux_out}/import-links/lib/libexample.so.1" SYMBOLIC)
  file(CREATE_LINK ../lib/libexample.so.1 "${_linux_out}/import-links/lib/libexample.so" SYMBOLIC)
  file(CREATE_LINK ../libexample.so "${_linux_out}/import-links/lib/inner/again" SYMBOLIC)
  list(APPEND _import_variables "KOMPOU_TEST_LINKS=${_linux_out}/import-links")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  list(APPEND _import_variables "KOMPOU_TEST_PROGRAM=$<TARGET_FILE:kompou>")
endif()
foreach(_format deb rpm)
  foreach(_name keys:tests/integration/keys-linux.ts unusual:tests/linux/import.ts audio-plugin:examples/audio-plugin/installer.ts
          hello:examples/hello/installer.ts)
    string(REGEX REPLACE "^([^:]+):(.+)$" "\\1;\\2" _name "${_name}")
    list(GET _name 0 _stem)
    list(GET _name 1 _entry)
    add_test(NAME import.${_format}-${_stem}
             COMMAND ${CMAKE_COMMAND} -E env ${_import_variables} ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_linux_root}/${_entry}"
                     -DKIND=${_format} "-DWORK=${_linux_out}/import-${_format}-${_stem}" -P "${_linux_root}/tests/macos/ImportRoundtrip.cmake")
    list(APPEND _linux_tests import.${_format}-${_stem})
  endforeach()
endforeach()
# Packages as other tools write them: the definition builds, and installs the same files. They have links, which Windows makes only for
# some users.
if(NOT WIN32)
  foreach(_format deb rpm)
    add_test(NAME import.${_format}-other
             COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DREADER_TESTS=$<TARGET_FILE:kompou_linux_reader_tests> -DKIND=${_format}
                     "-DWORK=${_linux_out}/import-${_format}-other" -P "${_linux_root}/tests/linux/ImportOther.cmake")
    list(APPEND _linux_tests import.${_format}-other)
  endforeach()
endif()
# `kompou diff` of these packages, and of files that are not two of one kind (DiffLinux.cmake).
add_test(NAME diff.linux
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${_linux_keys}" "-DOTHER=${_linux_root}/examples/hello/installer.ts"
                 "-DWORK=${_linux_out}/diff-linux" -P "${CMAKE_CURRENT_LIST_DIR}/DiffLinux.cmake")
list(APPEND _linux_tests diff.linux)
add_test(NAME linux.source-date-epoch
         COMMAND ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=yesterday
                 $<TARGET_FILE:kompou> build "${_linux_keys}" --target deb -o "${_linux_out}/sde.deb")
set_tests_properties(linux.source-date-epoch PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU4104")
# Signing an .rpm (sign/RpmPackage.h): the plan, a signer that does not suit it, and the real gpg with throwaway keys.
set(_linux_rpm_config "${_linux_out}/rpm-signing.json")
file(WRITE "${_linux_rpm_config}" "{ \"signer\": \"gpg\", \"gpg\": { \"key\": \"no-such-key\" } }\n")
add_test(NAME sign.rpm-dry-run
         COMMAND kompou build "${_linux_keys}" --target rpm -o "${_linux_out}/sign-dry.rpm" --dry-run --signing "${_linux_rpm_config}")
set_tests_properties(sign.rpm-dry-run PROPERTIES PASS_REGULAR_EXPRESSION "sign  rpm +[^\n]*sign-dry\\.rpm")
add_test(NAME sign.rpm-jsign
         COMMAND kompou build "${_linux_keys}" --target rpm -o "${_linux_out}/sign-dry.rpm" --dry-run
                 --signing "${_linux_root}/tests/signing/configs/jsign.json")
set_tests_properties(sign.rpm-jsign PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0421")
add_test(NAME sign.msi-gpg
         COMMAND kompou build "${_linux_keys}" --target msi -o "${_linux_out}/sign-dry.msi" --dry-run --signing "${_linux_rpm_config}")
set_tests_properties(sign.msi-gpg PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0421[^\n]*gpg cannot sign a Windows Installer package")
list(APPEND _linux_tests sign.rpm-dry-run sign.rpm-jsign sign.msi-gpg)
find_program(KOMPOU_GPG gpg HINTS "$ENV{ProgramFiles}/GnuPG/bin" "C:/Program Files (x86)/GnuPG/bin")
if(KOMPOU_NODE AND KOMPOU_GPG)
  add_test(NAME sign.rpm-gpg
           COMMAND "${KOMPOU_NODE}" "${CMAKE_CURRENT_LIST_DIR}/sign-rpm.mjs" --kompou $<TARGET_FILE:kompou> --gpg "${KOMPOU_GPG}"
                   --entry "${_linux_keys}" --out "${_linux_out}/sign-rpm")
  set_tests_properties(sign.rpm-gpg PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
  list(APPEND _linux_tests sign.rpm-gpg)
endif()
# What these packages do not have: the options of Windows Installer packages, a payload to sign first, and for a .deb a signature.
foreach(_format deb rpm)
  set(_refused --validate --payload=none)
  if(_format STREQUAL "deb")
    list(APPEND _refused --dry-run --signing=none)
  endif()
  foreach(_option IN LISTS _refused)
    string(REPLACE "=" ";" _option "${_option}")  # the option, and its value where it takes one
    list(GET _option 0 _name)
    add_test(NAME linux.refused-${_format}${_name}
             COMMAND kompou build "${_linux_keys}" --target ${_format} ${_option} -o "${_linux_out}/refused.${_format}")
    set_tests_properties(linux.refused-${_format}${_name} PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0004 at ${_name}")
    list(APPEND _linux_tests linux.refused-${_format}${_name})
  endforeach()
endforeach()
add_test(NAME linux.refused-stage COMMAND kompou stage "${_linux_keys}" --target deb -o "${_linux_out}/refused-staging")
set_tests_properties(linux.refused-stage PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0003")
# Definitions that a Linux target rejects, as tests/fail (`// expect: CODE ...`): each code, and no package. Those named
# rpm-* are built with --target rpm, the others with --target deb.
file(GLOB _linux_failing "${CMAKE_CURRENT_LIST_DIR}/fail/*.ts")
foreach(_entry IN LISTS _linux_failing)
  get_filename_component(_stem "${_entry}" NAME_WE)
  file(STRINGS "${_entry}" _first LIMIT_COUNT 1)
  string(REGEX MATCHALL "KOMPOU[0-9]+" _codes "${_first}")
  set(_format deb)
  if(_stem MATCHES "^rpm-")
    set(_format rpm)
  endif()
  set(_linux_build kompou build "${_entry}" --target ${_format} -o "${_linux_out}/linux-fail-${_stem}.${_format}")
  add_test(NAME linux.fail.${_stem} COMMAND ${_linux_build})
  set_tests_properties(linux.fail.${_stem} PROPERTIES WILL_FAIL TRUE)
  list(APPEND _linux_tests linux.fail.${_stem})
  foreach(_one IN LISTS _codes)
    add_test(NAME linux.fail.${_stem}.${_one} COMMAND ${_linux_build})
    set_tests_properties(linux.fail.${_stem}.${_one} PROPERTIES PASS_REGULAR_EXPRESSION "error ${_one}")
    list(APPEND _linux_tests linux.fail.${_stem}.${_one})
  endforeach()
endforeach()
if(_linux_env)
  set_tests_properties(${_linux_tests} linux.refused-stage PROPERTIES ENVIRONMENT "${_linux_env}")
  set_tests_properties(linux.source-date-epoch PROPERTIES ENVIRONMENT "${_linux_env}")
endif()
