cmake_minimum_required(VERSION 3.22)
project(MixDesk VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.11
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_gui_app(MixDesk PRODUCT_NAME "MixDesk")
target_sources(MixDesk PRIVATE src/Main.cpp)
target_compile_definitions(MixDesk PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_ASIO=1 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(MixDesk PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)
