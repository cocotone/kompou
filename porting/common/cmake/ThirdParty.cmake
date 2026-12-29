# The license texts and the SBOM of what a kompou build contains.
#
# At configure time this writes <build>/third-party/manifest.json: what is linked into kompou and where its version,
# hash and license text come from (kompou itself, choc with QuickJS, miniz with KOMPOU_MACOS_TARGETS or KOMPOU_LINUX_TARGETS, XZ Embedded and zstd with KOMPOU_LINUX_TARGETS, Unicode data with KOMPOU_MACOS_TARGETS, the backend, and the C and C++ runtime when they
# are linked statically). The gnome backend's libraries are dynamically linked: in the SBOM as DYNAMIC_LINK. porting/common/tools/third-party.mjs (Node.js, as the root's tools/make-sbom.mjs) reads it
# and writes <out>/licenses/ and <out>/sbom.spdx.json; the target kompou_third_party does that for <build>/third-party.
#
# Called at the end of _kompou_porting_build (Porting.cmake): it reads the backend's variables (Backend.cmake).

function(_kompou_json_string out value)
    # string(JSON SET) takes a JSON value: the string literal is written here.
    string(REPLACE "\\" "\\\\" value "${value}")
    string(REPLACE "\"" "\\\"" value "${value}")
    string(REPLACE "\n" "\\n" value "${value}")
    string(REPLACE "\t" "\\t" value "${value}")
    set(${out} "\"${value}\"" PARENT_SCOPE)
endfunction()

# _kompou_json_set(<json var> <member path...> <string value>): sets a string member.
macro(_kompou_json_set var)
    set(_args ${ARGN})
    list(POP_BACK _args _value)
    _kompou_json_string(_quoted "${_value}")
    string(JSON ${var} SET "${${var}}" ${_args} "${_quoted}")
endmacro()

