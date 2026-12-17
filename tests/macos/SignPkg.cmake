# Signs the audio plug-in package (tests/macos/audio-plugin.ts) with rcodesign and throwaway certificates that
# rcodesign makes (Developer ID Application and Installer, self-signed: no Apple account, nothing is notarized),
# in one build and step by step, and ad hoc; then reads the signatures back with rcodesign.
#   cmake -DKOMPOU=<kompou> -DRCODESIGN=<rcodesign> -DENTRY=<audio-plugin.ts> -DWORK=<folder> [-DBSDTAR=<bsdtar>]
#         -P SignPkg.cmake
cmake_minimum_required(VERSION 3.25)

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}")
set(ENV{SOURCE_DATE_EPOCH} 1700000000)
set(ENV{KOMPOU_TEST_P12_PASSWORD} kompou-test)

function(run what)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "${what} failed:\n${_out}")
  endif()
  set(_out "${_out}" PARENT_SCOPE)
endfunction()

function(expect text regex what)
  if(NOT text MATCHES "${regex}")
    message(FATAL_ERROR "${what}: no match for ${regex} in\n${text}")
  endif()
endfunction()

foreach(_profile application installer)
  run("rcodesign generate-self-signed-certificate" "${RCODESIGN}" generate-self-signed-certificate --profile developer-id-${_profile}
      --team-id KOMPOUTEST --person-name "Kompou Test" --p12-file "${WORK}/${_profile}.p12" --p12-password kompou-test)
endforeach()
file(WRITE "${WORK}/signing.json" "{
  \"signer\": \"rcodesign\",
  \"rcodesign\": { \"path\": \"${RCODESIGN}\" },
  \"developerIdApplication\": { \"type\": \"pkcs12\", \"file\": \"application.p12\", \"passwordEnv\": \"KOMPOU_TEST_P12_PASSWORD\" },
  \"developerIdInstaller\": { \"type\": \"pkcs12\", \"file\": \"installer.p12\", \"passwordEnv\": \"KOMPOU_TEST_P12_PASSWORD\" },
  \"timestamp\": \"none\"
}
")
file(WRITE "${WORK}/adhoc.json" "{ \"signer\": \"rcodesign\", \"rcodesign\": { \"path\": \"${RCODESIGN}\" } }\n")

# One build: the bundles, the package, no notarization.
run("kompou build --signing" "${KOMPOU}" build "${ENTRY}" --target pkg -o "${WORK}/signed.pkg" --signing "${WORK}/signing.json")
expect("${_out}" "signing 3 bundle\\(s\\) with rcodesign" "kompou build --signing")
expect("${_out}" "signing signed\\.pkg with rcodesign" "kompou build --signing")
expect("${_out}" "warning KOMPOU0423[^\n]*not notarized" "kompou build --signing")
if(_out MATCHES "kompou-test")
  message(FATAL_ERROR "the password is in the output:\n${_out}")
endif()
run("rcodesign print-signature-info" "${RCODESIGN}" print-signature-info "${WORK}/signed.pkg")
expect("${_out}" "Developer ID Installer: Kompou Test \\(KOMPOUTEST\\)" "the signature of the .pkg")
expect("${_out}" "checksum_verifies: true" "the table of contents of the .pkg")
# The uninstaller next to it, signed with the same certificate.
run("rcodesign print-signature-info" "${RCODESIGN}" print-signature-info "${WORK}/Uninstall signed.pkg")
expect("${_out}" "Developer ID Installer: Kompou Test \\(KOMPOUTEST\\)" "the signature of the uninstaller")
expect("${_out}" "checksum_verifies: true" "the table of contents of the uninstaller")

