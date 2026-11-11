cmake_minimum_required(VERSION 3.16)

find_package(Qt6 COMPONENTS Widgets REQUIRED)

add_library(prototype_vorbis STATIC ../../3rdParty/stb_vorbis/stb_vorbis_impl.cpp)
target_compile_definitions(prototype_vorbis PRIVATE _CRT_SECURE_NO_WARNINGS)
set_target_properties(prototype_vorbis PROPERTIES FOLDER "3rdParty")

add_executable(SpectrumMotionPrototype WIN32
    main.cpp
    MotionAnalyser.h MotionAnalyser.cpp
    SpectralNovelty.h BandActivity.h CausalToneBank.h
    AudioSession.h AudioSession.cpp
    reference.qrc
)
target_link_libraries(SpectrumMotionPrototype PRIVATE
    Qt6::Widgets fftw3 prototype_vorbis ole32 uuid propsys winmm mfplat mfreadwrite mfuuid
)
target_include_directories(SpectrumMotionPrototype PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/fftw3/api)
target_compile_definitions(SpectrumMotionPrototype PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(SpectrumMotionPrototype PRIVATE /utf-8 /W4)
set_target_properties(SpectrumMotionPrototype PROPERTIES FOLDER "Demo" AUTORCC ON)

add_executable(SpectrumAudioDecodeCheck EXCLUDE_FROM_ALL
    ../../docs/research/experiments/audio-decode-check.cpp
    MotionAnalyser.cpp
)
add_executable(SpectrumMotionCapture EXCLUDE_FROM_ALL
    ../../docs/research/experiments/rhythm-motion-capture.cpp
    MotionAnalyser.cpp
)
add_executable(SpectrumLoopbackCheck EXCLUDE_FROM_ALL
    ../../docs/research/experiments/loopback-device-check.cpp
    MotionAnalyser.cpp
)
foreach(research_target IN ITEMS SpectrumAudioDecodeCheck SpectrumMotionCapture SpectrumLoopbackCheck)
    target_include_directories(${research_target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/fftw3/api)
    target_link_libraries(${research_target} PRIVATE fftw3 prototype_vorbis ole32 uuid propsys winmm mfplat mfreadwrite mfuuid)
    target_compile_definitions(${research_target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(${research_target} PRIVATE /utf-8 /W4)
    set_target_properties(${research_target} PROPERTIES FOLDER "Research")
endforeach()
