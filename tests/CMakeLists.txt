# One test program per module: tests/<module>/*.cpp -> test_<module>.
add_library(catch2 STATIC "${CMAKE_SOURCE_DIR}/third_party/catch2/catch_amalgamated.cpp")
target_include_directories(catch2 SYSTEM PUBLIC "${CMAKE_SOURCE_DIR}/third_party/catch2")
set_target_properties(catch2 PROPERTIES FOLDER "third_party")

function(bitlody_add_test module)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/${module}/*.h")
    if(NOT sources)
        return()
    endif()
    add_executable(test_${module} ${sources})
    target_link_libraries(test_${module} PRIVATE catch2 bitlody_${module} ${ARGN})
    target_include_directories(test_${module} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(test_${module} PRIVATE BITLODY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    set_target_properties(test_${module} PROPERTIES FOLDER "tests")
    bitlody_warnings(test_${module})
    # The amalgamated Catch2 brings main(); tests that need the message thread create their own ScopedJuceInitialiser_GUI.
    add_test(NAME ${module} COMMAND test_${module})
endfunction()

foreach(module core music dsp devices chip analog effects host engine gfx api commands server boot ui_base ui_controls ui_overlay)
    bitlody_add_test(${module})
endforeach()
set_tests_properties(host PROPERTIES RUN_SERIAL TRUE)       # plugs in MIDI keyboards that all other programs see, too
bitlody_add_test(assistant bitlody_boot)
# Panels are tested with a complete session, so that their buttons run the real commands.
foreach(module ui_song ui_arrange ui_pianoroll ui_stepgrid ui_audioclip ui_mixer ui_devices ui_browser ui_statusbar ui_topbar ui_settings ui_ai ui)
    bitlody_add_test(${module} bitlody_boot)
endforeach()

# Small VST3 plug-ins that test_host loads; plugins/CMakeLists.txt also tells it where they are.
if(BITLODY_BUILD_TEST_PLUGINS)
    add_subdirectory(plugins)
endif()
