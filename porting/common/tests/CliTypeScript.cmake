# The CLI on a TypeScript definition: the replacements of core/Process.cpp and frontend/Frontend.cpp.
# findEsbuild finds esbuild in the node_modules of the definition's folder, kompou starts it (runProcess), and
# importRegFile reads .reg files in UTF-16LE and UTF-8; a file in an ANSI code page is an error (porting/README.md,
# the differences of the CLI from Windows). The definition sets product.codepage and product.language: the cultures from
# Windows' locale data (LCIDToLocaleName) come with the LCID table.
#
#   cmake -DKOMPOU=<kompou> -DESBUILD=<node_modules/@esbuild/<os>-<arch>/bin/esbuild> -DREG=<dir of the .reg files>
#         -DWORK=<dir> -P CliTypeScript.cmake
cmake_minimum_required(VERSION 3.25)

get_filename_component(KOMPOU "${KOMPOU}" ABSOLUTE)
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
foreach(reg utf16le.reg utf8.reg shift-jis.reg)
    file(COPY "${REG}/${reg}" DESTINATION "${WORK}")
endforeach()

# The project's own esbuild, where npm puts it: node_modules/@esbuild/<os>-<arch>/bin/esbuild.
# The .git makes WORK the project's folder, where the search ends (projectFolders in core/Paths.h): init writes a
# package.json into the folder below it.
file(MAKE_DIRECTORY "${WORK}/.git")
string(REGEX MATCH "node_modules/@esbuild/[^/]+/bin/esbuild$" esbuild_rel "${ESBUILD}")
if(NOT esbuild_rel)
    message(FATAL_ERROR "ESBUILD is not under node_modules/@esbuild/<os>-<arch>/bin: ${ESBUILD}")
endif()
get_filename_component(esbuild_dir "${WORK}/${esbuild_rel}" DIRECTORY)
file(MAKE_DIRECTORY "${esbuild_dir}")
file(CREATE_LINK "${ESBUILD}" "${WORK}/${esbuild_rel}" SYMBOLIC)

function(definition name reg)
    file(WRITE "${WORK}/${name}.ts" "import { defineProduct, importRegFile } from \"kompou\";
const settings: string = \"${reg}\";
export default defineProduct({
  product: { name: \"CLI TypeScript\", manufacturer: \"Kompou tests\", version: \"1.0.0\",
             codepage: 932, language: 1041, upgradeCode: \"{2FA96AF0-60F3-47A9-9B86-62996CE2215B}\" },
  directories: { INSTALLFOLDER: { parent: \"ProgramFiles64Folder\", name: \"CLI TypeScript\" } },
  features: { Main: { title: \"Main\" } },
  components: {
    Settings: { directory: \"INSTALLFOLDER\", feature: \"Main\", ...importRegFile(settings, { keyPath: true }) },
  },
});
")
endfunction()

# kompou <rc var> <out var> <args>: the exit code and stdout + stderr.
function(kompou rc_var out_var)
    execute_process(COMMAND ${CMAKE_COMMAND} -E env --unset=KOMPOU_ESBUILD "${KOMPOU}" ${ARGN} WORKING_DIRECTORY "${WORK}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    set(${rc_var} "${rc}" PARENT_SCOPE)
    set(${out_var} "${stdout}${stderr}" PARENT_SCOPE)
endfunction()

# init finds the project's esbuild (findEsbuild from the folder of the definition).
kompou(rc out init "${WORK}/init")
if(NOT rc EQUAL 0 OR NOT out MATCHES "esbuild: ${WORK}/node_modules/@esbuild/[^/]+/bin/esbuild\n")
    message(FATAL_ERROR "kompou init did not find the project's esbuild (exit ${rc}):\n${out}")
endif()

# UTF-16LE with a BOM (regedit's export) and UTF-8: the values are read as the text they hold.
foreach(case "utf16le;UTF-16;日本語のテキスト" "utf8;UTF-8;漢字とかな")
    list(GET case 0 name)
    list(GET case 1 key)
    list(GET case 2 text)
    definition(${name} ${name}.reg)
    kompou(rc out build ${name}.ts -o ${name}.msi)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "kompou build ${name}.ts failed (exit ${rc}):\n${out}")
    endif()
    kompou(rc out dump ${name}.msi -o ${name}.json)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "kompou dump ${name}.msi failed (exit ${rc}):\n${out}")
    endif()
    file(READ "${WORK}/${name}.json" json)
    string(JSON rows LENGTH "${json}" tables Registry rows)
    set(found "")
    math(EXPR last "${rows} - 1")
    foreach(i RANGE ${last})
        string(JSON k GET "${json}" tables Registry rows ${i} Key)
        string(JSON n GET "${json}" tables Registry rows ${i} Name)
        string(JSON v GET "${json}" tables Registry rows ${i} Value)
        if(k STREQUAL "Software\\Kompou tests\\${key}" AND n STREQUAL "Name")
            set(found "${v}")
        endif()
    endforeach()
    if(NOT found STREQUAL text)
        message(FATAL_ERROR "${name}.reg: the Registry value is '${found}', expected '${text}':\n${json}")
    endif()
endforeach()

# A REGEDIT4 file in Shift_JIS: Windows reads it in the ANSI code page; macOS and Linux have none.
definition(ansi shift-jis.reg)
kompou(rc out build ansi.ts -o ansi.msi)
if(rc EQUAL 0 OR NOT out MATCHES "error KOMPOU0202" OR NOT out MATCHES "is neither UTF-16 \\(with a BOM\\) nor UTF-8")
    message(FATAL_ERROR "kompou build ansi.ts: expected KOMPOU0202 for the Shift_JIS .reg file (exit ${rc}):\n${out}")
endif()

# A TypeScript error: esbuild's message comes back through the pipe (KOMPOU0201).
file(WRITE "${WORK}/broken.ts" "export default {\n")
kompou(rc out build broken.ts -o broken.msi)
if(rc EQUAL 0 OR NOT out MATCHES "error KOMPOU0201" OR NOT out MATCHES "broken\\.ts:[0-9]+:[0-9]+")
    message(FATAL_ERROR "kompou build broken.ts: expected esbuild's error as KOMPOU0201 (exit ${rc}):\n${out}")
endif()
