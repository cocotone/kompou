# kompou_lib: everything except main(), so tests can link it.
add_library(kompou_lib STATIC
    core/Text.cpp
    core/Json.cpp
    core/Uuid.cpp
    core/Diagnostics.cpp
    core/Process.cpp
    core/TsText.cpp
    ir/FromJson.cpp
    ir/Localization.cpp
    ir/WindowsOnly.cpp
    frontend/Frontend.cpp
    linuxpkg/Check.cpp
    linuxpkg/Folders.cpp
    lint/Lint.cpp
    msi/Schema.cpp
    msi/Tables.cpp
    msi/ShortNames.cpp
    msi/Sequences.cpp
    msi/Lower.cpp
    msi/Cabinet.cpp
    msi/Writer.cpp
    msi/Compare.cpp
    msi/Ui.cpp
    msi/Preview.cpp
    msi/UiStrings.cpp
    msi/Dump.cpp
    msi/PeMeaning.cpp
    msi/Validate.cpp
    msi/IceHints.cpp
    msi/Build.cpp
    msi/Inspect.cpp
    msi/Import.cpp
    pipeline/BuildPipeline.cpp
    pkg/Check.cpp
    pkg/Folders.cpp
    pkg/Identifiers.cpp
    practice/Generate.cpp
    practice/Practices.cpp
    project/NewProject.cpp
    sign/Config.cpp
    sign/Detect.cpp
    sign/DetectApple.cpp
    sign/Glob.cpp
    sign/Package.cpp
    sign/Plan.cpp
    sign/Secrets.cpp
    sign/Sha256.cpp
    sign/Signer.cpp
    sign/Stage.cpp
)
target_include_directories(kompou_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(kompou_lib PUBLIC kompou_quickjs choc msi cabinet version bcrypt ole32 shell32 windowscodecs)
# The macOS targets (KOMPOU_MACOS_TARGETS, the root's CMakeLists.txt): the writers of .pkg and
# .dmg files, and the signing of their code (sign/MacStage). pkg/Check, pkg/Folders and pkg/Identifiers, which
# read definitions for macOS, are built either way.
set(KOMPOU_MACOS_SOURCES
    pkg/Bom.cpp
    pkg/Build.cpp
    pkg/Cpio.cpp
    pkg/Distribution.cpp
    pkg/Languages.cpp
    pkg/Lower.cpp
    pkg/Names.cpp
    pkg/Uninstaller.cpp
    pkg/Xar.cpp
    dmg/Build.cpp
    dmg/DsStore.cpp
    dmg/Hfs.cpp
    dmg/Udif.cpp
    sign/MacStage.cpp)
if(KOMPOU_MACOS_TARGETS)
    target_sources(kompou_lib PRIVATE ${KOMPOU_MACOS_SOURCES})
    target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_TARGETS=1)
else()
    target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_TARGETS=0)
endif()
# Reading .pkg and .dmg files, for `kompou import` and `kompou diff` (KOMPOU_MACOS_IMPORT, experimental; it needs the macOS targets).
set(KOMPOU_MACOS_IMPORT_SOURCES
    core/Xml.cpp
    dmg/Read.cpp
    pkg/Compare.cpp
    pkg/Import.cpp
    pkg/LanguagesReader.cpp
    pkg/OtherTools.cpp
    pkg/Read.cpp
    pkg/XarReader.cpp)
if(KOMPOU_MACOS_IMPORT)
    target_sources(kompou_lib PRIVATE ${KOMPOU_MACOS_IMPORT_SOURCES})
    target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_IMPORT=1)
else()
    target_compile_definitions(kompou_lib PUBLIC KOMPOU_MACOS_IMPORT=0)
endif()
# The experimental Linux targets (KOMPOU_LINUX_TARGETS): the writers of .deb and .rpm files, the signing of an .rpm (sign/RpmPackage), and
# reading these files for `kompou import` and `kompou diff`. linuxpkg/Check and linuxpkg/Folders are built either way.
set(KOMPOU_LINUX_SOURCES
    linuxpkg/Compare.cpp
    linuxpkg/Deb.cpp
    linuxpkg/DebReader.cpp
    linuxpkg/Elf.cpp
    linuxpkg/Import.cpp
    linuxpkg/Lower.cpp
    linuxpkg/OtherTools.cpp
    linuxpkg/Output.cpp
    linuxpkg/Rpm.cpp
    linuxpkg/RpmHeader.cpp
    linuxpkg/RpmReader.cpp
    linuxpkg/Scripts.cpp
    linuxpkg/Tar.cpp
    linuxpkg/TarReader.cpp
    linuxpkg/Unpack.cpp
    sign/RpmPackage.cpp)
if(KOMPOU_LINUX_TARGETS)
    target_sources(kompou_lib PRIVATE ${KOMPOU_LINUX_SOURCES})
    target_compile_definitions(kompou_lib PUBLIC KOMPOU_LINUX_TARGETS=1)
    target_link_libraries(kompou_lib PRIVATE kompou_xz kompou_zstd)  # linuxpkg/Unpack.cpp
else()
    target_compile_definitions(kompou_lib PUBLIC KOMPOU_LINUX_TARGETS=0)
endif()
# Both compress with miniz, and have formats with SHA-1 checksums (.pkg, .rpm).
if(KOMPOU_MACOS_TARGETS OR KOMPOU_LINUX_TARGETS)
    target_sources(kompou_lib PRIVATE core/Compress.cpp core/Sha1.cpp)
    target_link_libraries(kompou_lib PUBLIC kompou_miniz)
endif()
# What the readers of both kinds of packages share.
if(KOMPOU_MACOS_IMPORT OR KOMPOU_LINUX_TARGETS)
    target_sources(kompou_lib PRIVATE core/CpioReader.cpp core/Inflate.cpp core/OutputFolder.cpp core/PackageDiff.cpp)
