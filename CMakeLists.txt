cmake_minimum_required(VERSION 3.22)

project(WiderPro
    VERSION 0.1.0
    DESCRIPTION "WiderPro cross-platform desktop application"
    HOMEPAGE_URL "https://github.com/qsynk/WiderPro"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(WIDERPRO_PCH "Precompile the Qt headers: builds are much faster" ON)
option(WIDERPRO_BUILD_TESTS "Build the unit tests" ON)
option(WIDERPRO_DEPLOY "Bundle the Qt runtime into the install tree (Windows and macOS)" OFF)

# Windows: put the .exe and Qt's DLLs at the top of the install folder so the
# zip is easy to use. Must be a cache entry set before GNUInstallDirs runs,
# because Qt's deploy step reads it from the cache.
if(WIN32)
    set(CMAKE_INSTALL_BINDIR "." CACHE STRING "Executable install folder, relative to the prefix")
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Svg Concurrent Sql Network)
qt_standard_project_setup()

# Lets CI and packaging scripts read the version without parsing this file.
file(WRITE "${CMAKE_BINARY_DIR}/version.txt" "${PROJECT_VERSION}")

option(WIDERPRO_BUNDLE_WEBP "Build the pinned static WebP codec for distribution" ${WIDERPRO_DEPLOY})
if(WIDERPRO_BUNDLE_WEBP)
    enable_language(C)
    add_subdirectory(cmake/webp EXCLUDE_FROM_ALL)
endif()

option(WIDERPRO_CAMERA "Enable webcam capture when Qt Multimedia 6.8+ is available" ON)
if(WIDERPRO_CAMERA AND Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
    find_package(Qt6Multimedia QUIET)
endif()

option(WIDERPRO_GPU "Enable the optional Qt Quick canvas" ON)
if(WIDERPRO_GPU AND Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
    find_package(Qt6QuickWidgets 6.8 QUIET)
endif()

add_subdirectory(src)

if(WIDERPRO_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

target_link_libraries(widerpro_core PRIVATE Qt6::Network)
add_executable(widerpro-mcp mcp/main.cpp)
target_link_libraries(widerpro-mcp PRIVATE Qt6::Core Qt6::Network)
add_dependencies(WiderPro widerpro-mcp)
if(APPLE)
    set_target_properties(widerpro-mcp PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
    install(TARGETS widerpro-mcp RUNTIME DESTINATION "WiderPro.app/Contents/MacOS")
    add_custom_target(mcp_bundle ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:widerpro-mcp>" "$<TARGET_FILE_DIR:WiderPro>/widerpro-mcp"
        DEPENDS WiderPro widerpro-mcp)
else()
    set_target_properties(widerpro-mcp PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/src")
    install(TARGETS widerpro-mcp RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(TARGET tst_agent_mcp)
    # Run the settings test next to the real adapter, as in a packaged install.
    set_target_properties(tst_agent_mcp PROPERTIES MACOSX_BUNDLE FALSE
        RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:widerpro-mcp>")
    add_dependencies(tst_agent_mcp widerpro-mcp)
endif()
