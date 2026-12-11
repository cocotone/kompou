# `kompou init --practice`: a definition from practices/audio-plugin.json, per machine and per user, type-checked
# (when NODE and TSC are given) and built with the files a plug-in's build makes. Then the package has each format in
# the folder the practice gives, desktop.ini with its attributes, and per user a HKCU value as the key path of each
# component (ICE38). Missing answers stop init with exit code 2 and the questions. The root's tests (Windows) and the
# porting's (macOS, Linux) run it.
#
#   cmake -DKOMPOU=<kompou> -DPRACTICE=<practices/audio-plugin.json> -DWORK=<dir> [-DNODE=<node> -DTSC=<tsc.js>]
#         -P CliPractice.cmake
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")

function(run)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        string(REPLACE ";" " " command "${ARGN}")
        message(FATAL_ERROR "${command}: exit code ${rc}\n${out}${err}")
    endif()
endfunction()

function(expect text regex what)
    if(NOT text MATCHES "${regex}")
        message(FATAL_ERROR "${what}: no match for ${regex}")
    endif()
endfunction()

foreach(scope perMachine perUser)
    set(dir "${WORK}/${scope}")
    run("${KOMPOU}" init "${dir}" --practice "${PRACTICE}" --set "vendor=Kompou tests" --set "plugin=Test Plug-in"
        --set formats=vst3,clap,lv2 --set scope=${scope})
    set(vst3 "${dir}/build/Test Plug-in.vst3")
    file(WRITE "${vst3}/Contents/x86_64-win/Test Plug-in.vst3" "dll")
    file(WRITE "${vst3}/Contents/Resources/moduleinfo.json" "{}")
    file(WRITE "${vst3}/desktop.ini" "[.ShellClassInfo]")
    file(WRITE "${dir}/build/Test Plug-in.clap" "clap")
    file(WRITE "${dir}/build/Test Plug-in.lv2/manifest.ttl" "ttl")
    if(NODE AND TSC)
        run("${NODE}" "${TSC}" -p "${dir}")
    endif()
    run("${KOMPOU}" build "${dir}/installer.ts" -o "${dir}/out.msi" --dump-tables "${dir}/out.tables.json")
    file(READ "${dir}/out.tables.json" tables)
    expect("${tables}" "\"FileName\": \"desktop\\.ini\"[^}]*\"Attributes\": 519" "${scope}: desktop.ini (system, read-only, hidden)")
    expect("${tables}" "\"Directory\": \"Vst3Bundle\", \"Directory_Parent\": \"Vst3Folder\", \"DefaultDir\": \"[^\"|]*\\|Test Plug-in\\.vst3\""
           "${scope}: the VST3 bundle")
    expect("${tables}" "\"FileName\": \"[^\"|]*\\|Test Plug-in\\.clap\"" "${scope}: the CLAP file")
    expect("${tables}" "\"Value\": \"Test Plug-in\"" "${scope}: the product's name")
    if(scope STREQUAL "perMachine")
        expect("${tables}" "\"Directory\": \"Vst3Folder\", \"Directory_Parent\": \"CommonFiles64Folder\"" "perMachine: VST3 in Common Files")
        expect("${tables}" "\"Directory\": \"Lv2Folder\", \"Directory_Parent\": \"CommonFiles64Folder\"" "perMachine: LV2 in Common Files")
    else()
        expect("${tables}" "\"Directory\": \"ProgramsFolder\", \"Directory_Parent\": \"LocalAppDataFolder\"" "perUser: %LOCALAPPDATA%\\Programs")
        expect("${tables}" "\"Directory\": \"Lv2Folder\", \"Directory_Parent\": \"AppDataFolder\"" "perUser: LV2 in %APPDATA%")
        expect("${tables}" "\"Registry\": \"Clap\\.reg0\", \"Root\": 1, \"Key\": \"Software[^\"]*Components\", \"Name\": \"Clap\", \"Value\": \"1\""
               "perUser: the CLAP component's key path in HKCU")
        expect("${tables}" "\"Component\": \"Clap\", \"ComponentId\": \"[^\"]*\",[^}]*\"KeyPath\": \"Clap\\.reg0\"" "perUser: the key path is the registry value")
    endif()
endforeach()

# Without the names: exit code 2, what is missing and the questions.
execute_process(COMMAND "${KOMPOU}" init "${WORK}/missing" --practice "${PRACTICE}" RESULT_VARIABLE rc ERROR_VARIABLE err OUTPUT_QUIET)
if(NOT rc EQUAL 2)
    message(FATAL_ERROR "init without answers: exit code ${rc}, not 2\n${err}")
endif()
expect("${err}" "give vendor .*give plugin .*the parameters of audio-plugin" "init without answers")
if(EXISTS "${WORK}/missing/installer.ts")
    message(FATAL_ERROR "init without answers wrote installer.ts")
endif()
message(STATUS "cli-practice: ok")
