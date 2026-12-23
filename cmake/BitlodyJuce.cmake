# All JUCE modules are compiled exactly once, into the static library bitlody_juce. Everything else
# links that library, so tests and tools do not rebuild JUCE.
set(BITLODY_JUCE_TAG 9.0.7)

if(NOT BITLODY_JUCE_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE/CMakeLists.txt")
    set(BITLODY_JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE")
endif()

if(BITLODY_JUCE_DIR)
    message(STATUS "Bitlody: JUCE from ${BITLODY_JUCE_DIR}")
    add_subdirectory("${BITLODY_JUCE_DIR}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
else()
    message(STATUS "Bitlody: downloading JUCE ${BITLODY_JUCE_TAG}")
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        ${BITLODY_JUCE_TAG}
        GIT_SHALLOW    TRUE
        GIT_PROGRESS   TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

add_library(bitlody_juce STATIC)

if(BITLODY_VST2_SDK_DIR)
    juce_set_vst2_sdk_path("${BITLODY_VST2_SDK_DIR}")
    target_link_libraries(bitlody_juce PRIVATE juce_vst2_sdk)
endif()

target_link_libraries(bitlody_juce
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_audio_devices
        juce::juce_audio_basics
        juce::juce_dsp
        juce::juce_opengl
        juce::juce_gui_extra
        juce::juce_gui_basics
        juce::juce_graphics
        juce::juce_data_structures
        juce::juce_events
        juce::juce_core
    PUBLIC
        juce::juce_recommended_config_flags)

target_compile_definitions(bitlody_juce
    PUBLIC
        JUCE_STANDALONE_APPLICATION=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_REPORT_APP_USAGE=0
        JUCE_MODAL_LOOPS_PERMITTED=1      # only for runDispatchLoopUntil() in tools and tests; the app never opens modal loops
        JUCE_STRICT_REFCOUNTEDPOINTER=1
        JUCE_CATCH_UNHANDLED_EXCEPTIONS=0
        JUCE_USE_FLAC=1
        JUCE_USE_OGGVORBIS=1
        JUCE_USE_MP3AUDIOFORMAT=1
        JUCE_PLUGINHOST_VST3=1
        JUCE_PLUGINHOST_LV2=$<BOOL:${BITLODY_HOST_LV2}>
        JUCE_PLUGINHOST_VST=$<BOOL:${BITLODY_VST2_SDK_DIR}>
        JUCE_VST3_CAN_REPLACE_VST2=0
        $<$<PLATFORM_ID:Darwin>:JUCE_PLUGINHOST_AU=1>
        $<$<PLATFORM_ID:Darwin>:JUCE_SILENCE_XCODE_15_LINKER_WARNING=1>
        $<$<PLATFORM_ID:Darwin>:GL_SILENCE_DEPRECATION=1>
        $<$<PLATFORM_ID:Windows>:JUCE_ASIO=1>
        $<$<PLATFORM_ID:Windows>:JUCE_WASAPI=1>
        $<$<PLATFORM_ID:Windows>:JUCE_DIRECTSOUND=1>
        $<$<PLATFORM_ID:Windows>:JUCE_USE_WINDOWS_MEDIA_FORMAT=1>
    INTERFACE
        $<TARGET_PROPERTY:bitlody_juce,COMPILE_DEFINITIONS>)

target_include_directories(bitlody_juce SYSTEM INTERFACE $<TARGET_PROPERTY:bitlody_juce,INCLUDE_DIRECTORIES>)

set_target_properties(bitlody_juce PROPERTIES
    POSITION_INDEPENDENT_CODE TRUE
    VISIBILITY_INLINES_HIDDEN TRUE
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    FOLDER "third_party")

# Small header-only dependencies are vendored; see third_party/README.md for versions and licences.
add_library(bitlody_third_party INTERFACE)
target_include_directories(bitlody_third_party SYSTEM INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/json"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/httplib"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/signalsmith"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tsf")
if(WIN32)
    target_link_libraries(bitlody_third_party INTERFACE ws2_32 crypt32)
endif()
