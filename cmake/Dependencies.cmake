# Third-party dependencies. Kompou depends on choc (which bundles QuickJS), plus the x86 WebView2
# loader for the 32-bit kompou-gui.exe (below); with KOMPOU_MACOS_TARGETS or KOMPOU_LINUX_TARGETS, also on miniz (deflate
# and CRC-32 for the package formats); with KOMPOU_LINUX_TARGETS, also on XZ Embedded and the decoder of zstd (to read packages).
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

# XZ Embedded and the decoder of zstd, for `kompou import` and `kompou diff` of .deb and .rpm files (src/linuxpkg/Unpack.cpp): the
# tools of the distributions compress with xz and zstd. Downloaded and built only with KOMPOU_LINUX_TARGETS. Kompou does not write these formats.
# Commit or version and hash go together, as for choc.
set(KOMPOU_XZ_EMBEDDED_COMMIT ae63ae3a36ed01724674e8f3d750dc47bf125410)  # the tag v2024-12-30
set(KOMPOU_XZ_EMBEDDED_SHA256 2dd3ad60d2a1c3fe39948bf977ddb977bc84bb92cc5f3b20b0dcae8faa619703)
set(KOMPOU_ZSTD_VERSION 1.6.0)  # not older: CVE-2026-124851, in the decompression of damaged data
set(KOMPOU_ZSTD_SHA256 2ba599ae2a257976278e7e71e998433a387bfd18aa7b78678229fd5d84f5e9b8)

if(KOMPOU_LINUX_TARGETS)
    FetchContent_Declare(xz_embedded_src
        URL https://github.com/tukaani-project/xz-embedded/archive/${KOMPOU_XZ_EMBEDDED_COMMIT}.tar.gz
        URL_HASH SHA256=${KOMPOU_XZ_EMBEDDED_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR do-not-add-subdirectory)  # it has no CMakeLists.txt
    FetchContent_MakeAvailable(xz_embedded_src)

    set(_xz ${xz_embedded_src_SOURCE_DIR}/linux/lib/xz)
    add_library(kompou_xz STATIC ${_xz}/xz_crc32.c ${_xz}/xz_crc64.c ${_xz}/xz_sha256.c ${_xz}/xz_dec_lzma2.c ${_xz}/xz_dec_stream.c)
    target_include_directories(kompou_xz SYSTEM PUBLIC ${xz_embedded_src_SOURCE_DIR}/linux/include/linux
                                                PRIVATE ${xz_embedded_src_SOURCE_DIR}/userspace)  # xz_config.h
    # Pieces of any size, streams after one another, and the checks of dpkg-deb (CRC-64) and rpmbuild (SHA-256). No filters for the code
    # of a processor: these tools do not use them.
    target_compile_definitions(kompou_xz PUBLIC XZ_USE_CRC64 XZ_DEC_CONCATENATED PRIVATE XZ_DEC_DYNALLOC XZ_USE_SHA256)
    target_compile_options(kompou_xz PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)

    # Only the parts below are taken out of the archive: its tests have symbolic links, which only some users of Windows can make.
    FetchContent_Declare(zstd_src
        URL https://github.com/facebook/zstd/releases/download/v${KOMPOU_ZSTD_VERSION}/zstd-${KOMPOU_ZSTD_VERSION}.tar.gz
        URL_HASH SHA256=${KOMPOU_ZSTD_SHA256}
        DOWNLOAD_NO_EXTRACT TRUE
        DOWNLOAD_NAME zstd-${KOMPOU_ZSTD_VERSION}.tar.gz
        DOWNLOAD_DIR ${CMAKE_BINARY_DIR}/_deps/zstd_src-download
        SOURCE_SUBDIR do-not-add-subdirectory)
    FetchContent_MakeAvailable(zstd_src)
    set(_zstd ${zstd_src_SOURCE_DIR}/lib)  # with FETCHCONTENT_SOURCE_DIR_ZSTD_SRC: a folder with the sources
    if(NOT EXISTS ${_zstd}/zstd.h)
        set(_zstd ${zstd_src_SOURCE_DIR}/zstd-${KOMPOU_ZSTD_VERSION}/lib)
        if(NOT EXISTS ${_zstd}/zstd.h)
            file(ARCHIVE_EXTRACT INPUT ${CMAKE_BINARY_DIR}/_deps/zstd_src-download/zstd-${KOMPOU_ZSTD_VERSION}.tar.gz
                 DESTINATION ${zstd_src_SOURCE_DIR} PATTERNS "*/LICENSE" "*/lib/common/*" "*/lib/decompress/*" "*/lib/zstd*.h")
        endif()
    endif()
    add_library(kompou_zstd STATIC
        ${_zstd}/common/debug.c ${_zstd}/common/entropy_common.c ${_zstd}/common/error_private.c ${_zstd}/common/fse_decompress.c
        ${_zstd}/common/xxhash.c ${_zstd}/common/zstd_common.c ${_zstd}/decompress/huf_decompress.c ${_zstd}/decompress/zstd_ddict.c
        ${_zstd}/decompress/zstd_decompress.c ${_zstd}/decompress/zstd_decompress_block.c)
    target_include_directories(kompou_zstd SYSTEM PUBLIC ${_zstd})
    # Hidden, so that a zstd that another library brings (the gnome backend) does not call this one. No assembly: MSVC cannot build it.
    target_compile_definitions(kompou_zstd PRIVATE ZSTD_LEGACY_SUPPORT=0 ZSTD_DISABLE_ASM=1 ZSTD_TRACE=0 ZSTDLIB_VISIBLE= ZSTDERRORLIB_VISIBLE=)
    set_target_properties(kompou_zstd kompou_xz PROPERTIES C_VISIBILITY_PRESET hidden)
    target_compile_options(kompou_zstd PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/W0,-w>)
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
