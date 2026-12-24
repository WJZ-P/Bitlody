# bitlody-cli travels with the application: next to Bitlody.exe on Windows, inside the bundle on macOS. AI
# clients are given its path, so it has to stay in one place when the application is moved or updated.
if(TARGET bitlody-cli)
    add_dependencies(Bitlody bitlody-cli)
    add_custom_command(TARGET Bitlody POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:bitlody-cli>" "$<TARGET_FILE_DIR:Bitlody>"
        VERBATIM)
endif()

# Packages: run `cpack -C RelWithDebInfo` in the build folder.
#   Windows: a .zip that runs from anywhere, and an installer when NSIS is installed (winget install NSIS.NSIS)
#   macOS:   a .dmg
#   Linux:   a .tar.gz
install(TARGETS Bitlody BUNDLE DESTINATION . COMPONENT Bitlody RUNTIME DESTINATION . COMPONENT Bitlody)
if(TARGET bitlody-cli AND NOT APPLE)
    install(TARGETS bitlody-cli RUNTIME DESTINATION . COMPONENT Bitlody)
endif()
if(WIN32)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon/song.ico" DESTINATION . COMPONENT Bitlody)
endif()
if(APPLE)
    # Without a developer certificate the bundle gets a local signature. It has to cover everything inside: macOS
    # calls a downloaded application with an incomplete one "damaged" and does not even offer to open it anyway.
    install(CODE [[
        set(app "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/Bitlody.app")
        file(GLOB programs "${app}/Contents/MacOS/*")
        foreach(item ${programs} "${app}")
            execute_process(COMMAND codesign --force --sign - "${item}" RESULT_VARIABLE failed ERROR_VARIABLE why)
            if(failed)
                message(FATAL_ERROR "codesign ${item}: ${why}")
            endif()
        endforeach()
        execute_process(COMMAND codesign --verify --deep --strict "${app}" RESULT_VARIABLE failed ERROR_VARIABLE why)
        if(failed)
            message(FATAL_ERROR "The signature of the application is not complete: ${why}")
        endif()
    ]] COMPONENT Bitlody)
endif()
include(cmake/BitlodyLicences.cmake)
bitlody_write_licences("${CMAKE_BINARY_DIR}/THIRD-PARTY-LICENSES.txt")
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE" DESTINATION . RENAME "LICENSE.txt" COMPONENT Bitlody)
install(FILES "${CMAKE_BINARY_DIR}/THIRD-PARTY-LICENSES.txt" DESTINATION . COMPONENT Bitlody)

set(CPACK_PACKAGE_NAME "Bitlody")
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};Bitlody;Bitlody;/")      # only our component: JUCE installs its own files as well
set(CPACK_PACKAGE_VENDOR "Bitlody")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "${PROJECT_DESCRIPTION}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "Bitlody")
set(CPACK_PACKAGE_EXECUTABLES "Bitlody" "Bitlody")
set(CPACK_VERBATIM_VARIABLES ON)
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")       # the installer for Windows shows it
if(WIN32)
    set(CPACK_PACKAGE_FILE_NAME "Bitlody-${PROJECT_VERSION}-windows-x64")
    set(CPACK_GENERATOR ZIP)
    find_program(BITLODY_MAKENSIS NAMES makensis PATHS "$ENV{ProgramFiles\(x86\)}/NSIS" "$ENV{ProgramFiles}/NSIS")
    if(BITLODY_MAKENSIS)
        list(APPEND CPACK_GENERATOR NSIS)
        set(CPACK_NSIS_INSTALLED_ICON_NAME "Bitlody.exe")
        set(CPACK_NSIS_ENABLE_UNINSTALL_BEFORE_INSTALL ON)
        # Double-clicking a song opens it. The last line makes the Explorer show the new icon at once.
        set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS [[
            WriteRegStr SHCTX "Software\Classes\.bitlody" "" "Bitlody.Song"
            WriteRegStr SHCTX "Software\Classes\Bitlody.Song" "" "Bitlody Song"
            WriteRegStr SHCTX "Software\Classes\Bitlody.Song\DefaultIcon" "" "$INSTDIR\song.ico"
            WriteRegStr SHCTX "Software\Classes\Bitlody.Song\shell\open\command" "" '"$INSTDIR\Bitlody.exe" "%1"'
            System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
        ]])
        set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS [[
            DeleteRegKey SHCTX "Software\Classes\Bitlody.Song"
            DeleteRegKey SHCTX "Software\Classes\.bitlody"
        ]])
    endif()
elseif(APPLE)
    set(CPACK_PACKAGE_FILE_NAME "Bitlody-${PROJECT_VERSION}-macos-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_GENERATOR DragNDrop)
else()
    set(CPACK_PACKAGE_FILE_NAME "Bitlody-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
    set(CPACK_GENERATOR TGZ)
endif()
include(CPack)
