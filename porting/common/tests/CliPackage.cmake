# The CLI on a package: kompou build of a .json definition (no esbuild needed), then dump, diff, import and
# inspect (with the target environment profiles) of the result. The definition sets product.codepage and
# product.language: the cultures from Windows' locale data (LCIDToLocaleName) need common/data/lcid.tsv.
#
#   cmake -DKOMPOU=<kompou> -DFIXTURES=<tests/fixtures> -DWORK=<dir> -P CliPackage.cmake
cmake_minimum_required(VERSION 3.25)

get_filename_component(KOMPOU "${KOMPOU}" ABSOLUTE)
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(COPY "${FIXTURES}/hello.txt" DESTINATION "${WORK}")

function(definition version)
    file(WRITE "${WORK}/installer.json" "{
  \"product\": { \"name\": \"CLI package\", \"manufacturer\": \"Kompou tests\", \"version\": \"${version}\",
               \"codepage\": 1252, \"language\": 1033,
               \"upgradeCode\": \"{2FA96AF0-60F3-47A9-9B86-62996CE2215B}\" },
  \"directories\": { \"INSTALLFOLDER\": { \"parent\": \"ProgramFiles64Folder\", \"name\": \"CLI package\" } },
  \"features\": { \"Main\": { \"title\": \"Main\" } },
  \"components\": {
    \"App\": { \"directory\": \"INSTALLFOLDER\", \"feature\": \"Main\", \"file\": \"hello.txt\" }
  }
}
")
endfunction()

