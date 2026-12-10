# kompou-gui on macOS (Phase 6): kompou-gui.app, the root's Editor and
# Previewer in a WKWebView window (choc::ui::WebView, as on Windows with WebView2).
#
# - The root's gui/GuiApp.cpp is compiled unchanged, with porting/common/src/gui/SystemWebView.h included first (its
#   WebView2 check answers for the system's web view). gui/Native.cpp and gui/main.cpp are replaced
#   (src/gui/Native.mm with AppKit, src/gui/main.cpp); RootSources.cmake records them.
# - The page is the root's src/gui/web, embedded as the root embeds it, with gui/macos.js (its settings, Command for
#   Ctrl) and porting/common/gui/posix.js (paths, words, icons, fonts) appended to app.js (GuiPage.cmake).
# - The bundle: Contents/MacOS/kompou-gui, Info.plist (gui/Info.plist.in), the icon made from the root's
#   src/res/kompou.ico (sips). `cmake --install` puts kompou-gui.app next to bin/ and lib/; the gnome backend's
#   libraries go to Contents/Frameworks (kompou_backend_install); the installed bundle is signed ad hoc.
function(kompou_porting_gui)
    set(dir "${KOMPOU_PORTING_DIR}/macos/common")
    kompou_porting_sources(GUI gui_sources)

    set(icon "${CMAKE_CURRENT_BINARY_DIR}/gui/kompou.icns")
    add_custom_command(OUTPUT "${icon}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/gui"
        COMMAND sips -s format icns "${KOMPOU_ROOT}/src/res/kompou.ico" --out "${icon}" > /dev/null
        DEPENDS "${KOMPOU_ROOT}/src/res/kompou.ico"
        COMMENT "kompou-gui: the icon from src/res/kompou.ico")
    set_source_files_properties("${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

    add_executable(kompou-gui MACOSX_BUNDLE ${gui_sources} "${dir}/src/gui/MessageBox.cpp" "${icon}")
    target_link_libraries(kompou-gui PRIVATE kompou_lib "-framework AppKit" "-framework WebKit"
        "-framework UniformTypeIdentifiers")
    target_include_directories(kompou-gui PRIVATE "${dir}/src/gui")
    # GuiApp.cpp: SystemWebView.h first; BOOL is the Objective-C runtime's there (winapi_base.h).
    set_source_files_properties("${KOMPOU_ROOT}/src/gui/GuiApp.cpp" PROPERTIES
        COMPILE_OPTIONS "-include;${KOMPOU_PORTING_DIR}/common/src/gui/SystemWebView.h"
        COMPILE_DEFINITIONS WINAPI_BOOL_FROM_OBJC)
    set_source_files_properties("${dir}/src/gui/Native.mm" PROPERTIES COMPILE_OPTIONS "-fobjc-arc;-Wall;-Wextra")
    set_source_files_properties("${dir}/src/gui/main.cpp" "${dir}/src/gui/MessageBox.cpp" PROPERTIES
        COMPILE_OPTIONS "-Wall;-Wextra")
    # LSMinimumSystemVersion: the deployment target (the rust entry sets 11.0), else the SDK's macOS.
    if(CMAKE_OSX_DEPLOYMENT_TARGET)
        set(KOMPOU_GUI_MINIMUM_SYSTEM "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else()
        execute_process(COMMAND xcrun --show-sdk-version OUTPUT_VARIABLE KOMPOU_GUI_MINIMUM_SYSTEM
            OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    endif()
    configure_file("${dir}/gui/Info.plist.in" "${CMAKE_CURRENT_BINARY_DIR}/gui/Info.plist.in" @ONLY)
    set_target_properties(kompou-gui PROPERTIES
        OUTPUT_NAME kompou-gui
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/gui/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")

    # The page: the root's files; app.js with gui/macos.js and posix.js appended. The test porting.gui-icons.
    kompou_porting_gui_page(kompou-gui "${dir}/gui/macos.js")

    install(TARGETS kompou-gui BUNDLE DESTINATION .)
    if(COMMAND kompou_backend_install)
        kompou_backend_install(kompou-gui "kompou-gui.app/Contents/MacOS/kompou-gui" "kompou-gui.app/Contents/Frameworks"
            "@executable_path/../Frameworks")
    endif()
    # The linker signs the executable alone (ad hoc), which `codesign --verify` rejects once the bundle has its
    # Info.plist and icon: sign the installed bundle (ad hoc; a Developer ID signature belongs to the release).
    install(CODE "
        execute_process(COMMAND codesign --force --sign - \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/kompou-gui.app\"
            COMMAND_ERROR_IS_FATAL ANY)")
endfunction()
