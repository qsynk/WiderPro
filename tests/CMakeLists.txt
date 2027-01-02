find_package(Qt6 REQUIRED COMPONENTS Test)

# One precompiled header for all tests: they have the same definitions.
if(WIDERPRO_PCH)
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/pch.cpp" CONTENT "// Only carries the header\n")
    add_library(widerpro_test_pch OBJECT "${CMAKE_CURRENT_BINARY_DIR}/pch.cpp")
    target_link_libraries(widerpro_test_pch PRIVATE widerpro_core Qt6::Test)
    target_precompile_headers(widerpro_test_pch PRIVATE
        <QtWidgets/QtWidgets> <QtTest/QtTest> <algorithm> <cmath> <functional> <memory> <optional> <vector>)
endif()

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-logs")
# One executable per tests/tst_*.cpp file.
file(GLOB test_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp")
# Without a display Windows has no fonts at all, only boxes, which are wider than
# letters: no panel would fit. The tests get one of the system's.
set(test_fonts "")
if(WIN32)
    file(TO_CMAKE_PATH "$ENV{WINDIR}/Fonts/arial.ttf" system_font)
    if(EXISTS "${system_font}")
        set(test_fonts "${CMAKE_BINARY_DIR}/test-fonts")
        file(COPY "${system_font}" DESTINATION "${test_fonts}")
    endif()
endif()
foreach(src IN LISTS test_sources)
    get_filename_component(name "${src}" NAME_WE)
    qt_add_executable(${name} "${src}")
    target_link_libraries(${name} PRIVATE widerpro_core Qt6::Test)
    if(WIDERPRO_PCH)
        target_precompile_headers(${name} REUSE_FROM widerpro_test_pch)
    endif()
    if(UNIX AND NOT APPLE AND CMAKE_BUILD_TYPE STREQUAL "Release")
        # The library's line numbers take 30 MB in each of the many tests: the
        # CI machines ran out of space. Function names stay.
        target_link_options(${name} PRIVATE -Wl,--strip-debug)
    endif()
    if(WIN32)
        # Without a console the results are not seen anywhere: keep them in a
        # file, which the CI prints when a test fails.
        add_test(NAME ${name} COMMAND ${name} -o "${CMAKE_BINARY_DIR}/test-logs/${name}.txt,txt")
    else()
        add_test(NAME ${name} COMMAND ${name})
    endif()
    # Run without a display, so tests work on CI machines too, and with
    # settings of their own that no other test changes.
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;WIDERPRO_TEST_SETTINGS=1")
    if(test_fonts)
        set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT "QT_QPA_FONTDIR=${test_fonts}")
    endif()
    if(WIN32)
        # Let the test find Qt's DLLs without deploying them.
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endforeach()
