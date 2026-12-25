# The page of kompou-gui on macOS / Linux: the root's src/gui/web, embedded
# as the root embeds it, with app.js followed by the OS's file (porting/<os>/common/gui/<os>.js: its settings) and
# porting/common/gui/posix.js (the paths, words, icons and fonts of Windows adapted). Used by <os>/common/Gui.cmake.
#
#   kompou_porting_gui_page(<target> <the OS's .js>)
#
# Also adds the test porting.gui-icons: every glyph of the page's icon font has a drawing in posix.js.
function(kompou_porting_gui_page target os_js)
    set(posix_js "${KOMPOU_PORTING_DIR}/common/gui/posix.js")
    # app.js with the two files appended, written at configure time when any of them changes.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${KOMPOU_ROOT}/src/gui/web/app.js" "${os_js}" "${posix_js}")
    file(READ "${KOMPOU_ROOT}/src/gui/web/app.js" app_text)
    file(READ "${os_js}" os_text)
    file(READ "${posix_js}" posix_text)
    set(app "${CMAKE_CURRENT_BINARY_DIR}/gui/app.js")
    set(old "")
    if(EXISTS "${app}")
        file(READ "${app}" old)
    endif()
    if(NOT old STREQUAL "${app_text}${os_text}${posix_text}")
        file(WRITE "${app}" "${app_text}${os_text}${posix_text}")
    endif()
    foreach(asset index.html style.css app.js codemirror.js completion.js completion-worker.js editor.js previewer.js)
        string(MAKE_C_IDENTIFIER "kompou_gui_${asset}" symbol)
        if(asset STREQUAL "app.js")
            kompou_porting_embed_text(${target} ${symbol} "${app}")
        else()
            kompou_porting_embed_text(${target} ${symbol} "${KOMPOU_ROOT}/src/gui/web/${asset}")
        endif()
    endforeach()
    kompou_porting_embed_text(${target} kompou_gui_typescript_js "${KOMPOU_ROOT}/src/gui/web/typescript.js" WORDS)

    # The page's icons are glyphs of a Windows font: each needs its drawing in posix.js.
    add_test(NAME porting.gui-icons COMMAND ${CMAKE_COMMAND} -DWEB=${KOMPOU_ROOT}/src/gui/web -DPOSIX_JS=${posix_js}
        -P ${KOMPOU_PORTING_DIR}/common/gui/CheckIcons.cmake)
endfunction()
