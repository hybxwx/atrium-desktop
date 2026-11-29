#include "shell/uninstall_target.h"

#include "settings.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <winrt/base.h>

#include <algorithm>
#include <cwctype>

namespace atrium {
namespace {

std::wstring ExpandEnv(const std::wstring& s)
{
    const DWORD n = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
    if (!n) return s;
    std::wstring out(n, L'\0');
    ExpandEnvironmentStringsW(s.c_str(), out.data(), n);
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return out;
}

std::wstring Lower(std::wstring s)
{
    std::ranges::transform(s, s.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return s;
}

bool Ends(const std::wstring& s, const wchar_t* suffix)
{
    const std::wstring a = Lower(s), b = Lower(suffix);
    return a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0;
}

} // namespace

std::wstring UninstallTargetFromPath(const std::wstring& path)
{
    if (path.empty()) return {};
    std::wstring full = path;
    if (full.find(L'%') != std::wstring::npos)
        full = ExpandEnv(full);

    if (Ends(full, L".lnk")) {
        winrt::com_ptr<IShellLinkW> link;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))))
            return {};
        winrt::com_ptr<IPersistFile> persist;
        if (FAILED(link->QueryInterface(IID_PPV_ARGS(persist.put()))) || FAILED(persist->Load(full.c_str(), 0)))
            return {};
        wchar_t target[MAX_PATH * 2] = {};
        WIN32_FIND_DATAW found{};
        if (SUCCEEDED(link->GetPath(target, DWORD(std::size(target)), &found, SLGP_RAWPATH)) && target[0])
            return target;
        return {};
    }

    // A bare executable, or a URL shortcut (.url): the latter names its target in the file.
    if (Ends(full, L".url")) {
        if (const std::wstring text = ReadTextFile(full); !text.empty()) {
            size_t at = Lower(text).find(L"url=");
            if (at != std::wstring::npos) {
                std::wstring url = text.substr(at + 4);
                const size_t end = url.find_first_of(L"\r\n");
                if (end != std::wstring::npos) url.resize(end);
                if (!url.empty() && url.find(L"file:///") == 0) return url.substr(8);
                if (!url.empty() && url[0] == L'"' && url.size() > 2) url = url.substr(1, url.find(L'"', 1) - 1);
                if (!url.empty() && url[0] != L'"' && url.find(L':') == std::wstring::npos) return url;
            }
        }
        return {};
    }

    if (Ends(full, L".exe")) return full;
    return {};
}

} // namespace atrium
