cmake_minimum_required(VERSION 3.22)

# the program's name and version: the only place they are set (code: APP_NAME in src/AppInfo.h, installer: workflow)
set(APP_NAME "MixDesk")
set(APP_VERSION "0.3.0")

project(${APP_NAME} VERSION ${APP_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.11
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

# SF Pro font files go into the exe (BinaryData), so the UI never depends on installed fonts.
# looks in referans/fontlar first, then referans/; any .otf / .ttf is taken, weights are read from the file names
file(GLOB APP_FONTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.otf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.OTF"
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/fontlar/*.TTF"
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.otf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.OTF"
    "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/referans/*.TTF")
list(REMOVE_DUPLICATES APP_FONTS)
list(LENGTH APP_FONTS APP_FONT_COUNT)
message(STATUS "${APP_NAME}: ${APP_FONT_COUNT} font files embedded")

juce_add_binary_data(AppData SOURCES ${APP_FONTS} resources/icon.png)

juce_add_gui_app(${APP_NAME}
    PRODUCT_NAME "${APP_NAME}"
    VERSION ${APP_VERSION}
    COMPANY_NAME "${APP_NAME}"
    ICON_BIG resources/icon.png)
target_sources(${APP_NAME} PRIVATE src/Main.cpp)
target_compile_definitions(${APP_NAME} PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_ASIO=1 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1
    APP_NAME_STR="${APP_NAME}" APP_VERSION_STR="${APP_VERSION}")
target_compile_options(${APP_NAME} PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>) # UI text in the sources is UTF-8
target_link_libraries(${APP_NAME} PRIVATE
    AppData
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
