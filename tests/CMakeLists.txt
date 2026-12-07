find_package(Qt6 REQUIRED COMPONENTS Test)

# One executable per tests/tst_*.cpp file.
file(GLOB test_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp")
foreach(src IN LISTS test_sources)
    get_filename_component(name "${src}" NAME_WE)
    qt_add_executable(${name} "${src}")
    target_link_libraries(${name} PRIVATE widerpro_core Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    # Run without a display, so tests work on CI machines too.
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(WIN32)
        # Let the test find Qt's DLLs without deploying them.
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endforeach()
