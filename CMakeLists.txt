cmake_minimum_required(VERSION 3.24)

# MSVC: debug information inside the object files, otherwise ccache/sccache cannot cache anything.
if(POLICY CMP0141)
    set(CMAKE_POLICY_DEFAULT_CMP0141 NEW)
    cmake_policy(SET CMP0141 NEW)
    set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
endif()

project(Bitlody VERSION 0.1.0 DESCRIPTION "AI-native digital audio workstation" LANGUAGES C CXX)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Please configure into a separate folder, e.g.  cmake -B build")
endif()

if(APPLE)
    enable_language(OBJC OBJCXX)
endif()

include(cmake/BitlodyOptions.cmake)
include(cmake/BitlodyJuce.cmake)
include(cmake/BitlodyModules.cmake)

# ------------------------------------------------------------------------------------------------
# Modules, lowest layer first. Each lives in src/<name>/ and only sees the layers it lists.
# Sources are globbed, so adding a file to a module never requires touching CMake.
# ------------------------------------------------------------------------------------------------
bitlody_add_assets()
bitlody_add_module(core)                                   # song model, history, editing, files
bitlody_add_module(music    DEPS core)                     # note notation, chords, generators
bitlody_add_module(dsp      DEPS core)                     # oscillators, filters, analysis
bitlody_add_module(devices  DEPS dsp)                      # device contract and catalog; the devices themselves:
bitlody_add_module(chip     DEPS devices DIR devices/chip)     #   chip, FM and drum instruments
bitlody_add_module(analog   DEPS devices DIR devices/analog)   #   analog synth, sampler, SoundFont, strings
bitlody_add_module(effects  DEPS devices DIR devices/effects)  #   audio and note effects
bitlody_add_module(host     DEPS devices)                  # plug-ins and MIDI hardware
bitlody_add_module(engine   DEPS chip analog effects host) # realtime graph, recording, media, rendering
bitlody_add_module(gfx      DEPS core bitlody_assets)      # pixel canvas, software + OpenGL renderers
bitlody_add_module(api      DEPS engine gfx bitlody_assets) # command system, session, editor state
bitlody_add_module(commands DEPS api music DIR api/commands)   #   everything that can be done to a song
bitlody_add_module(server   DEPS api DIR api/server)           #   MCP/HTTP server, history, proposals, UI access
bitlody_add_module(boot     DEPS commands server DIR api/boot) #   puts a complete session together
bitlody_add_module(assistant DEPS api)                         # the built-in AI assistant, without user interface
bitlody_add_module(ui_base     DEPS api DIR ui)                    # view tree, themes, animation, input
bitlody_add_module(ui_controls DEPS ui_base DIR ui/controls)       # buttons, knobs, faders, fields, lists
bitlody_add_module(ui_overlay  DEPS ui_controls DIR ui/overlay)    # menus, dialogs, toasts, drag & drop, particles
bitlody_add_module(ui_song     DEPS ui_overlay DIR ui/song)        # controls bound to the song, menus and drags all panels share
foreach(panel topbar browser arrange pianoroll stepgrid mixer devices audioclip ai statusbar settings gallery concept)
    bitlody_add_module(ui_${panel} DEPS ui_song DIR ui/${panel})
endforeach()
target_link_libraries(bitlody_ui_pianoroll PUBLIC bitlody_music)
target_link_libraries(bitlody_ui_ai PUBLIC bitlody_assistant)
bitlody_add_module(ui DIR ui/main DEPS ui_topbar ui_browser ui_arrange ui_pianoroll ui_stepgrid ui_mixer ui_devices ui_audioclip ui_ai ui_statusbar ui_settings ui_gallery ui_concept)

# ------------------------------------------------------------------------------------------------
# Programs
# ------------------------------------------------------------------------------------------------
bitlody_add_app()
bitlody_add_cli()
bitlody_add_shot(ui_shot ui)                               # any panel by name
bitlody_add_shot(shot_topbar ui_topbar createTopBar)       # one panel each: builds without the others
bitlody_add_shot(shot_browser ui_browser createBrowser)
bitlody_add_shot(shot_arrange ui_arrange createArrangement)
bitlody_add_shot(shot_pianoroll ui_pianoroll createPianoRoll)
bitlody_add_shot(shot_stepgrid ui_stepgrid createStepGrid)
bitlody_add_shot(shot_mixer ui_mixer createMixer)
bitlody_add_shot(shot_devices ui_devices createDeviceChain)
bitlody_add_shot(shot_audioclip ui_audioclip createAudioEditor)
bitlody_add_shot(shot_ai ui_ai createAiPanel)
bitlody_add_shot(shot_statusbar ui_statusbar createStatusBar)
bitlody_add_shot(shot_settings ui_settings createSettings)
bitlody_add_shot(shot_gallery ui_gallery createGallery)

add_executable(bench EXCLUDE_FROM_ALL tools/bench/main.cpp) # engine and interface speed with a huge song
target_link_libraries(bench PRIVATE bitlody_ui bitlody_boot)
set_target_properties(bench PROPERTIES FOLDER "tools")
bitlody_warnings(bench)

include(cmake/BitlodyPackage.cmake)

if(BITLODY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
