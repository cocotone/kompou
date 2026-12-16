# Tests: `ctest --preset x64-release` (or `ctest -C Release` in build/x64).
#
#   kompou_unit_tests     middle layer (GUIDs, short names, sequences, lowering)
#   kompou_cahost_tests   configuration file edits of the CA host
#   build.*              builds every sample, example and tests/integration definition with ICE
#                        validation (needs `npm ci` for esbuild)
#   fail.*               definitions that must fail with a specific diagnostic code
#   import.*             `kompou import` of every built package, rebuilt and compared with `kompou diff`
#   m1_hardcoded         M1 milestone: a package assembled without the definition frontend

add_executable(m1_hardcoded m1_hardcoded.cpp)
target_link_libraries(m1_hardcoded PRIVATE kompou_lib)

# A real service/program for the service, file association and COM samples (docs/samples/09-*).
add_executable(kompou_sample_service fixtures/service/SampleService.cpp)
set_target_properties(kompou_sample_service PROPERTIES OUTPUT_NAME sample-service)
target_link_options(kompou_sample_service PRIVATE /ENTRY:wmainCRTStartup)

# The program of docs/cookbook/desktop-app.ts and the in-process COM server of
# docs/cookbook/com-server.ts, with a version resource (versioned files) next to sample-service.exe.
set(SAMPLE_ICON "1 ICON \"${PROJECT_SOURCE_DIR}/src/res/kompou.ico\"")
set(SAMPLE_FILETYPE VFT_APP)
set(SAMPLE_DESCRIPTION "Kompou sample application")
set(SAMPLE_FILE sample-app.exe)
configure_file(fixtures/sample.rc.in "${CMAKE_CURRENT_BINARY_DIR}/sample-app.rc" @ONLY)
add_executable(kompou_sample_app WIN32 fixtures/app/SampleApp.cpp "${CMAKE_CURRENT_BINARY_DIR}/sample-app.rc")
set_target_properties(kompou_sample_app PROPERTIES OUTPUT_NAME sample-app)
target_link_options(kompou_sample_app PRIVATE /ENTRY:wWinMainCRTStartup)
target_link_libraries(kompou_sample_app PRIVATE user32)

set(SAMPLE_ICON "")
set(SAMPLE_FILETYPE VFT_DLL)
set(SAMPLE_DESCRIPTION "Kompou sample COM server")
set(SAMPLE_FILE sample-com-server.dll)
configure_file(fixtures/sample.rc.in "${CMAKE_CURRENT_BINARY_DIR}/sample-com-server.rc" @ONLY)
add_library(kompou_sample_com SHARED fixtures/com/SampleComServer.cpp fixtures/com/SampleComServer.def
                                    "${CMAKE_CURRENT_BINARY_DIR}/sample-com-server.rc")
set_target_properties(kompou_sample_com PROPERTIES OUTPUT_NAME sample-com-server)
target_link_libraries(kompou_sample_com PRIVATE uuid)

# The demo program of extras/vcredist (fixtures/vcrt-demo), built with the four runtime choices the
# dependency finder and the sandbox scenarios tell apart. Unlike everything else (static CRT, see
# CMakeLists.txt), vcrt-demo-md, -omp and -debug need the VC++ runtime DLLs. tools/package-release.ps1
# puts all but -debug into extras\vcredist\demo\bin of the release zip.
# version.dll is delay-loaded, so the finder's reading of the delay-load import table is tested too.
foreach(_vcrt md mt omp debug)
  add_executable(vcrt-demo-${_vcrt} fixtures/vcrt-demo/VcrtDemo.cpp)
  target_link_options(vcrt-demo-${_vcrt} PRIVATE /DELAYLOAD:version.dll)
  target_link_libraries(vcrt-demo-${_vcrt} PRIVATE delayimp)
