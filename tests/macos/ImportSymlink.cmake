# importDirectory() of a bundle with a framework, whose symbolic links a .pkg cannot carry yet: kompou build stops
# with KOMPOU1711 and names each link as it is in the folder (not what it points to), for --target pkg and dmg.
# Links that `exclude` leaves out are no error, and a link to a folder is reported with `include` too. A .msi
# build is as before.
#   cmake -DKOMPOU=<kompou> -DPLUGIN=<tests/macos/plugin> -DWORK=<folder> -P ImportSymlink.cmake
# The links are made here: a Git checkout on Windows has none. Where the system does not let a test make links
# (Windows without the developer mode), there is nothing to check.
# The definition is CommonJS, which kompou reads without esbuild too.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
file(COPY "${PLUGIN}/Unit.vst3" DESTINATION "${WORK}")
set(framework "${WORK}/Unit.vst3/Contents/Frameworks/F.framework")
file(WRITE "${framework}/Versions/A/F" "framework\n")

function(link target name)
  file(CREATE_LINK "${target}" "${name}" RESULT _result SYMBOLIC)
  if(NOT _result EQUAL 0)
    message(STATUS "no symbolic links here (${_result}): not checked")
    set(_no_links TRUE PARENT_SCOPE)
  endif()
endfunction()
link("${framework}/Versions/A" "${framework}/Versions/Current")  # a folder
if(_no_links)
  return()
endif()
link("${framework}/Versions/A/F" "${framework}/F")               # a file
link("${framework}/Versions/B" "${framework}/Missing")           # nothing

# <name> <options of importDirectory>: <name>.js
function(definition name options)
  file(WRITE "${WORK}/${name}.js" "
const { defineProduct, importDirectory, target } = require(\"kompou\");
const vst3 = importDirectory(\"Unit.vst3\", { directory: \"BUNDLE\", feature: \"Main\", prefix: \"Unit\"${options} });
module.exports = defineProduct({
  product: { name: \"Links\", manufacturer: \"Kompou tests\", version: \"1.0.0\", upgradeCode: \"{3D5B0C71-6E2A-4B8F-9C14-7A0E5D2F8B36}\" },
  directories: { BUNDLE: { parent: target() === \"msi\" ? \"ProgramFiles64Folder\" : \"MacVST3Folder\", name: \"Unit.vst3\" }, ...vst3.directories },
  features: { Main: {} },
  components: vst3.components,
  macos: { pkg: { identifier: \"com.example.kompou.links\" } },
});
")
endfunction()

# <name> <target>: sets _rc and _out.
function(build name target)
  execute_process(COMMAND "${KOMPOU}" build "${WORK}/${name}.js" --target ${target} -o "${WORK}/${name}.${target}"
                  RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
  set(_rc "${_rc}" PARENT_SCOPE)
  set(_out "${_out}${_err}" PARENT_SCOPE)
endfunction()

# <name> <target> <regex>: the build fails with KOMPOU1711 and this message, and writes nothing.
function(expect_links name target regex)
  build(${name} ${target})
  if(_rc EQUAL 0 OR NOT _out MATCHES "error KOMPOU1711 at importDirectory[^\n]*${regex}")
    message(FATAL_ERROR "${name}, ${target}: expected KOMPOU1711 with ${regex}, got exit code ${_rc} and\n${_out}")
  endif()
  if(EXISTS "${WORK}/${name}.${target}")
    message(FATAL_ERROR "${name}, ${target}: the package was written")
  endif()
endfunction()

function(expect_built name target)
  build(${name} ${target})
  if(NOT _rc EQUAL 0 OR _out MATCHES "error KOMPOU|KOMPOU1711")
    message(FATAL_ERROR "${name}, ${target}: expected a package, got exit code ${_rc} and\n${_out}")
  endif()
  set(_out "${_out}" PARENT_SCOPE)
endfunction()

set(in "Contents/Frameworks/F\\.framework")
definition(all "")
foreach(target pkg dmg)
  expect_links(all ${target} "3 symbolic links[^\n]*\\.${target} [^\n]*: ${in}/F, ${in}/Missing, ${in}/Versions/Current\n")
endforeach()
expect_built(all msi)

definition(some ", exclude: [\"**/F.framework/F\", \"Missing\"]")
expect_links(some pkg "a symbolic link [^\n]*: ${in}/Versions/Current\n")

definition(include ", include: \"Info.plist\"")
expect_links(include pkg "a symbolic link [^\n]*: ${in}/Versions/Current\n")

# Four files of the bundle and Versions/A/F.
definition(none ", exclude: [\"**/F.framework/F\", \"Missing\", \"Current\"]")
expect_built(none pkg)
if(NOT _out MATCHES "\\(1 packages, 5 files\\)")
  message(FATAL_ERROR "none: expected 5 files, got\n${_out}")
endif()

# The links are in a folder that is left out.
definition(folder ", exclude: \"Frameworks\"")
expect_built(folder pkg)
if(NOT _out MATCHES "\\(1 packages, 4 files\\)")
  message(FATAL_ERROR "folder: expected 4 files, got\n${_out}")
endif()
