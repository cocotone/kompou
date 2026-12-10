# Output that cannot be written must be reported, not lost:
#   - `kompou build` with external cabinets, where a folder stands in the place of a cabinet (KOMPOU4007);
#   - `kompou import`, where a file stands in the place of the folder the payload goes to (KOMPOU8004).
#   cmake -DKOMPOU=<kompou.exe> -DSOURCE=<repository> -DPACKAGE=<a package with files> -DOUT=<folder> -P output-errors.cmake
file(REMOVE_RECURSE "${OUT}")

file(MAKE_DIRECTORY "${OUT}/build/media1.cab")
execute_process(COMMAND "${KOMPOU}" build "${SOURCE}/docs/samples/15-media.ts" -o "${OUT}/build/media.msi"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(rc EQUAL 0 OR NOT "${out}${err}" MATCHES "error KOMPOU4007")
  message(FATAL_ERROR "kompou build did not report the cabinet it could not write (KOMPOU4007, exit code ${rc}):\n${out}${err}")
endif()

file(MAKE_DIRECTORY "${OUT}/import")
file(WRITE "${OUT}/import/files" "not a folder")
execute_process(COMMAND "${KOMPOU}" import "${PACKAGE}" -o "${OUT}/import/installer.ts"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(rc EQUAL 0 OR NOT "${out}${err}" MATCHES "error KOMPOU8004")
  message(FATAL_ERROR "kompou import did not report the folder it could not create (KOMPOU8004, exit code ${rc}):\n${out}${err}")
endif()
