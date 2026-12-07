include(FetchContent)

set(MD_JUCE_PATH "" CACHE PATH "Optional local path to an existing JUCE 9.0.6 checkout")
set(MD_JUCE_GIT_TAG "9.0.6" CACHE STRING "Pinned JUCE release tag")

if(MD_JUCE_PATH AND EXISTS "${MD_JUCE_PATH}/CMakeLists.txt")
    message(STATUS "[MixingDoctor] Using local JUCE checkout at: ${MD_JUCE_PATH}")
    add_subdirectory("${MD_JUCE_PATH}" "${CMAKE_CURRENT_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
else()
    message(STATUS "[MixingDoctor] Fetching pinned JUCE tag: ${MD_JUCE_GIT_TAG}")
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${MD_JUCE_GIT_TAG}
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(JUCE)
endif()