# The bundle inside, as installed: signed with the application certificate and the hardened runtime.
if(BSDTAR)
  file(MAKE_DIRECTORY "${WORK}/x" "${WORK}/vst3")
  run("bsdtar" "${BSDTAR}" -xf "${WORK}/signed.pkg" -C "${WORK}/x")
  run("bsdtar" "${BSDTAR}" -xf "${WORK}/x/VST3.pkg/Payload" -C "${WORK}/vst3")
  set(_bundle "${WORK}/vst3/Library/Audio/Plug-Ins/VST3/Unit.vst3")
  if(NOT EXISTS "${_bundle}/Contents/_CodeSignature/CodeResources")
    message(FATAL_ERROR "the Payload has no Contents/_CodeSignature/CodeResources")
  endif()
  run("rcodesign print-signature-info" "${RCODESIGN}" print-signature-info "${_bundle}/Contents/MacOS/Unit")
  expect("${_out}" "Developer ID Application: Kompou Test \\(KOMPOUTEST\\)" "the signature of Unit.vst3")
  expect("${_out}" "RUNTIME" "the hardened runtime of Unit.vst3")
endif()

# Step by step: stage, sign the payload, build from it, sign the package.
run("kompou stage" "${KOMPOU}" stage "${ENTRY}" --target pkg -o "${WORK}/staging")
run("kompou sign --stage payload" "${KOMPOU}" sign --stage payload "${WORK}/staging" --signing "${WORK}/signing.json")
run("kompou build --payload" "${KOMPOU}" build "${ENTRY}" --target pkg -o "${WORK}/steps.pkg" --payload "${WORK}/staging")
expect("${_out}" "next: kompou sign --stage pkg" "kompou build --payload")
run("kompou sign --stage pkg" "${KOMPOU}" sign --stage pkg "${WORK}/steps.pkg" --signing "${WORK}/signing.json")
run("rcodesign print-signature-info" "${RCODESIGN}" print-signature-info "${WORK}/steps.pkg")
expect("${_out}" "Developer ID Installer: Kompou Test" "the signature of the .pkg signed step by step")
execute_process(COMMAND "${KOMPOU}" sign --stage pkg "${WORK}/steps.pkg" --signing "${WORK}/signing.json" OUTPUT_VARIABLE _out
                ERROR_VARIABLE _out)
expect("${_out}" "error KOMPOU0421[^\n]*signed already" "signing a signed .pkg again")

# Ad hoc: the code signed without a certificate, the .pkg not signed.
run("kompou build --signing (ad hoc)" "${KOMPOU}" build "${ENTRY}" --target pkg -o "${WORK}/adhoc.pkg" --signing "${WORK}/adhoc.json")
expect("${_out}" "warning KOMPOU0423[^\n]*signed ad hoc" "kompou build --signing (ad hoc)")
expect("${_out}" "warning KOMPOU0423[^\n]*not signed" "kompou build --signing (ad hoc)")

# The disk image: the package inside signed (and not notarized on its own), the .dmg signed with the application
# certificate.
run("kompou build --target dmg --signing" "${KOMPOU}" build "${ENTRY}" --target dmg -o "${WORK}/signed.dmg" --signing "${WORK}/signing.json")
expect("${_out}" "signing [^\n]*\\.pkg with rcodesign.*signing signed\\.dmg with rcodesign" "kompou build --target dmg --signing")
expect("${_out}" "warning KOMPOU0423[^\n]*signed\\.dmg is signed but not notarized" "kompou build --target dmg --signing")
expect("${_out}" "signing Uninstall signed\\.pkg with rcodesign" "kompou build --target dmg --signing")
expect("${_out}" "warning KOMPOU0423[^\n]*Uninstall signed\\.pkg is signed but not notarized" "kompou build --target dmg --signing")
if(_out MATCHES "Kompou Unit Synth\\.pkg is signed but not notarized")
  message(FATAL_ERROR "the package inside the disk image is notarized on its own:\n${_out}")
endif()
run("rcodesign print-signature-info" "${RCODESIGN}" print-signature-info "${WORK}/signed.dmg")
expect("${_out}" "Developer ID Application: Kompou Test \\(KOMPOUTEST\\)" "the signature of the .dmg")
run("kompou build --target dmg --signing (ad hoc)" "${KOMPOU}" build "${ENTRY}" --target dmg -o "${WORK}/adhoc.dmg" --signing "${WORK}/adhoc.json")
expect("${_out}" "warning KOMPOU0423[^\n]*adhoc\\.dmg is not signed" "kompou build --target dmg --signing (ad hoc)")
