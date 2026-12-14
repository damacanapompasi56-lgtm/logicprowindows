#pragma once

// the program's name and version come from CMakeLists.txt (APP_NAME / APP_VERSION) as compile definitions,
// so the window title, menus, settings folders and the installer all use the same single value
#ifndef APP_NAME_STR
 #define APP_NAME_STR "MixDesk"
#endif
#ifndef APP_VERSION_STR
 #define APP_VERSION_STR "0.3.0"
#endif

inline constexpr const char* APP_NAME = APP_NAME_STR;
inline constexpr const char* APP_VERSION = APP_VERSION_STR;

// identifiers inside saved files: they stay the same if the program is renamed, so old projects still open
inline constexpr const char* PROJECT_FORMAT = "MixDesk";  // "format" field of a project file
inline constexpr const char* BUILTIN_FORMAT = "MixDesk";  // pluginFormatName of the built-in processors
