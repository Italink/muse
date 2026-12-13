find_package(Qt6 COMPONENTS Widgets Network REQUIRED)
add_library(SpectrumNowPlaying STATIC
    nowplaying/MediaModel.h nowplaying/MediaModel.cpp
    nowplaying/MediaSessionSource.h nowplaying/MediaSessionSource.cpp
    nowplaying/LyricsClient.h nowplaying/LyricsClient.cpp
    nowplaying/LyricsProviders.h nowplaying/LyricsProviders.cpp
    nowplaying/NowPlayingPanel.h nowplaying/NowPlayingPanel.cpp)
target_include_directories(SpectrumNowPlaying PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SpectrumNowPlaying PUBLIC Qt6::Widgets Qt6::Network PRIVATE windowsapp)
target_compile_definitions(SpectrumNowPlaying PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN QT_NO_KEYWORDS _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
target_compile_options(SpectrumNowPlaying PRIVATE /utf-8 /W4)
set_target_properties(SpectrumNowPlaying PROPERTIES FOLDER "examples")
if(NOT TARGET SpectrumStemRuntime)
    message(FATAL_ERROR "The Qt Algorithm Console requires SPECTRUM_BUILD_STEMS=ON")
endif()
add_library(SpectrumStems STATIC stems/StemPanel.h stems/StemPanel.cpp stems/StemLoadMonitor.h stems/QueuedUpdate.h)
target_include_directories(SpectrumStems PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SpectrumStems PUBLIC muse museStems Qt6::Widgets PRIVATE winmm)
target_compile_options(SpectrumStems PRIVATE /utf-8 /W4)
target_compile_definitions(SpectrumStems PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(SpectrumStems PROPERTIES FOLDER "examples")
add_executable(AlgorithmConsole WIN32 ExampleWidget.h ExampleWidget.cpp ApplicationStyle.h DemoDefaults.h Main.cpp)
target_link_libraries(AlgorithmConsole PRIVATE Qt6::Widgets muse SpectrumNowPlaying SpectrumStems)
target_compile_options(AlgorithmConsole PRIVATE /utf-8 /W4)
set_target_properties(AlgorithmConsole PROPERTIES FOLDER "examples")
set(SPECTRUM_QT_RUNTIME_OUTPUT_DIRECTORY "" CACHE PATH "Optional Qt demo output directory for side-by-side iterations")
if(SPECTRUM_QT_RUNTIME_OUTPUT_DIRECTORY)
    set_target_properties(AlgorithmConsole PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${SPECTRUM_QT_RUNTIME_OUTPUT_DIRECTORY}")
endif()
install(TARGETS AlgorithmConsole RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES stems/README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/muse RENAME native-stems.md)
if(EXISTS "${SPECTRUM_STEM_MODEL}" AND NOT IS_DIRECTORY "${SPECTRUM_STEM_MODEL_DIR}")
    add_custom_command(TARGET AlgorithmConsole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:AlgorithmConsole>/stems"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SPECTRUM_STEM_MODEL}" "$<TARGET_FILE_DIR:AlgorithmConsole>/stems/htdemucs-3.9.onnx")
endif()
if(IS_DIRECTORY "${SPECTRUM_STEM_MODEL_DIR}")
    add_custom_command(TARGET AlgorithmConsole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SPECTRUM_STEM_MODEL_DIR}" "$<TARGET_FILE_DIR:AlgorithmConsole>/stems")
endif()
if(EXISTS "${SPECTRUM_STEM_RUNTIME_DIR}/onnxruntime.dll")
    add_custom_command(TARGET AlgorithmConsole POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SPECTRUM_STEM_RUNTIME_DIR}" "$<TARGET_FILE_DIR:AlgorithmConsole>/stems/runtime")
endif()
