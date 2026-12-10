# kompou-gui on Linux (Phase 6): the root's Editor and Previewer in a GTK 3
# window with WebKitGTK (choc::ui::WebView, as on Windows with WebView2).
#
# WebKitGTK is the distribution's shared library, as WKWebView is macOS's and WebView2 Windows' (decided 2026-12-10):
# kompou-gui links GTK 3 and webkit2gtk-4.1 (the API choc uses) and needs their packages at run time
# (Debian / Ubuntu: libwebkit2gtk-4.1-0; Fedora: webkit2gtk4.1). It is built with the rust backend only: the gnome
# backend brings its own GLib, which would meet the system's that GTK loads (Porting.cmake does not call this there).
#
# - The root's gui/GuiApp.cpp is compiled unchanged, with porting/common/src/gui/SystemWebView.h included first (its
#   WebView2 check answers for the system's web view). gui/Native.cpp and gui/main.cpp are replaced
#   (src/gui/Native.cpp with GTK and GIO, src/gui/main.cpp); RootSources.cmake records them.
# - The page is the root's src/gui/web, embedded as the root embeds it, with gui/linux.js (its settings) and
#   porting/common/gui/posix.js (paths, words, icons, fonts) appended to app.js (GuiPage.cmake).
# - The icon: the root's src/res/kompou.ico, embedded (the window's icon), and its PNGs, written by the tool
#   kompou_ico_png (gui/IcoPng.cpp) for the desktop file.
# - `cmake --install` puts bin/kompou-gui, share/applications/kompou-gui.desktop and
#   share/icons/hicolor/<size>/apps/kompou-gui.png under the prefix (~/.local or /usr/local: the desktop finds them).
function(kompou_porting_gui)
    set(dir "${KOMPOU_PORTING_DIR}/linux/common")

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(KOMPOU_GTK IMPORTED_TARGET gtk+-3.0 webkit2gtk-4.1)
    if(NOT KOMPOU_GTK_FOUND)
        message(FATAL_ERROR
            "kompou-gui needs the development files of GTK 3 and WebKitGTK 4.1 (pkg-config: gtk+-3.0, webkit2gtk-4.1). "
            "Install them (Debian / Ubuntu: libgtk-3-dev libwebkit2gtk-4.1-dev; Fedora: gtk3-devel webkit2gtk4.1-devel; "
            "Arch: gtk3 webkit2gtk-4.1), or configure with -DKOMPOU_BUILD_GUI=OFF to build kompou alone.")
    endif()
    message(STATUS "kompou-gui: GTK ${KOMPOU_GTK_gtk+-3.0_VERSION}, WebKitGTK ${KOMPOU_GTK_webkit2gtk-4.1_VERSION}")

    kompou_porting_sources(GUI gui_sources)
    add_executable(kompou-gui ${gui_sources} "${dir}/src/gui/MessageBox.cpp")
    target_link_libraries(kompou-gui PRIVATE kompou_lib PkgConfig::KOMPOU_GTK)
    target_include_directories(kompou-gui PRIVATE "${dir}/src/gui")
    set_source_files_properties("${KOMPOU_ROOT}/src/gui/GuiApp.cpp" PROPERTIES
        COMPILE_OPTIONS "-include;${KOMPOU_PORTING_DIR}/common/src/gui/SystemWebView.h")
    set_source_files_properties("${dir}/src/gui/Native.cpp" "${dir}/src/gui/main.cpp" "${dir}/src/gui/MessageBox.cpp"
        PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
    kompou_porting_embed_text(kompou-gui kompou_gui_icon_ico "${KOMPOU_ROOT}/src/res/kompou.ico")

    # The page: the root's files; app.js with gui/linux.js and posix.js appended. The test porting.gui-icons.
    kompou_porting_gui_page(kompou-gui "${dir}/gui/linux.js")

    # The desktop file's icons: the sizes of the hicolor theme that the ICO has.
    set(sizes 16 24 32 48 64 256)
    add_executable(kompou_ico_png "${dir}/gui/IcoPng.cpp")
    target_include_directories(kompou_ico_png PRIVATE "${dir}/src/gui")
    set(icons_dir "${CMAKE_CURRENT_BINARY_DIR}/gui/icons")
    set(icons "")
    foreach(size IN LISTS sizes)
        list(APPEND icons "${icons_dir}/${size}.png")
    endforeach()
    add_custom_command(OUTPUT ${icons}
        COMMAND ${CMAKE_COMMAND} -E make_directory "${icons_dir}"
        COMMAND kompou_ico_png "${KOMPOU_ROOT}/src/res/kompou.ico" "${icons_dir}" ${sizes}
        DEPENDS kompou_ico_png "${KOMPOU_ROOT}/src/res/kompou.ico"
        COMMENT "kompou-gui: the icons of the desktop file from src/res/kompou.ico"
        VERBATIM)
    add_custom_target(kompou_gui_icons ALL DEPENDS ${icons})

    install(TARGETS kompou-gui RUNTIME DESTINATION bin)
    install(FILES "${dir}/gui/kompou-gui.desktop" DESTINATION share/applications)
    foreach(size IN LISTS sizes)
        install(FILES "${icons_dir}/${size}.png" DESTINATION "share/icons/hicolor/${size}x${size}/apps"
            RENAME kompou-gui.png)
    endforeach()
endfunction()
