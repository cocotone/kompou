# The option KOMPOU_MACOS_IMPORT (docs/macos.md, "Enabling the import"), for tests/CMakeLists.txt and
# porting/common/tests/CMakeLists.txt (include()), in every build. The tests of the import itself are in PkgTests.cmake.
#   _import_out    the folder for what they write
get_filename_component(_import_root "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_test(NAME macos.import-separation
         COMMAND ${CMAKE_COMMAND} "-DROOT=${_import_root}" "-DKOMPOU=$<TARGET_FILE:kompou>" "-DMACOS_IMPORT=${KOMPOU_MACOS_IMPORT}"
                 -P "${CMAKE_CURRENT_LIST_DIR}/ImportSeparation.cmake")
# Without the option, `kompou import` and `kompou diff` refuse these files (KOMPOU0005): one that starts as a .pkg does, and one with
# the last 512 bytes of a .dmg.
if(NOT KOMPOU_MACOS_IMPORT)
  set(_not_built "${CMAKE_CURRENT_BINARY_DIR}/not-built")
  string(REPEAT " " 508 _rest)
  file(WRITE "${_not_built}/x.pkg" "xar!")
  file(WRITE "${_not_built}/x.dmg" "koly${_rest}")
  add_test(NAME macos.not-built-import COMMAND kompou import "${_not_built}/x.pkg" -o "${_import_out}/not-built-import/installer.ts")
  add_test(NAME macos.not-built-import-dmg COMMAND kompou import "${_not_built}/x.dmg" -o "${_import_out}/not-built-import/installer.ts")
  add_test(NAME macos.not-built-diff COMMAND kompou diff "${_not_built}/x.pkg" "${_not_built}/x.pkg")
  set_tests_properties(macos.not-built-import macos.not-built-import-dmg macos.not-built-diff
                       PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0005.*KOMPOU_MACOS_IMPORT=ON")
endif()
