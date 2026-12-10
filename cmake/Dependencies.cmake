# Third-party dependencies. Kompou depends only on choc (which bundles QuickJS), plus the x86
# WebView2 loader for the 32-bit kompou-gui.exe (below).
include(FetchContent)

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
