# `kompou strings de-DE -o <file>` on a translation with one text missing: the missing text is
# added (in English), the translated ones are kept.
#   cmake -DKOMPOU=<kompou.exe> -DSRC=<de-DE.json> -DOUT=<copy> -P strings-merge.cmake
file(READ "${SRC}" text)
string(REGEX REPLACE "\"Next\": \"&Weiter\",[\r\n]+ *" "" text "${text}")
file(WRITE "${OUT}" "${text}")
execute_process(COMMAND "${KOMPOU}" strings de-DE -o "${OUT}" RESULT_VARIABLE rc ERROR_VARIABLE err)
file(READ "${OUT}" merged)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "kompou strings failed (${rc}): ${err}")
endif()
if(NOT err MATCHES "1 text\\(s\\) added")
  message(FATAL_ERROR "expected one added text: ${err}")
endif()
if(NOT merged MATCHES "\"Next\": \"&Next\"" OR NOT merged MATCHES "\"Back\": \"&Zur" OR NOT merged MATCHES "\"ProductName\": \"Kompou Lokalisierungsbeispiel\"")
  message(FATAL_ERROR "the merged file lost translations or did not add the missing text:\n${merged}")
endif()
