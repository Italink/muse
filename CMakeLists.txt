cmake_minimum_required(VERSION 3.16)

project(SpectrumEngine VERSION 0.3.1 LANGUAGES CXX)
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

add_library(SpectrumEngine STATIC
    src/spectrum/Analysis.h src/spectrum/Analysis.cpp
    src/spectrum/Realtime.h src/spectrum/Realtime.cpp
    src/spectrum/detail/FrameExchange.h src/spectrum/detail/FrameExchange.cpp
    src/spectrum/detail/AnalysisAccess.h
    src/spectrum/detail/FftPlanning.h
    src/spectrum/detail/ConfigurationControl.h src/spectrum/detail/ConfigurationControl.cpp
    src/spectrum/detail/SessionAccess.h
    src/spectrum/detail/SessionRuntime.inl
    src/spectrum/Session.h src/spectrum/Session.cpp
    src/spectrum/Pcm.h src/spectrum/Pcm.cpp src/spectrum/detail/PcmExchange.h
    src/spectrum/Rhythm.h src/spectrum/detail/RhythmTracker.h src/spectrum/detail/RhythmTracker.cpp
)
target_compile_options(SpectrumEngine PRIVATE /utf-8)
target_compile_features(SpectrumEngine PUBLIC cxx_std_17)
option(SPECTRUM_ENABLE_SIMD "Build an AVX2 kernel with automatic runtime CPU dispatch" ON)
if(MSVC AND SPECTRUM_ENABLE_SIMD AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^(x64|X86)$")
    add_library(spectrum_avx2 OBJECT src/spectrum/detail/ToneKernelAvx2.cpp)
    target_compile_options(spectrum_avx2 PRIVATE /utf-8 /W4 /arch:AVX2 /fp:precise)
    set_target_properties(spectrum_avx2 PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE INTERPROCEDURAL_OPTIMIZATION_RELEASE FALSE FOLDER "engine")
    target_compile_definitions(spectrum_avx2 PRIVATE SPECTRUM_AVX2_BACKEND)
    target_compile_definitions(SpectrumEngine PRIVATE SPECTRUM_AVX2_BACKEND)
    target_sources(SpectrumEngine PRIVATE $<TARGET_OBJECTS:spectrum_avx2>)
endif()
set_source_files_properties(src/spectrum/Analysis.cpp src/spectrum/Session.cpp
    src/spectrum/Realtime.cpp src/spectrum/detail/FrameExchange.cpp src/spectrum/detail/ConfigurationControl.cpp PROPERTIES
    COMPILE_DEFINITIONS "NOMINMAX;WIN32_LEAN_AND_MEAN" COMPILE_OPTIONS "/W4")
set_property(SOURCE src/spectrum/Realtime.cpp src/spectrum/Session.cpp src/spectrum/detail/FrameExchange.cpp APPEND PROPERTY COMPILE_OPTIONS /wd4324)
set_target_properties(fftw3 PROPERTIES 
                      FOLDER "3rdparty")
foreach(optimized_target IN ITEMS SpectrumEngine spectrum_vorbis fftw3)
    target_compile_options(${optimized_target} PRIVATE "$<$<CONFIG:Release>:/Oi;/Ot;/GF;/Gy;/Gw;/fp:precise>")
endforeach()
option(SPECTRUM_ENABLE_IPO "Enable Release link-time optimization with a compatible compiler" ON)
if(SPECTRUM_ENABLE_IPO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT spectrum_ipo_supported OUTPUT spectrum_ipo_error)
    if(spectrum_ipo_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET SpectrumEngine spectrum_vorbis fftw3 PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    endif()
endif()
add_link_options("$<$<CONFIG:Release>:/OPT:REF;/OPT:ICF>")

target_link_libraries(SpectrumEngine PUBLIC $<BUILD_INTERFACE:fftw3> $<INSTALL_INTERFACE:FFTW3::fftw3>)
target_link_libraries(SpectrumEngine PRIVATE spectrum_vorbis ole32 uuid propsys winmm mfplat mfreadwrite mfuuid)

target_include_directories(
    SpectrumEngine PUBLIC 
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/fftw3/api>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

option(SPECTRUM_BUILD_DEMOS "Build the Qt example" ON)
option(SPECTRUM_BUILD_STEMS "Build the optional native stem analysis module" ${SPECTRUM_BUILD_DEMOS})
if(SPECTRUM_BUILD_STEMS)
    add_subdirectory(src/stems)
endif()
if(SPECTRUM_BUILD_DEMOS)
    add_subdirectory(demo)
endif()
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

install(TARGETS SpectrumEngine spectrum_vorbis EXPORT SpectrumEngineTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY src/spectrum/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/spectrum FILES_MATCHING PATTERN "*.h" PATTERN "detail" EXCLUDE)
install(EXPORT SpectrumEngineTargets NAMESPACE SpectrumEngine:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/spectrumengine)
configure_package_config_file(cmake/SpectrumEngineConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfig.cmake INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/spectrumengine)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/spectrumengine)
install(FILES README.md docs/design/production-engine.md docs/design/production-engine-validation.md docs/design/engine-performance.md docs/design/rhythm-frame.md docs/design/rhythm-lock-fix.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/spectrumengine)
install(FILES docs/design/realtime-core.md docs/design/realtime-core-performance.json docs/design/realtime-core-review.md
    docs/design/realtime-session.md docs/design/realtime-session-performance.json docs/design/realtime-session-review.md
    docs/design/microphone-capture.md
    docs/design/now-playing.md
    docs/design/repository-cleanup.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/spectrumengine)
install(FILES tests/sdk-consumer/CMakeLists.txt tests/sdk-consumer/main.cpp DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/spectrumengine/examples/sdk-consumer)
if(SPECTRUM_BUILD_STEMS)
    install(FILES docs/design/stems-api.md docs/design/stem-performance-presets.md docs/design/stems-notification-latency.md docs/design/stems-buffer-performance.md docs/design/fast-stem-visualization.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/spectrumengine)
    install(FILES tests/sdk-stems-consumer/CMakeLists.txt tests/sdk-stems-consumer/main.cpp
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/spectrumengine/examples/stems-consumer)
endif()
install(FILES 3rdparty/fftw3/COPYING DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/spectrumengine RENAME FFTW-COPYING)
install(FILES 3rdparty/stb_vorbis/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/spectrumengine RENAME stb_vorbis-LICENSE)

