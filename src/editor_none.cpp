// Platforms without an editor yet (Linux): the plugin runs with the host's generic
// parameter view. The editor (EditorUi) is portable Dear ImGui; only a window is missing.

#include "editor_platform.h"
#include "editor_window.h"

#include <cstdlib>
#include <string>

namespace opeq
{

const char* EditorWindow::PlatformApi() { return nullptr; }
bool EditorWindow::UsesPhysicalPixels() { return true; }
std::unique_ptr<EditorWindow> EditorWindow::Create(EqPlugin&, uint32_t, uint32_t, double) { return nullptr; }

namespace platform
{
std::string PickFile(void*, const std::string&, const std::string&, const std::vector<std::string>&) { return {}; }
std::string PickSaveFile(void*, const std::string&, const std::string&, const std::string&, const std::string&) { return {}; }
void OpenUrl(const char*) {}
std::string SettingsFolder() { return {}; }
} // namespace platform

} // namespace opeq
