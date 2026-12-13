add_library(muse STATIC
    ../../include/spectrum/Features.h
    private/ToneKernelPrivate.h
    ../../include/spectrum/Analysis.h Analysis.cpp
    ../../include/spectrum/Realtime.h Realtime.cpp
    private/FrameExchangePrivate.h private/FrameExchange.cpp
    private/AnalysisAccessPrivate.h
    private/FftPlanningPrivate.h
    private/ConfigurationControlPrivate.h private/ConfigurationControl.cpp
    private/SessionAccessPrivate.h
    private/SessionRuntime.inl
    private/CaptureMixerPrivate.h private/CaptureMixer.cpp
    ../../include/spectrum/Session.h Session.cpp
    ../../include/spectrum/Offline.h private/AudioDecoderPrivate.h AudioDecoder.cpp OfflineAnalysis.cpp
    ../../include/spectrum/Pcm.h Pcm.cpp private/PcmExchangePrivate.h
    ../../include/spectrum/Rhythm.h private/RhythmTrackerPrivate.h private/RhythmTracker.cpp
)
add_library(muse::muse ALIAS muse)
set_target_properties(muse PROPERTIES FOLDER "engine")
target_compile_options(muse PRIVATE /utf-8 "$<$<CONFIG:Release>:/Oi;/Ot;/GF;/Gy;/Gw;/fp:precise>")
target_compile_features(muse PUBLIC cxx_std_17)
option(SPECTRUM_ENABLE_SIMD "Build an AVX2 kernel with automatic runtime CPU dispatch" ON)
if(MSVC AND SPECTRUM_ENABLE_SIMD AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^(x64|X86)$")
    add_library(spectrum_avx2 OBJECT private/ToneKernelAvx2.cpp)
    target_compile_options(spectrum_avx2 PRIVATE /utf-8 /W4 /arch:AVX2 /fp:precise)
    set_target_properties(spectrum_avx2 PROPERTIES INTERPROCEDURAL_OPTIMIZATION FALSE INTERPROCEDURAL_OPTIMIZATION_RELEASE FALSE FOLDER "engine")
    target_compile_definitions(spectrum_avx2 PRIVATE SPECTRUM_AVX2_BACKEND)
    target_compile_definitions(muse PRIVATE SPECTRUM_AVX2_BACKEND)
    target_sources(muse PRIVATE $<TARGET_OBJECTS:spectrum_avx2>)
endif()
set_source_files_properties(Analysis.cpp Session.cpp AudioDecoder.cpp OfflineAnalysis.cpp
    Realtime.cpp private/FrameExchange.cpp private/ConfigurationControl.cpp private/CaptureMixer.cpp PROPERTIES
    COMPILE_DEFINITIONS "NOMINMAX;WIN32_LEAN_AND_MEAN" COMPILE_OPTIONS "/W4")
set_property(SOURCE Realtime.cpp Session.cpp private/FrameExchange.cpp APPEND PROPERTY COMPILE_OPTIONS /wd4324)

target_link_libraries(muse PUBLIC $<BUILD_INTERFACE:fftw3> $<INSTALL_INTERFACE:FFTW3::fftw3>)
target_link_libraries(muse PRIVATE spectrum_vorbis ole32 uuid propsys winmm mfplat mfreadwrite mfuuid)
target_include_directories(muse PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../3rdparty/fftw3/api>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

install(TARGETS muse EXPORT museTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
