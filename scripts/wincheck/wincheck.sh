#!/usr/bin/env bash
# Compiles a CMake project for Windows x64 on a Mac, with llvm-mingw. It finds most Windows mistakes
# without a Windows machine; it does not replace a build with MSVC.
#
#   wincheck.sh <source folder> <build folder> [targets...] [-DNAME=value...]
#
#   -DBITLODY_JUCE_DIR=<folder>   patched JUCE copy to use. Without it one is made with prepare-juce.sh.
#
# Environment:
#   LLVM_MINGW_ROOT        folder with bin/x86_64-w64-mingw32-clang++        (required)
#   WINCHECK_CACHE         patched JUCE and ccache files; default <build folder>/.wincheck. Point several
#                          build folders at the same cache to share them.
#   WINCHECK_BUILD_TYPE    default RelWithDebInfo
#   WINCHECK_JOBS          default: as many as there are cores
#   WINCHECK_WINE          optional Wine program (or a wrapper around it): "ctest --test-dir <build folder>"
#                          and custom commands then run the Windows programs through it
#
# Prints only errors and warnings; the full log is <build folder>/wincheck.log.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
die() { echo "wincheck: $*" >&2; exit 2; }

[ $# -ge 2 ] || die "usage: wincheck.sh <source folder> <build folder> [targets...] [-DNAME=value...]"
[ -f "$1/CMakeLists.txt" ] || die "no CMakeLists.txt in '$1'"
[ -n "${LLVM_MINGW_ROOT:-}" ] || die "set LLVM_MINGW_ROOT to the unpacked llvm-mingw folder"
mkdir -p "$2"
source_dir="$(cd "$1" && pwd)"
build_dir="$(cd "$2" && pwd)"
shift 2

defines=()
targets=()
juce_given=no
for arg in "$@"; do
    case "$arg" in
        -DBITLODY_JUCE_DIR=*|-DBITLODY_JUCE_DIR:*) juce_given=yes; defines+=("$arg") ;;
        -*) defines+=("$arg") ;;
        *)  targets+=("$arg") ;;
    esac
done

cache="${WINCHECK_CACHE:-$build_dir/.wincheck}"
mkdir -p "$cache"
cache="$(cd "$cache" && pwd)"
log="$build_dir/wincheck.log"
export LLVM_MINGW_ROOT
export CCACHE_DIR="${CCACHE_DIR:-$cache/ccache}"
# JUCE builds a helper program for this computer during configuration, which must not see these.
unset CMAKE_TOOLCHAIN_FILE CC CXX CFLAGS CXXFLAGS LDFLAGS

if [ "$juce_given" = no ]; then
    "$here/prepare-juce.sh" "$cache/juce"
    defines+=("-DBITLODY_JUCE_DIR=$cache/juce")
fi

if command -v ccache > /dev/null; then
    defines+=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
fi

[ -z "${WINCHECK_WINE:-}" ] || defines+=("-DCMAKE_CROSSCOMPILING_EMULATOR=$WINCHECK_WINE")

configure=(cmake --fresh -S "$source_dir" -B "$build_dir" -G Ninja
    "-DCMAKE_TOOLCHAIN_FILE=$here/llvm-mingw.cmake"
    "-DCMAKE_BUILD_TYPE=${WINCHECK_BUILD_TYPE:-RelWithDebInfo}"
    "${defines[@]}")

# Ninja re-runs CMake by itself when a CMakeLists changes, so only new settings need a configure.
settings="${configure[*]} $(cksum < "$here/llvm-mingw.cmake")"
if [ ! -f "$build_dir/build.ninja" ] || [ "$(cat "$build_dir/.wincheck-settings" 2> /dev/null)" != "$settings" ]; then
    if ! "${configure[@]}" > "$log" 2>&1; then
        tail -n 40 "$log"
        echo "wincheck: CONFIGURE FAILED, full log: $log"
        exit 1
    fi
    echo "$settings" > "$build_dir/.wincheck-settings"
fi

build=(cmake --build "$build_dir")
[ ${#targets[@]} -eq 0 ] || build+=(--target "${targets[@]}")
build+=(-- -k 0)                        # keep going, to report the errors of every file at once
[ -z "${WINCHECK_JOBS:-}" ] || build+=(-j "$WINCHECK_JOBS")

result=0
"${build[@]}" > "$log" 2>&1 || result=1

grep -E '(error|warning): |^CMake Error|^FAILED: .*\.(exe|dll|vst3) ' "$log" | sed "s|$source_dir/||" | awk '!seen[$0]++' || true

if [ $result -ne 0 ]; then
    echo "wincheck: FAILED, full log: $log"
else
    echo "wincheck: OK, Windows build in $build_dir"
fi
exit $result
