#!/usr/bin/env bash
# Makes a copy of JUCE that llvm-mingw can compile, for scripts/wincheck/wincheck.sh.
#
#   prepare-juce.sh <output folder> [<JUCE checkout>]       default checkout: third_party/JUCE
#
# JUCE 9 refuses MinGW with an #error. The patch in this file removes that, fills the gaps in mingw-w64's
# headers, and gives JUCE a display tick under Wine. The checkout itself is never modified: the shipping
# Windows build uses MSVC and plain JUCE. Running this again is free while neither JUCE nor this script
# has changed.
set -euo pipefail

die() { echo "prepare-juce: $*" >&2; exit 1; }

main() {
    local self out src stamp state
    self="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/$(basename "${BASH_SOURCE[0]}")"
    out="${1:?usage: prepare-juce.sh <output folder> [<JUCE checkout>]}"
    src="${2:-$(dirname "$self")/../../third_party/JUCE}"
    stamp="$out/.wincheck-juce"

    [ -f "$src/modules/juce_core/juce_core.h" ] \
        || die "no JUCE checkout at '$src'. Clone the version pinned in cmake/BitlodyJuce.cmake there, or pass its path."

    state="$(cksum < "$self") $(cksum < "$src/modules/juce_core/system/juce_StandardHeader.h") $(git -C "$src" rev-parse HEAD 2> /dev/null || true)"
    if [ -f "$stamp" ] && [ "$(cat "$stamp")" = "$state" ]; then return 0; fi

    # Only ever delete a folder that this script made.
    if [ -d "$out" ] && [ -n "$(ls -A "$out")" ] && [ ! -f "$stamp" ]; then
        die "'$out' exists and was not made by this script"
    fi
    rm -rf "$out"
    mkdir -p "$out/extras"
    echo incomplete > "$stamp"
    cp -Rp "$src/CMakeLists.txt" "$src/LICENSE.md" "$src/modules" "$out/"
    cp -Rp "$src/extras/Build" "$out/extras/"

    # JUCE's sources have CRLF line endings, the patch has LF.
    juce_patch | sed -n 's|^+++ b/||p' | while read -r file; do
        tr -d '\r' < "$src/$file" > "$out/$file"
    done
    juce_patch | (cd "$out" && patch -p1 -F0 -s) \
        || die "the patch does not fit this version of JUCE, see the .rej files in '$out'"

    echo "$state" > "$stamp"
    echo "prepare-juce: patched copy of JUCE in $out"
}