function(kompou_porting_third_party)
    set(dir "${CMAKE_BINARY_DIR}/third-party")
    set(j "{}")
    _kompou_json_set(j os "${KOMPOU_PORTING_OS}")
    _kompou_json_set(j backend "${KOMPOU_PORTING_BACKEND}")
    _kompou_json_set(j version "${PROJECT_VERSION}")
    _kompou_json_set(j root "${KOMPOU_ROOT}")
    _kompou_json_set(j porting "${KOMPOU_PORTING_DIR}")

    # choc (with QuickJS), pinned by the root's cmake/Dependencies.cmake.
    string(JSON j SET "${j}" choc "{}")
    _kompou_json_set(j choc commit "${KOMPOU_CHOC_COMMIT}")
    _kompou_json_set(j choc sha256 "${KOMPOU_CHOC_SHA256}")
    _kompou_json_set(j choc dir "${KOMPOU_CHOC_DIR}")

    # miniz, pinned by the root's cmake/Dependencies.cmake: only in a build with the macOS or the Linux targets.
    if(KOMPOU_MACOS_TARGETS OR KOMPOU_LINUX_TARGETS)
        string(JSON j SET "${j}" miniz "{}")
        _kompou_json_set(j miniz version "${KOMPOU_MINIZ_VERSION}")
        _kompou_json_set(j miniz sha256 "${KOMPOU_MINIZ_SHA256}")
    endif()
    # XZ Embedded and the decoder of zstd, pinned there too: only in a build with the Linux targets.
    if(KOMPOU_LINUX_TARGETS)
        string(JSON j SET "${j}" xzEmbedded "{}")
        _kompou_json_set(j xzEmbedded commit "${KOMPOU_XZ_EMBEDDED_COMMIT}")
        _kompou_json_set(j xzEmbedded sha256 "${KOMPOU_XZ_EMBEDDED_SHA256}")
        string(JSON j SET "${j}" zstd "{}")
        _kompou_json_set(j zstd version "${KOMPOU_ZSTD_VERSION}")
        _kompou_json_set(j zstd sha256 "${KOMPOU_ZSTD_SHA256}")
    endif()
    if(KOMPOU_MACOS_TARGETS)
        # The tables generated from the Unicode Character Database (src/dmg/HfsUnicodeTable.inc, src/pkg/NameTable.inc).
        string(JSON j SET "${j}" unicode "{}")
        _kompou_json_set(j unicode version "3.2.0")
        _kompou_json_set(j unicode namesVersion "13.0.0")
    endif()

    # The custom action hosts embedded in kompou (-DKOMPOU_CAHOST_<ARCH>, porting/common/winapi/CMakeLists.txt).
    string(JSON j SET "${j}" cahost "[]")
    set(i 0)
    foreach(arch X64 X86 ARM64)
        if(KOMPOU_CAHOST_${arch})
            file(SHA256 "${KOMPOU_CAHOST_${arch}}" h)
            string(TOLOWER "${arch}" a)
            string(JSON j SET "${j}" cahost ${i} "{\"arch\": \"${a}\", \"sha256\": \"${h}\"}")
            math(EXPR i "${i} + 1")
        endif()
    endforeach()

    # The rust backend: the crates come from cargo metadata for each target.
    if(KOMPOU_PORTING_BACKEND STREQUAL "rust")
        get_filename_component(cargo_bin "${KOMPOU_CARGO}" DIRECTORY)
        find_program(KOMPOU_RUSTC rustc HINTS "${cargo_bin}" NO_DEFAULT_PATH)
        find_program(KOMPOU_RUSTC rustc)
        string(JSON j SET "${j}" rust "{}")
        _kompou_json_set(j rust cargo "${KOMPOU_CARGO}")
        _kompou_json_set(j rust rustc "${KOMPOU_RUSTC}")
        _kompou_json_set(j rust dir "${KOMPOU_RUST_DIR}")
        _kompou_json_set(j rust manifest "${KOMPOU_RUST_NATIVE_DIR}/Cargo.toml")
        _kompou_json_set(j rust config "${KOMPOU_RUST_CARGO_CONFIG}")
        string(JSON j SET "${j}" rust targets "[]")
        set(i 0)
        foreach(t IN LISTS kompou_rust_targets)
            _kompou_json_set(j rust targets ${i} "${t}")
            math(EXPR i "${i} + 1")
        endforeach()
        string(JSON j SET "${j}" rust msi "{}")
        _kompou_json_set(j rust msi commit "${KOMPOU_RUST_MSI_COMMIT}")
        _kompou_json_set(j rust msi sha256 "${KOMPOU_RUST_MSI_SHA256}")
        _kompou_json_set(j rust msi dir "${kompou_rust_msi_dir}")
    endif()

    # The gnome backend: the prefix of build-deps.sh, with share/kompou-third-party/ (Backend.cmake).
    if(KOMPOU_PORTING_BACKEND STREQUAL "gnome")
        string(JSON j SET "${j}" gnome "{}")
        _kompou_json_set(j gnome prefix "${KOMPOU_GNOME_DEPS_DIR}")
    endif()

    # The C and C++ runtime: in the SBOM only when kompou links it statically (the musl build). A dynamically linked
    # runtime is the system's and does not ship with kompou.
    set(static OFF)
    if(" ${CMAKE_EXE_LINKER_FLAGS} " MATCHES " -static ")
        set(static ON)
    endif()
    string(JSON j SET "${j}" runtime "{}")
    if(static)
        string(JSON j SET "${j}" runtime static "true")
    else()
        string(JSON j SET "${j}" runtime static "false")
    endif()
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpmachine OUTPUT_VARIABLE machine OUTPUT_STRIP_TRAILING_WHITESPACE)
    _kompou_json_set(j runtime machine "${machine}")
    _kompou_json_set(j runtime compiler "${CMAKE_CXX_COMPILER_ID}")
    _kompou_json_set(j runtime compilerVersion "${CMAKE_CXX_COMPILER_VERSION}")

    file(MAKE_DIRECTORY "${dir}")
    file(WRITE "${dir}/manifest.json.tmp" "${j}\n")
    file(COPY_FILE "${dir}/manifest.json.tmp" "${dir}/manifest.json" ONLY_IF_DIFFERENT)
    file(REMOVE "${dir}/manifest.json.tmp")

    # Node.js runs the generator (the root's release tools need it too). Without it, kompou_third_party is not defined
    # and the test is not added.
    find_program(KOMPOU_NODE node)
    set(script "${KOMPOU_PORTING_DIR}/common/tools/third-party.mjs")
    if(KOMPOU_NODE)
        add_custom_target(kompou_third_party
            COMMAND "${KOMPOU_NODE}" "${script}" --manifest "${dir}/manifest.json" --binary "$<TARGET_FILE:kompou>"
                    --out "${dir}"
            DEPENDS kompou "${script}"
            COMMENT "Writing the license texts and the SBOM (${dir})"
            VERBATIM)
        set(KOMPOU_THIRD_PARTY_COMMAND "${KOMPOU_NODE}" "${script}" --manifest "${dir}/manifest.json" CACHE INTERNAL "")
    else()
        message(STATUS "porting: Node.js not found: no target kompou_third_party (license texts and SBOM)")
        set(KOMPOU_THIRD_PARTY_COMMAND "" CACHE INTERNAL "")
    endif()
endfunction()
