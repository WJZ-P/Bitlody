# CMake toolchain file: builds Windows x64 programs on a Mac with llvm-mingw (clang, lld, the UCRT
# flavour of mingw-w64, libc++). For wincheck.sh; the shipping Windows build is made with MSVC.
#
# LLVM_MINGW_ROOT, an environment variable or a -D cache variable, is the folder that contains
# bin/x86_64-w64-mingw32-clang++.

if(NOT LLVM_MINGW_ROOT)
    set(LLVM_MINGW_ROOT "$ENV{LLVM_MINGW_ROOT}")
endif()

# try_compile() runs this file again in a nested project, which must see the same value.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW_ROOT)

set(_wc_prefix "${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32")

if(NOT EXISTS "${_wc_prefix}-clang++")
    message(FATAL_ERROR
        "llvm-mingw not found: there is no '${_wc_prefix}-clang++'. Unpack a release of llvm-mingw "
        "(ucrt, for macOS) somewhere and point LLVM_MINGW_ROOT at it.")
endif()

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_VERSION 10.0)
set(CMAKE_SYSTEM_PROCESSOR AMD64)     # spelled as on a real Windows machine

set(CMAKE_C_COMPILER   "${_wc_prefix}-clang")
set(CMAKE_CXX_COMPILER "${_wc_prefix}-clang++")
set(CMAKE_RC_COMPILER  "${_wc_prefix}-windres")

# Things that cl.exe and the Windows SDK do by default:
#   -fms-extensions   #pragma comment (lib, ...), __declspec (uuid (...)), __uuidof
#   _WIN32_WINNT      target Windows 10 (mingw-w64 defaults to Windows 7)
set(CMAKE_C_FLAGS_INIT   "-fms-extensions -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00")
# -fms-extensions also silences narrowing in braces, which MSVC rejects: long n { vector.size() };
# The hardened libc++ stops where MSVC's debug library does: v[0] of an empty vector, sort with <=.
set(CMAKE_CXX_FLAGS_INIT "${CMAKE_C_FLAGS_INIT} -Werror=c++11-narrowing -D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG")

# Put libc++ and libunwind inside the binaries: they then only need DLLs that Windows has.
foreach(_wc_kind EXE SHARED MODULE)
    set(CMAKE_${_wc_kind}_LINKER_FLAGS_INIT "-static")
endforeach()

set(CMAKE_FIND_ROOT_PATH "${LLVM_MINGW_ROOT}/x86_64-w64-mingw32")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