# kompou <args>: fails the test on a non-zero exit; the output goes to `out`.
function(kompou out)
    execute_process(COMMAND "${KOMPOU}" ${ARGN} WORKING_DIRECTORY "${WORK}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "kompou ${ARGN} failed (exit ${rc}):\n${stdout}${stderr}")
    endif()
    set(${out} "${stdout}" PARENT_SCOPE)
endfunction()

definition(1.0.0)
kompou(out build installer.json -o v1.msi --dump-tables v1.tables.json)
definition(1.1.0)
kompou(out build installer.json -o v2.msi)

# dump: the tables and the file row.
kompou(out dump v1.msi -o v1.json)
file(READ "${WORK}/v1.json" json)
string(JSON files LENGTH "${json}" tables File rows)
string(JSON cabinet GET "${json}" tables Media rows 0 Cabinet)
if(NOT files EQUAL 1 OR NOT cabinet MATCHES "^#")
    message(FATAL_ERROR "kompou dump: unexpected tables (File rows ${files}, Media.Cabinet '${cabinet}'):\n${json}")
endif()
# --dump-tables writes the same document.
file(READ "${WORK}/v1.tables.json" dumped)
if(NOT dumped STREQUAL json)
    message(FATAL_ERROR "build --dump-tables and dump differ")
endif()

# diff: the version change.
kompou(out diff v1.msi v2.msi)
if(NOT out MATCHES "ProductVersion  Value: \"1.0.0\" -> \"1.1.0\"")
    message(FATAL_ERROR "kompou diff: no ProductVersion change in:\n${out}")
endif()

# import: the definition and the file, extracted from the embedded cabinet.
kompou(out import v1.msi -o imported/installer.ts)
file(SHA256 "${WORK}/hello.txt" a)
file(SHA256 "${WORK}/imported/files/INSTALLFOLDER/hello.txt" b)
if(NOT a STREQUAL b)
    message(FATAL_ERROR "kompou import: the extracted file differs from the original")
endif()
file(READ "${WORK}/imported/installer.ts" ts)
if(NOT ts MATCHES "CLI package")
    message(FATAL_ERROR "kompou import: the definition does not name the product:\n${ts}")
endif()

# validate and build --validate: ICE validation needs Windows Installer; both stop with KOMPOU5003 (not skipped).
foreach(args "validate;v1.msi" "build;installer.json;-o;v3.msi;--validate" "validate;v1.msi;--cub;darice.cub")
    execute_process(COMMAND "${KOMPOU}" ${args} WORKING_DIRECTORY "${WORK}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(rc EQUAL 0 OR NOT "${stdout}${stderr}" MATCHES "error KOMPOU5003")
        string(REPLACE ";" " " shown "${args}")
        message(FATAL_ERROR "kompou ${shown}: expected KOMPOU5003 (exit ${rc}):\n${stdout}${stderr}")
    endif()
endforeach()

# LZX: the cab crate cannot write it. The build stops (KOMPOU4004 from the root's Cabinet.cpp) and the backend
# says once what to use instead; no .msi is left half-written as a success.
file(READ "${WORK}/installer.json" base)
string(REPLACE "\"features\":" "\"media\": { \"compression\": \"lzx\" },\n  \"features\":" lzx "${base}")
file(WRITE "${WORK}/lzx.json" "${lzx}")
execute_process(COMMAND "${KOMPOU}" build lzx.json -o lzx.msi WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(rc EQUAL 0 OR NOT "${stdout}${stderr}" MATCHES "error KOMPOU4004"
   OR NOT "${stderr}" MATCHES "LZX compression cannot be written on [a-z]+ \\([a-z]+ backend")
    message(FATAL_ERROR "kompou build with LZX: expected KOMPOU4004 and the note of the backend (exit ${rc}):\n${stdout}${stderr}")
endif()

# The code page corrections: U+01F9 (ǹ) is in encoding_rs's GBK and not in Windows' 936. Windows stops with
# KOMPOU3001; so must kompou here. U+4E2D (中) is in both.
foreach(case "ǹ;KOMPOU3001" "中;")
    list(GET case 0 text)
    list(GET case 1 code)
    string(REPLACE "\"codepage\": 1252, \"language\": 1033" "\"codepage\": 936, \"language\": 2052" cp936 "${base}")
    string(REPLACE "\"title\": \"Main\"" "\"title\": \"Main ${text}\"" cp936 "${cp936}")
    file(WRITE "${WORK}/cp936.json" "${cp936}")
    execute_process(COMMAND "${KOMPOU}" build cp936.json -o cp936.msi WORKING_DIRECTORY "${WORK}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(code AND (rc EQUAL 0 OR NOT "${stdout}${stderr}" MATCHES "error ${code}"))
        message(FATAL_ERROR "kompou build with '${text}' in code page 936: expected ${code} (exit ${rc}):\n${stdout}${stderr}")
    elseif(NOT code AND NOT rc EQUAL 0)
        message(FATAL_ERROR "kompou build with '${text}' in code page 936 failed (exit ${rc}):\n${stdout}${stderr}")
    endif()
endforeach()

# inspect resolves for the target environment profile: win11-x64 by default, win11-arm64 with --target (taken
# out of the arguments by the porting's main); the computer name names the profile.
foreach(case "win11-x64;;WIN11-X64" "win11-arm64;--target;WIN11-ARM64")
    list(GET case 1 flag)
    list(GET case 2 computer)
    set(target "")
    if(flag)
        list(GET case 0 profile)
        set(target --target ${profile})
    endif()
    kompou(out inspect v1.msi -o inspect.json ${target})
    file(READ "${WORK}/inspect.json" report)
    string(JSON computerName GET "${report}" properties ComputerName)
    string(JSON folder GET "${report}" properties INSTALLFOLDER)
    string(JSON windows64 GET "${report}" scope windows64)
    if(NOT computerName STREQUAL computer OR NOT folder STREQUAL "C:\\Program Files\\CLI package\\" OR NOT windows64)
        message(FATAL_ERROR "kompou inspect ${target}: ComputerName '${computerName}', INSTALLFOLDER '${folder}', windows64 ${windows64}")
    endif()
endforeach()
string(JSON arm64 ERROR_VARIABLE none GET "${report}" properties MsiArm64)
if(NOT arm64 STREQUAL "1")
    message(FATAL_ERROR "kompou inspect --target win11-arm64: MsiArm64 is '${arm64}'")
endif()
execute_process(COMMAND "${KOMPOU}" inspect v1.msi --target win10 WORKING_DIRECTORY "${WORK}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT rc EQUAL 2 OR NOT stderr MATCHES "unknown profile 'win10' \\(the profiles: win11-x64, win11-arm64\\)")
    message(FATAL_ERROR "kompou inspect --target win10: expected exit 2 and the profiles (exit ${rc}):\n${stdout}${stderr}")
endif()
