configure_file(version.h.in "${CMAKE_CURRENT_BINARY_DIR}/version.h" @ONLY)

# Application code lives in a library so the tests can use it too.
qt_add_library(widerpro_core STATIC
    MainWindow.cpp
    MainWindow.h
)
target_include_directories(widerpro_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(widerpro_core PUBLIC Qt6::Widgets)

set(RES_DIR "${PROJECT_SOURCE_DIR}/resources")
set(platform_sources)

if(WIN32)
    configure_file("${RES_DIR}/windows/widerpro.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/widerpro.rc" @ONLY)
    list(APPEND platform_sources "${CMAKE_CURRENT_BINARY_DIR}/widerpro.rc")
elseif(APPLE)
    set(mac_icon "${RES_DIR}/macos/widerpro.icns")
    set_source_files_properties("${mac_icon}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    list(APPEND platform_sources "${mac_icon}")
endif()

qt_add_executable(WiderPro main.cpp ${platform_sources})
target_link_libraries(WiderPro PRIVATE widerpro_core)

qt_add_resources(WiderPro "app_icons"
    PREFIX "/icons"
    BASE "${RES_DIR}/icons"
    FILES "${RES_DIR}/icons/widerpro.png"
)

set_target_properties(WiderPro PROPERTIES
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "WiderPro"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.qsynk.widerpro"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE "widerpro.icns"
)

# ---- Install / packaging -------------------------------------------------
install(TARGETS WiderPro
    BUNDLE  DESTINATION .
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

if(UNIX AND NOT APPLE)
    install(FILES "${RES_DIR}/linux/widerpro.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
    install(FILES "${RES_DIR}/icons/widerpro.svg"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
    install(FILES "${RES_DIR}/icons/widerpro.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps")
endif()

# Windows and macOS: copy Qt's libraries and plugins next to the app
# (windeployqt / macdeployqt). Linux bundling is done by linuxdeploy in CI.
if(WIDERPRO_DEPLOY AND (WIN32 OR APPLE))
    qt_generate_deploy_app_script(
        TARGET WiderPro
        OUTPUT_SCRIPT deploy_script
        NO_TRANSLATIONS
        NO_COMPILER_RUNTIME
    )
    install(SCRIPT "${deploy_script}")

    if(WIN32)
        # Ship the Microsoft C++ runtime DLLs so users don't need to install it.
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION "${CMAKE_INSTALL_BINDIR}")
        include(InstallRequiredSystemLibraries)
    endif()
endif()
