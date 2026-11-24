cmake_minimum_required(VERSION 3.16)

project(muse VERSION 0.3.1 LANGUAGES CXX)
include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

add_subdirectory(3rdparty/fftw3)
include(cmake/DetectMsvcIncludes.cmake)
add_library(spectrum_vorbis STATIC 3rdparty/stb_vorbis/stb_vorbis_impl.cpp)
target_compile_definitions(spectrum_vorbis PRIVATE _CRT_SECURE_NO_WARNINGS)
set_target_properties(spectrum_vorbis PROPERTIES FOLDER "3rdparty")

set_target_properties(fftw3 PROPERTIES FOLDER "3rdparty")
foreach(optimized_target IN ITEMS spectrum_vorbis fftw3)
    target_compile_options(${optimized_target} PRIVATE "$<$<CONFIG:Release>:/Oi;/Ot;/GF;/Gy;/Gw;/fp:precise>")
endforeach()
option(SPECTRUM_ENABLE_IPO "Enable Release link-time optimization with a compatible compiler" ON)
if(SPECTRUM_ENABLE_IPO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT spectrum_ipo_supported OUTPUT spectrum_ipo_error)
    if(spectrum_ipo_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET spectrum_vorbis fftw3 PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
endif()
add_link_options("$<$<CONFIG:Release>:/OPT:REF;/OPT:ICF>")

option(SPECTRUM_BUILD_DEMOS "Build the Qt Algorithm Console" ON)
option(SPECTRUM_BUILD_STEMS "Build the optional native stem analysis module" ${SPECTRUM_BUILD_DEMOS})
add_subdirectory(engine)
option(MUSE_BUILD_APP "Build the Win32 muse desktop application" OFF)
if(MUSE_BUILD_APP)
    add_subdirectory(apps/muse)
endif()
if(SPECTRUM_BUILD_DEMOS)
    add_subdirectory(examples)
endif()
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

install(TARGETS spectrum_vorbis EXPORT museTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/spectrum DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h")
install(EXPORT museTargets NAMESPACE muse:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/muse)
configure_package_config_file(cmake/museConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/museConfig.cmake INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/muse)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/museConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/museConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/museConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/muse)
install(FILES README.md docs/design/production-engine.md docs/design/production-engine-validation.md docs/design/engine-performance.md docs/design/rhythm-frame.md docs/design/rhythm-lock-fix.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/muse)
install(FILES docs/design/realtime-core.md docs/design/realtime-core-performance.json docs/design/realtime-core-review.md
    docs/design/realtime-session.md docs/design/realtime-session-performance.json docs/design/realtime-session-review.md
    docs/design/microphone-capture.md
    docs/design/now-playing.md
    docs/design/repository-cleanup.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/muse)
install(FILES tests/sdk-consumer/CMakeLists.txt tests/sdk-consumer/Main.cpp DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/muse/examples/sdk-consumer)
if(SPECTRUM_BUILD_STEMS)
    install(FILES docs/design/stems-api.md docs/design/stem-performance-presets.md docs/design/stems-notification-latency.md docs/design/stems-buffer-performance.md docs/design/fast-stem-visualization.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/muse)
    install(FILES tests/sdk-stems-consumer/CMakeLists.txt tests/sdk-stems-consumer/Main.cpp
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/muse/examples/stems-consumer)
endif()
install(FILES 3rdparty/fftw3/COPYING DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/muse RENAME FFTW-COPYING)
install(FILES 3rdparty/stb_vorbis/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/muse RENAME stb_vorbis-LICENSE)