endforeach()
set_target_properties(vcrt-demo-md vcrt-demo-omp PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
set_target_properties(vcrt-demo-mt PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
set_target_properties(vcrt-demo-debug PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDebugDLL)
target_compile_options(vcrt-demo-omp PRIVATE /openmp)

# Development tool, not a test: shows one dialog of a package (no installation) and records the
# real rendering, for comparing with `kompou preview` (see tests/tools/compare-preview.py).
add_executable(kompou_dialogshot tools/dialogshot.cpp)
target_link_libraries(kompou_dialogshot PRIVATE msi windowscodecs ole32 user32 gdi32)
target_link_options(kompou_dialogshot PRIVATE /ENTRY:wmainCRTStartup)

add_executable(kompou_unit_tests unit_tests.cpp)
target_link_libraries(kompou_unit_tests PRIVATE kompou_lib)
target_compile_definitions(kompou_unit_tests PRIVATE
    KOMPOU_TEST_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    KOMPOU_TEST_VERSIONED_FILE="$<TARGET_FILE:kompou_cahost>"
    KOMPOU_TYPES_DTS="${PROJECT_SOURCE_DIR}/types/msi.d.ts")
add_test(NAME unit COMMAND kompou_unit_tests)

# Code signing (src/sign): detection, plans, signing.json, the arguments of each signing tool (with a
# recording runner), the staging folder. No signing tool needed.
add_executable(kompou_sign_tests sign_tests.cpp)
target_link_libraries(kompou_sign_tests PRIVATE kompou_lib)
add_test(NAME sign.unit COMMAND kompou_sign_tests "${CMAKE_CURRENT_BINARY_DIR}/out/sign-unit")

# The configuration file edits of the CA host (cahost/ConfigEdit.cpp), without an installer.
add_executable(kompou_cahost_tests cahost_tests.cpp ${PROJECT_SOURCE_DIR}/cahost/ConfigEdit.cpp)
target_link_libraries(kompou_cahost_tests PRIVATE msxml6 ole32 oleaut32)
add_test(NAME cahost COMMAND kompou_cahost_tests)

set(_out "${CMAKE_CURRENT_BINARY_DIR}/out")
file(MAKE_DIRECTORY "${_out}")

add_test(NAME m1_hardcoded COMMAND m1_hardcoded "${_out}/m1.msi" "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
add_test(NAME m1_hardcoded.validate COMMAND kompou validate "${_out}/m1.msi")
set_tests_properties(m1_hardcoded.validate PROPERTIES DEPENDS m1_hardcoded)

# Every sample and example must build and pass ICE validation with 0 errors and 0 warnings.
# Each build writes its evaluated definition to ${_out}/ir (--dump-ir) for definition.keys below.
set(_key_definitions "")
file(GLOB _samples "${PROJECT_SOURCE_DIR}/docs/samples/*.ts" "${PROJECT_SOURCE_DIR}/docs/samples/*.js")
file(GLOB _integration "${CMAKE_CURRENT_SOURCE_DIR}/integration/*.ts")
# docs/cookbook: files starting with "_" are shared modules, not packages.
file(GLOB _cookbook "${PROJECT_SOURCE_DIR}/docs/cookbook/[a-z]*.ts")
set(_entries ${_samples} ${_integration} ${_cookbook}
    "${PROJECT_SOURCE_DIR}/examples/hello/installer.ts"
    "${PROJECT_SOURCE_DIR}/examples/full/installer.ts"
    "${PROJECT_SOURCE_DIR}/examples/start-menu/installer.ts"
    "${PROJECT_SOURCE_DIR}/examples/multi-folder/installer.ts"
    "${PROJECT_SOURCE_DIR}/examples/localized/installer.ts"
    "${PROJECT_SOURCE_DIR}/examples/audio-plugin/installer.ts")
foreach(_entry IN LISTS _entries)
  get_filename_component(_stem "${_entry}" NAME_WE)
  get_filename_component(_dir "${_entry}" DIRECTORY)
  get_filename_component(_dirname "${_dir}" NAME)
  if(_stem STREQUAL "installer")
    set(_stem "${_dirname}")
  endif()
  add_test(NAME build.${_stem}
           COMMAND kompou build "${_entry}" -o "${_out}/${_stem}.msi" --validate --dump-tables "${_out}/${_stem}.tables.json"
                   --dump-ir "${_out}/ir/${_stem}.json")
  list(APPEND _key_definitions build.${_stem})
  set_tests_properties(build.${_stem} PROPERTIES
                       FAIL_REGULAR_EXPRESSION "[1-9][0-9]* warning\\(s\\)"
                       ENVIRONMENT "SAMPLE_BIN_DIR=$<TARGET_FILE_DIR:kompou_sample_service>")
endforeach()

# Localization: one package per culture (examples/localized; build.localized above is en-US).
set(_localized "${PROJECT_SOURCE_DIR}/examples/localized/installer.ts")
foreach(_culture ja-JP de-DE)
  add_test(NAME build.localized-${_culture}
           COMMAND kompou build "${_localized}" --culture ${_culture} -o "${_out}/localized-{culture}.msi" --validate
                   --dump-tables "${_out}/localized-${_culture}.tables.json")
  set_tests_properties(build.localized-${_culture} PROPERTIES FAIL_REGULAR_EXPRESSION "[1-9][0-9]* warning\\(s\\)")
endforeach()
# German: ProductLanguage 1031, code page 1252, every dialog text from strings/de-DE.json.
add_test(NAME localized.de-DE-tables COMMAND kompou dump "${_out}/localized-de-DE.msi")
set_tests_properties(localized.de-DE-tables PROPERTIES DEPENDS build.localized-de-DE
                     PASS_REGULAR_EXPRESSION "\"Codepage\": 1252.*\"Template\": \"x64.1031\".*Dieser Assistent bringt.*\"Text\": \"Gr[^\"]+e\"")
# Several cultures in one call: "-<culture>" is added to the output name.
add_test(NAME build.localized-all
         COMMAND kompou build "${_localized}" --culture en-US,ja-JP,de-DE -o "${_out}/localized-all.msi")
set_tests_properties(build.localized-all PROPERTIES
                     PASS_REGULAR_EXPRESSION "localized-all-en-US.msi.*localized-all-ja-JP.msi.*localized-all-de-DE.msi")
add_test(NAME preview.localized-de-DE
         COMMAND kompou preview "${_out}/localized-de-DE.msi" -o "${_out}/preview-localized-de-DE")
set_tests_properties(preview.localized-de-DE PROPERTIES DEPENDS build.localized-de-DE)
add_test(NAME culture.unknown
         COMMAND kompou build "${PROJECT_SOURCE_DIR}/docs/samples/01-minimal.ts" --culture xx-YY -o "${_out}/culture-unknown.msi")
set_tests_properties(culture.unknown PROPERTIES PASS_REGULAR_EXPRESSION "KOMPOU0303")
# An explicit product.language / codepage that is not the requested culture's is reported.
add_test(NAME culture.mismatch
         COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/integration/japanese-932.ts" --culture en-US -o "${_out}/culture-mismatch.msi")
set_tests_properties(culture.mismatch PROPERTIES PASS_REGULAR_EXPRESSION "KOMPOU0307.*product.language")
# `kompou strings`: a template with every dialog text; an existing file keeps its translations.
add_test(NAME strings.template COMMAND kompou strings fr-FR)
set_tests_properties(strings.template PROPERTIES
                     PASS_REGULAR_EXPRESSION "\"culture\": \"fr-FR\".*\"WelcomeTitle\": \"Setting up.*\"uiText\"")
add_test(NAME strings.merge
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DSRC=${PROJECT_SOURCE_DIR}/examples/localized/strings/de-DE.json
                 -DOUT=${_out}/strings-merge.json -P "${CMAKE_CURRENT_SOURCE_DIR}/strings-merge.cmake")
add_test(NAME strings.unknown-culture COMMAND kompou strings xx)
set_tests_properties(strings.unknown-culture PROPERTIES PASS_REGULAR_EXPRESSION "KOMPOU0303")

# Installer dialogs: every UI showcase package (examples/ui-showcase, one per dialog set) must
# build with 0 ICE errors and 0 warnings. Files starting with "_" are shared modules.
file(GLOB _showcase "${PROJECT_SOURCE_DIR}/examples/ui-showcase/*.ts")
foreach(_entry IN LISTS _showcase)
  get_filename_component(_stem "${_entry}" NAME_WE)
  if(_stem MATCHES "^_")
    continue()
  endif()
  add_test(NAME ui-showcase.${_stem}
           COMMAND kompou build "${_entry}" -o "${_out}/ui-${_stem}.msi" --validate --dump-tables "${_out}/ui-${_stem}.tables.json"
                   --dump-ir "${_out}/ir/ui-${_stem}.json")
  list(APPEND _key_definitions ui-showcase.${_stem})
  set_tests_properties(ui-showcase.${_stem} PROPERTIES FAIL_REGULAR_EXPRESSION "[1-9][0-9]* warning\\(s\\)")
endforeach()

# `kompou preview` renders every dialog of a package to SVG (all states of the setupType set; a package
# without dialogs is rejected).
foreach(_state install change repair remove resume)
  add_test(NAME preview.setup-type-${_state}
           COMMAND kompou preview "${_out}/ui-setup-type.msi" -o "${_out}/preview-setup-type-${_state}" --state ${_state})
  set_tests_properties(preview.setup-type-${_state} PROPERTIES DEPENDS ui-showcase.setup-type
                       PASS_REGULAR_EXPRESSION "kompou preview: 2[0-9] dialog\\(s\\)")
endforeach()
add_test(NAME preview.one-dialog
         COMMAND kompou preview "${_out}/ui-japanese.msi" -o "${_out}/preview-japanese" --dialog LicenseDlg --set LicenseAccepted=1)
set_tests_properties(preview.one-dialog PROPERTIES DEPENDS ui-showcase.japanese PASS_REGULAR_EXPRESSION "1 dialog\\(s\\)")
# --dpi lays the dialogs out for a display scale (fonts measured at that DPI, picture at 100 % size).
add_test(NAME preview.dpi
         COMMAND kompou preview "${_out}/ui-japanese.msi" -o "${_out}/preview-japanese-dpi" --dpi 144)
set_tests_properties(preview.dpi PROPERTIES DEPENDS ui-showcase.japanese PASS_REGULAR_EXPRESSION "kompou preview: [0-9]+ dialog\\(s\\)")
add_test(NAME preview.bad-dpi COMMAND kompou preview "${_out}/ui-japanese.msi" -o "${_out}/preview-bad-dpi" --dpi 20)
set_tests_properties(preview.bad-dpi PROPERTIES DEPENDS ui-showcase.japanese PASS_REGULAR_EXPRESSION "KOMPOU7003")
add_test(NAME preview.no-dialogs COMMAND kompou preview "${_out}/m1.msi" -o "${_out}/preview-m1")
set_tests_properties(preview.no-dialogs PROPERTIES DEPENDS m1_hardcoded PASS_REGULAR_EXPRESSION "KOMPOU7001")

# `kompou inspect` reports what a package does to the system. The full example is a dual-purpose
# package installed per-user by default: its folders go to %LOCALAPPDATA%\Programs; --scope machine
# moves them to Program Files; --set moves INSTALLFOLDER; the report shows the JavaScript custom
# action code and that a newer installed version blocks the installation.
add_test(NAME inspect.per-user COMMAND kompou inspect "${_out}/full.msi")
set_tests_properties(inspect.per-user PROPERTIES DEPENDS build.full
                     PASS_REGULAR_EXPRESSION "\"effective\":\"user\".*Programs\\\\\\\\Kompou Full Example\\\\\\\\bin\\\\\\\\hello\\.cmd.*\"blocksDowngrade\":true")
add_test(NAME inspect.per-machine COMMAND kompou inspect "${_out}/full.msi" --scope machine)
set_tests_properties(inspect.per-machine PROPERTIES DEPENDS build.full
                     PASS_REGULAR_EXPRESSION "\"effective\":\"machine\".*Program Files\\\\\\\\Kompou Full Example\\\\\\\\bin\\\\\\\\hello\\.cmd.*HKLM\\\\\\\\Software\\\\\\\\Kompou examples")
add_test(NAME inspect.set-folder COMMAND kompou inspect "${_out}/full.msi" --set "INSTALLFOLDER=D:\\Apps\\Full\\")
set_tests_properties(inspect.set-folder PROPERTIES DEPENDS build.full
                     PASS_REGULAR_EXPRESSION "\"path\":\"D:\\\\\\\\Apps\\\\\\\\Full\\\\\\\\bin\\\\\\\\hello\\.cmd\"")
add_test(NAME inspect.script COMMAND kompou inspect "${_out}/full.msi")
set_tests_properties(inspect.script PROPERTIES DEPENDS build.full
                     PASS_REGULAR_EXPRESSION "\"id\":\"RecordInstall\".*\"script\":\".*\"actionDataResolved\":\"[A-Z]:")
add_test(NAME inspect.bad-scope COMMAND kompou inspect "${_out}/full.msi" --scope everyone)
set_tests_properties(inspect.bad-scope PROPERTIES DEPENDS build.full WILL_FAIL TRUE)
# Windows Installer writes the Add/Remove Programs entry under HKLM for per-user installations too.
add_test(NAME inspect.arp-per-user COMMAND kompou inspect "${_out}/full.msi")
set_tests_properties(inspect.arp-per-user PROPERTIES DEPENDS build.full
                     PASS_REGULAR_EXPRESSION "\"arp\":{\"registryKey\":\"HKLM\\\\\\\\Software\\\\\\\\Microsoft\\\\\\\\Windows\\\\\\\\CurrentVersion\\\\\\\\Uninstall\\\\\\\\{")

# extras\ (the sandbox E2E test of the release zip) without a sandbox: the scripts parse and have a
# BOM, the .wsb, the PC checks, the scenario checks, the leftover comparison and the expectation of
# full.msi (tests/extras/extras-tests.ps1).
add_test(NAME extras.scripts
         COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/extras/extras-tests.ps1"
                 -Kompou $<TARGET_FILE:kompou> -Msi "${_out}/full.msi")
set_tests_properties(extras.scripts PROPERTIES DEPENDS build.full PASS_REGULAR_EXPRESSION "all checks passed")
# extras\vcredist without a sandbox: the knowledge, the PE reader and the dependency finder with the
# demo programs of fixtures/vcrt-demo and made-up programs of every architecture
# (tests/extras/vcredist-tests.ps1).
add_test(NAME extras.vcredist
         COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/extras/vcredist-tests.ps1"
                 -Kompou $<TARGET_FILE:kompou> -Bin $<TARGET_FILE_DIR:vcrt-demo-md> -Out "${_out}/vcredist")
set_tests_properties(extras.vcredist PROPERTIES PASS_REGULAR_EXPRESSION "all checks passed")

# Feature and component conditions (docs/samples/11-conditions.ts): with MODE=server EXTRAS=1 NODOCS=1
# the Condition table disables Docs (level 0) and enables Extras (level 1), ServerMode replaces
# ClientMode; the feature tree of the preview leaves Docs out and selects Extras.
add_test(NAME inspect.conditions
         COMMAND kompou inspect "${_out}/11-conditions.msi" --set MODE=server --set EXTRAS=1 --set NODOCS=1)
set_tests_properties(inspect.conditions PROPERTIES DEPENDS build.11-conditions
                     PASS_REGULAR_EXPRESSION "\"id\":\"Docs\".*\"effectiveLevel\":0,\"selectedByDefault\":false.*\"id\":\"Extras\".*\"effectiveLevel\":1,\"selectedByDefault\":true.*\"id\":\"ClientMode\".*\"conditionResult\":false.*\"id\":\"ServerMode\".*\"conditionResult\":true")
add_test(NAME preview.conditions
         COMMAND kompou preview "${_out}/11-conditions.msi" -o "${_out}/preview-conditions" --dialog CustomizeDlg
                 --set NODOCS=1 --set EXTRAS=1)
set_tests_properties(preview.conditions PROPERTIES DEPENDS build.11-conditions PASS_REGULAR_EXPRESSION "1 dialog\\(s\\)")
add_test(NAME preview.conditions-tree COMMAND ${CMAKE_COMMAND} -E cat "${_out}/preview-conditions/CustomizeDlg.svg")
set_tests_properties(preview.conditions-tree PROPERTIES DEPENDS preview.conditions
                     PASS_REGULAR_EXPRESSION ">Extras<" FAIL_REGULAR_EXPRESSION ">Documentation<|#a00000")

# Permissions (docs/samples/12-permissions.ts): every MsiLockPermissionsEx row with the path it applies to.
add_test(NAME inspect.permissions COMMAND kompou inspect "${_out}/12-permissions.msi")
set_tests_properties(inspect.permissions PROPERTIES DEPENDS build.12-permissions
                     PASS_REGULAR_EXPRESSION "\"permissions\":\\[\\{\"id\":\"perm\\.AdminNotes\",\"table\":\"File\",[^}]*\"target\":\"[A-Z]:\\\\\\\\ProgramData\\\\\\\\Sample Permissions\\\\\\\\admin-notes\\.txt\",\"sddl\":\"D:P\\(A;;FA;;;SY\\)\\(A;;FA;;;BA\\)\".*\"table\":\"CreateFolder\".*\"target\":\"HKLM\\\\\\\\Software\\\\\\\\Kompou samples\\\\\\\\Permissions\"")

# docs/samples/15-media.ts: external cabinets split by file count, and (SAMPLE_LAYOUT) an
# uncompressed layout. The package needs the files written next to it.
add_test(NAME media.external-cabinets
         COMMAND ${CMAKE_COMMAND} -E sha256sum "${_out}/media1.cab" "${_out}/media2.cab")
set_tests_properties(media.external-cabinets PROPERTIES DEPENDS build.15-media)
add_test(NAME build.15-media-uncompressed
         COMMAND kompou build "${PROJECT_SOURCE_DIR}/docs/samples/15-media.ts" -o "${_out}/loose/15-media.msi" --validate)
set_tests_properties(build.15-media-uncompressed PROPERTIES ENVIRONMENT "SAMPLE_LAYOUT=uncompressed"
                     FAIL_REGULAR_EXPRESSION "[1-9][0-9]* warning\\(s\\)")
add_test(NAME media.uncompressed-layout
         COMMAND ${CMAKE_COMMAND} -E sha256sum "${_out}/loose/PFiles64/Sample Media/readme.txt"
                 "${_out}/loose/PFiles64/Sample Media/sub/b.txt")
set_tests_properties(media.uncompressed-layout PROPERTIES DEPENDS build.15-media-uncompressed)

# `kompou import`: every package built above becomes a definition again, which must build into a
# package with the same rows (tests/import-roundtrip.cmake). Covers external cabinets and the
# uncompressed layout (15-media), script custom actions, native actions, dialogs and raw tables.
set(_imports)
foreach(_entry IN LISTS _entries)
  get_filename_component(_stem "${_entry}" NAME_WE)
  get_filename_component(_dir "${_entry}" DIRECTORY)
  get_filename_component(_dirname "${_dir}" NAME)
  if(_stem STREQUAL "installer")
    set(_stem "${_dirname}")
  endif()
  list(APPEND _imports "${_stem}|${_out}/${_stem}.msi|build.${_stem}")
endforeach()
foreach(_entry IN LISTS _showcase)
  get_filename_component(_stem "${_entry}" NAME_WE)
  if(NOT _stem MATCHES "^_")
    list(APPEND _imports "ui-${_stem}|${_out}/ui-${_stem}.msi|ui-showcase.${_stem}")
  endif()
endforeach()
list(APPEND _imports "15-media-uncompressed|${_out}/loose/15-media.msi|build.15-media-uncompressed"
                     "localized-ja-JP|${_out}/localized-ja-JP.msi|build.localized-ja-JP")
foreach(_import IN LISTS _imports)
  string(REPLACE "|" ";" _parts "${_import}")
  list(GET _parts 0 _name)
  list(GET _parts 1 _msi)
  list(GET _parts 2 _after)
  add_test(NAME import.${_name}
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DMSI=${_msi} -DOUT=${_out}/import/${_name}
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/import-roundtrip.cmake")
  set_tests_properties(import.${_name} PROPERTIES DEPENDS ${_after})
endforeach()
add_test(NAME import.exists COMMAND kompou import "${_out}/01-minimal.msi" -o "${_out}/import/01-minimal/installer.ts")
set_tests_properties(import.exists PROPERTIES DEPENDS import.01-minimal PASS_REGULAR_EXPRESSION "KOMPOU8002")
add_test(NAME import.not-a-package COMMAND kompou import "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt" -o "${_out}/import/bad/installer.ts")
set_tests_properties(import.not-a-package PROPERTIES PASS_REGULAR_EXPRESSION "KOMPOU8001")

# docs/samples/04-import-directory.ts: `exclude` leaves out payload/tree/app.map and payload/tree/cache, and
# `file` makes every imported file read-only (File.Attributes 1 + vital 512).
add_test(NAME import-directory.exclude COMMAND ${CMAKE_COMMAND} -E cat "${_out}/04-import-directory.tables.json")
set_tests_properties(import-directory.exclude PROPERTIES DEPENDS build.04-import-directory
                     PASS_REGULAR_EXPRESSION "\"FileName\": \"b\\.txt\", \"FileSize\": [0-9]+, \"Version\": null, \"Language\": null, \"Attributes\": 513"
                     FAIL_REGULAR_EXPRESSION "app\\.map|temp\\.txt|tree_dir_cache")

# docs/cookbook/vcredist-check.ts has registry searches only: the package still has a Signature table
# (empty), which AppSearch needs (error 2228 without it).
add_test(NAME build.appsearch-signature COMMAND ${CMAKE_COMMAND} -E cat "${_out}/vcredist-check.tables.json")
set_tests_properties(build.appsearch-signature PROPERTIES DEPENDS build.vcredist-check
                     PASS_REGULAR_EXPRESSION "\"Signature\": \\{[^}]*\"columns\"")

# docs/cookbook/conditional-install.ts: without the host application the plug-in feature is off;
# the Windows 11 component follows the build number the search would find.
add_test(NAME inspect.cookbook-conditional
         COMMAND kompou inspect "${_out}/conditional-install.msi" --set WINDOWS_BUILD=22631)
set_tests_properties(inspect.cookbook-conditional PROPERTIES DEPENDS build.conditional-install
                     PASS_REGULAR_EXPRESSION "\"id\":\"Plugin\",\"parent\":\"Main\",.*\"condition\":\"NOT Installed AND NOT HOSTAPPFOUND\",\"result\":true..,\"effectiveLevel\":0.*\"condition\":\"WINDOWS_BUILD >= 22000\",\"conditionResult\":true")

# `kompou init` scaffolds a project whose package.json pins the esbuild version of the root
# package.json; the package name comes from the folder name. esbuild is found (the repository's
# node_modules), so init points to `kompou build` and lists npm as optional.
file(READ "${PROJECT_SOURCE_DIR}/package.json" _root_package_json)
string(JSON _esbuild_version GET "${_root_package_json}" devDependencies esbuild)
string(REPLACE "." "\\." _esbuild_version_re "${_esbuild_version}")
add_test(NAME init.scaffold COMMAND kompou init "${_out}/Init Test" --force)
set_tests_properties(init.scaffold PROPERTIES
                     PASS_REGULAR_EXPRESSION "create .*installer\\.ts.*create .*package\\.json.*esbuild: .*next: kompou build --validate.*optional, with Node\\.js: npm install \\(")
add_test(NAME init.package-json COMMAND ${CMAKE_COMMAND} -E cat "${_out}/Init Test/package.json")
set_tests_properties(init.package-json PROPERTIES DEPENDS init.scaffold
                     PASS_REGULAR_EXPRESSION "\"name\": \"init-test\".*\"esbuild\": \"${_esbuild_version_re}\".*\"typescript\": ")
add_test(NAME init.keep-package-json COMMAND kompou init "${_out}/Init Test")
set_tests_properties(init.keep-package-json PROPERTIES DEPENDS init.package-json
                     PASS_REGULAR_EXPRESSION "skip .*package\\.json.*optional, with Node\\.js: npm install --save-dev esbuild@${_esbuild_version_re} typescript")
add_test(NAME init.build COMMAND kompou build "${_out}/Init Test/installer.ts" -o "${_out}/init-test.msi")
set_tests_properties(init.build PROPERTIES DEPENDS init.scaffold)

# `kompou init --practice`: a definition from practices/audio-plugin.json, type-checked when Node.js and TypeScript
# are there, and built (tests/CliPractice.cmake; the porting's tests run it too).
find_program(KOMPOU_NODE node)
set(_practice_tsc "")
if(KOMPOU_NODE AND EXISTS "${PROJECT_SOURCE_DIR}/node_modules/typescript/bin/tsc")
  set(_practice_tsc -DNODE=${KOMPOU_NODE} "-DTSC=${PROJECT_SOURCE_DIR}/node_modules/typescript/bin/tsc")
endif()
add_test(NAME init.practice
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPRACTICE=${PROJECT_SOURCE_DIR}/practices/audio-plugin.json"
                 "-DWORK=${_out}/init-practice" ${_practice_tsc} -P "${CMAKE_CURRENT_SOURCE_DIR}/CliPractice.cmake")

# Script custom actions for every platform whose CA host is embedded in kompou.exe
# (x86 / arm64: configure with KOMPOU_CAHOST_X86 / KOMPOU_CAHOST_ARM64, see CMakePresets.json).
foreach(_arch x64 x86 arm64)
  string(TOUPPER "${_arch}" _ARCH)
  if(KOMPOU_ARCH STREQUAL _arch OR KOMPOU_CAHOST_${_ARCH})
    add_test(NAME platform.${_arch}
             COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/platforms/custom-actions.ts"
                     -o "${_out}/platform-${_arch}.msi" --validate)
    set_tests_properties(platform.${_arch} PROPERTIES
                         FAIL_REGULAR_EXPRESSION "[1-9][0-9]* warning\\(s\\)"
                         ENVIRONMENT "KOMPOU_TEST_PLATFORM=${_arch}")
    # The packages of the lifecycle tests (tests/smoke/lifecycle-all.mjs installs them in CI), with
    # ICE validation. The only warning allowed is the lint note about the failing action.
    foreach(_scope perMachine perUser perUserOrMachine)
      add_test(NAME lifecycle.${_scope}-${_arch}
               COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/lifecycle/product.ts"
                       -o "${_out}/lifecycle-${_scope}-${_arch}.msi" --validate)
      set_tests_properties(lifecycle.${_scope}-${_arch} PROPERTIES
                           PASS_REGULAR_EXPRESSION "0 error\\(s\\), [01] warning\\(s\\)"
                           FAIL_REGULAR_EXPRESSION "warning (KOMPOU|ICE)"
                           ENVIRONMENT "KOMPOU_LIFECYCLE_SCOPE=${_scope};KOMPOU_LIFECYCLE_PLATFORM=${_arch};KOMPOU_LIFECYCLE_VERSION=1.1.0")
    endforeach()
  endif()
endforeach()

# Secrets stay out of the install log: hiddenProperties becomes MsiHiddenProperties (with the
# actions whose data must be hidden), and those actions get msidbCustomActionTypeHideTarget (8192):
# Explicit = 1025 + 8192 (hideData), Secret = 1025 + 8192 (data references DB_PASSWORD), Visible = 1025.
add_test(NAME security.hidden-data
         COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/security/hidden-data.ts" -o "${_out}/hidden-data.msi"
                 --dump-tables "${_out}/hidden-data.tables.json")
add_test(NAME security.hidden-data-property COMMAND ${CMAKE_COMMAND} -E cat "${_out}/hidden-data.tables.json")
set_tests_properties(security.hidden-data-property PROPERTIES DEPENDS security.hidden-data
                     PASS_REGULAR_EXPRESSION "\"MsiHiddenProperties\", *\"Value\": *\"DB_PASSWORD;Secret;Explicit\"")
add_test(NAME security.hidden-data-inspect COMMAND kompou inspect "${_out}/hidden-data.msi")
set_tests_properties(security.hidden-data-inspect PROPERTIES DEPENDS security.hidden-data
                     PASS_REGULAR_EXPRESSION "\"id\":\"Explicit\",\"type\":9217,[^{}]*\"hidesData\":true.*\"id\":\"Secret\",\"type\":9217,[^{}]*\"hidesData\":true.*\"id\":\"Visible\",\"type\":1025,[^{}]*\"hidesData\":false")
# A host DLL older than KOMPOU_CAHOST_PROTOCOL 4 (version.dll has no such resource at all) does not
# read the CustomActionData of this kompou version's deferred actions, and older than 2 would run code
# from it; kompou refuses to embed deferred scripts in it.
add_test(NAME security.old-cahost
         COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/security/hidden-data.ts" -o "${_out}/hidden-data-old.msi"
                 --cahost "$ENV{SystemRoot}/System32/version.dll")
set_tests_properties(security.old-cahost PROPERTIES PASS_REGULAR_EXPRESSION "KOMPOU0212")

# Lint precision: comments, variable names and regexes must not trigger the custom action lint;
# calls and string literals must.
add_test(NAME lint.quiet COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/lint/quiet.ts" -o "${_out}/lint-quiet.msi")
set_tests_properties(lint.quiet PROPERTIES FAIL_REGULAR_EXPRESSION "LINT-")
foreach(_code LINT-CA001 LINT-CA003 LINT-CA006 LINT-CA008 LINT-CA040 LINT-CA041 LINT-CA042)
  add_test(NAME lint.noisy-${_code} COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/lint/noisy.ts" -o "${_out}/lint-noisy-${_code}.msi")
  set_tests_properties(lint.noisy-${_code} PROPERTIES PASS_REGULAR_EXPRESSION "${_code}")
endforeach()

# Every diagnostic code has a test below, or a reason in diagnostics-untested.txt, and is listed in
# docs/diagnostics.md.
add_test(NAME diagnostics.coverage COMMAND ${CMAKE_COMMAND} -DSOURCE=${PROJECT_SOURCE_DIR} -P "${CMAKE_CURRENT_SOURCE_DIR}/diagnostics-coverage.cmake")

# The declarations of types/msi.d.ts are frozen for 1.x (docs/compatibility.md): they must match
# tests/api/msi.d.ts.api. Needs Node.js and the TypeScript of `npm ci`.
find_program(KOMPOU_NODE node)
if(KOMPOU_NODE AND EXISTS "${PROJECT_SOURCE_DIR}/node_modules/typescript")
  add_test(NAME api.surface COMMAND "${KOMPOU_NODE}" "${PROJECT_SOURCE_DIR}/tools/api-surface.mjs")
  # The SBOM that tools/package-release.ps1 puts into each release zip, for the binaries built here.
  add_test(NAME release.sbom
           COMMAND "${KOMPOU_NODE}" "${PROJECT_SOURCE_DIR}/tools/make-sbom.mjs" --version ${PROJECT_VERSION} --arch ${KOMPOU_ARCH}
                   --stage $<TARGET_FILE_DIR:kompou> --choc-dir "${KOMPOU_CHOC_DIR}" -o "${_out}/sbom.spdx.json")
  # 5 packages for kompou.exe alone; with kompou-gui.exe, also the CodeMirror packages of its code editor.
  set_tests_properties(release.sbom PROPERTIES PASS_REGULAR_EXPRESSION "make-sbom: .*sbom\\.spdx\\.json \\([0-9]+ packages, [12] files\\)")
  # kompou-gui's code editor (src/gui/web/codemirror.js) and its license texts are what package-lock.json gives.
  if(EXISTS "${PROJECT_SOURCE_DIR}/node_modules/@codemirror/view")
    add_test(NAME gui.codemirror COMMAND "${KOMPOU_NODE}" "${PROJECT_SOURCE_DIR}/tools/bundle-codemirror.mjs" --check)
  endif()
else()
  message(STATUS "api.surface test skipped: needs node and `npm ci` (node_modules/typescript)")
endif()

# The practices (practices/*.json) against their schema, their sources and facts, and msi.d.ts. Needs Node.js only.
if(KOMPOU_NODE)
  add_test(NAME practices.check COMMAND "${KOMPOU_NODE}" "${PROJECT_SOURCE_DIR}/tools/check-practices.mjs")
endif()

# Definitions that must be rejected; the expected code is on the first line: `// expect: CODE`.
# A definition that checks several codes at once lists them: `// expect: KOMPOU1010 KOMPOU1011 ...`;
# each code gets its own test, so a code that is no longer reported shows up by name.
file(GLOB _failing "${CMAKE_CURRENT_SOURCE_DIR}/fail/*.ts")
foreach(_entry IN LISTS _failing)
  get_filename_component(_stem "${_entry}" NAME_WE)
  file(STRINGS "${_entry}" _first LIMIT_COUNT 1)
  string(REGEX REPLACE "^// expect: *" "" _code "${_first}")
  add_test(NAME fail.${_stem} COMMAND kompou build "${_entry}" -o "${_out}/fail-${_stem}.msi")
  set_tests_properties(fail.${_stem} PROPERTIES WILL_FAIL TRUE)
  if(_code MATCHES "^KOMPOU[0-9][0-9][0-9][0-9]( +KOMPOU[0-9][0-9][0-9][0-9])+ *$")
    string(REGEX REPLACE " +" ";" _codes "${_code}")
    foreach(_one IN LISTS _codes)
      if(_one STREQUAL "")
        continue()
      endif()
      add_test(NAME fail.${_stem}.${_one} COMMAND kompou build "${_entry}" -o "${_out}/fail-${_stem}-${_one}.msi")
      set_tests_properties(fail.${_stem}.${_one} PROPERTIES PASS_REGULAR_EXPRESSION "(error|warning) ${_one}")
    endforeach()
  else()
    add_test(NAME fail.${_stem}.code COMMAND kompou build "${_entry}" -o "${_out}/fail-${_stem}.msi")
    set_tests_properties(fail.${_stem}.code PROPERTIES PASS_REGULAR_EXPRESSION "${_code}")
  endif()
endforeach()

# The release builds leave the experimental macOS targets out: the option is OFF in the release presets and by default.
add_test(NAME release.no-experimental-macos
         COMMAND ${CMAKE_COMMAND} "-DROOT=${PROJECT_SOURCE_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/ReleasePresets.cmake")

# macOS packages (--target pkg / dmg, docs/macos.md): experimental, built with KOMPOU_EXPERIMENTAL_MACOS only.
if(KOMPOU_EXPERIMENTAL_MACOS)
  # macOS packages (--target pkg / dmg, docs/macos.md). keys-macos builds as a .pkg and as a .dmg with no error.
  add_test(NAME macos.keys-pkg
           COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/integration/keys-macos.ts" --target pkg -o "${_out}/keys-macos.pkg")
  set_tests_properties(macos.keys-pkg PROPERTIES PASS_REGULAR_EXPRESSION "built [^\n]*keys-macos\\.pkg \\(3 packages, 1 files\\)"
                                                 FAIL_REGULAR_EXPRESSION "(error|warning) KOMPOU")
  add_test(NAME macos.keys-dmg
           COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/integration/keys-macos.ts" --target dmg -o "${_out}/keys-macos.dmg")
  set_tests_properties(macos.keys-dmg PROPERTIES
                       PASS_REGULAR_EXPRESSION "built [^\n]*keys-macos\\.dmg \\(the volume \"Keys macOS\" with Keys macOS\\.pkg\\)"
                       FAIL_REGULAR_EXPRESSION "(error|warning) KOMPOU")
  # A volume name longer than HFS+ names can be (KOMPOU4106).
  add_test(NAME macos.dmg-long-name
           COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/macos/dmg-long-name.ts" --target dmg -o "${_out}/dmg-long-name.dmg")
  set_tests_properties(macos.dmg-long-name PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU4106 at macos\\.dmg\\.volumeName")
  # The disk images of keys-macos (a picture in the window) and of the audio plug-in (none) built twice, with the
  # .pkg inside; read back by 7-Zip where there is one (the runners of GitHub have it).
  find_program(KOMPOU_7ZIP NAMES 7z 7zz HINTS "$ENV{ProgramFiles}/7-Zip")
  add_test(NAME macos.dmg-image
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_SOURCE_DIR}/integration/keys-macos.ts"
                   "-DNAME=Keys macOS" -DBACKGROUND=kompou-icon.png "-DWORK=${_out}/dmg-image" "-DSEVENZIP=${KOMPOU_7ZIP}"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/DmgImage.cmake")
  add_test(NAME macos.dmg-plugin
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_SOURCE_DIR}/macos/audio-plugin.ts"
                   "-DNAME=Kompou Unit Synth" "-DWORK=${_out}/dmg-plugin" "-DSEVENZIP=${KOMPOU_7ZIP}"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/DmgImage.cmake")
  # The same .pkg from two builds, read back by bsdtar (libarchive; the tar.exe of Windows) where there is one.
  find_program(KOMPOU_BSDTAR NAMES bsdtar)
  if(NOT KOMPOU_BSDTAR AND EXISTS "$ENV{SystemRoot}/System32/tar.exe")
    file(TO_CMAKE_PATH "$ENV{SystemRoot}/System32/tar.exe" KOMPOU_BSDTAR)
  endif()
  add_test(NAME macos.pkg-archive
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_SOURCE_DIR}/integration/keys-macos.ts"
                   -DCHECKS=keys "-DWORK=${_out}/pkg-archive" "-DBSDTAR=${KOMPOU_BSDTAR}"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/PkgArchive.cmake")
  # An audio plug-in in three formats (tests/macos/audio-plugin.ts): bundles, executables, a choice per format.
  add_test(NAME macos.audio-plugin
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_SOURCE_DIR}/macos/audio-plugin.ts"
                   -DCHECKS=plugin "-DWORK=${_out}/audio-plugin" "-DBSDTAR=${KOMPOU_BSDTAR}"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/PkgArchive.cmake")
  # A package for one user (tests/macos/per-user.ts): the home folder only, no root.
  add_test(NAME macos.per-user
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DENTRY=${CMAKE_CURRENT_SOURCE_DIR}/macos/per-user.ts"
                   -DCHECKS=peruser "-DWORK=${_out}/per-user" "-DBSDTAR=${KOMPOU_BSDTAR}"
                   -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/PkgArchive.cmake")
  # examples/audio-plugin for macOS: the package (a package per format) and the disk image (build.audio-plugin is the .msi).
  add_test(NAME macos.example-pkg
           COMMAND kompou build "${PROJECT_SOURCE_DIR}/examples/audio-plugin/installer.ts" --target pkg -o "${_out}/example-audio-plugin.pkg")
  set_tests_properties(macos.example-pkg PROPERTIES PASS_REGULAR_EXPRESSION "built [^\n]*example-audio-plugin\\.pkg \\(3 packages, 8 files\\)")
  add_test(NAME macos.example-dmg
           COMMAND kompou build "${PROJECT_SOURCE_DIR}/examples/audio-plugin/installer.ts" --target dmg -o "${_out}/example-audio-plugin.dmg")
  set_tests_properties(macos.example-dmg PROPERTIES PASS_REGULAR_EXPRESSION "the volume \"Example Synth\" with Example Synth\\.pkg")
  # `kompou init --practice audio-plugin-macos`: a definition for the macOS targets, built as a .pkg and read back
  # (tests/macos/PracticeMacos.cmake; the porting's tests run it too).
  add_test(NAME init.practice-macos
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPRACTICE=${PROJECT_SOURCE_DIR}/practices/audio-plugin-macos.json"
                   "-DPLUGIN=${CMAKE_CURRENT_SOURCE_DIR}/macos/plugin" "-DWORK=${_out}/init-practice-macos" ${_practice_tsc}
                   "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/PracticeMacos.cmake")
  # Symbolic links below a folder of importDirectory stop the macOS targets (KOMPOU1711), unless `exclude` leaves them out.
  add_test(NAME macos.import-symlink
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DPLUGIN=${CMAKE_CURRENT_SOURCE_DIR}/macos/plugin"
                   "-DWORK=${_out}/import-symlink" -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/ImportSymlink.cmake")
  # SOURCE_DATE_EPOCH that is not a number (KOMPOU4104).
  add_test(NAME macos.source-date-epoch
           COMMAND ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=yesterday
                   $<TARGET_FILE:kompou> build "${CMAKE_CURRENT_SOURCE_DIR}/integration/keys-macos.ts" --target pkg -o "${_out}/sde.pkg")
  set_tests_properties(macos.source-date-epoch PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU4104")
  # Definitions that the macOS targets reject, as tests/fail (`// expect: CODE ...`), built with --target pkg.
  file(GLOB _macos_failing "${CMAKE_CURRENT_SOURCE_DIR}/macos/fail/*.ts")
  foreach(_entry IN LISTS _macos_failing)
    get_filename_component(_stem "${_entry}" NAME_WE)
    file(STRINGS "${_entry}" _first LIMIT_COUNT 1)
    string(REGEX REPLACE "^// expect: *" "" _code "${_first}")
    string(REGEX REPLACE " +" ";" _codes "${_code}")
    add_test(NAME macos.fail.${_stem} COMMAND kompou build "${_entry}" --target pkg -o "${_out}/macos-fail-${_stem}.pkg")
    set_tests_properties(macos.fail.${_stem} PROPERTIES WILL_FAIL TRUE)
    foreach(_one IN LISTS _codes)
      if(_one STREQUAL "")
        continue()
      endif()
      add_test(NAME macos.fail.${_stem}.${_one} COMMAND kompou build "${_entry}" --target pkg -o "${_out}/macos-fail-${_stem}.pkg")
      set_tests_properties(macos.fail.${_stem}.${_one} PROPERTIES PASS_REGULAR_EXPRESSION "error ${_one}")
    endforeach()
  endforeach()
else()
  # Without them, kompou refuses the macOS targets (KOMPOU0005): building, staging and signing.
  set(_keys_macos "${CMAKE_CURRENT_SOURCE_DIR}/integration/keys-macos.ts")
  add_test(NAME macos.not-built-pkg COMMAND kompou build "${_keys_macos}" --target pkg -o "${_out}/keys-macos.pkg")
  add_test(NAME macos.not-built-dmg COMMAND kompou build "${_keys_macos}" --target dmg -o "${_out}/keys-macos.dmg")
  add_test(NAME macos.not-built-stage COMMAND kompou stage "${_keys_macos}" --target pkg -o "${_out}/keys-macos-staging")
  add_test(NAME macos.not-built-sign COMMAND kompou sign --stage pkg "${_out}/keys-macos.pkg" --dry-run)
  set_tests_properties(macos.not-built-pkg macos.not-built-dmg macos.not-built-stage macos.not-built-sign PROPERTIES
                       PASS_REGULAR_EXPRESSION "error KOMPOU0005")
endif()

# Definitions that build but must warn; the expected code is on the first line: `// expect: CODE`
# (or several codes, as for the failing definitions). An ICE code is checked with --validate.
# Each build writes its definition to ${_out}/ir (see definition-keys below).
file(GLOB _warning "${CMAKE_CURRENT_SOURCE_DIR}/warn/*.ts")
foreach(_entry IN LISTS _warning)
  get_filename_component(_stem "${_entry}" NAME_WE)
  file(STRINGS "${_entry}" _first LIMIT_COUNT 1)
  string(REGEX REPLACE "^// expect: *" "" _code "${_first}")
  set(_args "")
  if(_code MATCHES "^ICE")
    set(_args --validate)
  endif()
  if(_code MATCHES "^KOMPOU[0-9][0-9][0-9][0-9]( +KOMPOU[0-9][0-9][0-9][0-9])+ *$")
    string(REGEX REPLACE " +" ";" _codes "${_code}")
    foreach(_one IN LISTS _codes)
      if(_one STREQUAL "")
        continue()
      endif()
      add_test(NAME warn.${_stem}.${_one} COMMAND kompou build "${_entry}" -o "${_out}/warn-${_stem}-${_one}.msi" ${_args}
                                                --dump-ir "${_out}/ir/warn-${_stem}-${_one}.json")
      set_tests_properties(warn.${_stem}.${_one} PROPERTIES PASS_REGULAR_EXPRESSION "warning ${_one}")
      list(APPEND _key_definitions "warn.${_stem}.${_one}")
    endforeach()
  else()
    add_test(NAME warn.${_stem} COMMAND kompou build "${_entry}" -o "${_out}/warn-${_stem}.msi" ${_args}
                                   --dump-ir "${_out}/ir/warn-${_stem}.json")
    set_tests_properties(warn.${_stem} PROPERTIES PASS_REGULAR_EXPRESSION "warning ${_code}")
    list(APPEND _key_definitions "warn.${_stem}")
  endif()
endforeach()

# Every key of the definition reader is used by one of the definitions above, or has a reason in
# definition-keys-untested.txt.
add_test(NAME definition.keys
         COMMAND ${CMAKE_COMMAND} -DSOURCE=${PROJECT_SOURCE_DIR} -DIR=${_out}/ir -P "${CMAKE_CURRENT_SOURCE_DIR}/definition-keys.cmake")
set_tests_properties(definition.keys PROPERTIES DEPENDS "${_key_definitions}")

# Errors that come from the command line or from files other than a TypeScript definition (tests/cli).
set(_cli "${CMAKE_CURRENT_SOURCE_DIR}/cli")
set(_minimal "${PROJECT_SOURCE_DIR}/docs/samples/01-minimal.ts")
add_test(NAME cli.definition-missing COMMAND kompou build "${_cli}/no-such-definition.ts" -o "${_out}/cli-missing.msi")
set_tests_properties(cli.definition-missing PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0200")
add_test(NAME cli.definition-type COMMAND kompou build "${_cli}/definition.txt" -o "${_out}/cli-type.msi")
set_tests_properties(cli.definition-type PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0204")
add_test(NAME cli.json-syntax COMMAND kompou build "${_cli}/invalid.json" -o "${_out}/cli-json.msi")
set_tests_properties(cli.json-syntax PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0100")
# A .json definition can repeat a key (an id), which a TypeScript object cannot.
add_test(NAME cli.json-duplicate-key COMMAND kompou build "${_cli}/duplicate-ids.json" -o "${_out}/cli-duplicate.msi")
set_tests_properties(cli.json-duplicate-key PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0100[^\n]*already contains")
# --target: an unknown target, and an option of Windows Installer packages with a macOS target.
add_test(NAME cli.target-unknown COMMAND kompou build "${_minimal}" --target appx -o "${_out}/cli-target.appx")
set_tests_properties(cli.target-unknown PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0003")
add_test(NAME cli.target-msi-only COMMAND kompou build "${_minimal}" --target pkg --validate -o "${_out}/cli-target.pkg")
set_tests_properties(cli.target-msi-only PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0004 at --validate")
# kompou targets: every target, and whether this kompou can build it (KOMPOU_EXPERIMENTAL_MACOS).
if(KOMPOU_EXPERIMENTAL_MACOS)
  set(_macos_notes "experimental")
  set(_macos_available "true")
else()
  set(_macos_notes "experimental, not in this build")
  set(_macos_available "false")
endif()
add_test(NAME cli.targets COMMAND kompou targets)
set_tests_properties(cli.targets PROPERTIES PASS_REGULAR_EXPRESSION
  "^msi  [^\n]*[(]default[)]\r?\npkg  [^\n]*[(]${_macos_notes}[)]\r?\ndmg  [^\n]*[(]${_macos_notes}[)]\r?\n$")
add_test(NAME cli.targets-json COMMAND kompou targets --json)
set_tests_properties(cli.targets-json PROPERTIES PASS_REGULAR_EXPRESSION
  "\"name\":\"msi\"[^}]*\"default\":true,\"experimental\":false,\"available\":true}.*\"name\":\"pkg\"[^}]*\"default\":false,\"experimental\":true,\"available\":${_macos_available}}.*\"name\":\"dmg\"[^}]*\"default\":false,\"experimental\":true,\"available\":${_macos_available}}")
add_test(NAME cli.targets-unknown-argument COMMAND kompou targets --all)
set_tests_properties(cli.targets-unknown-argument PROPERTIES PASS_REGULAR_EXPRESSION "unknown argument '--all'")
add_test(NAME cli.esbuild-missing COMMAND kompou build "${_minimal}" --esbuild "${_cli}/no-such-esbuild.exe" -o "${_out}/cli-esbuild.msi")
set_tests_properties(cli.esbuild-missing PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0002")
add_test(NAME cli.cahost-missing
         COMMAND kompou build "${PROJECT_SOURCE_DIR}/docs/samples/06-custom-actions.ts" --cahost "${_cli}/no-such-cahost.dll"
                 -o "${_out}/cli-cahost.msi")
set_tests_properties(cli.cahost-missing PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU1300")
add_test(NAME cli.cub-missing COMMAND kompou validate "${_out}/01-minimal.msi" --cub "${_cli}/no-such.cub")
set_tests_properties(cli.cub-missing PROPERTIES DEPENDS build.01-minimal PASS_REGULAR_EXPRESSION "error KOMPOU5001")
add_test(NAME cli.preview-unknown-dialog COMMAND kompou preview "${_out}/ui-japanese.msi" -o "${_out}/preview-unknown" --dialog NoSuchDlg)
set_tests_properties(cli.preview-unknown-dialog PROPERTIES DEPENDS ui-showcase.japanese PASS_REGULAR_EXPRESSION "error KOMPOU7002")
# `kompou import` of a package whose external cabinets were not copied with it.
add_test(NAME import.missing-cabinets
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DMSI=${_out}/15-media.msi -DOUT=${_out}/import-missing-cabinets
                 -P "${CMAKE_CURRENT_SOURCE_DIR}/import-missing-files.cmake")
set_tests_properties(import.missing-cabinets PROPERTIES DEPENDS build.15-media)
# Output that cannot be written: a cabinet of `kompou build`, a folder of `kompou import`.
add_test(NAME cli.output-errors
         COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> -DSOURCE=${PROJECT_SOURCE_DIR} -DPACKAGE=${_out}/01-minimal.msi
                 -DOUT=${_out}/output-errors -P "${CMAKE_CURRENT_SOURCE_DIR}/output-errors.cmake")
set_tests_properties(cli.output-errors PROPERTIES DEPENDS build.01-minimal)

# `kompou diff` warnings: same-code-2 is a higher version that keeps the ProductCode of same-code-1 and
# has a file of a lower version; compared the other way round, or with itself, the version is lower
# or the same; upgrade/v1 is another product.
foreach(_n 1 2)
  add_test(NAME diff.same-code-${_n}
           COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/upgrade/same-code-${_n}.ts" -o "${_out}/diff-same-code-${_n}.msi")
endforeach()
set(_diff1 "${_out}/diff-same-code-1.msi")
set(_diff2 "${_out}/diff-same-code-2.msi")
foreach(_case "product-code|${_diff1}|${_diff2}|KOMPOU6004" "file-version|${_diff1}|${_diff2}|KOMPOU6012"
              "lower-version|${_diff2}|${_diff1}|KOMPOU6002" "same-version|${_diff1}|${_diff1}|KOMPOU6003"
              "upgrade-code|${_out}/upgrade-v1.msi|${_diff1}|KOMPOU6001")
  string(REPLACE "|" ";" _parts "${_case}")
  list(GET _parts 0 _name)
  list(GET _parts 1 _old)
  list(GET _parts 2 _new)
  list(GET _parts 3 _code)
  add_test(NAME diff.${_name} COMMAND kompou diff "${_old}" "${_new}")
  set_tests_properties(diff.${_name} PROPERTIES DEPENDS "diff.same-code-1;diff.same-code-2;upgrade.v1"
                       PASS_REGULAR_EXPRESSION "warning ${_code}")
endforeach()

# Upgrade rules: v2 is checked against v1 with --baseline and must report the component rule violations.
add_test(NAME upgrade.v1 COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/upgrade/v1.ts" -o "${_out}/upgrade-v1.msi")
add_test(NAME upgrade.v2-baseline
         COMMAND kompou build "${CMAKE_CURRENT_SOURCE_DIR}/upgrade/v2.ts" -o "${_out}/upgrade-v2.msi" --baseline "${_out}/upgrade-v1.msi")
set_tests_properties(upgrade.v2-baseline PROPERTIES DEPENDS upgrade.v1 WILL_FAIL TRUE)
foreach(_code KOMPOU6010 KOMPOU6011)
  add_test(NAME upgrade.v2-${_code} COMMAND kompou diff "${_out}/upgrade-v1.msi" "${_out}/upgrade-v2.msi")
  set_tests_properties(upgrade.v2-${_code} PROPERTIES DEPENDS upgrade.v2-baseline PASS_REGULAR_EXPRESSION "${_code}")
endforeach()

# Code signing from the command line (tests/signing/product.ts; the unit tests are sign.unit above).
# Without signing tools: the plan of a dry run, signing.json errors, the staging folder.
set(_sign_def "${CMAKE_CURRENT_SOURCE_DIR}/signing/product.ts")
set(_sign_env "KOMPOU_SIGN_TEST_BIN=$<TARGET_FILE_DIR:kompou_sample_service>")
add_test(NAME sign.dry-run COMMAND kompou build "${_sign_def}" -o "${_out}/sign-dry.msi" --dry-run)
set_tests_properties(sign.dry-run PROPERTIES ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION
  "sign  pe [^\n]*sample-app\.exe.*skip  script  payload/app\.js.*excluded by \"sample-service\.exe\".*copy  pe [^\n]*binaries\.Helper.*custom action host.*4 file\\(s\\) to sign, 2 copied from a signed file, 3 skipped")
add_test(NAME sign.no-timestamp
         COMMAND kompou build "${_sign_def}" -o "${_out}/sign-dry.msi" --dry-run --signing "${CMAKE_CURRENT_SOURCE_DIR}/signing/configs/no-timestamp.json")
set_tests_properties(sign.no-timestamp PROPERTIES ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION "warning KOMPOU0405")
add_test(NAME sign.no-config COMMAND kompou build "${_sign_def}" -o "${_out}/sign-dry.msi" --signing "${_out}/no-such-signing.json")
set_tests_properties(sign.no-config PROPERTIES ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION "error KOMPOU0400")
file(MAKE_DIRECTORY "${_out}/sign-occupied")
file(WRITE "${_out}/sign-occupied/keep.txt" "not a staging folder\n")
add_test(NAME sign.stage-occupied COMMAND kompou stage "${_sign_def}" -o "${_out}/sign-occupied")
set_tests_properties(sign.stage-occupied PROPERTIES ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION "error KOMPOU0417")
add_test(NAME sign.stage COMMAND kompou stage "${_sign_def}" -o "${_out}/sign-staging")
set_tests_properties(sign.stage PROPERTIES ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION "next: kompou sign --stage payload")
add_test(NAME sign.unsigned-payload COMMAND kompou build "${_sign_def}" -o "${_out}/sign-unsigned.msi" --payload "${_out}/sign-staging")
set_tests_properties(sign.unsigned-payload PROPERTIES DEPENDS sign.stage ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION "error KOMPOU0419")

# A signer for macOS code with an .msi (every build: signing.json reads the macOS signers either way).
add_test(NAME sign.msi-rcodesign
         COMMAND kompou build "${_sign_def}" -o "${_out}/sign-dry.msi" --dry-run
                 --signing "${CMAKE_CURRENT_SOURCE_DIR}/signing/configs/rcodesign-adhoc.json")
set_tests_properties(sign.msi-rcodesign PROPERTIES ENVIRONMENT "${_sign_env}" PASS_REGULAR_EXPRESSION "error KOMPOU0421")
if(KOMPOU_EXPERIMENTAL_MACOS)
  # macOS packages (sign/MacStage.h): the plan of the plug-in's bundles, signers that do not suit the target, the
  # staging folder of a .pkg.
  set(_plugin_def "${CMAKE_CURRENT_SOURCE_DIR}/macos/audio-plugin.ts")
  add_test(NAME sign.pkg-dry-run
           COMMAND kompou build "${_plugin_def}" --target pkg -o "${_out}/sign-plugin.pkg" --dry-run
                   --signing "${CMAKE_CURRENT_SOURCE_DIR}/signing/configs/rcodesign-adhoc.json")
  set_tests_properties(sign.pkg-dry-run PROPERTIES PASS_REGULAR_EXPRESSION
    "sign  bundle  plugin/Unit\\.clap.*sign  bundle  plugin/Unit\\.component.*sign  bundle  plugin/Unit\\.vst3.*3 file\\(s\\) to sign.*not signed \\(no developerIdInstaller\\)")
  # A .dmg: the .pkg on it, then the disk image, neither signed without certificates.
  add_test(NAME sign.dmg-dry-run
           COMMAND kompou build "${_plugin_def}" --target dmg -o "${_out}/sign-plugin.dmg" --dry-run
                   --signing "${CMAKE_CURRENT_SOURCE_DIR}/signing/configs/rcodesign-adhoc.json")
  set_tests_properties(sign.dmg-dry-run PROPERTIES PASS_REGULAR_EXPRESSION
    "3 file\\(s\\) to sign.*Kompou Unit Synth\\.pkg, not signed \\(no developerIdInstaller\\); then the disk image [^\n]*sign-plugin\\.dmg, not signed \\(no developerIdApplication\\)")
  add_test(NAME sign.pkg-jsign
           COMMAND kompou build "${_plugin_def}" --target pkg -o "${_out}/sign-plugin.pkg" --dry-run
                   --signing "${CMAKE_CURRENT_SOURCE_DIR}/signing/configs/jsign.json")
  set_tests_properties(sign.pkg-jsign PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0421")
  add_test(NAME sign.pkg-stage COMMAND kompou stage "${_plugin_def}" --target pkg -o "${_out}/sign-pkg-staging")
  set_tests_properties(sign.pkg-stage PROPERTIES PASS_REGULAR_EXPRESSION "next: kompou sign --stage payload")
  add_test(NAME sign.pkg-unsigned-payload
           COMMAND kompou build "${_plugin_def}" --target pkg -o "${_out}/sign-plugin.pkg" --payload "${_out}/sign-pkg-staging")
  set_tests_properties(sign.pkg-unsigned-payload PROPERTIES DEPENDS sign.pkg-stage PASS_REGULAR_EXPRESSION "error KOMPOU0419")
  add_test(NAME sign.pkg-msi-staging
           COMMAND kompou build "${_sign_def}" -o "${_out}/sign-unsigned.msi" --payload "${_out}/sign-pkg-staging")
  set_tests_properties(sign.pkg-msi-staging PROPERTIES DEPENDS sign.pkg-stage ENVIRONMENT "${_sign_env}"
                       PASS_REGULAR_EXPRESSION "error KOMPOU0418[^\n]*made for a \\.pkg")
  # With rcodesign (apple-codesign 0.29.0; CI downloads it into %LOCALAPPDATA%\kompou-test-tools\rcodesign, or give
  # -DKOMPOU_RCODESIGN=<path>) and throwaway certificates: the plug-in package signed, read back by rcodesign.
  find_program(KOMPOU_RCODESIGN rcodesign HINTS "$ENV{LOCALAPPDATA}/kompou-test-tools/rcodesign")
  if(KOMPOU_RCODESIGN)
    add_test(NAME sign.pkg-e2e
             COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DRCODESIGN=${KOMPOU_RCODESIGN}" "-DENTRY=${_plugin_def}"
                     "-DWORK=${_out}/sign-pkg-e2e" "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/SignPkg.cmake")
    set_tests_properties(sign.pkg-e2e PROPERTIES TIMEOUT 300)
  endif()
endif()

# With real tools and a throwaway certificate (tests/signing/sign-e2e.mjs): jsign, osslsigncode and
# openssl, from PATH or %LOCALAPPDATA%\kompou-test-tools (CI downloads them there); signtool when the
# Windows SDK has it. Skipped when a tool is missing.
file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/kompou-test-tools" _sign_tools)
set(_jsign_jar "$ENV{KOMPOU_JSIGN_JAR}")
if(NOT _jsign_jar)
  file(GLOB _jars "${_sign_tools}/jsign/jsign-*.jar")
  list(SORT _jars)
  list(POP_BACK _jars _jsign_jar)
endif()
file(GLOB _ossl_dirs LIST_DIRECTORIES true "${_sign_tools}/osslsigncode/*")
find_program(KOMPOU_OSSLSIGNCODE osslsigncode HINTS ${_ossl_dirs} "${_sign_tools}/osslsigncode")
find_program(KOMPOU_OPENSSL openssl HINTS "C:/Program Files/Git/mingw64/bin" "C:/Program Files/Git/usr/bin")
find_program(KOMPOU_JAVA java HINTS "$ENV{JAVA_HOME}/bin")
file(TO_CMAKE_PATH "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin" _kits)
file(GLOB _signtools "${_kits}/10.*/x64/signtool.exe")
set(_signtool "")
list(SORT _signtools)
list(POP_BACK _signtools _signtool)
if(KOMPOU_NODE)
  add_test(NAME sign.e2e
           COMMAND "${KOMPOU_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/signing/sign-e2e.mjs"
                   --kompou "$<TARGET_FILE:kompou>" --bin "$<TARGET_FILE_DIR:kompou_sample_service>" --out "${_out}/sign-e2e"
                   --jsign-jar "${_jsign_jar}" --osslsigncode "${KOMPOU_OSSLSIGNCODE}" --openssl "${KOMPOU_OPENSSL}"
                   --java "${KOMPOU_JAVA}" --signtool "${_signtool}")
  set_tests_properties(sign.e2e PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)
endif()

# The automatic expectation of the sandbox E2E test (a .msi without a scenario) covers what the round
# trips of CI expect (tests/extras/ci-parity.ps1 reads them from .github/workflows/ci.yml). Last, so
# that the packages are built when ctest runs serially; packages that are not built are skipped.
add_test(NAME extras.ci-parity
         COMMAND powershell.exe -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/extras/ci-parity.ps1"
                 -Kompou $<TARGET_FILE:kompou> -Out "${_out}")
set_tests_properties(extras.ci-parity PROPERTIES PASS_REGULAR_EXPRESSION "all round trips covered")
