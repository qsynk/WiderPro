find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_executable(tst_mainwindow tst_mainwindow.cpp)
target_link_libraries(tst_mainwindow PRIVATE widerpro_core Qt6::Test)

add_test(NAME tst_mainwindow COMMAND tst_mainwindow)

# Run without a display, so tests work on CI machines too.
set_tests_properties(tst_mainwindow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
if(WIN32)
    # Let the test find Qt's DLLs without deploying them.
    set_tests_properties(tst_mainwindow PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()
