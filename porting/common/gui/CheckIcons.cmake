# porting.gui-icons: every glyph of the icon font (Segoe Fluent Icons) that the root's page uses, as an HTML entity
# (&#xE838;), a CSS escape (content: "\E946") or a JavaScript escape (), has a drawing in porting/common/gui/posix.js
# (its ICONS, "    E838: "). macOS and Linux have no such font, so a glyph without a drawing shows as an empty box.
#   cmake -DWEB=<root>/src/gui/web -DPOSIX_JS=<porting>/common/gui/posix.js -P CheckIcons.cmake
cmake_minimum_required(VERSION 3.25)  # policies for a script (IN_LIST needs CMP0057 on CMake 3.x)
file(READ "${POSIX_JS}" js)
string(REGEX MATCHALL "\n    [EF][0-9A-F][0-9A-F][0-9A-F]:" drawn "${js}")
string(REGEX REPLACE "[\n :]" "" drawn "${drawn}")
list(LENGTH drawn drawn_count)
if(drawn_count EQUAL 0)
    message(FATAL_ERROR "${POSIX_JS}: no ICONS found")
endif()

# (The entity's ";" is left out of the match: CMake would take it for a list separator.)
# The page's own files: codemirror.js and typescript.js (bundled by tools/bundle-codemirror.mjs and
# tools/bundle-typescript.mjs) draw no icons with the font.
file(GLOB sources "${WEB}/*.html" "${WEB}/*.js" "${WEB}/*.css")
list(FILTER sources EXCLUDE REGEX "/(codemirror|typescript)\\.js$")
set(missing "")
set(used "")
foreach(source IN LISTS sources)
    file(READ "${source}" text)
    # The private use area, U+E000 to U+F8FF, where the font's glyphs are.
    string(REGEX MATCHALL "&#x([Ee][0-9A-Fa-f]|[Ff][0-8])[0-9A-Fa-f][0-9A-Fa-f]|\\\\[uU]?([Ee][0-9A-Fa-f]|[Ff][0-8])[0-9A-Fa-f][0-9A-Fa-f]" found "${text}")
    foreach(f IN LISTS found)
        string(REGEX REPLACE "^(&#x|\\\\[uU]?)" "" code "${f}")
        string(TOUPPER "${code}" code)
        list(APPEND used "${code}")
        if(NOT code IN_LIST drawn)
            get_filename_component(name "${source}" NAME)
            list(APPEND missing "U+${code} (${name})")
        endif()
    endforeach()
endforeach()
list(REMOVE_DUPLICATES used)
list(REMOVE_DUPLICATES missing)
list(LENGTH used used_count)
if(missing)
    list(JOIN missing ", " missing)
    message(FATAL_ERROR "icons of the page without a drawing in porting/common/gui/posix.js: ${missing}")
endif()
message(STATUS "the page's ${used_count} icons all have a drawing (${drawn_count} in porting/common/gui/posix.js)")
