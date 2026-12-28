# Third-party dependencies. Kompou depends on choc (which bundles QuickJS), plus the x86 WebView2
# loader for the 32-bit kompou-gui.exe (below); with KOMPOU_MACOS_TARGETS, also on miniz (deflate
# and CRC-32 for the macOS package formats).
include(FetchContent)

# The name of KOMPOU_MACOS_TARGETS until v1.2.0. An error, so that a build that turns the targets on or off with it is not
# ignored (the root and porting/ both include this file).
if(DEFINED KOMPOU_EXPERIMENTAL_MACOS)
    message(FATAL_ERROR "KOMPOU_EXPERIMENTAL_MACOS is KOMPOU_MACOS_TARGETS now, and ON by default. Use the new name; in a "
                        "build tree configured before, also remove the old one: cmake -UKOMPOU_EXPERIMENTAL_MACOS <build tree>")
endif()

# The commit and the SHA-256 of its archive go together: the build fails when the download differs.
# After changing the commit, put the new archive's hash here
# (`cmake -E sha256sum` on build/<arch>/_deps/choc_src-subbuild/.../<commit>.tar.gz).
set(KOMPOU_CHOC_COMMIT 8af031c2ba4f5723f4b0a5ca14e0b4984af15b0e)
set(KOMPOU_CHOC_SHA256 930607066e0120438e6452d6caac21f886bf0289ae6db4717b3ce892e4d09b8a)

FetchContent_Declare(choc_src
    URL https://github.com/Tracktion/choc/archive/${KOMPOU_CHOC_COMMIT}.tar.gz
    URL_HASH SHA256=${KOMPOU_CHOC_SHA256}
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add-subdirectory)  # header-only: do not build choc's own tests
FetchContent_MakeAvailable(choc_src)

add_library(choc INTERFACE)
target_include_directories(choc SYSTEM INTERFACE ${choc_src_SOURCE_DIR})
set(KOMPOU_CHOC_DIR ${choc_src_SOURCE_DIR} CACHE INTERNAL "")

# miniz: zlib-compatible deflate / inflate and CRC-32, for the macOS and Linux package writers (src/pkg,
# src/dmg, src/linuxpkg: gzip payloads, the zlib-compressed xar table of contents, UDZO chunks), downloaded and
# built only with the macOS or the Linux targets (KOMPOU_MACOS_TARGETS, KOMPOU_LINUX_TARGETS). The release zip holds
# the amalgamated miniz.c / miniz.h. Version and hash go together, as for choc. The archive (ZIP)
# API, stdio and time are left out; the zlib names (crc32, compress, ...) are left out too, so that
# miniz cannot clash with a zlib that another library brings (the gnome backend).
set(KOMPOU_MINIZ_VERSION 3.1.2)
set(KOMPOU_MINIZ_SHA256 f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a)

if(KOMPOU_MACOS_TARGETS OR KOMPOU_LINUX_TARGETS)
    FetchContent_Declare(miniz_src
        URL https://github.com/richgel999/miniz/releases/download/${KOMPOU_MINIZ_VERSION}/miniz-${KOMPOU_MINIZ_VERSION}.zip
        URL_HASH SHA256=${KOMPOU_MINIZ_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR do-not-add-subdirectory)  # the amalgamated files: built below
    FetchContent_MakeAvailable(miniz_src)

    add_library(kompou_miniz STATIC ${miniz_src_SOURCE_DIR}/miniz.c)
    target_include_directories(kompou_miniz SYSTEM PUBLIC ${miniz_src_SOURCE_DIR})
    target_compile_definitions(kompou_miniz PUBLIC
        MINIZ_NO_ARCHIVE_APIS MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
    target_compile_options(kompou_miniz PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
    set(KOMPOU_MINIZ_DIR ${miniz_src_SOURCE_DIR} CACHE INTERNAL "")
endif()

# The WebView2 SDK, for one file: the x86 WebView2Loader.dll. choc embeds the loader for x64 and
# ARM64 only, so the 32-bit kompou-gui.exe embeds this one itself (src/CMakeLists.txt,
# src/gui/WebView2Loader.cpp). Same version as the loader inside choc. Only downloaded by the x86
# tree when it builds the GUI.
set(KOMPOU_WEBVIEW2_VERSION 1.0.2365.46)
FetchContent_Declare(webview2_sdk
    URL https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/${KOMPOU_WEBVIEW2_VERSION}
    URL_HASH SHA256=1b0146d842344b8462520fb38ad8eff46e52031c19b955376c227bec619faefd
    DOWNLOAD_NAME microsoft.web.webview2.${KOMPOU_WEBVIEW2_VERSION}.zip  # a .nupkg is a zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add-subdirectory)
