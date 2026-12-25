#pragma once
// OS services the editor needs. One implementation per platform (win32/editor_platform_win32.cpp,
// mac/editor_platform_mac.mm; editor_none.cpp on Linux for now). Paths are UTF-8.

#include <string>
#include <vector>

namespace opeq::platform
{

/// Native "open file" dialog, modal to nativeParent (HWND / NSView*). filterName / patterns:
/// "Presets", {"*.fxp", "*.fxb"}. Empty if cancelled.
std::string PickFile(void* nativeParent, const std::string& title, const std::string& filterName, const std::vector<std::string>& patterns);

/// Native "save file" dialog; asks before it replaces a file. extension: "fxp". Empty if cancelled.
std::string PickSaveFile(void* nativeParent, const std::string& title, const std::string& filterName, const std::string& extension,
                         const std::string& suggestedName);

/// Opens a URL in the default browser.
void OpenUrl(const char* url);

/// This plug-in's folder for the user's settings; it may not exist yet. Empty if there is none.
std::string SettingsFolder();

} // namespace opeq::platform
