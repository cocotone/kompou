# `kompou import` and `kompou diff` of .deb and .rpm files in a kompou without the experimental Linux targets, for tests/CMakeLists.txt
# and porting/common/tests/CMakeLists.txt (include()): files that start as these packages do are refused (KOMPOU0005). The tests of the
# import and the comparison themselves are in LinuxTests.cmake.
#   _linux_out    the folder for what they write
if(NOT KOMPOU_LINUX_TARGETS)
  string(ASCII 237 171 238 219 _rpm_magic)
  file(WRITE "${_linux_out}/not-built/x.rpm" "${_rpm_magic}")
  file(CONFIGURE OUTPUT "${_linux_out}/not-built/x.deb" CONTENT "!<arch>\ndebian-binary   " @ONLY NEWLINE_STYLE LF)  # WRITE makes CR LF on Windows
  foreach(_format deb rpm)
    add_test(NAME linux.not-built-import-${_format}
             COMMAND kompou import "${_linux_out}/not-built/x.${_format}" -o "${_linux_out}/not-built-import/installer.ts")
    add_test(NAME linux.not-built-diff-${_format} COMMAND kompou diff "${_linux_out}/not-built/x.${_format}" "${_linux_out}/not-built/x.${_format}")
    set_tests_properties(linux.not-built-import-${_format} linux.not-built-diff-${_format} PROPERTIES PASS_REGULAR_EXPRESSION "error KOMPOU0005.*KOMPOU_LINUX_TARGETS=ON")
  endforeach()
endif()
