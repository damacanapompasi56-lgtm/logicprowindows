#pragma once
#include <juce_core/juce_core.h>

// the program's name and version are set once, in CMakeLists.txt (APP_NAME / APP_VERSION). CMake writes them into
// AppConfig.h (UTF-8), so a name with Turkish letters never has to pass through a compiler command line
#if __has_include("AppConfig.h")
 #include "AppConfig.h"
#endif
#ifndef APP_NAME_STR
 #define APP_NAME_STR "Maşallah Studio"
#endif
#ifndef APP_VERSION_STR
 #define APP_VERSION_STR "0.4.0"
#endif
#ifndef APP_DIR_STR
 #define APP_DIR_STR "MasallahStudio"
#endif

// the name as a juce::String (decoded as UTF-8): window title, menus, About, settings folders
inline const juce::String APP_NAME = juce::String (juce::CharPointer_UTF8 (APP_NAME_STR));
inline const juce::String APP_VERSION = juce::String (juce::CharPointer_UTF8 (APP_VERSION_STR));

// the name on disk (folders, files): ASCII only, no spaces — "MasallahStudio"
inline const juce::String APP_DIR = APP_DIR_STR;

// Documents/MasallahStudio: recordings, audio, channel presets
inline juce::File documentsFolder() { return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (APP_DIR); }

// identifiers inside saved files: they stay the same if the program is renamed, so old projects still open
inline constexpr const char* PROJECT_FORMAT = "MixDesk";  // "format" field of a project file
inline constexpr const char* BUILTIN_FORMAT = "MixDesk";  // pluginFormatName of the built-in processors

// %APPDATA%/MasallahStudio: settings, plug-in list, crash.log. the first run takes over an older folder
// ("Maşallah Studio", then MixDesk), so settings, the plug-in list and channel presets are kept
inline juce::File appDataFolder()
{
    static const juce::File dir = []
    {
        const auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
        auto now = base.getChildFile (APP_DIR);
        for (const auto& name : { APP_NAME, juce::String ("MixDesk") })
            if (const auto old = base.getChildFile (name); ! now.isDirectory() && old.isDirectory() && old != now)
                old.copyDirectoryTo (now);
        now.createDirectory();
        return now;
    }();
    return dir;
}
