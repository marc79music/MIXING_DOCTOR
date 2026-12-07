if(NOT APPLE)
    message(STATUS "[MixingDoctor] Building AU targets is intended for macOS (skipping AU formats on non-Apple hosts).")
endif()

set(MD_PLUGIN_FORMATS AU)

juce_add_plugin(MixingDoctorTrack
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "MixingDoctor"
    BUNDLE_ID "com.mixingdoctor.track"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE MxDr
    PLUGIN_CODE Mdtr
    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_EXPORT_PREFIX MixingDoctorTrackAU
    FORMATS ${MD_PLUGIN_FORMATS}
    PRODUCT_NAME "MIXING DOCTOR TRACK"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    SUPPRESS_AU_PLIST_RESOURCE_USAGE TRUE
)

target_sources(MixingDoctorTrack
    PRIVATE
        common/MixingDoctorPluginUtils.hpp
        common/MixingDoctorUi.hpp
        track/TrackPluginProcessor.hpp
        track/TrackPluginProcessor.cpp
        track/TrackPluginEditor.hpp
        track/TrackPluginEditor.cpp
)

target_include_directories(MixingDoctorTrack
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/common
        ${CMAKE_CURRENT_SOURCE_DIR}/track
)

target_compile_definitions(MixingDoctorTrack
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(MixingDoctorTrack
    PRIVATE
        MixingDoctorCore
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)

juce_add_plugin(MixingDoctorMaster
    VERSION ${PROJECT_VERSION}
    COMPANY_NAME "MixingDoctor"
    BUNDLE_ID "com.mixingdoctor.master"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE MxDr
    PLUGIN_CODE Mdms
    AU_MAIN_TYPE kAudioUnitType_Effect
    AU_EXPORT_PREFIX MixingDoctorMasterAU
    FORMATS ${MD_PLUGIN_FORMATS}
    PRODUCT_NAME "MIXING DOCTOR MASTER"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
    SUPPRESS_AU_PLIST_RESOURCE_USAGE TRUE
)

target_sources(MixingDoctorMaster
    PRIVATE
        common/MixingDoctorPluginUtils.hpp
        common/MixingDoctorUi.hpp
        master/MasterPluginProcessor.hpp
        master/MasterPluginProcessor.cpp
        master/MasterPluginEditor.hpp
        master/MasterPluginEditor.cpp
)

target_include_directories(MixingDoctorMaster
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/common
        ${CMAKE_CURRENT_SOURCE_DIR}/master
)

target_compile_definitions(MixingDoctorMaster
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(MixingDoctorMaster
    PRIVATE
        MixingDoctorCore
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
