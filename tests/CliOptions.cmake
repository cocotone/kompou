# The command line of kompou: `--help` of every command prints its help and does nothing else, and an option or an
# argument that a command does not take is an error (exit code 2) before anything is written: a misspelled --validate must
# not skip the validation. The definition is a .json file, so no esbuild is needed. The root's tests (Windows) and the
# porting's (macOS, Linux) run it.
#
#   cmake -DKOMPOU=<kompou> -DWORK=<dir> -P CliOptions.cmake
cmake_minimum_required(VERSION 3.25)

get_filename_component(KOMPOU "${KOMPOU}" ABSOLUTE)
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(WRITE "${WORK}/hello.txt" "hello")
file(WRITE "${WORK}/installer.json" [[{
  "product": { "name": "Options", "manufacturer": "Kompou tests", "version": "1.0.0", "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  "directories": { "INSTALLFOLDER": { "parent": "ProgramFiles64Folder", "name": "Options" } },
  "features": { "Main": { "title": "Main" } },
  "components": { "Hello": { "directory": "INSTALLFOLDER", "feature": "Main", "file": "hello.txt" } }
}]])

# kompou(<exit code> <regex for stdout> <regex for stderr> <args>...); an empty regex: that stream is empty.
function(kompou code out_regex err_regex)
    execute_process(COMMAND "${KOMPOU}" ${ARGN} WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    string(REPLACE ";" " " command "kompou ${ARGN}")
    if(NOT rc EQUAL code)
        message(FATAL_ERROR "${command}: exit code ${rc}, not ${code}\n${out}${err}")
    endif()
    foreach(stream out err)
        if("${${stream}_regex}" STREQUAL "")
            if(NOT "${${stream}}" STREQUAL "")
                message(FATAL_ERROR "${command}: std${stream} is not empty:\n${${stream}}")
            endif()
        elseif(NOT "${${stream}}" MATCHES "${${stream}_regex}")
            message(FATAL_ERROR "${command}: no match for ${${stream}_regex} in\n${${stream}}")
        endif()
    endforeach()
endfunction()

function(nothing_written after)
    file(GLOB files RELATIVE "${WORK}" "${WORK}/*")
    if(NOT files STREQUAL "hello.txt;installer.json")
        message(FATAL_ERROR "${after}: files were written: ${files}")
    endif()
endfunction()

# Help: of all commands, and of each one, wherever --help is.
set(commands init build stage sign strings validate dump diff preview inspect import practices targets guid)
foreach(command IN LISTS commands)
    kompou(0 "^usage:\r?\n  kompou ${command} " "" ${command} --help)
    kompou(0 "^usage:\r?\n  kompou ${command} " "" ${command} -h)
    kompou(0 "^usage:\r?\n  kompou ${command} " "" help ${command})
    kompou(0 "usage:.*\n  kompou ${command} " "" --help)
    kompou(2 "" "kompou ${command}: unknown option '--no-such-option'\r?\nusage:\r?\n  kompou ${command} " ${command} --no-such-option)
endforeach()
kompou(0 "^usage:\r?\n  kompou build " "" build installer.json --validate --help)
kompou(2 "" "unknown command 'biuld'" biuld --help)
kompou(2 "" "unknown command 'biuld'" help biuld)

# What build does not take.
kompou(2 "" "unknown option '--validat', did you mean '--validate'[?]" build installer.json --validat)
kompou(2 "" "unknown option '--signnig', did you mean '--signing'[?]" build installer.json --signnig=signing.json)
kompou(2 "" "unknown option '-validate', did you mean '--validate'[?]" build installer.json -validate)
kompou(2 "" "unknown option '--types-only'\r?\n" build installer.json --types-only)
kompou(2 "" "--validate takes no value" build installer.json --validate=false)
kompou(2 "" "-o needs a value" build installer.json -o)
kompou(2 "" "--out needs a value" build installer.json --out --validate)
kompou(2 "" "unexpected argument 'second.json'" build installer.json second.json)
kompou(2 "" "unexpected argument 'tables.txt'" build installer.json --dump-tables tables.txt)

# Options of the other commands.
kompou(2 "" "--target does not go with --practice" init app --practice audio-plugin --target pkg)
kompou(2 "" "--set and --lang go with --practice" init app --set vendor=V)
kompou(2 "" "unexpected argument 'app2'" init app app2)
kompou(2 "" "unknown option '--statee', did you mean '--state'[?]" preview app.msi --statee=remove)
kompou(2 "" "--set takes <Property=Value>, not 'NAME'" preview app.msi --set NAME)
kompou(2 "" "unknown scope 'all'" inspect app.msi --scope all)
kompou(2 "" "add takes no options" practices add practice.json --json)
kompou(2 "" "unknown option '--target'" dump app.msi --target win11-x64)
kompou(1 "" "error KOMPOU0003 at --target" build installer.json --target win11-x64)
nothing_written("the refused command lines")
# --uninstaller is for a .pkg: not for a .msi (the first 8 bytes of one), nor for a .dmg (the last 512), a .deb or an .rpm.
string(ASCII 208 207 17 224 161 177 26 225 _msi)
string(REPEAT " " 508 _rest)
file(WRITE "${WORK}/app.msi" "${_msi}")
file(WRITE "${WORK}/app.dmg" "koly${_rest}")
file(CONFIGURE OUTPUT "${WORK}/app.deb" CONTENT "!<arch>\ndebian-binary   " @ONLY NEWLINE_STYLE LF)  # WRITE makes CR LF on Windows
string(ASCII 237 171 238 219 _rpm)
file(WRITE "${WORK}/app.rpm" "${_rpm}")
foreach(_package app.msi app.dmg app.deb app.rpm)
    kompou(2 "" "kompou import: --uninstaller goes with a .pkg only" import ${_package} --uninstaller remove.pkg)
    file(REMOVE "${WORK}/${_package}")
endforeach()
nothing_written("import with --uninstaller")

# What stays: -o and --out=, a repeated option (the last one counts), an empty value (an unset variable of a script) as
# if the option were not there, --dump-tables with and without its file.
kompou(0 "" "built [^\n]*second\\.msi" build installer.json --dump-tables -o first.msi --out=second.msi --baseline=)
kompou(0 "" "built [^\n]*third\\.msi" build --dump-tables third.json installer.json -o third.msi)
foreach(file second.msi second.msi.tables.json third.msi third.json)
    if(NOT EXISTS "${WORK}/${file}")
        message(FATAL_ERROR "no ${file}")
    endif()
endforeach()
message(STATUS "cli-options: ok")
