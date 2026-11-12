cmake_minimum_required(VERSION 3.16)

project(SpectrumEngine LANGUAGES CXX)
include(CTest)

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set_property(GLOBAL PROPERTY USE_FOLDERS ON)

file(GLOB PROJECT_SOURCE FILES Src/*.h Src/*.cpp)

add_subdirectory(3rdParty/fftw3)
add_subdirectory(Demo)

add_library(SpectrumEngine
    ${PROJECT_SOURCE}
    Src/Spectrum/Analysis.h Src/Spectrum/Analysis.cpp
)
target_compile_options(SpectrumEngine PRIVATE /utf-8)
set_source_files_properties(Src/Spectrum/Analysis.cpp PROPERTIES
    COMPILE_DEFINITIONS "NOMINMAX;WIN32_LEAN_AND_MEAN" COMPILE_OPTIONS "/W4")
set_target_properties(fftw3 PROPERTIES 
                      FOLDER "3rdParty")

target_link_libraries(SpectrumEngine PUBLIC fftw3)

target_include_directories(
    SpectrumEngine PUBLIC 
    Src
    3rdparty/fftw3/api
)

if(BUILD_TESTING)
    add_subdirectory(Tests)
endif()

