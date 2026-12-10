# `kompou import` of a package whose external cabinets are not next to it: the definition is still
# written, with a warning (KOMPOU8003) that the files could not be extracted.
#   cmake -DKOMPOU=<kompou.exe> -DMSI=<package.msi with external cabinets> -DOUT=<folder> -P import-missing-files.cmake
file(REMOVE_RECURSE "${OUT}")
get_filename_component(name "${MSI}" NAME)
file(COPY "${MSI}" DESTINATION "${OUT}/package")
execute_process(COMMAND "${KOMPOU}" import "${OUT}/package/${name}" -o "${OUT}/installer.ts"
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kompou import failed (${rc}):\n${out}${err}")
endif()
if(NOT "${out}${err}" MATCHES "warning KOMPOU8003")
  message(FATAL_ERROR "kompou import did not report the missing cabinets (KOMPOU8003):\n${out}${err}")
endif()
if(NOT EXISTS "${OUT}/installer.ts")
  message(FATAL_ERROR "kompou import wrote no definition")
endif()
