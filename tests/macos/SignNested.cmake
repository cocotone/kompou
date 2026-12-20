# Signs a bundle with a framework, helpers and an app inside, ad hoc, with rcodesign, and reads the signature of each back: all
# need the hardened runtime. rcodesign takes it for nested code by the path in the bundle, which it writes with '\' on Windows.
#   cmake -DKOMPOU=<kompou> -DRCODESIGN=<rcodesign> -DWORK=<folder> -P SignNested.cmake
# The definition is CommonJS, which kompou reads without esbuild too. Needs sh (Git for Windows has one).
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
find_program(_sh sh REQUIRED)

function(run what)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "${what} failed:\n${_out}")
  endif()
  set(_out "${_out}" PARENT_SCOPE)
endfunction()

run("framework-bundle.sh" "${_sh}" "${CMAKE_CURRENT_LIST_DIR}/ci/framework-bundle.sh" 1.0 "${WORK}")
set(_bundle "${WORK}/Framework.vst3")
set(_program "${_bundle}/Contents/MacOS/Unit")
set(_code
  Contents/Helpers/tool
  Contents/Helpers/In.app/Contents/MacOS/Unit
  Contents/Helpers/In.app/Contents/Helpers/tool
  Contents/Frameworks/Fx.framework/Versions/A/Helpers/tool)
foreach(_file IN LISTS _code)
  configure_file("${_program}" "${_bundle}/${_file}" COPYONLY)
endforeach()
configure_file("${_bundle}/Contents/Info.plist" "${_bundle}/Contents/Helpers/In.app/Contents/Info.plist" COPYONLY)
file(WRITE "${WORK}/installer.js" "
const { defineProduct, importDirectory } = require(\"kompou\");
const bundle = importDirectory(\"Framework.vst3\", { directory: \"BUNDLE\", feature: \"Main\" });
module.exports = defineProduct({
  product: { name: \"Nested\", manufacturer: \"Kompou tests\", version: \"1.0.0\", upgradeCode: \"{6E0B93D4-58A7-4C1F-9D26-B3F7A1E5C840}\" },
  directories: { BUNDLE: { parent: \"MacVST3Folder\", name: \"Framework.vst3\" }, ...bundle.directories },
  features: { Main: {} },
  components: bundle.components,
  macos: { pkg: { identifier: \"com.example.kompou.nested\" } },
});
")
file(WRITE "${WORK}/signing.json" "{ \"signer\": \"rcodesign\", \"rcodesign\": { \"path\": \"${RCODESIGN}\" } }\n")

run("kompou stage" "${KOMPOU}" stage "${WORK}/installer.js" --target pkg -o "${WORK}/staging")
run("kompou sign --stage payload" "${KOMPOU}" sign --stage payload "${WORK}/staging" --signing "${WORK}/signing.json")
file(GLOB _staged "${WORK}/staging/files/*/*/Framework.vst3")
list(LENGTH _staged _count)
if(NOT _count EQUAL 1)
  message(FATAL_ERROR "the staging folder has ${_count} signed copies of Framework.vst3")
endif()
set(_failed "")
foreach(_file Contents/MacOS/Unit Contents/Frameworks/Fx.framework/Versions/A/Fx ${_code})
  run("rcodesign print-signature-info ${_file}" "${RCODESIGN}" print-signature-info "${_staged}/${_file}")
  if(NOT _out MATCHES "RUNTIME")
    string(APPEND _failed "\n  ${_file}")
  endif()
endforeach()
if(_failed)
  message(FATAL_ERROR "signed without the hardened runtime:${_failed}")
endif()