juce_patch() { cat << 'END_OF_PATCH'
--- a/modules/juce_core/native/juce_BasicNativeHeaders.h
+++ b/modules/juce_core/native/juce_BasicNativeHeaders.h
@@ -95,6 +95,10 @@
   #pragma warning (push, 0) // disable all warnings whilst including system headers
  #endif
 
+ #ifdef __MINGW32__ // [wincheck] silent with MSVC as well, because of the line above
+  #pragma clang diagnostic ignored "-Wmacro-redefined"
+ #endif
+
  #define NOMINMAX
 
  #define _WINSOCK_DEPRECATED_NO_WARNINGS 1
@@ -135,6 +139,13 @@
   #define S_FALSE (1) // (apparently some obscure win32 dev environments don't define this)
  #endif
 
+ #ifdef __MINGW32__ // [wincheck] Windows SDK declarations that mingw-w64 does not have
+  #define __callback
+  #define NS_E_NO_MORE_SAMPLES ((HRESULT) 0xC00D0BCFL)
+  enum CaretPosition { CaretPosition_Unknown = 0, CaretPosition_EndOfLine = 1, CaretPosition_BeginningOfLine = 2 };
+  enum D2D1_SATURATION_PROP { D2D1_SATURATION_PROP_SATURATION = 0 };
+ #endif
+
  #undef PACKED
 
  #if JUCE_MSVC
@@ -152,7 +163,10 @@
   #pragma comment (lib, "shlwapi.lib")
   #pragma comment (lib, "winmm.lib")
 
-  #ifdef _NATIVE_WCHAR_T_DEFINED
+  #if defined (__MINGW32__) // [wincheck] comutil.h is header-only here, and GUIDs live in import libraries
+   #pragma comment (lib, "sapi.lib")
+   #pragma comment (lib, "ksguid.lib")
+  #elif defined (_NATIVE_WCHAR_T_DEFINED)
    #ifdef _DEBUG
     #pragma comment (lib, "comsuppwd.lib")
    #else
--- a/modules/juce_core/native/juce_ComSmartPtr_windows.h
+++ b/modules/juce_core/native/juce_ComSmartPtr_windows.h
@@ -35,7 +35,23 @@
 namespace juce
 {
 
-#if ! defined (_MSC_VER) && ! defined (__uuidof)
+#ifdef __MINGW32__ // [wincheck] JUCE's own interfaces carry __declspec (uuid), mingw-w64's use a template
+ #undef __uuidof
+ template <class ComClass> class ComSmartPtr;
+
+ template <typename Type, typename = void>
+ struct MingwUuid                                                { static constexpr const GUID& get() { return __mingw_uuidof<Type>(); } };
+
+ template <typename Type>
+ struct MingwUuid<Type, std::void_t<decltype (__uuidof (Type))>> { static constexpr const GUID& get() { return __uuidof (Type); } };
+
+ template <typename Type>
+ struct MingwUuid<ComSmartPtr<Type>, void> : MingwUuid<Type> {};
+
+ #define __uuidof(x)                     ::juce::MingwUuid<__typeof (x)>::get()
+ #define JUCE_DECLARE_UUID_GETTER(name, uuid)
+ #define JUCE_COMCLASS(name, guid)       struct __declspec (uuid (guid)) name
+#elif ! defined (_MSC_VER) && ! defined (__uuidof)
  #ifdef __uuidof
   #undef __uuidof
  #endif
--- a/modules/juce_core/system/juce_TargetPlatform.h
+++ b/modules/juce_core/system/juce_TargetPlatform.h
@@ -109,8 +109,12 @@
     #define JUCE_DEBUG 1
   #endif
 
-  #ifdef __MINGW32__
-    #error "MinGW is not supported. Please use an alternative compiler."
+  #ifdef __MINGW32__ // [wincheck] unsupported by JUCE, used only as a compile check
+    #ifdef _WIN64
+      #define JUCE_64BIT 1
+    #else
+      #define JUCE_32BIT 1
+    #endif
   #endif
 
   /** If defined, this indicates that the processor is little-endian. */
--- a/modules/juce_graphics/native/juce_Direct2DGraphicsContext_windows.cpp
+++ b/modules/juce_graphics/native/juce_Direct2DGraphicsContext_windows.cpp
@@ -1266,7 +1266,8 @@
         // for fonts like MS PGothic
         constexpr auto renderMode = DWRITE_RENDERING_MODE_OUTLINE;
 
-        if (FAILED (factory->CreateCustomRenderingParams (oldParams->GetGamma(),
+        // [wincheck] the SDK's IDWriteFactory4 un-hides this overload, mingw-w64's does not
+        if (FAILED (static_cast<IDWriteFactory*> (factory.get())->CreateCustomRenderingParams (oldParams->GetGamma(),
                                                           oldParams->GetEnhancedContrast(),
                                                           oldParams->GetClearTypeLevel(),
                                                           oldParams->GetPixelGeometry(),
--- a/modules/juce_gui_basics/native/juce_VBlank_windows.cpp
+++ b/modules/juce_gui_basics/native/juce_VBlank_windows.cpp
@@ -117,7 +117,15 @@
     {
         for (;;)
         {
-            if (output->WaitForVBlank() == S_OK)
+            auto result = output->WaitForVBlank();
+
+            if (result == E_NOTIMPL) // [wincheck] Wine. Without ticks nothing repaints and no window can close
+            {
+                sleep (16);
+                result = S_OK;
+            }
+
+            if (result == S_OK)
             {
                 const auto now = Time::getMillisecondCounterHiRes();
 
END_OF_PATCH
}

main "$@"
