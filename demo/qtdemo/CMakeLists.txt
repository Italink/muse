find_package(Qt6 COMPONENTS Widgets Network REQUIRED)
add_library(SpectrumNowPlaying STATIC
    nowplaying/MediaModel.h nowplaying/MediaModel.cpp
    nowplaying/MediaSessionSource.h nowplaying/MediaSessionSource.cpp
    nowplaying/LyricsClient.h nowplaying/LyricsClient.cpp
    nowplaying/LyricsProviders.h nowplaying/LyricsProviders.cpp
    nowplaying/NowPlayingPanel.h nowplaying/NowPlayingPanel.cpp)
target_include_directories(SpectrumNowPlaying PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SpectrumNowPlaying PUBLIC Qt6::Widgets Qt6::Network PRIVATE windowsapp)
target_compile_definitions(SpectrumNowPlaying PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN QT_NO_KEYWORDS)
target_compile_options(SpectrumNowPlaying PRIVATE /utf-8 /W4)
set_target_properties(SpectrumNowPlaying PROPERTIES FOLDER "demo")
add_executable(QtDemo WIN32 ExampleWidget.h ExampleWidget.cpp main.cpp)
target_link_libraries(QtDemo PRIVATE Qt6::Widgets SpectrumEngine SpectrumNowPlaying)
target_compile_options(QtDemo PRIVATE /utf-8 /W4)
set_target_properties(QtDemo PROPERTIES FOLDER "demo")
install(TARGETS QtDemo RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
