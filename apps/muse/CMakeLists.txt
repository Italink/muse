set(MUSE_QT_VERSION "6.12.1")
set(MUSE_JSON_INCLUDE_DIR "${PROJECT_SOURCE_DIR}/3rdparty/nlohmann-json" CACHE PATH "Directory containing json.hpp")
if(NOT EXISTS "${MUSE_JSON_INCLUDE_DIR}/json.hpp")
    message(FATAL_ERROR "Set MUSE_JSON_INCLUDE_DIR to the nlohmann/json single-header directory")
endif()
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 ${MUSE_QT_VERSION} EXACT REQUIRED COMPONENTS Core Gui Widgets Network WebChannel Quick QuickWidgets QuickWidgetsPrivate)
find_package(Qt6WebEngineWidgets 6.140.0 EXACT REQUIRED)

add_library(museAppModel STATIC StateStore.cpp)
target_include_directories(museAppModel PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${MUSE_JSON_INCLUDE_DIR}")
target_link_libraries(museAppModel PUBLIC Qt6::Core)

add_library(museAgentControl STATIC McpServer.cpp PackageWriter.cpp)
target_include_directories(museAgentControl PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${MUSE_JSON_INCLUDE_DIR}")
target_link_libraries(museAgentControl PUBLIC Qt6::Network)
if(WIN32)
    target_compile_definitions(museAgentControl PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(museAgentControl PRIVATE advapi32)
endif()

add_library(museWebSurface STATIC WebSurface.cpp WebSurface.h WidgetEditFrame.cpp WidgetEditFrame.h)
set_target_properties(museWebSurface PROPERTIES AUTOMOC ON)
target_include_directories(museWebSurface PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}" "${MUSE_JSON_INCLUDE_DIR}")
target_link_libraries(museWebSurface PUBLIC Qt6::WebEngineWidgets Qt6::WebChannel Qt6::QuickWidgets PRIVATE Qt6::QuickWidgetsPrivate)

set(app_output "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
qt_add_executable(museApp WIN32 Main.cpp App.cpp AudioRuntime.cpp FfmpegMuxer.cpp OfflineRenderer.cpp OfflineRenderWorker.cpp WidgetToolbar.cpp HubChrome.cpp PopupStyle.cpp TrayMenu.cpp)
if(WIN32)
    set_source_files_properties(platform/windows/NowPlaying.cpp PROPERTIES
        COMPILE_DEFINITIONS _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS)
    target_sources(museApp PRIVATE platform/windows/DesktopHost.cpp platform/windows/NowPlaying.cpp Muse.rc)
    target_compile_definitions(museApp PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(museApp PRIVATE user32 shell32 winmm crypt32 windowsapp winhttp)
else()
    target_sources(museApp PRIVATE platform/PreviewDesktopHost.cpp platform/PreviewNowPlaying.cpp)
endif()
set_target_properties(museApp PROPERTIES OUTPUT_NAME muse RUNTIME_OUTPUT_DIRECTORY "${app_output}")
qt_add_resources(museApp museIcons PREFIX "/muse" FILES Muse.ico)
target_link_libraries(museApp PRIVATE muse::muse museAppModel museWebSurface museAgentControl Qt6::Network)
foreach(target IN ITEMS museApp museAppModel museWebSurface museAgentControl)
    if(MSVC)
        target_compile_options(${target} PRIVATE /utf-8 /W4)
    endif()
endforeach()
if(TARGET muse::Stems)
    target_compile_definitions(museApp PRIVATE MUSE_HAS_STEMS)
    target_link_libraries(museApp PRIVATE muse::Stems)
endif()

if(BUILD_TESTING AND TARGET muse::Stems)
    add_executable(museAudioRuntimeTests tests/AudioRuntimeTests.cpp AudioRuntime.cpp)
    target_include_directories(museAudioRuntimeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${MUSE_JSON_INCLUDE_DIR}")
    target_compile_definitions(museAudioRuntimeTests PRIVATE MUSE_HAS_STEMS)
    target_link_libraries(museAudioRuntimeTests PRIVATE muse::Stems Qt6::Core)
    if(MSVC)
        target_compile_options(museAudioRuntimeTests PRIVATE /utf-8 /W4)
    endif()
    add_test(NAME muse.app.audio.assets COMMAND museAudioRuntimeTests)
    set_tests_properties(muse.app.audio.assets PROPERTIES TIMEOUT 5 LABELS "headless;unit"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()

option(MUSE_BUNDLE_FFMPEG "Bundle local ffmpeg executable with the muse desktop application" ${WIN32})
set(MUSE_FFMPEG_EXECUTABLE "" CACHE FILEPATH "Optional local ffmpeg executable to bundle instead of downloading")
set(MUSE_BUNDLED_FFMPEG_EXECUTABLE "")
set(MUSE_BUNDLED_FFMPEG_LICENSE_DIR "")
set(MUSE_BUNDLED_FFMPEG_VERSION "")
if(MUSE_BUNDLE_FFMPEG)
    if(MUSE_FFMPEG_EXECUTABLE)
        if(NOT EXISTS "${MUSE_FFMPEG_EXECUTABLE}")
            message(FATAL_ERROR "MUSE_FFMPEG_EXECUTABLE must point to an existing ffmpeg executable: ${MUSE_FFMPEG_EXECUTABLE}")
        endif()
        set(MUSE_BUNDLED_FFMPEG_EXECUTABLE "${MUSE_FFMPEG_EXECUTABLE}")
        set(MUSE_BUNDLED_FFMPEG_VERSION "custom")
    elseif(WIN32)
        include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FetchFfmpeg.cmake")
        muse_fetch_ffmpeg()
    else()
        message(FATAL_ERROR "Set MUSE_FFMPEG_EXECUTABLE when MUSE_BUNDLE_FFMPEG=ON on non-Windows platforms")
    endif()
endif()

set(muse_app_asset_commands
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/hub" "${app_output}/hub"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars" "${app_output}/wallpapers/spectrum-bars"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/widgets/spectrum" "${app_output}/widgets/spectrum"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/widgets/clock" "${app_output}/widgets/clock"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/widgets/media" "${app_output}/widgets/media"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/wallpapers/README.md" "${app_output}/wallpapers/README.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/widgets/README.md" "${app_output}/widgets/README.md"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/.agents/skills/muse-control" "${app_output}/.agents/skills/muse-control"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/.agents/skills/muse-design" "${app_output}/.agents/skills/muse-design"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/.agents/skills/muse-render" "${app_output}/.agents/skills/muse-render"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/.agents/skills/muse-wallpaper" "${app_output}/.agents/skills/muse-wallpaper"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/.agents/skills/muse-wallpaper-loop" "${app_output}/.agents/skills/muse-wallpaper-loop"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/.agents/skills/muse-widget" "${app_output}/.agents/skills/muse-widget"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/docs/agents" "${app_output}/docs/agents"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/docs/adr" "${app_output}/docs/adr"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/docs/muse-mcp.md" "${app_output}/docs/muse-mcp.md"
)
if(MUSE_BUNDLED_FFMPEG_EXECUTABLE)
    if(WIN32)
        set(muse_ffmpeg_target_name "ffmpeg.exe")
    else()
        set(muse_ffmpeg_target_name "ffmpeg")
    endif()
    list(APPEND muse_app_asset_commands
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${MUSE_BUNDLED_FFMPEG_EXECUTABLE}" "${app_output}/${muse_ffmpeg_target_name}"
    )
    if(MUSE_BUNDLED_FFMPEG_LICENSE_DIR AND IS_DIRECTORY "${MUSE_BUNDLED_FFMPEG_LICENSE_DIR}")
        list(APPEND muse_app_asset_commands
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${MUSE_BUNDLED_FFMPEG_LICENSE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-licenses"
        )
    endif()
endif()
add_custom_target(museAppAssets ALL
    ${muse_app_asset_commands}
    VERBATIM
)
add_dependencies(museApp museAppAssets)
install(TARGETS museApp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(MUSE_BUNDLED_FFMPEG_EXECUTABLE)
    install(PROGRAMS "${MUSE_BUNDLED_FFMPEG_EXECUTABLE}" DESTINATION "${CMAKE_INSTALL_BINDIR}" RENAME "${muse_ffmpeg_target_name}")
endif()
if(MUSE_BUNDLED_FFMPEG_LICENSE_DIR AND IS_DIRECTORY "${MUSE_BUNDLED_FFMPEG_LICENSE_DIR}")
    install(DIRECTORY "${MUSE_BUNDLED_FFMPEG_LICENSE_DIR}/" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/muse/FFmpeg")
endif()
install(DIRECTORY hub DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars" DESTINATION "${CMAKE_INSTALL_BINDIR}/wallpapers")
install(DIRECTORY "${PROJECT_SOURCE_DIR}/widgets/spectrum" "${PROJECT_SOURCE_DIR}/widgets/clock" "${PROJECT_SOURCE_DIR}/widgets/media" DESTINATION "${CMAKE_INSTALL_BINDIR}/widgets")
install(FILES "${PROJECT_SOURCE_DIR}/wallpapers/README.md" DESTINATION "${CMAKE_INSTALL_BINDIR}/wallpapers")
install(FILES "${PROJECT_SOURCE_DIR}/widgets/README.md" DESTINATION "${CMAKE_INSTALL_BINDIR}/widgets")
install(DIRECTORY "${PROJECT_SOURCE_DIR}/.agents/skills/muse-control" "${PROJECT_SOURCE_DIR}/.agents/skills/muse-design"
                  "${PROJECT_SOURCE_DIR}/.agents/skills/muse-render" "${PROJECT_SOURCE_DIR}/.agents/skills/muse-wallpaper"
                  "${PROJECT_SOURCE_DIR}/.agents/skills/muse-wallpaper-loop" "${PROJECT_SOURCE_DIR}/.agents/skills/muse-widget"
        DESTINATION "${CMAKE_INSTALL_BINDIR}/.agents/skills")
install(DIRECTORY "${PROJECT_SOURCE_DIR}/docs/agents" "${PROJECT_SOURCE_DIR}/docs/adr" DESTINATION "${CMAKE_INSTALL_BINDIR}/docs")
install(FILES "${PROJECT_SOURCE_DIR}/docs/muse-mcp.md" DESTINATION "${CMAKE_INSTALL_BINDIR}/docs")
install(FILES "${PROJECT_SOURCE_DIR}/3rdparty/nlohmann-json/LICENSE.MIT"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/muse" RENAME nlohmann-json-LICENSE.MIT)

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    set(MUSE_GUI_TEST_WRAPPER)
    if(WIN32 AND Python3_EXECUTABLE)
        set(MUSE_GUI_TEST_WRAPPER "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/run-hidden-desktop.py" --)
    endif()
    add_executable(museMcpTests tests/McpTests.cpp)
    target_link_libraries(museMcpTests PRIVATE museAgentControl)
    if(MSVC)
        target_compile_options(museMcpTests PRIVATE /utf-8 /W4)
    endif()
    add_test(NAME muse.app.mcp COMMAND museMcpTests)
    set_tests_properties(muse.app.mcp PROPERTIES TIMEOUT 30 LABELS "headless;unit"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    if(WIN32)
        add_executable(museNowPlayingTests tests/NowPlayingTests.cpp platform/windows/NowPlaying.cpp)
        target_include_directories(museNowPlayingTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${MUSE_JSON_INCLUDE_DIR}")
        target_compile_definitions(museNowPlayingTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(museNowPlayingTests PRIVATE Qt6::Core Qt6::Network user32 crypt32 windowsapp winhttp)
        if(MSVC)
            target_compile_options(museNowPlayingTests PRIVATE /utf-8 /W4)
        endif()
        add_test(NAME muse.app.nowplaying COMMAND museNowPlayingTests)
        set_tests_properties(muse.app.nowplaying PROPERTIES TIMEOUT 20 LABELS "headless;unit"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
    add_executable(museWidgetEditFrameTests tests/WidgetEditFrameTests.cpp WidgetEditFrame.cpp)
    target_include_directories(museWidgetEditFrameTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(museWidgetEditFrameTests PRIVATE Qt6::Widgets)
    add_test(NAME muse.widget.resize COMMAND museWidgetEditFrameTests)
    set_tests_properties(muse.widget.resize PROPERTIES TIMEOUT 10 LABELS "headless;offscreen"
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    find_program(MUSE_NODE_EXECUTABLE NAMES node)
    if(MUSE_NODE_EXECUTABLE)
        add_test(NAME muse.settings.tree COMMAND "${MUSE_NODE_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/SettingsTreeTests.js")
        set_tests_properties(muse.settings.tree PROPERTIES TIMEOUT 10 LABELS "headless;unit")
    endif()
    add_executable(museWidgetSceneTests tests/WidgetSceneTests.cpp)
    target_link_libraries(museWidgetSceneTests PRIVATE museWebSurface)
    if(MSVC)
        target_compile_options(museWidgetSceneTests PRIVATE /utf-8 /W4)
    endif()
    set_target_properties(museWidgetSceneTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_output}")
    add_test(NAME muse.widget.scene COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWidgetSceneTests> "${PROJECT_SOURCE_DIR}/widgets/spectrum")
    add_test(NAME muse.widget.growth COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWidgetSceneTests> "${PROJECT_SOURCE_DIR}/widgets/spectrum"
        --growth-probe "${CMAKE_CURRENT_SOURCE_DIR}/tests/WidgetGrowthProbe.js")
    add_test(NAME muse.widget.gpu COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWidgetSceneTests> "${PROJECT_SOURCE_DIR}/widgets/spectrum"
        --gpu-probe "${CMAKE_CURRENT_SOURCE_DIR}/tests/WidgetGpuProbe.js")
    add_test(NAME muse.widget.preview COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWidgetSceneTests> "${PROJECT_SOURCE_DIR}/widgets/spectrum" --standalone)
    add_test(NAME muse.widget.preview.silent COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWidgetSceneTests> "${PROJECT_SOURCE_DIR}/widgets/spectrum" --standalone --silent)
    set_tests_properties(muse.widget.scene muse.widget.growth muse.widget.gpu muse.widget.preview muse.widget.preview.silent PROPERTIES
        TIMEOUT 16 RUN_SERIAL TRUE LABELS "gui;gui-scene" ENVIRONMENT "MUSE_TEST_QUIET=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_executable(museWidgetHostTests tests/WidgetHostTests.cpp App.cpp AudioRuntime.cpp FfmpegMuxer.cpp OfflineRenderer.cpp WidgetToolbar.cpp HubChrome.cpp PopupStyle.cpp TrayMenu.cpp)
    if(WIN32)
        target_sources(museWidgetHostTests PRIVATE platform/windows/DesktopHost.cpp platform/windows/NowPlaying.cpp)
        target_compile_definitions(museWidgetHostTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(museWidgetHostTests PRIVATE user32 crypt32 windowsapp winhttp)
    else()
        target_sources(museWidgetHostTests PRIVATE platform/PreviewDesktopHost.cpp platform/PreviewNowPlaying.cpp)
    endif()
    if(MSVC)
        target_compile_options(museWidgetHostTests PRIVATE /utf-8 /W4)
    endif()
    set_target_properties(museWidgetHostTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_output}")
    target_link_libraries(museWidgetHostTests PRIVATE muse::muse museAppModel museWebSurface museAgentControl Qt6::Network)
    qt_add_resources(museWidgetHostTests widgetHostTestIcons PREFIX "/muse" FILES Muse.ico)
    add_dependencies(museWidgetHostTests museAppAssets)
    add_test(NAME muse.widget.host COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWidgetHostTests> "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg" "${CMAKE_CURRENT_BINARY_DIR}/widget-host-check")
    set_tests_properties(muse.widget.host PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE LABELS "gui;gui-host" ENVIRONMENT "MUSE_TEST_QUIET=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_executable(museWallpaperSceneTests tests/WallpaperSceneTests.cpp)
    target_link_libraries(museWallpaperSceneTests PRIVATE museWebSurface)
    if(MSVC)
        target_compile_options(museWallpaperSceneTests PRIVATE /utf-8 /W4)
    endif()
    set_target_properties(museWallpaperSceneTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_output}")
    add_test(NAME muse.wallpaper.scene COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWallpaperSceneTests> "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars")
    add_test(NAME muse.wallpaper.mirror COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWallpaperSceneTests> "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars"
        --mirror-probe "${CMAKE_CURRENT_SOURCE_DIR}/tests/WallpaperMirrorProbe.js")
    add_test(NAME muse.wallpaper.preview COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWallpaperSceneTests> "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars" --standalone)
    add_test(NAME muse.wallpaper.preview.silent COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWallpaperSceneTests> "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars" --standalone --silent)
    set_tests_properties(muse.wallpaper.scene muse.wallpaper.mirror muse.wallpaper.preview muse.wallpaper.preview.silent PROPERTIES
        TIMEOUT 15 RUN_SERIAL TRUE LABELS "gui;gui-scene" ENVIRONMENT "MUSE_TEST_QUIET=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_executable(museHubChromeTests tests/HubChromeTests.cpp App.cpp AudioRuntime.cpp FfmpegMuxer.cpp OfflineRenderer.cpp WidgetToolbar.cpp HubChrome.cpp PopupStyle.cpp TrayMenu.cpp)
    if(WIN32)
        target_sources(museHubChromeTests PRIVATE platform/windows/DesktopHost.cpp platform/windows/NowPlaying.cpp)
        target_compile_definitions(museHubChromeTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(museHubChromeTests PRIVATE user32 crypt32 windowsapp winhttp)
    else()
        target_sources(museHubChromeTests PRIVATE platform/PreviewDesktopHost.cpp platform/PreviewNowPlaying.cpp)
    endif()
    if(MSVC)
        target_compile_options(museHubChromeTests PRIVATE /utf-8 /W4)
    endif()
    set_target_properties(museHubChromeTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_output}")
    target_link_libraries(museHubChromeTests PRIVATE muse::muse museAppModel museWebSurface museAgentControl Qt6::Network)
    qt_add_resources(museHubChromeTests chromeTestIcons PREFIX "/muse" FILES Muse.ico)
    add_dependencies(museHubChromeTests museAppAssets)
    add_test(NAME muse.app.chrome COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museHubChromeTests> "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg"
        "${CMAKE_CURRENT_BINARY_DIR}/chrome-check")
    set_tests_properties(muse.app.chrome PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE LABELS "gui;gui-host"
        ENVIRONMENT "QT_SCREEN_SCALE_FACTORS=1;QT_SCALE_FACTOR=1;MUSE_TEST_QUIET=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_test(NAME muse.app.chrome.hidpi COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museHubChromeTests> "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg"
        "${CMAKE_CURRENT_BINARY_DIR}/chrome-check-hidpi")
    set_tests_properties(muse.app.chrome.hidpi PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE LABELS "gui;gui-host"
        ENVIRONMENT "QT_SCREEN_SCALE_FACTORS=1;QT_SCALE_FACTOR=1.5;MUSE_TEST_QUIET=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    add_executable(museMenuTests tests/MenuTests.cpp tests/WallpaperPlaybackTest.cpp App.cpp AudioRuntime.cpp FfmpegMuxer.cpp OfflineRenderer.cpp WidgetToolbar.cpp HubChrome.cpp PopupStyle.cpp TrayMenu.cpp)
    if(WIN32)
        target_sources(museMenuTests PRIVATE platform/windows/DesktopHost.cpp platform/windows/NowPlaying.cpp)
        target_compile_definitions(museMenuTests PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(museMenuTests PRIVATE user32 crypt32 windowsapp winhttp)
    else()
        target_sources(museMenuTests PRIVATE platform/PreviewDesktopHost.cpp platform/PreviewNowPlaying.cpp)
    endif()
    if(MSVC)
        target_compile_options(museMenuTests PRIVATE /utf-8 /W4)
    endif()
    set_target_properties(museMenuTests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${app_output}")
    target_link_libraries(museMenuTests PRIVATE muse::muse museAppModel museWebSurface museAgentControl Qt6::Network)
    qt_add_resources(museMenuTests menuTestIcons PREFIX "/muse" FILES Muse.ico)
    add_dependencies(museMenuTests museAppAssets)
    add_test(NAME muse.wallpaper.playback COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museMenuTests> --playback "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg")
    if(WIN32)
        find_program(MUSE_PWSH NAMES pwsh)
        if(MUSE_PWSH)
            add_test(NAME muse.app.login COMMAND ${MUSE_GUI_TEST_WRAPPER} "${MUSE_PWSH}" -NoProfile -File
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/LoginStartupTest.ps1" -Exe "$<TARGET_FILE:museApp>"
                -Audio "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg")
            set_tests_properties(muse.app.login PROPERTIES TIMEOUT 35 RUN_SERIAL TRUE LABELS "gui;gui-host"
                ENVIRONMENT "MUSE_TEST_QUIET=1")
        endif()
    endif()
    set_tests_properties(muse.wallpaper.playback PROPERTIES TIMEOUT 40 RUN_SERIAL TRUE LABELS "gui;gui-host"
        ENVIRONMENT "MUSE_TEST_QUIET=1"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    foreach(scale IN ITEMS 1 1.5)
        add_test(NAME muse.app.menus.${scale} COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museMenuTests> "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg"
            "${CMAKE_CURRENT_BINARY_DIR}/menu-check-${scale}")
        set_tests_properties(muse.app.menus.${scale} PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE LABELS "gui;gui-host"
            ENVIRONMENT "QT_SCREEN_SCALE_FACTORS=1;QT_SCALE_FACTOR=${scale};MUSE_TEST_QUIET=1"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endforeach()
    add_executable(museAppModelTests tests/ModelTests.cpp)
    target_link_libraries(museAppModelTests PRIVATE museAppModel)
    if(MSVC)
        target_compile_options(museAppModelTests PRIVATE /utf-8 /W4)
    endif()
    add_test(NAME muse.app.model COMMAND museAppModelTests "${PROJECT_SOURCE_DIR}")
    set_tests_properties(muse.app.model PROPERTIES LABELS "headless;unit")
    add_executable(museWebSurfaceTests tests/WebSurfaceTests.cpp)
    target_link_libraries(museWebSurfaceTests PRIVATE museWebSurface)
    add_test(NAME muse.app.websurface COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museWebSurfaceTests>)
    add_test(NAME muse.app.webengine COMMAND ${MUSE_GUI_TEST_WRAPPER} $<TARGET_FILE:museApp> --smoke --preview
        --audio-file "${PROJECT_SOURCE_DIR}/tests/fixtures/tone.ogg"
        --data-dir "${CMAKE_CURRENT_BINARY_DIR}/smoke-data"
        --report "${CMAKE_CURRENT_BINARY_DIR}/smoke-report.json")
    set_tests_properties(muse.app.model muse.app.websurface muse.app.webengine PROPERTIES
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    set_tests_properties(muse.app.webengine PROPERTIES TIMEOUT 40 RUN_SERIAL TRUE LABELS "gui;gui-host" ENVIRONMENT "MUSE_TEST_QUIET=1")
    set_tests_properties(muse.app.websurface PROPERTIES TIMEOUT 20 RUN_SERIAL TRUE LABELS "gui;gui-host" ENVIRONMENT "MUSE_TEST_QUIET=1")
endif()
