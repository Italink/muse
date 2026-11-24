set(MUSE_WEBVIEW2_SDK "" CACHE PATH "Extracted Microsoft.Web.WebView2 NuGet package")
set(MUSE_JSON_INCLUDE_DIR "" CACHE PATH "Directory containing the nlohmann json.hpp single header")
if(NOT EXISTS "${MUSE_WEBVIEW2_SDK}/build/native/include/WebView2.h")
    message(FATAL_ERROR "Set MUSE_WEBVIEW2_SDK to the extracted WebView2 SDK package")
endif()
if(NOT EXISTS "${MUSE_JSON_INCLUDE_DIR}/json.hpp")
    message(FATAL_ERROR "Set MUSE_JSON_INCLUDE_DIR to the directory containing json.hpp")
endif()
set(webview_native "${MUSE_WEBVIEW2_SDK}/build/native")
string(TOLOWER "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}" webview_architecture)
if(webview_architecture STREQUAL "win32")
    set(webview_architecture x86)
endif()

set(app_output "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
add_executable(museApp WIN32 Main.cpp NowPlaying.cpp StateStore.cpp WidgetToolbar.cpp Muse.rc)
set_target_properties(museApp PROPERTIES OUTPUT_NAME muse RUNTIME_OUTPUT_DIRECTORY "${app_output}")
target_compile_definitions(museApp PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(museApp PRIVATE /utf-8 /W4)
target_include_directories(museApp PRIVATE "${webview_native}/include" "${MUSE_JSON_INCLUDE_DIR}")
target_link_libraries(museApp PRIVATE muse::muse
    "${webview_native}/${webview_architecture}/WebView2LoaderStatic.lib"
    ole32 user32 gdi32 gdiplus comctl32 shell32 advapi32 crypt32 dwmapi windowsapp winhttp)
if(TARGET muse::Stems)
    target_compile_definitions(museApp PRIVATE MUSE_HAS_STEMS)
    target_link_libraries(museApp PRIVATE muse::Stems)
endif()

add_custom_target(museAppAssets ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/hub" "${app_output}/hub"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars" "${app_output}/wallpapers/spectrum-bars"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/widgets/now-playing" "${app_output}/widgets/now-playing"
    VERBATIM
)
add_dependencies(museApp museAppAssets)

install(TARGETS museApp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY hub DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY "${PROJECT_SOURCE_DIR}/wallpapers/spectrum-bars" DESTINATION "${CMAKE_INSTALL_BINDIR}/wallpapers")
install(DIRECTORY "${PROJECT_SOURCE_DIR}/widgets/now-playing" DESTINATION "${CMAKE_INSTALL_BINDIR}/widgets")
