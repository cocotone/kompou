# `kompou import` of a .pkg in several languages (examples/localized-pkg), for PkgTests.cmake: the definition has the texts in
# the first culture, and the import lists what it leaves out, on the console and at the top of the definition. The same
# product in one language has only its .rtfd page left out.
#   cmake -DKOMPOU=<kompou> -DENTRY=<installer.ts> -DWORK=<folder> -P ImportLanguages.cmake
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

# import(<name> <build option>...): sets `out` to what the import prints and `definition` to what it writes; the definition
# must build.
function(import name)
  execute_process(COMMAND "${KOMPOU}" build "${ENTRY}" --target pkg ${ARGN} -o "${WORK}/${name}.pkg"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the definition does not build (${rc}):\n${out}${err}")
  endif()
  execute_process(COMMAND "${KOMPOU}" import "${WORK}/${name}.pkg" -o "${WORK}/${name}/installer.ts"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE printed ERROR_VARIABLE err)
  message("${printed}${err}")
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "kompou import failed (${rc})")
  endif()
  execute_process(COMMAND "${KOMPOU}" build "${WORK}/${name}/installer.ts" --target pkg -o "${WORK}/${name}/rebuilt.pkg"
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the imported definition does not build (${rc}):\n${out}${err}")
  endif()
  file(READ "${WORK}/${name}/installer.ts" text)
  set(out "${printed}" PARENT_SCOPE)
  set(definition "${text}" PARENT_SCOPE)
endfunction()

# has(<text>...): the import prints the text, and the definition has it.
function(has)
  foreach(text IN LISTS ARGN)
    foreach(where out definition)
      string(FIND "${${where}}" "${text}" at)
      if(at EQUAL -1)
        message(FATAL_ERROR "no \"${text}\" in the ${where}:\n${${where}}")
      endif()
    endforeach()
  endforeach()
endfunction()

import(all)
has("the package has several languages (en, ja, de): the definition has the texts in en only, and no macos.pkg.cultures"
    "left out: the texts in ja (6), de (6), from Resources/<language>.lproj/Localizable.strings")
foreach(page "welcome|welcome.rtfd" "readme|readme.html" "license|license.txt" "conclusion|conclusion.html")
  string(REPLACE "|" ";" page "${page}")
  list(GET page 0 key)
  list(GET page 1 file)
  has("left out: macos.pkg.${key}, which differs between the languages: Resources/<language>.lproj/${file}")
endforeach()
# The pictures are the same in every language: they come back.
if(out MATCHES "left out: macos\\.pkg\\.background" OR NOT definition MATCHES "dark: \"macos/background-dark\\.png\"")
  message(FATAL_ERROR "the pictures do not come back:\n${definition}")
endif()
# So does the check for a newer release, whose message is a key of Localizable.strings.
if(definition MATCHES "allowDowngrades")
  message(FATAL_ERROR "the check for a newer release does not come back:\n${definition}")
endif()

import(one --culture ja-JP)
has("left out: macos.pkg.welcome, a folder, which the import does not read yet: Resources/welcome.rtfd")
if(out MATCHES "several languages|left out: (the texts|macos\\.pkg\\.[^w])")
  message(FATAL_ERROR "the import lists more than the .rtfd as left out")
endif()
if(NOT definition MATCHES "readme: \"macos/readme\\.html\"")
  message(FATAL_ERROR "the pages do not come back:\n${definition}")
endif()
