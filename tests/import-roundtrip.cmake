# `kompou import` round trip: import a package, build the definition again and compare the two
# packages with `kompou diff`. Every table row and the summary information must be the same.
#   cmake -DKOMPOU=<kompou.exe> -DMSI=<package.msi> -DOUT=<folder> -P import-roundtrip.cmake
file(REMOVE_RECURSE "${OUT}")
execute_process(COMMAND "${KOMPOU}" import "${MSI}" -o "${OUT}/installer.ts"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kompou import failed (${rc}):\n${out}${err}")
endif()
message("${out}")
execute_process(COMMAND "${KOMPOU}" build "${OUT}/installer.ts" -o "${OUT}/rebuilt.msi"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "the imported definition does not build (${rc}):\n${out}${err}")
endif()
execute_process(COMMAND "${KOMPOU}" diff "${MSI}" "${OUT}/rebuilt.msi" --no-upgrade-check
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT out MATCHES "^no differences")
  message(FATAL_ERROR "the rebuilt package differs from ${MSI}:\n${out}${err}")
endif()
