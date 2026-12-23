option(BITLODY_BUILD_TESTS        "Build the test suites"                                    ON)
option(BITLODY_BUILD_TEST_PLUGINS "Build the small VST3 plug-ins used by the hosting tests"   OFF)
option(BITLODY_USE_CCACHE         "Use ccache/sccache when it is installed"                   ON)
option(BITLODY_HOST_LV2           "Host LV2 plug-ins as well as VST3 (and AU on macOS)"       OFF)

set(BITLODY_JUCE_DIR ""     CACHE PATH "JUCE checkout to use. Empty: third_party/JUCE, or a download of the pinned tag")
set(BITLODY_VST2_SDK_DIR "" CACHE PATH "Optional VST 2.4 SDK; when set, legacy VST2 plug-ins can be loaded too")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

get_property(_bitlody_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT _bitlody_multi_config AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Debug, Release, RelWithDebInfo or MinSizeRel" FORCE)
endif()

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0 CACHE STRING "Oldest supported macOS" FORCE)
endif()

if(MSVC)
    # Static CRT keeps the release a single .exe without a redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8 /permissive- /Zc:__cplusplus /bigobj)
    if(CMAKE_GENERATOR MATCHES "Visual Studio")
        add_compile_options(/MP)            # Ninja starts one compiler for each file, there it would only confuse a compiler cache
    endif()
else()
    # Line tables are enough for backtraces and keep the build folders small.
    string(REPLACE "-g" "-gline-tables-only" CMAKE_CXX_FLAGS_RELWITHDEBINFO    "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "-g" "-gline-tables-only" CMAKE_C_FLAGS_RELWITHDEBINFO      "${CMAKE_C_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "-g" "-gline-tables-only" CMAKE_OBJCXX_FLAGS_RELWITHDEBINFO "${CMAKE_OBJCXX_FLAGS_RELWITHDEBINFO}")
    string(REPLACE "-g" "-gline-tables-only" CMAKE_OBJC_FLAGS_RELWITHDEBINFO   "${CMAKE_OBJC_FLAGS_RELWITHDEBINFO}")
endif()

if(WIN32)
    # Not UNICODE/_UNICODE: JUCE sets them where it needs them, and they would turn main() of the tests into wmain().
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00 WINVER=0x0A00)
endif()

if(BITLODY_USE_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    # Build servers for Windows have an old ccache lying around that does not know MSVC; sccache does.
    if(WIN32)
        find_program(BITLODY_CCACHE NAMES sccache ccache)
    else()
        find_program(BITLODY_CCACHE NAMES ccache sccache)
    endif()
    if(BITLODY_CCACHE AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
        foreach(_lang C CXX OBJC OBJCXX)
            set(CMAKE_${_lang}_COMPILER_LAUNCHER "${BITLODY_CCACHE}")
        endforeach()
        message(STATUS "Bitlody: compiler cache ${BITLODY_CCACHE}")
    endif()
endif()
