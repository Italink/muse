cmake_minimum_required(VERSION 3.16)

project(SpectrumEngine VERSION 0.2.0 LANGUAGES CXX)
include(CTest)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

file(GLOB PROJECT_SOURCE FILES Src/*.h Src/*.cpp)

add_subdirectory(3rdParty/fftw3)
add_library(spectrum_vorbis STATIC 3rdparty/stb_vorbis/stb_vorbis_impl.cpp)
target_compile_definitions(spectrum_vorbis PRIVATE _CRT_SECURE_NO_WARNINGS)
set_target_properties(spectrum_vorbis PROPERTIES FOLDER "3rdParty")

add_library(SpectrumEngine STATIC
    ${PROJECT_SOURCE}
    Src/Spectrum/Analysis.h Src/Spectrum/Analysis.cpp
    Src/Spectrum/Session.h Src/Spectrum/Session.cpp
)
target_compile_options(SpectrumEngine PRIVATE /utf-8)
set_source_files_properties(Src/Spectrum/Analysis.cpp Src/Spectrum/Session.cpp PROPERTIES
    COMPILE_DEFINITIONS "NOMINMAX;WIN32_LEAN_AND_MEAN" COMPILE_OPTIONS "/W4")
set_target_properties(fftw3 PROPERTIES 
                      FOLDER "3rdParty")

target_link_libraries(SpectrumEngine PUBLIC $<BUILD_INTERFACE:fftw3> $<INSTALL_INTERFACE:FFTW3::fftw3>)
target_link_libraries(SpectrumEngine PRIVATE spectrum_vorbis ole32 uuid propsys winmm mfplat mfreadwrite mfuuid)

target_include_directories(
    SpectrumEngine PUBLIC 
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/Src>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/fftw3/api>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

option(SPECTRUM_BUILD_DEMOS "Build Console and Qt examples" ON)
if(SPECTRUM_BUILD_DEMOS)
    add_subdirectory(Demo)
endif()
if(BUILD_TESTING)
    add_subdirectory(Tests)
endif()

install(TARGETS SpectrumEngine spectrum_vorbis EXPORT SpectrumEngineTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY Src/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h")
install(EXPORT SpectrumEngineTargets NAMESPACE SpectrumEngine:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/SpectrumEngine)
configure_package_config_file(cmake/SpectrumEngineConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfig.cmake INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/SpectrumEngine)
write_basic_package_version_file(${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfigVersion.cmake
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/SpectrumEngineConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/SpectrumEngine)
install(FILES README.md docs/design/production-engine.md docs/design/production-engine-validation.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/SpectrumEngine)
install(FILES 3rdparty/fftw3/COPYING DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/SpectrumEngine RENAME FFTW-COPYING)
install(FILES 3rdparty/stb_vorbis/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/SpectrumEngine RENAME stb_vorbis-LICENSE)

