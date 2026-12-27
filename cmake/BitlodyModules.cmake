function(bitlody_warnings target)
    if(MSVC)
        # 4100 unused parameter, 4244/4267/4305 numeric narrowing, 4458 shadowed member: noise in DSP and UI code.
        target_compile_options(${target} PRIVATE /W4 /wd4100 /wd4244 /wd4267 /wd4305 /wd4458 /wd4127)
    else()
        # Pedantic + these errors keep GNU extensions, which MSVC rejects, out of the code base.
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic -Wno-unused-parameter -Wno-missing-field-initializers
            -Werror=vla -Werror=return-type -Werror=reorder)
    endif()
endfunction()

# bitlody_add_module(<name> [DIR <folder below src>] [DEPS <module or target>...]) -> static library bitlody_<name>
# Sources: src/<DIR or name>/**. The sub-folders of "devices", "api" and "ui_base" are modules of their own.
function(bitlody_add_module name)
    cmake_parse_arguments(M "" "DIR" "DEPS" ${ARGN})
    set(glob GLOB_RECURSE)
    if(name STREQUAL "devices" OR name STREQUAL "api" OR name STREQUAL "ui_base")
        set(glob GLOB)
    endif()
    if(NOT M_DIR)
        set(M_DIR ${name})
    endif()
    set(dir "${CMAKE_CURRENT_SOURCE_DIR}/src/${M_DIR}")
    file(${glob} sources CONFIGURE_DEPENDS "${dir}/*.cpp" "${dir}/*.h")
    if(APPLE)
        file(${glob} mac_sources CONFIGURE_DEPENDS "${dir}/*.mm")
        list(APPEND sources ${mac_sources})
    endif()

    set(target bitlody_${name})
    if(NOT sources MATCHES "\\.(cpp|mm)")   # header-only so far
        add_library(${target} INTERFACE)
        target_include_directories(${target} INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        target_link_libraries(${target} INTERFACE bitlody_juce bitlody_third_party)
        foreach(dep ${M_DEPS})
            if(TARGET ${dep})
                target_link_libraries(${target} INTERFACE ${dep})
            else()
                target_link_libraries(${target} INTERFACE bitlody_${dep})
            endif()
        endforeach()
        return()
    endif()
    add_library(${target} STATIC ${sources})
    set_target_properties(${target} PROPERTIES LINKER_LANGUAGE CXX FOLDER "bitlody" POSITION_INDEPENDENT_CODE TRUE)
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(${target} PUBLIC bitlody_juce bitlody_third_party)
    foreach(dep ${M_DEPS})
        if(TARGET ${dep})
            target_link_libraries(${target} PUBLIC ${dep})
        else()
            target_link_libraries(${target} PUBLIC bitlody_${dep})
        endif()
    endforeach()
    target_compile_definitions(${target} PUBLIC BITLODY_VERSION="${PROJECT_VERSION}")
    source_group(TREE "${dir}" FILES ${sources})
    bitlody_warnings(${target})
endfunction()

# Everything in assets/ is embedded in the programs (namespace bitlody_assets), so there is nothing to install.
function(bitlody_add_assets)
    file(GLOB_RECURSE files CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/*.ttz"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/*.icons"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/sprites/*.sprites"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/themes/*.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang/*.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/demos/*.bitlody"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/transcription/kong.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/docs/*.md")
    # Only the UI sizes go in the texture atlas. JUCE packages the 1024px artwork separately.
    foreach(size 16 24 32 48 64 96 192)
        list(APPEND files "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-${size}.png")
    endforeach()
    juce_add_binary_data(bitlody_assets HEADER_NAME BitlodyAssets.h NAMESPACE bitlody_assets SOURCES ${files})
    set_target_properties(bitlody_assets PROPERTIES POSITION_INDEPENDENT_CODE TRUE FOLDER "bitlody")
endfunction()

function(bitlody_add_app)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/app/*.h")
    if(APPLE)
        file(GLOB_RECURSE mac_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/app/*.mm")
        list(APPEND sources ${mac_sources})
    endif()
    if(NOT sources)
        return()
    endif()
    set(icon_args)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-1024.png")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-1024.png" "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-32.png")
        set(icon_args ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-1024.png"
                      ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/icon-32.png")
    endif()
    # Song files: their own name and icon in the Finder. The Windows installer registers the same.
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/assets/macos/song-type.plist" song_type)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/macos/song-type.plist")
    juce_add_gui_app(Bitlody
        PRODUCT_NAME "Bitlody"
        COMPANY_NAME "Bitlody"
        BUNDLE_ID "app.bitlody.daw"
        VERSION "${PROJECT_VERSION}"
        PLIST_TO_MERGE "${song_type}"
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "Bitlody records audio tracks from your microphone or audio interface."
        ${icon_args})
    target_sources(Bitlody PRIVATE ${sources})
    if(APPLE)
        set(resources "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/song.icns")
        set_source_files_properties(${resources} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
        foreach(language en zh-Hans zh-Hant)
            set(words "${CMAKE_CURRENT_SOURCE_DIR}/assets/macos/${language}.lproj/InfoPlist.strings")
            set_source_files_properties("${words}" PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/${language}.lproj")
            list(APPEND resources "${words}")
        endforeach()
        target_sources(Bitlody PRIVATE ${resources})
    endif()
    target_link_libraries(Bitlody PRIVATE bitlody_ui bitlody_boot)
    set_target_properties(Bitlody PROPERTIES FOLDER "programs")
    if(WIN32)
        target_link_libraries(Bitlody PRIVATE dwmapi imm32)
    endif()
    bitlody_warnings(Bitlody)
    set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT Bitlody)
endfunction()

# bitlody-cli: command line client and MCP stdio bridge. A plain console program so that it can be
# launched by AI clients on Windows with working stdin/stdout.
function(bitlody_add_cli)
    file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/cli/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/cli/*.h")
    if(NOT sources)
        return()
    endif()
    add_executable(bitlody-cli ${sources})
    target_include_directories(bitlody-cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(bitlody-cli PRIVATE bitlody_core)
    set_target_properties(bitlody-cli PROPERTIES FOLDER "programs")
    bitlody_warnings(bitlody-cli)
endfunction()

# Renders views to PNG on the CPU, without a window or a GPU; see tools/ui_shot/main.cpp.
# bitlody_add_shot(<program> <ui module> [<factory function of a single panel>])
function(bitlody_add_shot name module)
    add_executable(${name} EXCLUDE_FROM_ALL "${CMAKE_CURRENT_SOURCE_DIR}/tools/ui_shot/main.cpp")
    target_link_libraries(${name} PRIVATE bitlody_${module} bitlody_boot)
    if(ARGC GREATER 2)
        target_compile_definitions(${name} PRIVATE BITLODY_SHOT_FACTORY=${ARGV2})
    endif()
    set_target_properties(${name} PROPERTIES FOLDER "tools")
    bitlody_warnings(${name})
endfunction()
