# importDirectory() of a bundle with a framework: --target pkg and dmg package its symbolic links as links, also one to a
# folder, with `exclude` and `include` as for files. A link that does not lead to something in the package is
# KOMPOU1711, and so is a file where a framework has the link Versions/Current. A .msi build is as before.
#   cmake -DKOMPOU=<kompou> -DPLUGIN=<tests/macos/plugin> -DWORK=<folder> [-DBSDTAR=<bsdtar>] -P ImportSymlink.cmake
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
link(A "${framework}/Versions/Current")     # a folder
if(_no_links)
  return()
endif()
link(Versions/Current/F "${framework}/F")  # a file
link(B "${framework}/Missing")             # nothing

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

# <name> <target> <regex>: the build fails with KOMPOU1711 and this message, and writes nothing. The regex has "/" in
# paths; the message has those of the system, with "\" on Windows.
function(expect_links name target regex)
  build(${name} ${target})
  string(REPLACE "\\" "/" _out "${_out}")
  if(_rc EQUAL 0 OR NOT _out MATCHES "error KOMPOU1711 at [^\n]*${regex}")
    message(FATAL_ERROR "${name}, ${target}: expected KOMPOU1711 with ${regex}, got exit code ${_rc} and\n${_out}")
  endif()
  string(REGEX MATCHALL "error KOMPOU" _errors "${_out}")
  list(LENGTH _errors _count)
  if(NOT _count EQUAL 1)
    message(FATAL_ERROR "${name}, ${target}: expected one error, got\n${_out}")
  endif()
  if(EXISTS "${WORK}/${name}.${target}")
    message(FATAL_ERROR "${name}, ${target}: the package was written")
  endif()
endfunction()

# <name> <target> [<number of files>]
function(expect_built name target)
  build(${name} ${target})
  if(NOT _rc EQUAL 0 OR _out MATCHES "error KOMPOU")
    message(FATAL_ERROR "${name}, ${target}: expected a package, got exit code ${_rc} and\n${_out}")
  endif()
  if(ARGC GREATER 2 AND NOT _out MATCHES "\\(1 packages, ${ARGV2} files\\)")
    message(FATAL_ERROR "${name}: expected ${ARGV2} files, got\n${_out}")
  endif()
endfunction()

set(in "Contents/Frameworks/F\\.framework")
definition(all "")
foreach(target pkg dmg)
  expect_links(all ${target} "${in}/Missing points to B, which is not in the package of its feature")
endforeach()
expect_built(all msi)

# Four files of the bundle, Versions/A/F and the two links.
definition(links ", exclude: \"Missing\"")
expect_built(links pkg 7)
expect_built(links dmg)
if(BSDTAR)
  file(MAKE_DIRECTORY "${WORK}/x" "${WORK}/payload")
  execute_process(COMMAND "${BSDTAR}" -xf "${WORK}/links.pkg" -C "${WORK}/x" COMMAND_ERROR_IS_FATAL ANY)
  execute_process(COMMAND "${BSDTAR}" -tvf "${WORK}/x/Main.pkg/Payload" OUTPUT_VARIABLE _list COMMAND_ERROR_IS_FATAL ANY)
  foreach(_link "${in}/Versions/Current -> A" "${in}/F -> Versions/Current/F")
    if(NOT _list MATCHES "\nlrwxr-xr-x [^\n]*/${_link}\r?\n")
      message(FATAL_ERROR "the Payload has no link ${_link}:\n${_list}")
    endif()
  endforeach()
endif()

# A link whose way leads through one that is left out, and links that `include` does not name.
definition(some ", exclude: [\"Missing\", \"Current\"]")
expect_links(some pkg "${in}/F points to Versions/Current/F, which is not in the package")
definition(include ", include: \"Info.plist\"")
expect_built(include pkg 1)
definition(none ", exclude: [\"**/F.framework/F\", \"Missing\", \"Current\"]")
expect_built(none pkg 5)

# The links are in a folder that is left out.
definition(folder ", exclude: \"Frameworks\"")
expect_built(folder pkg 4)

# An absolute path, on the machine that built the plug-in.
file(REMOVE "${framework}/Missing")
link("${framework}/Versions/A/F" "${framework}/Absolute")
expect_links(all pkg "${in}/Absolute points to [^\n]*, an absolute path")
file(REMOVE "${framework}/Absolute")

# What Git writes without symbolic links: a file with the path that the link points to.
file(REMOVE "${framework}/Versions/Current" "${framework}/F")
file(WRITE "${framework}/Versions/Current" "A")
expect_links(all pkg "${in}/Versions/Current is a file, not the symbolic link")
