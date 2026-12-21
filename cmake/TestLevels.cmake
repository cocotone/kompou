# The test levels: `ctest -L minimum` runs the minimum tests, plain `ctest` all of them (the full level).
#
#   kompou_label_minimum_tests(<list file>)
#
# Call it at the end of a directory that adds tests (tests/CMakeLists.txt; porting/common/tests/CMakeLists.txt). Each
# line of <list file> (tests/minimum-tests.txt) is a regular expression for whole test names; the tests of this
# directory that match get the label "minimum", and so do the tests they DEPENDS on, transitively: ctest -L would run
# them without the tests that build their packages otherwise. (FIXTURES_REQUIRED needs nothing: ctest adds the setup
# tests itself.) Lines that are empty or start with # are skipped.
#
# The test workflow (.github/workflows/test.yml, level minimum), scripts/test.sh and scripts\test.bat run the
# minimum tests with `ctest -L minimum`; the full level runs every test.
function(kompou_label_minimum_tests list_file)
    file(STRINGS "${list_file}" lines)
    set(patterns "")
    foreach(line IN LISTS lines)
        string(STRIP "${line}" line)
        if(line STREQUAL "" OR line MATCHES "^#")
            continue()
        endif()
        list(APPEND patterns "${line}")
    endforeach()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${list_file}")

    get_property(all DIRECTORY PROPERTY TESTS)
    set(chosen "")
    foreach(test IN LISTS all)
        foreach(pattern IN LISTS patterns)
            if(test MATCHES "^(${pattern})$")
                list(APPEND chosen "${test}")
                break()
            endif()
        endforeach()
    endforeach()

    # The tests they depend on, until nothing is added.
    set(pending "${chosen}")
    while(pending)
        list(POP_FRONT pending test)
        get_test_property("${test}" DEPENDS depends)
        if(NOT depends)
            continue()
        endif()
        foreach(dep IN LISTS depends)
            if(dep IN_LIST all AND NOT dep IN_LIST chosen)
                list(APPEND chosen "${dep}")
                list(APPEND pending "${dep}")
            endif()
        endforeach()
    endwhile()

    foreach(test IN LISTS chosen)
        set_property(TEST "${test}" APPEND PROPERTY LABELS minimum)
    endforeach()
    list(LENGTH chosen chosen_count)
    list(LENGTH all all_count)
    message(STATUS "tests: ${chosen_count} of ${all_count} labeled minimum (${list_file})")
endfunction()
