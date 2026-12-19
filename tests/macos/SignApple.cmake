# Signs a bundle with a framework, helpers and an app inside, ad hoc, with "signer": "apple" (codesign), and has codesign verify
# what is in the .pkg. Nothing is installed, and no certificate is needed. For macOS: it needs codesign and pkgutil.
# With -DRCODESIGN=<rcodesign> it does the same with "signer": "rcodesign".
#   cmake -DKOMPOU=<kompou> -DWORK=<folder> [-DRCODESIGN=<rcodesign>] -P SignApple.cmake
# The definition is CommonJS, which kompou reads without esbuild too.
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
execute_process(COMMAND sh "${CMAKE_CURRENT_LIST_DIR}/ci/framework-bundle.sh" 1.0 "${WORK}" COMMAND_ERROR_IS_FATAL ANY)
set(contents "Framework.vst3/Contents")
set(program "${WORK}/${contents}/MacOS/Unit")
configure_file("${program}" "${WORK}/${contents}/Helpers/tool" COPYONLY)
configure_file("${program}" "${WORK}/${contents}/MacOS/helper" COPYONLY)
# An app that was signed ad hoc with an entitlement. Its program is a copy of kompou: codesign gives entitlements to programs only,
# and Unit is a plug-in.
configure_file("${KOMPOU}" "${WORK}/${contents}/Helpers/In.app/Contents/MacOS/Unit" COPYONLY)
configure_file("${WORK}/${contents}/Info.plist" "${WORK}/${contents}/Helpers/In.app/Contents/Info.plist" COPYONLY)
file(WRITE "${WORK}/installer.js" "
const { defineProduct, importDirectory } = require(\"kompou\");
const bundle = importDirectory(\"Framework.vst3\", { directory: \"BUNDLE\", feature: \"Main\" });
module.exports = defineProduct({
  product: { name: \"Signed\", manufacturer: \"Kompou tests\", version: \"1.0.0\", upgradeCode: \"{3F8A6D15-0C72-4E9B-B5D4-71E2A9C06F38}\" },
  directories: { BUNDLE: { parent: \"MacVST3Folder\", name: \"Framework.vst3\" }, ...bundle.directories },
  features: { Main: {} },
  components: bundle.components,
  macos: { pkg: { identifier: \"com.example.kompou.signed\" } },
});
")
if(RCODESIGN)
  file(WRITE "${WORK}/signing.json" "{ \"signer\": \"rcodesign\", \"rcodesign\": { \"path\": \"${RCODESIGN}\" } }\n")
else()
  file(WRITE "${WORK}/signing.json" "{ \"signer\": \"apple\" }\n")
endif()

function(run what)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "${what} failed:\n${_out}")
  endif()
  set(_out "${_out}" PARENT_SCOPE)
endfunction()

set(_entitlement "com.apple.security.device.audio-input")
file(WRITE "${WORK}/app.entitlements" "<?xml version=\"1.0\" encoding=\"UTF-8\"?>
<plist version=\"1.0\"><dict><key>${_entitlement}</key><true/></dict></plist>
")
run("codesign --entitlements" codesign --force --sign - --entitlements "${WORK}/app.entitlements" "${WORK}/${contents}/Helpers/In.app")

run("kompou build --signing" "${KOMPOU}" build "${WORK}/installer.js" --target pkg -o "${WORK}/signed.pkg" --signing "${WORK}/signing.json")
set(_build "${_out}")
run("pkgutil --expand-full" pkgutil --expand-full "${WORK}/signed.pkg" "${WORK}/x")
set(bundle "${WORK}/x/Main.pkg/Payload/Library/Audio/Plug-Ins/VST3/Framework.vst3")
run("codesign --verify --deep" codesign --verify --deep --strict --verbose=2 "${bundle}")
foreach(_code "" "/Contents/Helpers/tool" "/Contents/Helpers/In.app" "/Contents/MacOS/helper" "/Contents/Frameworks/Fx.framework/Versions/A")
  run("codesign --display ${_code}" codesign --display --verbose=2 "${bundle}${_code}")
  if(NOT _out MATCHES "flags=0x[0-9a-f]+\\(adhoc,runtime\\)")
    message(FATAL_ERROR "Framework.vst3${_code} is not signed ad hoc with the hardened runtime:\n${_out}")
  endif()
endforeach()
if(NOT EXISTS "${bundle}/Contents/Frameworks/Fx.framework/Versions/A/_CodeSignature/CodeResources")
  message(FATAL_ERROR "the framework is not signed as a bundle")
endif()

# codesign leaves the entitlements out, and Kompou warns (KOMPOU0426). rcodesign keeps them, and there is no warning.
run("codesign --display --entitlements" codesign --display --entitlements - --xml "${bundle}/Contents/Helpers/In.app")
string(FIND "${_out}" "${_entitlement}" _kept)
string(REGEX MATCH "warning KOMPOU0426[^\n]*In\\.app/Contents/MacOS/Unit lost its entitlements[^\n]*${_entitlement}" _warned "${_build}")
if(RCODESIGN AND (_kept EQUAL -1 OR _build MATCHES "KOMPOU0426"))
  message(FATAL_ERROR "rcodesign is expected to keep the entitlements of In.app, without a warning:\n${_out}\n${_build}")
elseif(NOT RCODESIGN AND (NOT _kept EQUAL -1 OR NOT _warned))
  message(FATAL_ERROR "codesign is expected to leave the entitlements of In.app out, with a warning:\n${_out}\n${_build}")
endif()
