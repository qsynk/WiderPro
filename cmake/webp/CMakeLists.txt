# Keep libwebp's utilities, install rules and Qt autogen out of our packages.
include(FetchContent)
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)
set(BUILD_SHARED_LIBS OFF)
foreach(tool ANIM_UTILS CWEBP DWEBP GIF2WEBP IMG2WEBP VWEBP WEBPINFO LIBWEBPMUX WEBPMUX EXTRAS)
    set(WEBP_BUILD_${tool} OFF)
endforeach()
# A universal binary cannot use the host machine's SIMD detection for both slices.
if(APPLE)
    set(WEBP_ENABLE_SIMD OFF)
    # libwebp 1.6.0 probes -mno-sse2 even with SIMD kernels disabled.
    # The probe compiles an empty main, but x86_64 requires SSE2 for floating
    # point returns. Reject the flag in libwebp's secondary compile check.
    set("FLAG_-mno-sse2" FALSE)
endif()
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
FetchContent_Declare(wp_webp
    URL https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz
    URL_HASH SHA256=e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564
)
FetchContent_MakeAvailable(wp_webp)
set(WP_WEBP_SOURCE_DIR "${wp_webp_SOURCE_DIR}" PARENT_SCOPE)
