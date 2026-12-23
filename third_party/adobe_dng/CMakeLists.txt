# Adobe DNG SDK 1.7.1 build 2802, downloaded from Adobe on 2026-11-25.
# Keep source notices and LICENSE.txt with all redistributions.
find_package(ZLIB REQUIRED)
find_package(JPEG REQUIRED)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static dependencies" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
foreach(feature TOOLS DEVTOOLS BENCHMARK EXAMPLES DOXYGEN MANPAGES JNI SJPEG
                OPENEXR VIEWERS PLUGINS FUZZERS JPEGLI JPEGLI_LIBJPEG)
    set(JPEGXL_ENABLE_${feature} OFF CACHE BOOL "" FORCE)
endforeach()
set(HWY_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(HWY_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(HWY_ENABLE_CONTRIB OFF CACHE BOOL "" FORCE)
add_subdirectory(libjxl EXCLUDE_FROM_ALL)
file(GLOB sdk_sources CONFIGURE_DEPENDS source/*.cpp)
list(FILTER sdk_sources EXCLUDE REGEX "dng_(validate|xmp_sdk|update_meta)\\.cpp$")
add_library(trichrome_adobe_dng STATIC ${sdk_sources})
target_include_directories(trichrome_adobe_dng PUBLIC source)
target_compile_definitions(trichrome_adobe_dng PUBLIC
    qDNGUseXMP=0 qDNGXMPFiles=0 qDNGXMPDocOps=0 qDNGUseLibJPEG=1
    qDNGSupportVC5=0 qDNGAVXSupport=0 qDNGExperimental=0 qDNGValidate=0
    qDNGThreadSafe=1)
if(WIN32)
    target_compile_definitions(trichrome_adobe_dng PUBLIC qWinOS=1 NOMINMAX)
elseif(APPLE)
    target_compile_definitions(trichrome_adobe_dng PUBLIC qMacOS=1)
    find_library(DNG_CORE_SERVICES CoreServices REQUIRED)
    # dng_date_time uses CFCalendar and CFTimeZone directly.
    # Link the framework even for test executables without AppKit.
    find_library(DNG_CORE_FOUNDATION CoreFoundation REQUIRED)
    target_link_libraries(trichrome_adobe_dng PUBLIC
        "${DNG_CORE_SERVICES}" "${DNG_CORE_FOUNDATION}")
else()
    target_compile_definitions(trichrome_adobe_dng PUBLIC qLinux=1)
endif()
target_link_libraries(trichrome_adobe_dng PUBLIC ZLIB::ZLIB JPEG::JPEG jxl jxl_threads)
