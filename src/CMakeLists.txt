configure_file(version.h.in "${CMAKE_CURRENT_BINARY_DIR}/version.h" @ONLY)

# Every .cpp/.h under src/ is part of the app. Modules register their tools and
# panels themselves (see tools/ToolRegistry.h, panels/PanelRegistry.h), so adding
# a feature never requires editing this file.
file(GLOB_RECURSE wp_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)
list(FILTER wp_sources EXCLUDE REGEX "/app/main\\.cpp$")

# Keep Qt Quick includes, defines and deployment optional and local to the presenter.
set(presenter "${CMAKE_CURRENT_SOURCE_DIR}/render/gpu/Presentation.cpp")
list(REMOVE_ITEM wp_sources "${presenter}")
add_library(widerpro_presentation STATIC "${presenter}")
target_link_libraries(widerpro_presentation PRIVATE Qt6::Widgets)
if(WIDERPRO_GPU AND TARGET Qt6::QuickWidgets)
    target_link_libraries(widerpro_presentation PRIVATE Qt6::QuickWidgets)
    target_compile_definitions(widerpro_presentation PRIVATE WP_QUICK)
endif()

# OBJECT library: all object files are linked into the app and the tests,
# so self-registration in anonymous namespaces is never dropped by the linker.
qt_add_library(widerpro_core OBJECT ${wp_sources})
target_link_libraries(widerpro_core INTERFACE widerpro_presentation)
target_include_directories(widerpro_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(widerpro_core PUBLIC Qt6::Widgets Qt6::Svg Qt6::Concurrent Qt6::Sql)
if(WIDERPRO_BUNDLE_WEBP)
    target_link_libraries(widerpro_core INTERFACE webp)
    set_source_files_properties(io/export/AnimatedImage.cpp PROPERTIES
        COMPILE_DEFINITIONS WP_BUNDLED_WEBP
        INCLUDE_DIRECTORIES "${WP_WEBP_SOURCE_DIR}/src")
    if(APPLE)
        set(webp_notices "WiderPro.app/Contents/Resources/licenses/libwebp")
    elseif(WIN32)
        set(webp_notices "licenses/libwebp")
    else()
        set(webp_notices "share/licenses/WiderPro/libwebp")
    endif()
    install(FILES "${WP_WEBP_SOURCE_DIR}/COPYING" "${WP_WEBP_SOURCE_DIR}/PATENTS"
        DESTINATION "${webp_notices}")
endif()
# Notices of the libraries inside the 3D engine.
if(APPLE)
    set(wp_3d_notices "WiderPro.app/Contents/Resources/licenses/3d")
elseif(WIN32)
    set(wp_3d_notices "licenses/3d")
else()
    set(wp_3d_notices "share/licenses/WiderPro/3d")
endif()
install(FILES "${PROJECT_SOURCE_DIR}/rust/crates/wp-3d/NOTICES.txt" DESTINATION "${wp_3d_notices}")
if(MSVC)
    target_compile_options(widerpro_presentation PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
    if(CMAKE_GENERATOR MATCHES "Visual Studio")
        # MSBuild parallelizes projects. Compile the large core project's
        # translation units concurrently too, without multiplying test jobs.
        target_compile_options(widerpro_core PRIVATE /MP3)
    endif()
    target_compile_options(widerpro_core PUBLIC /W3 /permissive- /Zc:__cplusplus /utf-8)
else()
    target_compile_options(widerpro_core PUBLIC -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
endif()

if(WIDERPRO_PCH)
    # Most of the time to compile a file goes into Qt's headers.
    target_precompile_headers(widerpro_core PRIVATE
        <QtWidgets/QtWidgets> <algorithm> <cmath> <functional> <memory> <optional> <vector>)
    # Has definitions of its own, which a shared header cannot follow.
    set_source_files_properties(io/export/AnimatedImage.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
endif()
# The Rust part (rust/). Cargo knows by itself what has to be built again.
find_program(WP_CARGO cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin" REQUIRED)
set(wp_rust_dir "${PROJECT_BINARY_DIR}/rust")
set(wp_rust_name "${CMAKE_STATIC_LIBRARY_PREFIX}widerpro_rs${CMAKE_STATIC_LIBRARY_SUFFIX}")
set(wp_rust_env)
if(APPLE)
    # One library for every architecture asked for, made of one for each.
    set(wp_rust_env ${CMAKE_COMMAND} -E env
        "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    set(arches ${CMAKE_OSX_ARCHITECTURES})
    if(NOT arches)
        set(arches ${CMAKE_SYSTEM_PROCESSOR})
    endif()
    set(wp_rust_args)
    set(wp_rust_parts)
    foreach(arch IN LISTS arches)
        string(REPLACE "arm64" "aarch64" cpu "${arch}")
        list(APPEND wp_rust_args --target ${cpu}-apple-darwin)
        list(APPEND wp_rust_parts "${wp_rust_dir}/${cpu}-apple-darwin/release/${wp_rust_name}")
    endforeach()
    set(wp_rust_lib "${wp_rust_dir}/${wp_rust_name}")
    set(wp_rust_join COMMAND lipo -create ${wp_rust_parts} -output "${wp_rust_lib}")
else()
    if(WIN32 AND CMAKE_GENERATOR_PLATFORM STREQUAL "ARM64")
        set(wp_rust_target aarch64-pc-windows-msvc)
    elseif(WIN32 AND MSVC)
        set(wp_rust_target x86_64-pc-windows-msvc)
    endif()
    if(wp_rust_target)
        set(wp_rust_args --target ${wp_rust_target})
        set(wp_rust_lib "${wp_rust_dir}/${wp_rust_target}/release/${wp_rust_name}")
    else()
        set(wp_rust_args)
        set(wp_rust_lib "${wp_rust_dir}/release/${wp_rust_name}")
    endif()
    set(wp_rust_join)
endif()
add_custom_target(widerpro_rust
    COMMAND ${wp_rust_env} "${WP_CARGO}" build --release --locked -p wp-ffi
        --manifest-path "${PROJECT_SOURCE_DIR}/rust/Cargo.toml" --target-dir "${wp_rust_dir}" ${wp_rust_args}
    ${wp_rust_join}
    BYPRODUCTS "${wp_rust_lib}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/rust"
    USES_TERMINAL
    VERBATIM
)
add_library(widerpro_rs STATIC IMPORTED GLOBAL)
set_target_properties(widerpro_rs PROPERTIES IMPORTED_LOCATION "${wp_rust_lib}")
target_include_directories(widerpro_rs INTERFACE "${PROJECT_SOURCE_DIR}/rust/crates/wp-ffi/include")
add_dependencies(widerpro_rs widerpro_rust)
if(WIN32)
    # What Rust's standard library itself needs.
    target_link_libraries(widerpro_rs INTERFACE kernel32 ntdll userenv ws2_32 dbghelp synchronization)
elseif(UNIX AND NOT APPLE)
    find_package(Threads REQUIRED)
    target_link_libraries(widerpro_rs INTERFACE Threads::Threads ${CMAKE_DL_LIBS} m)
endif()
target_link_libraries(widerpro_core PUBLIC widerpro_rs)
add_dependencies(widerpro_core widerpro_rust)

set(RES_DIR "${PROJECT_SOURCE_DIR}/resources")
file(GLOB_RECURSE wp_icons CONFIGURE_DEPENDS "${RES_DIR}/icons/*.svg" "${RES_DIR}/icons/*.png")
file(GLOB wp_shortcut_presets CONFIGURE_DEPENDS "${RES_DIR}/shortcuts/*.json")
qt_add_resources(widerpro_core "app_icons"
    PREFIX "/"
    BASE "${RES_DIR}"
    FILES ${wp_icons} ${wp_shortcut_presets}
)

set(platform_sources)
if(WIN32)
    configure_file("${RES_DIR}/windows/widerpro.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/widerpro.rc" @ONLY)
    list(APPEND platform_sources "${CMAKE_CURRENT_BINARY_DIR}/widerpro.rc")
elseif(APPLE)
    set(mac_icon "${RES_DIR}/macos/widerpro.icns")
    set_source_files_properties("${mac_icon}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    list(APPEND platform_sources "${mac_icon}")
endif()

qt_add_executable(WiderPro app/main.cpp ${platform_sources})
target_link_libraries(WiderPro PRIVATE widerpro_core)

if(WIDERPRO_CAMERA AND TARGET Qt6::Multimedia)
    target_link_libraries(widerpro_core PRIVATE Qt6::Multimedia)
    if(APPLE)
        # Set the plist in the executable's directory before Qt finalizes
        # the target and selects static Darwin permission plugins.
        # macOS terminates a bundle that requests camera access without a purpose string.
        file(READ "${CMAKE_ROOT}/Modules/MacOSXBundleInfo.plist.in" camera_plist)
        string(REPLACE "</dict>" "<key>NSCameraUsageDescription</key>
    <string>Preview and capture webcam frames into animation cells.</string>
</dict>" camera_plist "${camera_plist}")
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/CameraInfo.plist.in" "${camera_plist}")
        set_property(TARGET WiderPro PROPERTY MACOSX_BUNDLE_INFO_PLIST
            "${CMAKE_CURRENT_BINARY_DIR}/CameraInfo.plist.in")
    endif()
endif()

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

# The Metal device list is a native Objective-C++ API.
if(APPLE)
    enable_language(OBJCXX)
    set_property(TARGET widerpro_core PROPERTY OBJCXX_STANDARD 20)
    target_sources(widerpro_core PRIVATE render/gpu/MetalProbe.mm)
    target_link_libraries(widerpro_core PRIVATE "-framework Metal" "-framework Foundation")
endif()
