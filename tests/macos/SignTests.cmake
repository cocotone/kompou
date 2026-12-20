# The tests of signing macOS packages from the command line, for tests/CMakeLists.txt and porting/common/tests/CMakeLists.txt
# (include()): the plan of the plug-in's bundles, signers that do not suit the target, the staging folder of a .pkg.
#   _mac_out         the folder for what they write
#   _mac_env         optional: environment variables of kompou (KOMPOU_ESBUILD, where it does not find esbuild itself)
#   KOMPOU_BSDTAR    optional
set(_plugin_def "${CMAKE_CURRENT_LIST_DIR}/audio-plugin.ts")
set(_sign_configs "${CMAKE_CURRENT_LIST_DIR}/../signing/configs")
add_test(NAME sign.pkg-dry-run
         COMMAND kompou build "${_plugin_def}" --target pkg -o "${_mac_out}/sign-plugin.pkg" --dry-run
                 --signing "${_sign_configs}/rcodesign-adhoc.json")
set_tests_properties(sign.pkg-dry-run PROPERTIES PASS_REGULAR_EXPRESSION
  "sign  bundle  plugin/Unit\\.clap.*sign  bundle  plugin/Unit\\.component.*sign  bundle  plugin/Unit\\.vst3.*3 file\\(s\\) to sign.*not signed \\(no developerIdInstaller\\)")
# A .dmg: the .pkg and the uninstaller on it, then the disk image, neither signed without certificates.
add_test(NAME sign.dmg-dry-run
         COMMAND kompou build "${_plugin_def}" --target dmg -o "${_mac_out}/sign-plugin.dmg" --dry-run
                 --signing "${_sign_configs}/rcodesign-adhoc.json")
set_tests_properties(sign.dmg-dry-run PROPERTIES PASS_REGULAR_EXPRESSION
  "3 file\\(s\\) to sign.*the packages Kompou Unit Synth\\.pkg and Uninstall Kompou Unit Synth\\.pkg, not signed \\(no developerIdInstaller\\); then the disk image [^\n]*sign-plugin\\.dmg, not signed \\(no developerIdApplication\\)")
add_test(NAME sign.pkg-jsign
         COMMAND kompou build "${_plugin_def}" --target pkg -o "${_mac_out}/sign-plugin.pkg" --dry-run
                 --signing "${_sign_configs}/jsign.json")
set_tests_properties(sign.pkg-jsign PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0421")
add_test(NAME sign.pkg-stage COMMAND kompou stage "${_plugin_def}" --target pkg -o "${_mac_out}/sign-pkg-staging")
set_tests_properties(sign.pkg-stage PROPERTIES PASS_REGULAR_EXPRESSION "next: kompou sign --stage payload")
add_test(NAME sign.pkg-unsigned-payload
         COMMAND kompou build "${_plugin_def}" --target pkg -o "${_mac_out}/sign-plugin.pkg" --payload "${_mac_out}/sign-pkg-staging")
set_tests_properties(sign.pkg-unsigned-payload PROPERTIES DEPENDS sign.pkg-stage PASS_REGULAR_EXPRESSION "error KOMPOU0419")
set(_sign_mac_tests sign.pkg-dry-run sign.dmg-dry-run sign.pkg-jsign sign.pkg-stage sign.pkg-unsigned-payload)
# With rcodesign (apple-codesign 0.29.0; CI downloads it into %LOCALAPPDATA%\\kompou-test-tools\\rcodesign, or give
# -DKOMPOU_RCODESIGN=<path>) and throwaway certificates: the plug-in package signed, read back by rcodesign.
find_program(KOMPOU_RCODESIGN rcodesign HINTS "$ENV{LOCALAPPDATA}/kompou-test-tools/rcodesign")
if(KOMPOU_RCODESIGN)
  add_test(NAME sign.pkg-e2e
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DRCODESIGN=${KOMPOU_RCODESIGN}" "-DENTRY=${_plugin_def}"
                   "-DWORK=${_mac_out}/sign-pkg-e2e" "-DBSDTAR=${KOMPOU_BSDTAR}" -P "${CMAKE_CURRENT_LIST_DIR}/SignPkg.cmake")
  add_test(NAME sign.pkg-nested
           COMMAND ${CMAKE_COMMAND} -DKOMPOU=$<TARGET_FILE:kompou> "-DRCODESIGN=${KOMPOU_RCODESIGN}" "-DWORK=${_mac_out}/sign-pkg-nested"
                   -P "${CMAKE_CURRENT_LIST_DIR}/SignNested.cmake")
  set_tests_properties(sign.pkg-e2e sign.pkg-nested PROPERTIES TIMEOUT 300)
  list(APPEND _sign_mac_tests sign.pkg-e2e sign.pkg-nested)
endif()
if(_mac_env)
  set_tests_properties(${_sign_mac_tests} PROPERTIES ENVIRONMENT "${_mac_env}")
endif()
