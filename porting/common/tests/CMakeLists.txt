# The porting tests. They use the root's tests and fixtures where those
# do not need Windows; what is left out, and why, is in porting/README.md and unit-expected-failures.txt.

# CheckRoot: the classification of the root sources and the hashes of the replaced root files. Strict here, as
# in CI: a changed root file behind a replacement fails the test.
add_test(NAME porting.check-root
    COMMAND ${CMAKE_COMMAND} -DSTRICT=ON -P "${KOMPOU_PORTING_DIR}/common/cmake/CheckRoot.cmake")
add_test(NAME porting.check-root-selftest
    COMMAND ${CMAKE_COMMAND} -DPORTING=${KOMPOU_PORTING_DIR} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/check-root-selftest
            -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckRootSelfTest.cmake")

# The release builds have the macOS targets, and not the experimental Linux ones (the root's release.targets).
add_test(NAME release.targets
    COMMAND ${CMAKE_COMMAND} "-DROOT=${KOMPOU_ROOT}" -P "${KOMPOU_ROOT}/tests/ReleasePresets.cmake")

# The files cmd.exe runs have CR LF line ends whatever the checkout's settings (the root's source.line-ends).
find_package(Git QUIET)
if(GIT_EXECUTABLE AND EXISTS "${KOMPOU_ROOT}/.git")
    add_test(NAME source.line-ends
        COMMAND ${CMAKE_COMMAND} "-DROOT=${KOMPOU_ROOT}" "-DGIT=${GIT_EXECUTABLE}" -P "${KOMPOU_ROOT}/tests/LineEnds.cmake")
else()
    message(STATUS "source.line-ends test skipped: needs git and a clone of the repository")
endif()

# The root's practices (practices/*.json): data, checked the same way everywhere (the root's practices.check).
find_program(KOMPOU_NODE node)
if(KOMPOU_NODE)
    add_test(NAME practices.check COMMAND "${KOMPOU_NODE}" "${KOMPOU_ROOT}/tools/check-practices.mjs")
    # The code completion and the Build pane of kompou-gui, without the app (the root's gui.completion and gui.build).
    add_test(NAME gui.completion COMMAND "${KOMPOU_NODE}" "${KOMPOU_ROOT}/tests/gui/completion.mjs")
    add_test(NAME gui.build COMMAND "${KOMPOU_NODE}" "${KOMPOU_ROOT}/tests/gui/build.mjs")
endif()

# `kompou init --practice` (the root's tests/CliPractice.cmake): a definition from a practice, type-checked when
# Node.js and TypeScript are there, and built.
set(_practice_tsc "")
if(KOMPOU_NODE AND EXISTS "${KOMPOU_ROOT}/node_modules/typescript/bin/tsc")
    set(_practice_tsc -DNODE=${KOMPOU_NODE} "-DTSC=${KOMPOU_ROOT}/node_modules/typescript/bin/tsc")
endif()
add_test(NAME init.practice
    COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPRACTICE=${KOMPOU_ROOT}/practices/audio-plugin.json"
            "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/init-practice" ${_practice_tsc} -P "${KOMPOU_ROOT}/tests/CliPractice.cmake")
# The macOS packages, only with the macOS targets (KOMPOU_MACOS_TARGETS), as the root's tests. The tests
# that the root has too are below, after esbuild.
if(KOMPOU_MACOS_TARGETS)
    find_program(KOMPOU_BSDTAR NAMES bsdtar)
    # The script of an uninstaller, run on a folder with a stand-in for pkgutil. Here only: the root's tests run on Windows.
    if(KOMPOU_BSDTAR)
        add_test(NAME macos.uninstall-script
            COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DBSDTAR=${KOMPOU_BSDTAR}"
                    "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/uninstall-script" -P "${KOMPOU_ROOT}/tests/macos/UninstallScript.cmake")
    elseif(KOMPOU_PORTING_STRICT)
        # CI and the releases: the tests of the macOS packages do not read them back without it.
        message(FATAL_ERROR "porting: no bsdtar (Debian, Ubuntu, Alpine: the package libarchive-tools)")
    else()
        message(STATUS "porting: no bsdtar: no test macos.uninstall-script")
    endif()
    # The signer "apple" on a bundle with a framework, ad hoc. Here only: it needs a Mac.
    if(APPLE)
        add_test(NAME sign.pkg-apple
            COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/sign-pkg-apple"
                    -P "${KOMPOU_ROOT}/tests/macos/SignApple.cmake")
    endif()
endif()

# The Win32 compatibility layer against the behavior of the Windows API.
add_executable(kompou_winapi_tests winapi_tests.cpp)
target_link_libraries(kompou_winapi_tests PRIVATE kompou_winapi choc)
kompou_porting_own_warnings(kompou_winapi_tests)
add_test(NAME porting.winapi COMMAND kompou_winapi_tests "${CMAKE_CURRENT_BINARY_DIR}/winapi-work")

# GDI from the font width tables: the table format on a fixture, and the functions against the tables this
# build embeds (porting/common/data/fonts/), or that a build without them says so.
add_executable(kompou_gdi_tests gdi_tests.cpp)
target_link_libraries(kompou_gdi_tests PRIVATE kompou_winapi)
kompou_porting_own_warnings(kompou_gdi_tests)
add_test(NAME porting.gdi COMMAND kompou_gdi_tests "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

# The PE resources: LoadLibraryExW + FindResourceW, UpdateResourceW, the version information, the module's own
# resources. It also writes the versioned DLL the root's unit test reads when no CA host is embedded.
add_executable(kompou_pe_tests pe_tests.cpp)
target_link_libraries(kompou_pe_tests PRIVATE kompou_winapi)
kompou_porting_own_warnings(kompou_pe_tests)
if(KOMPOU_CAHOST_X64)
    get_filename_component(_cahost_x64 "${KOMPOU_CAHOST_X64}" ABSOLUTE)
    target_compile_definitions(kompou_pe_tests PRIVATE "KOMPOU_TEST_CAHOST_X64=\"${_cahost_x64}\"")
    set(_versioned "${_cahost_x64}")
else()
    set(_versioned "${CMAKE_CURRENT_BINARY_DIR}/versioned.dll")
endif()
add_test(NAME porting.pe COMMAND kompou_pe_tests "${CMAKE_CURRENT_BINARY_DIR}/pe-work" "${CMAKE_CURRENT_BINARY_DIR}/versioned.dll")
set_tests_properties(porting.pe PROPERTIES FIXTURES_SETUP versioned_dll)

# The locale functions against the culture table they are built from. Only with the table
# (porting/common/data/lcid.tsv, from the Windows job).
get_property(_lcid_rows GLOBAL PROPERTY KOMPOU_LCID_TABLE_ROWS)
if(_lcid_rows GREATER 0)
    add_executable(kompou_locale_tests locale_tests.cpp)
    target_link_libraries(kompou_locale_tests PRIVATE kompou_winapi)
    kompou_porting_own_warnings(kompou_locale_tests)
    add_test(NAME porting.locale COMMAND kompou_locale_tests "${KOMPOU_PORTING_DIR}/common/data/lcid.tsv")
endif()

# SDDL to a security descriptor (msi/Lower.cpp, KOMPOU1170), byte for byte; the Windows job compares the same cases
# with the real function (windows/sddl_compare.cpp).
add_executable(kompou_sddl_tests sddl_tests.cpp)
target_link_libraries(kompou_sddl_tests PRIVATE kompou_winapi)
kompou_porting_own_warnings(kompou_sddl_tests)
add_test(NAME porting.sddl COMMAND kompou_sddl_tests)

# The characters a code page round-trips, for porting/common/tools/codepages.py (the CI runs it against
# Microsoft's tables). Not a test by itself: the tables come from the network.
add_executable(kompou_codepage_list codepage_list.cpp)
target_link_libraries(kompou_codepage_list PRIVATE kompou_winapi)
kompou_porting_own_warnings(kompou_codepage_list)

# The replacement of core/Process.cpp: processes (with extra environment variables), PATH.
add_executable(kompou_process_tests process_tests.cpp)
target_link_libraries(kompou_process_tests PRIVATE kompou_lib)
kompou_porting_own_warnings(kompou_process_tests)
add_test(NAME porting.process COMMAND kompou_process_tests "${CMAKE_CURRENT_BINARY_DIR}/process-work")

# The backend: msi.h / msiquery.h, fci.h / fdi.h and the code pages, through the root's code (buildMsi,
# readSnapshot, buildCabinet, extractFromCabinet) and directly; the same tests for both backends.
add_executable(kompou_backend_tests backend_tests.cpp)
target_link_libraries(kompou_backend_tests PRIVATE kompou_lib)
target_compile_definitions(kompou_backend_tests PRIVATE "KOMPOU_TEST_FIXTURES=\"${KOMPOU_ROOT}/tests/fixtures\"")
kompou_porting_own_warnings(kompou_backend_tests)
add_test(NAME porting.backend COMMAND kompou_backend_tests "${CMAKE_CURRENT_BINARY_DIR}/backend-work")
# The CLI on a package: build, dump, diff, import.
add_test(NAME cli.package
    COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DFIXTURES=${KOMPOU_ROOT}/tests/fixtures
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-package -P "${CMAKE_CURRENT_SOURCE_DIR}/CliPackage.cmake")
# The installed layout: `cmake --install` to a directory, then cli.package with the installed kompou (for the gnome
# backend, with the libraries of <dir>/lib and nothing from the build's prefix), and kompou-gui.app when it is built.
set(_deps "")
if(KOMPOU_PORTING_BACKEND STREQUAL "gnome")
    set(_deps "-DDEPS=${KOMPOU_GNOME_DEPS_DIR}")
endif()
add_test(NAME porting.install
    COMMAND ${CMAKE_COMMAND} -DBUILD=${CMAKE_BINARY_DIR} -DCMAKE_COMMAND=${CMAKE_COMMAND}
            -DFIXTURES=${KOMPOU_ROOT}/tests/fixtures -DWORK=${CMAKE_CURRENT_BINARY_DIR}/install ${_deps}
            -DGUI=$<TARGET_EXISTS:kompou-gui> -P "${CMAKE_CURRENT_SOURCE_DIR}/Install.cmake")
# extras/tart-e2e: its scripts parse, and it refuses wrong input before it starts a VM. (With a VM it is run by hand.)
if(APPLE)
    add_test(NAME extras.tart-e2e COMMAND sh "${KOMPOU_ROOT}/tests/extras/tart-e2e-tests.sh" "${CMAKE_CURRENT_BINARY_DIR}/tart-e2e")
endif()
# The CLI on a TypeScript definition: esbuild and the .reg files (needs `npm ci` in the root for esbuild).
file(GLOB _esbuild "${KOMPOU_ROOT}/node_modules/@esbuild/*/bin/esbuild")
if(_esbuild)
    list(GET _esbuild 0 _esbuild)
    add_test(NAME cli.typescript
        COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DESBUILD=${_esbuild}
                -DREG=${CMAKE_CURRENT_SOURCE_DIR}/fixtures -DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-typescript
                -P "${CMAKE_CURRENT_SOURCE_DIR}/CliTypeScript.cmake")
    # `kompou init` for every target and for one alone, built (the root's tests/CliInit.cmake).
    add_test(NAME cli.init-targets
        COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DMACOS_TARGETS=${KOMPOU_MACOS_TARGETS}" "-DLINUX_TARGETS=${KOMPOU_LINUX_TARGETS}"
                "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/init-targets" ${_practice_tsc} -P "${KOMPOU_ROOT}/tests/CliInit.cmake")
    set_tests_properties(cli.init-targets PROPERTIES ENVIRONMENT "KOMPOU_ESBUILD=${_esbuild}")
    # Every example with the script of the macOS and Linux packages. examples/full has a script custom action, which needs
    # the x64 CA host (KOMPOU1300 without it).
    if(KOMPOU_MACOS_TARGETS AND KOMPOU_CAHOST_X64)
        add_test(NAME porting.examples-build-all COMMAND sh "${KOMPOU_ROOT}/examples/build-all.sh")
        set_tests_properties(porting.examples-build-all PROPERTIES
            ENVIRONMENT "KOMPOU=$<TARGET_FILE:kompou>;OUT=${CMAKE_CURRENT_BINARY_DIR}/examples;KOMPOU_ESBUILD=${_esbuild}")
    endif()
    # Without KOMPOU_MACOS_TARGETS, `kompou build` refuses the macOS targets (KOMPOU0005).
    if(NOT KOMPOU_MACOS_TARGETS)
        add_test(NAME macos.not-built-pkg
            COMMAND kompou build "${KOMPOU_ROOT}/tests/integration/keys-macos.ts" --target pkg --esbuild "${_esbuild}"
                    -o "${CMAKE_CURRENT_BINARY_DIR}/keys-macos.pkg")
        set_tests_properties(macos.not-built-pkg PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0005")
    endif()
else()
    message(STATUS "porting: no esbuild in ${KOMPOU_ROOT}/node_modules (npm ci): no tests cli.typescript and cli.init-targets, and few of macos.* and sign.*")
endif()
# Reading .pkg and .dmg files (KOMPOU_MACOS_IMPORT, experimental): the root's tests (tests/macos/ImportTests.cmake).
set(_import_out "${CMAKE_CURRENT_BINARY_DIR}")
include("${KOMPOU_ROOT}/tests/macos/ImportTests.cmake")
# Building and signing macOS packages: the root's tests (tests/macos/PkgTests.cmake, SignTests.cmake). 7-Zip does not read the
# disk images back here: the root's tests on Windows and tests/macos/ci/check-dmgs.sh do.
if(KOMPOU_MACOS_TARGETS)
    set(_mac_out "${CMAKE_CURRENT_BINARY_DIR}")
    set(_mac_typescript FALSE)
    if(_esbuild)
        set(_mac_typescript TRUE)
        set(_mac_env "KOMPOU_ESBUILD=${_esbuild}")
    endif()
    include("${KOMPOU_ROOT}/tests/macos/PkgTests.cmake")
    if(_esbuild)
        include("${KOMPOU_ROOT}/tests/macos/SignTests.cmake")
    endif()
endif()
# The writers of the Linux packages are apart from the rest (the root's tests/linux/Separation.cmake).
add_test(NAME linux.separation
    COMMAND ${CMAKE_COMMAND} "-DROOT=${KOMPOU_ROOT}" "-DKOMPOU=$<TARGET_FILE:kompou>" "-DLINUX_TARGETS=${KOMPOU_LINUX_TARGETS}"
            -P "${KOMPOU_ROOT}/tests/linux/Separation.cmake")
# Building and importing Linux packages: the root's tests (tests/linux/LinuxTests.cmake, ImportTests.cmake).
set(_linux_out "${CMAKE_CURRENT_BINARY_DIR}")
include("${KOMPOU_ROOT}/tests/linux/ImportTests.cmake")
if(_esbuild AND KOMPOU_LINUX_TARGETS)
    set(_linux_env "KOMPOU_ESBUILD=${_esbuild}")
    include("${KOMPOU_ROOT}/tests/linux/LinuxTests.cmake")
elseif(_esbuild)
    foreach(_format deb rpm)
        add_test(NAME linux.not-built-${_format}
            COMMAND kompou build "${KOMPOU_ROOT}/tests/integration/keys-linux.ts" --target ${_format} --esbuild "${_esbuild}"
                    -o "${CMAKE_CURRENT_BINARY_DIR}/keys-linux.${_format}")
        set_tests_properties(linux.not-built-${_format} PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0005")
    endforeach()
    add_test(NAME linux.not-built-sign COMMAND kompou sign --stage rpm "${CMAKE_CURRENT_BINARY_DIR}/keys-linux.rpm" --dry-run)
    set_tests_properties(linux.not-built-sign PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0005")
endif()
if(KOMPOU_PORTING_BACKEND STREQUAL "rust")
    # The wrapper crate's own tests (kompou-native, cargo test).
    add_test(NAME porting.rust.cargo-test COMMAND ${KOMPOU_RUST_TEST_COMMAND} WORKING_DIRECTORY "${KOMPOU_RUST_DIR}")
endif()

# The license texts and the SBOM of what kompou contains (ThirdParty.cmake, tools/third-party.mjs): fails when a
# component has no license text or a license that is not permissive (the LGPL only for the gnome backend's shared
# libraries). Needs Node.js.
if(KOMPOU_THIRD_PARTY_COMMAND)
    add_test(NAME porting.third-party
        COMMAND ${KOMPOU_THIRD_PARTY_COMMAND} --binary $<TARGET_FILE:kompou> --out "${CMAKE_CURRENT_BINARY_DIR}/third-party")
endif()

# The root's unit tests (tests/unit_tests.cpp: GUIDs, short names, sequences, definition parsing (IR), lowering,
# conditions, localization). The failures still allowed are in unit-expected-failures.txt.
add_executable(kompou_unit_tests "${KOMPOU_ROOT}/tests/unit_tests.cpp")
target_link_libraries(kompou_unit_tests PRIVATE kompou_lib)
target_compile_definitions(kompou_unit_tests PRIVATE
    "KOMPOU_TEST_FIXTURES=\"${KOMPOU_ROOT}/tests/fixtures\""
    # On Windows, the CA host DLL (a PE with a version resource): the embedded one when the build has it, otherwise
    # the DLL porting.pe writes.
    "KOMPOU_TEST_VERSIONED_FILE=\"${_versioned}\""
    "KOMPOU_TYPES_DTS=\"${KOMPOU_ROOT}/types/msi.d.ts\"")
# Without the culture table, the test of the cultures cannot pass: it is expected to fail in such a build only.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/unit-expected-failures.txt" _expected)
if(NOT _lcid_rows GREATER 0)
    string(APPEND _expected "cultures_from_windows_locales     no culture table in this build (porting/common/data/lcid.tsv)\n")
endif()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/unit-expected-failures.txt" CONTENT "${_expected}" @ONLY)
add_test(NAME unit
    COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:kompou_unit_tests>
            -DEXPECTED=${CMAKE_CURRENT_BINARY_DIR}/unit-expected-failures.txt
            -P "${CMAKE_CURRENT_SOURCE_DIR}/RunUnitTests.cmake")
set_tests_properties(unit PROPERTIES FIXTURES_REQUIRED versioned_dll)

# Code signing (the root's tests/sign_tests.cpp): detection, plans, signing.json, the arguments of each signing tool.
add_executable(kompou_sign_tests "${KOMPOU_ROOT}/tests/sign_tests.cpp")
target_link_libraries(kompou_sign_tests PRIVATE kompou_lib)
add_test(NAME sign.unit COMMAND kompou_sign_tests "${CMAKE_CURRENT_BINARY_DIR}/sign-unit")

# The readers of .pkg and .dmg files (the root's tests/reader_tests.cpp), with crafted and damaged ones.
if(KOMPOU_MACOS_IMPORT)
    add_executable(kompou_reader_tests "${KOMPOU_ROOT}/tests/reader_tests.cpp")
    target_link_libraries(kompou_reader_tests PRIVATE kompou_lib)
    add_test(NAME macos.readers COMMAND kompou_reader_tests "${CMAKE_CURRENT_BINARY_DIR}/readers")
endif()

# The import and the comparison of .deb and .rpm files (the root's tests/linux_reader_tests.cpp), with crafted and damaged ones.
if(KOMPOU_LINUX_TARGETS)
    add_executable(kompou_linux_reader_tests "${KOMPOU_ROOT}/tests/linux_reader_tests.cpp")
    target_link_libraries(kompou_linux_reader_tests PRIVATE kompou_lib)
    add_test(NAME linux.readers COMMAND kompou_linux_reader_tests "${CMAKE_CURRENT_BINARY_DIR}/linux-readers")
endif()

# The CLI: what works without a backend.
add_test(NAME cli.version COMMAND kompou --version)
set_tests_properties(cli.version PROPERTIES PASS_REGULAR_EXPRESSION "^kompou ${PROJECT_VERSION}\n$")
add_test(NAME cli.help COMMAND kompou --help)
set_tests_properties(cli.help PROPERTIES PASS_REGULAR_EXPRESSION "usage:")
add_test(NAME cli.guid COMMAND kompou guid)
set_tests_properties(cli.guid PROPERTIES
    PASS_REGULAR_EXPRESSION "^[{][0-9A-F]+-[0-9A-F]+-4[0-9A-F]+-[89AB][0-9A-F]+-[0-9A-F]+[}]\n$")
# kompou targets: every target, and whether this kompou can build it (KOMPOU_MACOS_TARGETS, KOMPOU_LINUX_TARGETS).
if(KOMPOU_MACOS_TARGETS)
    set(_macos_notes "")
    set(_macos_available "true")
else()
    set(_macos_notes "[(]not in this build[)]")
    set(_macos_available "false")
endif()
if(KOMPOU_LINUX_TARGETS)
    set(_linux_notes "[(]experimental[)]")
    set(_linux_available "true")
else()
    set(_linux_notes "[(]experimental, not in this build[)]")
    set(_linux_available "false")
endif()
add_test(NAME cli.targets COMMAND kompou targets)
set_tests_properties(cli.targets PROPERTIES PASS_REGULAR_EXPRESSION
    "^msi  [^\n]*[(]default[)]\r?\npkg  [^\n(]*${_macos_notes}\r?\ndmg  [^\n(]*${_macos_notes}\r?\ndeb  [^\n(]*${_linux_notes}\r?\nrpm  [^\n(]*${_linux_notes}\r?\n$")
add_test(NAME cli.targets-json COMMAND kompou targets --json)
set_tests_properties(cli.targets-json PROPERTIES PASS_REGULAR_EXPRESSION
    "\"name\":\"msi\"[^}]*\"default\":true,\"experimental\":false,\"available\":true}.*\"name\":\"pkg\"[^}]*\"default\":false,\"experimental\":false,\"available\":${_macos_available}}.*\"name\":\"dmg\"[^}]*\"default\":false,\"experimental\":false,\"available\":${_macos_available}}.*\"name\":\"deb\"[^}]*\"default\":false,\"experimental\":true,\"available\":${_linux_available}}.*\"name\":\"rpm\"[^}]*\"default\":false,\"experimental\":true,\"available\":${_linux_available}}")
add_test(NAME cli.targets-unknown-argument COMMAND kompou targets --all)
set_tests_properties(cli.targets-unknown-argument PROPERTIES PASS_REGULAR_EXPRESSION "unknown option '--all'")
# --help of every command, and what a command does not take (the root's tests/CliOptions.cmake).
add_test(NAME cli.options
    COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli-options"
            -P "${KOMPOU_ROOT}/tests/CliOptions.cmake")
set(_init "${CMAKE_CURRENT_BINARY_DIR}/init-test")
add_test(NAME cli.init COMMAND kompou init "${_init}" --force)
add_test(NAME cli.init-package-json COMMAND ${CMAKE_COMMAND} -E cat "${_init}/package.json")
set_tests_properties(cli.init-package-json PROPERTIES DEPENDS cli.init
    PASS_REGULAR_EXPRESSION "\"esbuild\": \"${KOMPOU_ESBUILD_VERSION}\"")

# The label "minimum" on the tests of the root's tests/minimum-tests.txt (`ctest -L ^minimum$`; the root's
# cmake/TestLevels.cmake), as the root's tests have it. Last: it labels the tests added above.
include("${KOMPOU_ROOT}/cmake/TestLevels.cmake")
kompou_label_minimum_tests("${KOMPOU_ROOT}/tests/minimum-tests.txt")
