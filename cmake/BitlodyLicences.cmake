# Writes THIRD-PARTY-LICENSES.txt for the packages: the list of what is inside, then the licence texts, which most of
# those licences want to travel with the program. Files that say the same are taken once.
function(bitlody_write_licences to)
    set(here "${CMAKE_CURRENT_SOURCE_DIR}")
    set(juce "${BITLODY_JUCE_DIR}")
    if(NOT juce)
        set(juce "${juce_SOURCE_DIR}")
    endif()
    set(files
        "${here}/third_party/httplib/LICENSE"
        "${here}/third_party/json/LICENSE.MIT"
        "${here}/third_party/signalsmith/LICENSE.txt"
        "${here}/third_party/tsf/LICENSE"
        "${here}/assets/fonts/LICENSE-ResourceHanRounded.txt"
        "${here}/assets/icons/LICENSE-phosphor.txt"
        "${here}/assets/lang/LICENSE-OpenCC.txt"
        "${juce}/LICENSE.md"
        "${juce}/modules/juce_graphics/image_formats/jpglib/README")
    foreach(file ${files})
        if(NOT EXISTS "${file}")
            message(FATAL_ERROR "The licence ${file} is missing: the packages have to contain it.")
        endif()
    endforeach()
    set(parts juce_core juce_graphics juce_audio_formats juce_audio_processors_headless)
    if(WIN32)
        list(APPEND parts juce_audio_devices/native/asio)
    endif()
    foreach(part ${parts})
        file(GLOB_RECURSE found "${juce}/modules/${part}/LICENSE" "${juce}/modules/${part}/LICENSE.txt" "${juce}/modules/${part}/COPYING" "${juce}/modules/${part}/*Licence.txt")
        if(NOT found)
            message(FATAL_ERROR "No licence texts in ${juce}/modules/${part}: the packages have to contain them.")
        endif()
        list(SORT found)
        list(APPEND files ${found})
    endforeach()

    file(READ "${here}/third_party/README.md" text)
    set(text "Bitlody is free software under the GNU Affero General Public License, version 3: see LICENSE.txt.\nIts source code: https://github.com/WJZ-P/Bitlody\n\nIt contains work of others. The list comes first, then their licences.\n\n${text}")
    set(seen)
    foreach(file ${files})
        file(SHA256 "${file}" sum)
        if(sum IN_LIST seen)
            continue()
        endif()
        list(APPEND seen ${sum})
        file(READ "${file}" licence)
        string(REPLACE "${juce}/modules/" "JUCE: " name "${file}")
        string(REPLACE "${juce}/" "JUCE: " name "${name}")
        string(REPLACE "${here}/" "" name "${name}")
        string(APPEND text "\n\n================================================================================\n${name}\n================================================================================\n\n${licence}")
    endforeach()
    file(WRITE "${to}" "${text}")
endfunction()
