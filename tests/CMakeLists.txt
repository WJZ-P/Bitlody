# One test program per module: tests/<module>/*.cpp -> test_<module>.
add_library(catch2 STATIC "${CMAKE_SOURCE_DIR}/third_party/catch2/catch_amalgamated.cpp")
target_include_directories(catch2 SYSTEM PUBLIC "${CMAKE_SOURCE_DIR}/third_party/catch2")
set_target_properties(catch2 PROPERTIES FOLDER "third_party")

function(bitlody_add_test module)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${module}/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/${module}/*.h")
    if(NOT sources)
        return()
    endif()
    add_executable(test_${module} ${sources} "${CMAKE_CURRENT_SOURCE_DIR}/support/Watchdog.cpp")
    target_link_libraries(test_${module} PRIVATE catch2 bitlody_${module} ${ARGN})
    target_include_directories(test_${module} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    if(WIN32)
        target_link_libraries(test_${module} PRIVATE dbghelp)       # support/Watchdog.cpp
    endif()
    target_compile_definitions(test_${module} PRIVATE BITLODY_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    set_target_properties(test_${module} PROPERTIES FOLDER "tests")
    bitlody_warnings(test_${module})
    # The amalgamated Catch2 brings main(); tests that need the message thread create their own ScopedJuceInitialiser_GUI.
    # The slowest programs run in parts, side by side: `ctest -R server` still runs all of them.
    set(parts_of_server 4)
    set(parts_of_ui_controls 6)
    set(parts_of_effects 3)
    if(DEFINED parts_of_${module})
        set(count ${parts_of_${module}})
        foreach(part RANGE 1 ${count})
            math(EXPR index "${part} - 1")
            add_test(NAME ${module}.${part} COMMAND test_${module} --order lex --shard-count ${count} --shard-index ${index})
        endforeach()
    else()
        add_test(NAME ${module} COMMAND test_${module})
    endif()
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

# The optional piano worker has a dependency-free decoder test. The host needs no Python.
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME transcription_worker COMMAND "${Python3_EXECUTABLE}" -I -B "${CMAKE_CURRENT_SOURCE_DIR}/transcription/worker_tests.py")
endif()
