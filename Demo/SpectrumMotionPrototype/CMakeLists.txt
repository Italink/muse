cmake_minimum_required(VERSION 3.16)

find_package(Qt6 COMPONENTS Widgets REQUIRED)

add_executable(SpectrumMotionPrototype WIN32
    main.cpp
    MotionAnalyser.h MotionAnalyser.cpp
    SpectralNovelty.h BandActivity.h CausalToneBank.h
    AudioSession.h AudioSession.cpp
    reference.qrc
)
target_link_libraries(SpectrumMotionPrototype PRIVATE
    Qt6::Widgets fftw3 ole32 uuid propsys winmm mfplat mfreadwrite mfuuid
)
target_include_directories(SpectrumMotionPrototype PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/fftw3/api)
target_compile_definitions(SpectrumMotionPrototype PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(SpectrumMotionPrototype PRIVATE /utf-8 /W4)
set_target_properties(SpectrumMotionPrototype PROPERTIES FOLDER "Demo" AUTORCC ON)
