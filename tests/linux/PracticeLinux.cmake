# `kompou init --practice audio-plugin-linux`: a definition for the Linux targets, for x64 and for Arm64, type-checked (when
# NODE and TSC are given) and built as a .deb and an .rpm with stand-ins for what a plug-in's build makes. Then each format is
# in the folder the practice gives (read back by bsdtar where there is one), LV2 in /usr/lib64 in the .rpm. Answers that a
# Linux package cannot have stop init with exit code 2.
#
#   cmake -DKOMPOU=<kompou> -DPRACTICE=<practices/audio-plugin-linux.json> -DWORK=<dir>
#         [-DNODE=<node> -DTSC=<tsc.js>] [-DBSDTAR=<bsdtar>] -P PracticeLinux.cmake
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(ENV{SOURCE_DATE_EPOCH} 1700000000)

function(run out)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE rc OUTPUT_VARIABLE text ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        string(REPLACE ";" " " command "${ARGN}")
        message(FATAL_ERROR "${command}: exit code ${rc}\n${text}${err}")
    endif()
    set(${out} "${text}${err}" PARENT_SCOPE)
endfunction()

function(expect text regex what)
    if(NOT text MATCHES "${regex}")
        message(FATAL_ERROR "${what}: no match for ${regex} in\n${text}")
    endif()
endfunction()

set(answers --set "vendor=Kompou: tests" --set "plugin=Test Plug-in" --set packageName=kompou-test-plugin
    --set "maintainer=Kompou tests <kompou@example.com>" --set license=MIT)
foreach(arch x64 arm64)
    set(dir "${WORK}/${arch}")
    run(said "${KOMPOU}" init "${dir}" --practice "${PRACTICE}" ${answers} --set formats=vst3,clap,lv2 --set arch=${arch})
    expect("${said}" "next: kompou build --target deb" "${arch}: what comes next")
    file(READ "${dir}/installer.ts" ts)
    expect("${ts}" "platform: \"${arch}\"" "${arch}: the processor")
    expect("${ts}" "packageName: \"kompou-test-plugin\"" "${arch}: the package name")
    expect("${ts}" "rpm: { license: \"MIT\" }" "${arch}: the license")
    set(folder x86_64-linux)
    set(deb_arch amd64)
    set(rpm_arch x86_64)
    if(arch STREQUAL "arm64")
        set(folder aarch64-linux)
        set(deb_arch arm64)
        set(rpm_arch aarch64)
    endif()
    expect("${ts}" "Contents/${folder}/Test Plug-in\\.so" "${arch}: the architecture folder")
    file(WRITE "${dir}/build/Test Plug-in.vst3/Contents/${folder}/Test Plug-in.so" "so")
    file(WRITE "${dir}/build/Test Plug-in.vst3/Contents/Resources/moduleinfo.json" "{}")
    file(WRITE "${dir}/build/Test Plug-in.clap" "clap")
    file(WRITE "${dir}/build/Test Plug-in.lv2/manifest.ttl" "ttl")
    file(WRITE "${dir}/build/presets/Init.vstpreset" "preset")
    # The factory presets: the folder of them, given at the top of installer.ts.
    string(REPLACE "const FACTORY_PRESETS: string | undefined = undefined;" "const FACTORY_PRESETS: string | undefined = \"build/presets\";"
           ts "${ts}")
    file(WRITE "${dir}/installer.ts" "${ts}")
    if(NODE AND TSC)
        run(ignored "${NODE}" "${TSC}" -p "${dir}")
    endif()
    foreach(format deb rpm)
        run(said "${KOMPOU}" build "${dir}/installer.ts" --target ${format} -o "${dir}/out.${format}")
        expect("${said}" "kompou-test-plugin 1\\.0\\.0 for ${${format}_arch}, 5 files" "${arch}: the .${format}")
        if(said MATCHES "warning KOMPOU")
            message(FATAL_ERROR "${arch}: a warning in the .${format}\n${said}")
        endif()
    endforeach()
    if(NOT BSDTAR)
        continue()
    endif()
    run(ignored "${BSDTAR}" -xf "${dir}/out.deb" -C "${dir}")
    run(deb "${BSDTAR}" -tf "${dir}/data.tar.gz")
    run(rpm "${BSDTAR}" -tf "${dir}/out.rpm")
    foreach(format deb rpm)
        set(lv2 "usr/lib/lv2")
        if(format STREQUAL "rpm")
            set(lv2 "usr/lib64/lv2")
        endif()
        foreach(path "usr/lib/vst3/Test Plug-in\\.vst3/Contents/${folder}/Test Plug-in\\.so"
                     "usr/lib/vst3/Test Plug-in\\.vst3/Contents/Resources/moduleinfo\\.json"
                     "usr/lib/clap/Test Plug-in\\.clap"
                     "${lv2}/Test Plug-in\\.lv2/manifest\\.ttl"
                     "usr/share/vst3/presets/Kompou_ tests/Test Plug-in/Init\\.vstpreset")
            expect("${${format}}" "\\./${path}\r?\n" "${arch}: the .${format}")
        endforeach()
    endforeach()
endforeach()

# What init refuses: a name that is not a package name, no address of the maintainer, no license, a format for macOS.
foreach(case "packageName=Test_Plugin|is not a package name"
             "maintainer=Kompou tests|is not a maintainer"
             "license=|give license"
             "formats=vst3,au|au is not one of")
    string(REPLACE "|" ";" case "${case}")
    list(GET case 0 set)
    list(GET case 1 regex)
    execute_process(COMMAND "${KOMPOU}" init "${WORK}/refused" --practice "${PRACTICE}" ${answers} --set "${set}"
                    RESULT_VARIABLE rc ERROR_VARIABLE err OUTPUT_QUIET)
    if(NOT rc EQUAL 2)
        message(FATAL_ERROR "init --set ${set}: exit code ${rc}, not 2\n${err}")
    endif()
    expect("${err}" "${regex}" "init --set ${set}")
endforeach()
if(EXISTS "${WORK}/refused/installer.ts")
    message(FATAL_ERROR "init wrote installer.ts for refused answers")
endif()
message(STATUS "practice-linux: ok")
