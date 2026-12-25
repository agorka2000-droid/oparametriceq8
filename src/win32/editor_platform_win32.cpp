#include "../editor_platform.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <iterator>

namespace opeq::platform
{

namespace
{
std::wstring Utf8ToWide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string WideToUtf8(const wchar_t* w)
{
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(size_t(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

} // namespace

namespace
{
/// COM for a dialog. The host's UI thread is normally STA already; then this changes nothing.
struct ComScope
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~ComScope()
    {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

std::string RunDialog(IFileDialog* dlg, void* nativeParent, const std::string& title, const std::string& filterName, const std::string& patterns,
                      DWORD options)
{
    const std::wstring name = Utf8ToWide(filterName), spec = Utf8ToWide(patterns);
    const COMDLG_FILTERSPEC filters[] = {{name.c_str(), spec.c_str()}, {L"All files (*.*)", L"*.*"}};
    dlg->SetFileTypes(UINT(std::size(filters)), filters);
    dlg->SetTitle(Utf8ToWide(title).c_str());
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | options);
    std::string result;
    IShellItem* item = nullptr;
    if (SUCCEEDED(dlg->Show(static_cast<HWND>(nativeParent))) && SUCCEEDED(dlg->GetResult(&item)))
    {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        {
            result = WideToUtf8(path);
            CoTaskMemFree(path);
        }
        item->Release();
    }
    return result;
}
} // namespace

std::string PickFile(void* nativeParent, const std::string& title, const std::string& filterName, const std::vector<std::string>& patterns)
{
    ComScope com;
    std::string joined, result;
    for (const auto& p : patterns) joined += (joined.empty() ? "" : ";") + p;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    result = RunDialog(dlg, nativeParent, title, filterName, joined, FOS_FILEMUSTEXIST);
    dlg->Release();
    return result;
}

std::string PickSaveFile(void* nativeParent, const std::string& title, const std::string& filterName, const std::string& extension,
                         const std::string& suggestedName)
{
    ComScope com;
    std::string result;
    IFileSaveDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    dlg->SetDefaultExtension(Utf8ToWide(extension).c_str());
    dlg->SetFileName(Utf8ToWide(suggestedName).c_str());
    result = RunDialog(dlg, nativeParent, title, filterName, "*." + extension, FOS_OVERWRITEPROMPT);
    dlg->Release();
    return result;
}

void OpenUrl(const char* url) { ShellExecuteW(nullptr, L"open", Utf8ToWide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

std::string SettingsFolder()
{
    PWSTR path = nullptr;
    std::string result;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &path))) result = WideToUtf8(path) + "\\OParametricEQ8";
    CoTaskMemFree(path);
    return result;
}

} // namespace opeq::platform