endif()
kompou_embed_text(kompou_lib kompou_runtime_js ${CMAKE_CURRENT_SOURCE_DIR}/frontend/runtime.js)
kompou_embed_text(kompou_lib kompou_types_dts ${PROJECT_SOURCE_DIR}/types/msi.d.ts)

# The CA host DLL(s) are embedded into kompou.exe as RCDATA resources: the one built in this
# tree for its own architecture, plus prebuilt hosts for the other architectures (built in
# separate x86 / arm64 trees, see CMakePresets.json and docs/architecture.md).
set(KOMPOU_CAHOST_X64 "" CACHE FILEPATH "Prebuilt x64 CA host DLL to embed (default: the one built here)")
set(KOMPOU_CAHOST_X86 "" CACHE FILEPATH "Prebuilt x86 CA host DLL to embed (optional)")
set(KOMPOU_CAHOST_ARM64 "" CACHE FILEPATH "Prebuilt arm64 CA host DLL to embed (optional)")
# Icon 1 is the application icon of kompou.exe and kompou-gui.exe (Explorer shows the first icon
# group); kompou-gui also loads it for its window. tools/make-icon.mjs makes it from the logo.
set(rc_content "1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/res/kompou.ico\"\n")
foreach(arch x64 x86 arm64)
    string(TOUPPER "${arch}" ARCH)
    set(dll "${KOMPOU_CAHOST_${ARCH}}")
    if(dll)
        file(TO_CMAKE_PATH "${dll}" dll)  # forward slashes: backslashes are escapes in .rc strings
        if(NOT EXISTS "${dll}")
            message(FATAL_ERROR "KOMPOU_CAHOST_${ARCH}: ${dll} does not exist")
        endif()
    elseif(KOMPOU_ARCH STREQUAL arch)
        set(dll "$<TARGET_FILE:kompou_cahost>")
    endif()
    if(dll)
        string(APPEND rc_content "KOMPOU_CAHOST_${ARCH} RCDATA \"${dll}\"\n")
        message(STATUS "embedding ${arch} CA host: ${dll}")
    endif()
endforeach()
set(rc_file "${CMAKE_CURRENT_BINARY_DIR}/kompou_$<CONFIG>.rc")
file(GENERATE OUTPUT "${rc_file}" CONTENT "${rc_content}")

add_executable(kompou cli/main.cpp cli/Commands.cpp cli/BuildCommand.cpp cli/InitCommand.cpp cli/SignCommand.cpp cli/PracticesCommand.cpp cli/TargetsCommand.cpp "${rc_file}")
target_link_libraries(kompou PRIVATE kompou_lib)

# `kompou init` writes a package.json that pins the esbuild version this repository builds and tests
# with (the root package.json), so new projects get the same esbuild after `npm install`.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/package.json")
file(READ "${PROJECT_SOURCE_DIR}/package.json" _root_package_json)
string(JSON KOMPOU_ESBUILD_VERSION GET "${_root_package_json}" devDependencies esbuild)
string(JSON KOMPOU_TYPESCRIPT_VERSION GET "${_root_package_json}" devDependencies typescript)
set_source_files_properties(cli/InitCommand.cpp PROPERTIES COMPILE_DEFINITIONS
    "KOMPOU_ESBUILD_VERSION=\"${KOMPOU_ESBUILD_VERSION}\";KOMPOU_TYPESCRIPT_VERSION=\"${KOMPOU_TYPESCRIPT_VERSION}\"")
target_link_options(kompou PRIVATE /ENTRY:wmainCRTStartup)
add_dependencies(kompou kompou_cahost)

# kompou-gui.exe: the Editor and Previewer (docs/gui.md). A separate Windows-subsystem executable
# so that no console window opens; it embeds the same CA hosts as kompou.exe. The page in gui/web
# is embedded and served to WebView2 through choc::ui::WebView. The WebView2 loader comes from
# choc for x64 and ARM64; choc has none for x86, so the x86 build embeds the one from the WebView2
# SDK (gui/WebView2Loader.cpp). The WebView2 runtime is part of Windows.
if(KOMPOU_BUILD_GUI)
    add_executable(kompou-gui WIN32 gui/main.cpp gui/GuiApp.cpp gui/Native.cpp gui/WebView2Loader.cpp "${rc_file}")
    if(KOMPOU_ARCH STREQUAL x86)
        FetchContent_MakeAvailable(webview2_sdk)
        kompou_embed_text(kompou-gui kompou_webview2loader_x86 "${webview2_sdk_SOURCE_DIR}/build/native/x86/WebView2Loader.dll")
        set_source_files_properties(gui/WebView2Loader.cpp PROPERTIES COMPILE_DEFINITIONS
            "KOMPOU_WEBVIEW2_VERSION=\"${KOMPOU_WEBVIEW2_VERSION}\"")
    endif()
    target_link_libraries(kompou-gui PRIVATE kompou_lib dwmapi)
    target_link_options(kompou-gui PRIVATE /ENTRY:wWinMainCRTStartup)
    set_source_files_properties(gui/GuiApp.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
    foreach(asset index.html style.css app.js codemirror.js completion.js completion-worker.js editor.js previewer.js)
        string(MAKE_C_IDENTIFIER "kompou_gui_${asset}" symbol)
        kompou_embed_text(kompou-gui ${symbol} ${CMAKE_CURRENT_SOURCE_DIR}/gui/web/${asset})
    endforeach()
    kompou_embed_text(kompou-gui kompou_gui_typescript_js ${CMAKE_CURRENT_SOURCE_DIR}/gui/web/typescript.js WORDS)
    add_dependencies(kompou-gui kompou_cahost)
endif()
