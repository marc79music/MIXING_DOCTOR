cmake_minimum_required(VERSION 3.22)

project(MixingDoctor VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(MD_BUILD_TESTS "Build automated unit tests" ON)
option(MD_ENABLE_JUCE "Configure JUCE 9.0.6 dependency" OFF)
option(MD_BUILD_PLUGINS "Build AUv2 plugin targets (requires macOS + MD_ENABLE_JUCE=ON)" OFF)

if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target macOS architecture")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "Minimum macOS deployment target")
endif()

if(MD_BUILD_PLUGINS AND NOT MD_ENABLE_JUCE)
    message(STATUS "[MixingDoctor] Enabling MD_ENABLE_JUCE because MD_BUILD_PLUGINS=ON")
    set(MD_ENABLE_JUCE ON CACHE BOOL "Configure JUCE 9.0.6 dependency" FORCE)
endif()

if(MD_ENABLE_JUCE)
    include(cmake/FetchJuce.cmake)
endif()

add_library(MixingDoctorDsp STATIC
    plugins/common/dsp/IntegratedLoudness.cpp
    plugins/common/dsp/TruePeak.cpp
)

target_include_directories(MixingDoctorDsp
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/plugins/common
)

target_compile_features(MixingDoctorDsp PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(MixingDoctorDsp PRIVATE /W4 /WX)
else()
    target_compile_options(MixingDoctorDsp PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)
endif()

add_library(MixingDoctorCore STATIC
    core/src/Uuid.cpp
    core/src/BasicAnalyzer.cpp
    core/src/UdsTransport.cpp
    core/src/SessionRegistry.cpp
    core/src/TrackRuntime.cpp
    core/src/MasterRuntime.cpp
)

target_include_directories(MixingDoctorCore
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/core/include
)

target_compile_features(MixingDoctorCore PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(MixingDoctorCore PRIVATE /W4 /WX)
else()
    target_compile_options(MixingDoctorCore PRIVATE -Wall -Wextra -Wpedantic -Wconversion)
endif()

find_package(Threads REQUIRED)
target_link_libraries(MixingDoctorCore
    PUBLIC
        Threads::Threads
        MixingDoctorDsp
)

if(MD_BUILD_PLUGINS AND APPLE)
    add_subdirectory(plugins)
elseif(MD_BUILD_PLUGINS AND NOT APPLE)
    message(WARNING "[MixingDoctor] MD_BUILD_PLUGINS=ON requested on non-Apple host; AUv2 plugins require macOS. Skipping plugins directory.")
endif()

if(MD_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
