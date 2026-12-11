# Checks for the CMake script tests: check(<name> <actual> <expected>)
# reports one, and check_done() fails the script if any failed.
set(fails 0)

macro(check name actual expected)
    if("${actual}" STREQUAL "${expected}")
        message("ok   ${name}")
    else()
        message("FAIL ${name}: [${actual}], not [${expected}]")
        math(EXPR fails "${fails} + 1")
    endif()
endmacro()

macro(check_done)
    if(fails)
        message(FATAL_ERROR "${fails} failed")
    endif()
endmacro()
