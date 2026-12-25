# kompou_embed_text(<target> <symbol> <file> [WORDS])
# Generates a .cpp defining `extern const char <symbol>[]` (NUL-terminated) and
# `extern const unsigned long long <symbol>_size` holding the bytes of <file>.
# WORDS, for files of megabytes: <symbol> is an array of unsigned long long over the same bytes, which takes the
# compiler a fraction of the memory and time.
function(kompou_embed_text target symbol file)
    cmake_parse_arguments(PARSE_ARGV 3 arg "WORDS" "" "")
    set(out "${CMAKE_CURRENT_BINARY_DIR}/embedded/${symbol}.cpp")
    add_custom_command(
        OUTPUT "${out}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${file} -DOUTPUT=${out} -DSYMBOL=${symbol} -DWORDS=${arg_WORDS}
                -P "${PROJECT_SOURCE_DIR}/cmake/EmbedFileScript.cmake"
        DEPENDS "${file}" "${PROJECT_SOURCE_DIR}/cmake/EmbedFileScript.cmake"
        COMMENT "Embedding ${file}"
        VERBATIM)
    target_sources(${target} PRIVATE "${out}")
endfunction()
