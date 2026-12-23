# Small VST3 plug-ins for tests/host. They stay in the build folder and are never installed.
#
# Each juce_add_plugin target compiles the JUCE modules once more, which takes a minute without ccache;
# therefore they are only built with -DBITLODY_BUILD_TEST_PLUGINS=ON.
# No manifest: its generator would load the plug-in during the build, and BitlodyTestCrash would crash it.
function(bitlody_add_test_plugin name code)
    juce_add_plugin(${name}
        PRODUCT_NAME "${name}"
        COMPANY_NAME "Bitlody Tests"
        BUNDLE_ID "app.bitlody.tests.${name}"
        PLUGIN_MANUFACTURER_CODE Btld
        PLUGIN_CODE ${code}
        FORMATS VST3
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_AUTO_MANIFEST FALSE
        ${ARGN})
    target_sources(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp")
    target_compile_definitions(${name} PUBLIC
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_REPORT_APP_USAGE=0)
    target_link_libraries(${name} PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
    set_target_properties(${name} PROPERTIES FOLDER "tests/plugins")
    set_target_properties(${name}_VST3 PROPERTIES FOLDER "tests/plugins")
    # JUCE hides the symbols of plug-ins, but forgets those from Objective-C++. Many real plug-ins are like that.
    # The synth is left so on purpose: it crashes in a host that shows its own symbols (see below).
    if(NOT name STREQUAL "BitlodyTestSynth")
        set_target_properties(${name} ${name}_VST3 PROPERTIES OBJC_VISIBILITY_PRESET hidden OBJCXX_VISIBILITY_PRESET hidden)
    endif()
endfunction()

bitlody_add_test_plugin(BitlodyTestSynth Bts1 IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE VST3_CATEGORIES Instrument Synth)
bitlody_add_test_plugin(BitlodyTestGain  Btg1 VST3_CATEGORIES Fx Dynamics)
bitlody_add_test_plugin(BitlodyTestCrash Btc1 VST3_CATEGORIES Fx)

# Tells test_host where they are.
if(TARGET test_host)
    # A program that hosts plug-ins must keep the symbols of JUCE to itself. On macOS the loader merges visible C++
    # symbols of the program and of plug-ins made with JUCE, and then one of them frees the static data of the other.
    # Only new and delete stay visible, so that tests/support/NoAlloc.h also counts what the C++ library allocates.
    if(APPLE)
        target_link_options(test_host PRIVATE "LINKER:-exported_symbol,_main,-exported_symbol,__Zn*,-exported_symbol,__Zd*")
    endif()
    foreach(plugin Synth Gain Crash)
        get_target_property(file BitlodyTest${plugin}_VST3 JUCE_PLUGIN_ARTEFACT_FILE)
        string(TOUPPER ${plugin} upper)
        target_compile_definitions(test_host PRIVATE "BITLODY_TEST_${upper}=\"${file}\"")
        add_dependencies(test_host BitlodyTest${plugin}_VST3)
    endforeach()
endif()
