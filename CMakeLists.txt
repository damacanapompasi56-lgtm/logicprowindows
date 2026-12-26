cmake_minimum_required(VERSION 3.22)

# the program's name and version: the only place they are set. everything else (window title, menus, About, settings
# folder, exe name, installer) is derived from these two lines
set(APP_NAME "Maşallah Studio")
set(APP_VERSION "0.4.0")

# file-system form of the name (exe, installer, settings and document folders): ASCII letters only, no spaces —
# "MasallahStudio". only windows, menus and shortcuts show APP_NAME itself
set(APP_FILE_NAME "${APP_NAME}")
foreach(pair "ş;s" "Ş;S" "ı;i" "İ;I" "ğ;g" "Ğ;G" "ü;u" "Ü;U" "ö;o" "Ö;O" "ç;c" "Ç;C")
    list(GET pair 0 from)
    list(GET pair 1 to)
    string(REPLACE "${from}" "${to}" APP_FILE_NAME "${APP_FILE_NAME}")
endforeach()
string(REGEX REPLACE "[^A-Za-z0-9]" "" APP_FILE_NAME "${APP_FILE_NAME}")
set(APP_TARGET "${APP_FILE_NAME}")

project(${APP_TARGET} VERSION ${APP_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ARA 2 hosting (Melodyne ile düzenle): on when Celemony's ARA SDK is found (the build workflow clones it into ARA_SDK/;
# by hand: git clone --recursive --branch releases/2.2.0 https://github.com/Celemony/ARA_SDK.git). without it Melodyne
# opens in Transfer mode
set(ARA_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ARA_SDK" CACHE PATH "ARA SDK folder (with ARA_API and ARA_Library)")
if(EXISTS "${ARA_SDK_DIR}/ARA_API/ARAInterface.h" AND EXISTS "${ARA_SDK_DIR}/ARA_Library")
    set(APP_ARA ON)
    set(JUCE_GLOBAL_ARA_SDK_PATH "${ARA_SDK_DIR}")
    message(STATUS "ARA SDK: ${ARA_SDK_DIR} - ARA 2 host on (Melodyne in ARA mode)")
else()
    set(APP_ARA OFF)
    message(STATUS "ARA SDK not found at ${ARA_SDK_DIR} - ARA host off (Melodyne in Transfer mode)")
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.11
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# name and version for the code, as a UTF-8 header (no non-ASCII text on compiler command lines)
configure_file(src/AppConfig.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/AppConfig.h" @ONLY ENCODING UTF-8)

# SF Pro font files go into the exe (BinaryData), so the UI never depends on installed fonts.
# looks in referans/fontlar first, then referans/; any .otf / .ttf is taken, weights are read from the file names
file(GLOB APP_FONTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.otf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.OTF"
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.TTF"
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.otf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.OTF"
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.TTF")
list(REMOVE_DUPLICATES APP_FONTS)
list(LENGTH APP_FONTS APP_FONT_COUNT)
message(STATUS "${APP_TARGET}: ${APP_FONT_COUNT} font files embedded")

# the logo (transparent PNG): app icon (JUCE makes the multi-size .ico from it), title bar, start page, About, Setup
set(APP_LOGO "${CMAKE_CURRENT_SOURCE_DIR}/referans/logo/logo.png")
if(NOT EXISTS "${APP_LOGO}")
    set(APP_LOGO "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon.png")
endif()

juce_add_binary_data(AppData SOURCES ${APP_FONTS} "${APP_LOGO}")

juce_add_gui_app(${APP_TARGET}
    PRODUCT_NAME "${APP_FILE_NAME}"
    VERSION ${APP_VERSION}
    COMPANY_NAME "${APP_FILE_NAME}"
    ICON_BIG "${APP_LOGO}")
target_sources(${APP_TARGET} PRIVATE src/Main.cpp src/Platform.cpp)
target_include_directories(${APP_TARGET} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(${APP_TARGET} PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_ASIO=1 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
    JUCE_DISPLAY_SPLASH_SCREEN=0)
if(APP_ARA)
    target_compile_definitions(${APP_TARGET} PRIVATE JUCE_PLUGINHOST_ARA=1)
endif()
target_compile_options(${APP_TARGET} PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8 /Zi> # UTF-8 sources; debug info for crash.log stack traces
    $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/O2 /Oi /Ot /Gy>) # Release: full speed optimisation
if(MSVC)
    # a .pdb next to the exe gives crash.log function names and line numbers
    target_link_options(${APP_TARGET} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
endif()
target_link_libraries(${APP_TARGET} PRIVATE
    AppData
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
if(WIN32)
    target_link_libraries(${APP_TARGET} PRIVATE dbghelp dwmapi)
endif()

# voice models next to the exe (Debug reads the same voice\ folder as Release): copies <repo>/voice or the Release
# output's voice\ (voice\model-tr, voice\model-en, libvosk) into the built exe's folder
add_custom_command(TARGET ${APP_TARGET} POST_BUILD
    COMMAND ${CMAKE_COMMAND}
        "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DRELEASE_DIR=${CMAKE_CURRENT_BINARY_DIR}/${APP_TARGET}_artefacts/Release"
        "-DTARGET_DIR=$<TARGET_FILE_DIR:${APP_TARGET}>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/prepare-voice.cmake"
    VERBATIM)

# for the build workflow and the installer: names and paths, one KEY=value per line
set(APP_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/${APP_TARGET}_artefacts/Release")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/appinfo.txt"
    "name=${APP_NAME}\nversion=${APP_VERSION}\nfile=${APP_FILE_NAME}\ntarget=${APP_TARGET}\n"
    "dir=${APP_OUT_DIR}\nexe=${APP_OUT_DIR}/${APP_FILE_NAME}.exe\n"
    "ico=${CMAKE_CURRENT_BINARY_DIR}/${APP_TARGET}_artefacts/JuceLibraryCode/icon.ico\nlogo=${APP_LOGO}\n")
