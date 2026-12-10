# The rust backend: msi.h / msiquery.h, fci.h / fdi.h and the code page
# conversion of the Win32 compatibility layer (src/), implemented over the msi and cab crates through the C ABI of the
# wrapper crate kompou-native (kompou-native/include/kompou_native.h), linked statically.
#
# - The Rust toolchain is pinned by rust-toolchain.toml (rustup installs it); Cargo.lock pins the crates (--locked).
# - The msi crate is a pinned commit of rust-msi's main branch with patches/msi applied (the fixes go
#   upstream; until they are released, the patched source is used). It is downloaded and patched at configure time
#   into <build>/_deps/rust-msi-<hash of the commit and the patches>, and cargo uses it through
#   --config 'patch.crates-io.msi.path="..."'.
# - cargo builds into <build>/cargo (CARGO_TARGET_DIR) for each target: aarch64 / x86_64-apple-darwin from
#   CMAKE_OSX_ARCHITECTURES on macOS (two of them are combined with lipo), the host's target on Linux. KOMPOU_RUST_TARGET
#   overrides the Linux target (e.g. a musl one).
set(KOMPOU_RUST_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(KOMPOU_RUST_NATIVE_DIR "${KOMPOU_RUST_DIR}/kompou-native")

# The msi crate: the commit and the SHA-256 of its archive go together (as choc in the root's cmake/Dependencies.cmake).
set(KOMPOU_RUST_MSI_COMMIT 3767cf24a40f977b8c89259c79c4ec2c21e0607d)
set(KOMPOU_RUST_MSI_SHA256 234493a5a0e2a6fb5816eb82833733def0b64825eab3588662856f4e8cd7ea5c)

find_program(KOMPOU_CARGO cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin")
if(NOT KOMPOU_CARGO)
    message(FATAL_ERROR "porting: the rust backend needs cargo (install rustup: https://rustup.rs). "
        "porting/common/rust/rust-toolchain.toml pins the Rust version; rustup installs it.")
endif()
find_program(KOMPOU_RUSTUP rustup HINTS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin")
find_package(Git REQUIRED)

# Downloads the pinned msi crate and applies patches/msi once per combination of commit and patches.
function(_kompou_rust_prepare_msi out)
    file(GLOB patches CONFIGURE_DEPENDS "${KOMPOU_RUST_DIR}/patches/msi/*.patch")
    list(SORT patches)
    set(key "${KOMPOU_RUST_MSI_COMMIT}")
    foreach(p IN LISTS patches)
        file(SHA256 "${p}" h)
        string(APPEND key ";${h}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${p}")
    endforeach()
    string(SHA256 key "${key}")
    string(SUBSTRING "${key}" 0 16 key)
    set(dir "${CMAKE_BINARY_DIR}/_deps/rust-msi-${key}")
    if(NOT EXISTS "${dir}/Cargo.toml")
        set(archive "${CMAKE_BINARY_DIR}/_deps/rust-msi-${KOMPOU_RUST_MSI_COMMIT}.tar.gz")
        if(EXISTS "${archive}")
            file(SHA256 "${archive}" h)
            if(NOT h STREQUAL KOMPOU_RUST_MSI_SHA256)
                file(REMOVE "${archive}")
            endif()
        endif()
        if(NOT EXISTS "${archive}")
            message(STATUS "porting: downloading the msi crate (rust-msi ${KOMPOU_RUST_MSI_COMMIT})")
            file(DOWNLOAD "https://github.com/mdsteele/rust-msi/archive/${KOMPOU_RUST_MSI_COMMIT}.tar.gz" "${archive}"
                EXPECTED_HASH SHA256=${KOMPOU_RUST_MSI_SHA256} STATUS status)
            list(GET status 0 code)
            if(NOT code EQUAL 0)
                file(REMOVE "${archive}")
                message(FATAL_ERROR "porting: downloading the msi crate failed: ${status}")
            endif()
        endif()
        set(tmp "${dir}.tmp")
        file(REMOVE_RECURSE "${tmp}")
        file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${tmp}")
        set(src "${tmp}/rust-msi-${KOMPOU_RUST_MSI_COMMIT}")
        # A repository of its own: git apply in a directory inside another work tree (build/ is inside this
        # repository) would resolve the paths against that work tree.
        execute_process(COMMAND "${GIT_EXECUTABLE}" init -q WORKING_DIRECTORY "${src}" RESULT_VARIABLE rc)
        if(NOT rc EQUAL 0)
            message(FATAL_ERROR "porting: git init failed in ${src}")
        endif()
        foreach(p IN LISTS patches)
            execute_process(COMMAND "${GIT_EXECUTABLE}" apply "${p}" WORKING_DIRECTORY "${src}"
                RESULT_VARIABLE rc ERROR_VARIABLE err)
            if(NOT rc EQUAL 0)
                message(FATAL_ERROR "porting: ${p} does not apply to rust-msi ${KOMPOU_RUST_MSI_COMMIT}:\n${err}")
            endif()
        endforeach()
        file(REMOVE_RECURSE "${src}/.git")
        # The crate prepared with earlier patches goes.
        file(GLOB old LIST_DIRECTORIES true "${CMAKE_BINARY_DIR}/_deps/rust-msi-*")
        foreach(o IN LISTS old)
            if(IS_DIRECTORY "${o}" AND NOT o STREQUAL tmp)
                file(REMOVE_RECURSE "${o}")
            endif()
        endforeach()
        file(RENAME "${src}" "${dir}")
        file(REMOVE_RECURSE "${tmp}")
    endif()
    set(${out} "${dir}" PARENT_SCOPE)
endfunction()

_kompou_rust_prepare_msi(kompou_rust_msi_dir)
set(KOMPOU_RUST_CARGO_CONFIG "patch.crates-io.msi.path=\"${kompou_rust_msi_dir}\"" CACHE INTERNAL "")

# The Rust targets.
set(kompou_rust_targets "")
if(APPLE)
    set(archs "${CMAKE_OSX_ARCHITECTURES}")
    if(NOT archs)
        set(archs "${CMAKE_HOST_SYSTEM_PROCESSOR}")
    endif()
    foreach(arch IN LISTS archs)
        if(arch STREQUAL "arm64" OR arch STREQUAL "aarch64")
            list(APPEND kompou_rust_targets aarch64-apple-darwin)
        elseif(arch STREQUAL "x86_64")
            list(APPEND kompou_rust_targets x86_64-apple-darwin)
        else()
            message(FATAL_ERROR "porting: no Rust target for the macOS architecture ${arch}")
        endif()
    endforeach()
else()
    set(KOMPOU_RUST_TARGET "" CACHE STRING "Rust target triple (default: the host's, *-unknown-linux-gnu)")
    if(KOMPOU_RUST_TARGET)
        set(kompou_rust_targets "${KOMPOU_RUST_TARGET}")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
        set(kompou_rust_targets x86_64-unknown-linux-gnu)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
        set(kompou_rust_targets aarch64-unknown-linux-gnu)
    else()
        message(FATAL_ERROR "porting: no Rust target for ${CMAKE_SYSTEM_PROCESSOR}; set KOMPOU_RUST_TARGET")
    endif()
endif()

# The pinned toolchain needs each target's standard library (rustup target add; a no-op when it is there).
if(KOMPOU_RUSTUP)
    foreach(t IN LISTS kompou_rust_targets)
        execute_process(COMMAND "${KOMPOU_RUSTUP}" target add "${t}" WORKING_DIRECTORY "${KOMPOU_RUST_DIR}"
            RESULT_VARIABLE rc OUTPUT_QUIET ERROR_VARIABLE err)
        if(NOT rc EQUAL 0)
            message(FATAL_ERROR "porting: rustup target add ${t} failed:\n${err}")
        endif()
    endforeach()
endif()

file(GLOB_RECURSE kompou_rust_sources CONFIGURE_DEPENDS "${KOMPOU_RUST_NATIVE_DIR}/src/*.rs")
set(kompou_rust_inputs ${kompou_rust_sources} "${KOMPOU_RUST_NATIVE_DIR}/Cargo.toml" "${KOMPOU_RUST_NATIVE_DIR}/Cargo.lock"
    "${KOMPOU_RUST_DIR}/rust-toolchain.toml")
set(kompou_cargo_dir "${CMAKE_BINARY_DIR}/cargo")
# MAKEFLAGS is unset: cargo would try make's jobserver, whose descriptors a custom command does not pass on.
set(kompou_cargo_env --unset=MAKEFLAGS --unset=MFLAGS "CARGO_TARGET_DIR=${kompou_cargo_dir}")
if(APPLE AND CMAKE_OSX_DEPLOYMENT_TARGET)
    list(APPEND kompou_cargo_env "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()

set(kompou_rust_commands "")
set(kompou_rust_libs "")
foreach(t IN LISTS kompou_rust_targets)
    list(APPEND kompou_rust_commands COMMAND "${CMAKE_COMMAND}" -E env ${kompou_cargo_env}
        "${KOMPOU_CARGO}" build --release --locked --quiet --target ${t}
        --manifest-path "${KOMPOU_RUST_NATIVE_DIR}/Cargo.toml" --config "${KOMPOU_RUST_CARGO_CONFIG}")
    list(APPEND kompou_rust_libs "${kompou_cargo_dir}/${t}/release/libkompou_native.a")
endforeach()
set(kompou_native_lib "${CMAKE_BINARY_DIR}/rust/libkompou_native.a")
list(LENGTH kompou_rust_libs n)
if(n GREATER 1)
    find_program(KOMPOU_LIPO lipo REQUIRED)
    list(APPEND kompou_rust_commands COMMAND "${KOMPOU_LIPO}" -create -output "${kompou_native_lib}" ${kompou_rust_libs})
else()
    list(APPEND kompou_rust_commands COMMAND "${CMAKE_COMMAND}" -E copy ${kompou_rust_libs} "${kompou_native_lib}")
endif()
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/rust")
add_custom_command(
    OUTPUT "${kompou_native_lib}"
    ${kompou_rust_commands}
    # rustup reads rust-toolchain.toml from the working directory.
    WORKING_DIRECTORY "${KOMPOU_RUST_DIR}"
    DEPENDS ${kompou_rust_inputs} "${kompou_rust_msi_dir}/Cargo.toml"
    COMMENT "Building kompou-native (cargo: ${kompou_rust_targets})"
    USES_TERMINAL
    VERBATIM)
add_custom_target(kompou_native_build DEPENDS "${kompou_native_lib}")

add_library(kompou_native STATIC IMPORTED GLOBAL)
set_target_properties(kompou_native PROPERTIES
    IMPORTED_LOCATION "${kompou_native_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${KOMPOU_RUST_NATIVE_DIR}/include")
add_dependencies(kompou_native kompou_native_build)
# What the Rust standard library needs from the system (cargo rustc -- --print native-static-libs). On macOS that is
# -lSystem -lc -lm, all of which are libSystem, which every link has.
if(NOT APPLE)
    set_property(TARGET kompou_native PROPERTY INTERFACE_LINK_LIBRARIES "Threads::Threads;${CMAKE_DL_LIBS};m")
endif()

add_library(kompou_backend STATIC
    "${KOMPOU_RUST_DIR}/src/Cabinet.cpp"
    "${KOMPOU_RUST_DIR}/src/CodePage.cpp"
    "${KOMPOU_RUST_DIR}/src/Database.cpp"
    "${KOMPOU_PORTING_DIR}/common/backend/Records.cpp"
    "${KOMPOU_PORTING_DIR}/common/backend/Sql.cpp")
target_include_directories(kompou_backend PRIVATE "${KOMPOU_PORTING_DIR}/common/winapi/src" "${KOMPOU_PORTING_DIR}/common/backend")
target_link_libraries(kompou_backend PUBLIC kompou_winapi kompou_native)
kompou_porting_own_warnings(kompou_backend)

# The wrapper crate's own tests (cargo test), for porting/common/tests.
set(KOMPOU_RUST_TEST_COMMAND "${CMAKE_COMMAND}" -E env --unset=MAKEFLAGS --unset=MFLAGS "CARGO_TARGET_DIR=${CMAKE_BINARY_DIR}/cargo-test"
    "${KOMPOU_CARGO}" test --locked --quiet --manifest-path "${KOMPOU_RUST_NATIVE_DIR}/Cargo.toml"
    --config "${KOMPOU_RUST_CARGO_CONFIG}" CACHE INTERNAL "")
set(KOMPOU_RUST_DIR "${KOMPOU_RUST_DIR}" CACHE INTERNAL "")
