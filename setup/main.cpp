// [CUSTOM] The installer for this distribution.
//
// The payload is a zip of the whole application, embedded in the setup executable as an RCDATA
// resource. Installing is that zip unwound into a folder, plus the two things Windows needs to
// treat the result as installed software.
//
//   Atrium-Setup.exe             shows the window
//   Atrium-Setup.exe /S          installs silently into the default folder
//   Atrium-Setup.exe /S /D=dir   installs silently into `dir`
//
// It installs per user, under %LOCALAPPDATA%\Programs, so it never asks for administrator rights
// and uninstalling never does either.
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <objidl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <tlhelp32.h>

#include <string>
#include <vector>

#include "payload.h"

namespace {

constexpr wchar_t kAppName[] = L"Atrium";
constexpr wchar_t kVersion[] = L"3.2.0";
constexpr int kWidth = 620;
constexpr int kHeight = 430;

// Messages from the worker thread to the window.
constexpr UINT kMsgStatus = WM_APP + 1;
constexpr UINT kMsgDone = WM_APP + 2;

enum : int {
    kIdInstallDir = 1001,
    kIdBrowse = 1002,
    kIdDesktop = 1003,
    kIdLaunch = 1004,
    kIdInstall = 1005,
    kIdCancel = 1006,
    kIdBar = 1007,
};

HINSTANCE g_instance = nullptr;
HWND g_window = nullptr;
HWND g_dir = nullptr;
HWND g_browse = nullptr;
HWND g_desktop = nullptr;
HWND g_launch = nullptr;
HWND g_install = nullptr;
HWND g_cancel = nullptr;
HWND g_bar = nullptr;
HFONT g_titleFont = nullptr;
HFONT g_bodyFont = nullptr;
HFONT g_smallFont = nullptr;
HBRUSH g_background = nullptr;
std::wstring g_status;
bool g_working = false;
bool g_ok = false;
bool g_finished = false;
// An owner-drawn button keeps no checked state of its own, so the two ticks are tracked here.
bool g_desktopChecked = true;
bool g_launchChecked = true;
// Whether the desktop shortcut actually made it there, so the closing line can say so.
bool g_desktopShortcutMade = false;

// ---- helpers -------------------------------------------------------------

std::wstring KnownFolder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)))
        out = raw;
    CoTaskMemFree(raw);
    return out;
}

std::wstring DefaultInstallDir() { return KnownFolder(FOLDERID_LocalAppData) + L"\\Programs\\Atrium"; }

// The temp folder, for the moment the payload sits on disk.
std::wstring TempFolder()
{
    wchar_t buffer[MAX_PATH + 2]{};
    const DWORD n = GetTempPathW(ARRAYSIZE(buffer), buffer);
    return n > 0 && n < ARRAYSIZE(buffer) ? std::wstring(buffer, n) : std::wstring(L"C:\\Windows\\Temp");
}

std::wstring ExeDir(const std::wstring& path)
{
    const size_t cut = path.find_last_of(L'\\');
    return cut == std::wstring::npos ? path : path.substr(0, cut);
}

bool DirectoryExists(const std::wstring& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool FileExists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

void MakeDirectories(const std::wstring& path)
{
    std::wstring partial;
    for (size_t i = 0; i < path.size(); ++i) {
        partial.push_back(path[i]);
        if (path[i] == L'\\' || i + 1 == path.size())
            CreateDirectoryW(partial.c_str(), nullptr);
    }
}

std::wstring Quote(const std::wstring& value) { return L"\"" + value + L"\""; }

// A command run hidden and waited for. `exitCode` is what the program said; false means it could
// not be started at all.
bool RunHidden(const std::wstring& command, DWORD& exitCode)
{
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');
    if (!CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return false;
    const DWORD waited = WaitForSingleObject(pi.hProcess, 10 * 60 * 1000);
    exitCode = 1;
    if (waited == WAIT_OBJECT_0)
        GetExitCodeProcess(pi.hProcess, &exitCode);
    else
        TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return waited == WAIT_OBJECT_0;
}

// Atrium running means its files are locked, and killing it would leave Windows' taskbar hidden.
// The windows are asked to close first; only what refuses after that is ended.
void CloseRunningAtrium()
{
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return;
    std::vector<DWORD> pids;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    const DWORD self = GetCurrentProcessId();
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == self || _wcsicmp(entry.szExeFile, L"Atrium.exe") != 0)
                continue;
            pids.push_back(entry.th32ProcessID);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    if (pids.empty())
        return;

    for (const DWORD pid : pids) {
        HWND window = nullptr;
        while ((window = FindWindowExW(nullptr, window, nullptr, nullptr)) != nullptr) {
            DWORD owner = 0;
            GetWindowThreadProcessId(window, &owner);
            if (owner == pid)
                PostMessageW(window, WM_CLOSE, 0, 0);
        }
    }
    for (int i = 0; i < 60; ++i) {
        bool any = false;
        for (const DWORD pid : pids) {
            HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
            if (process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT)
                any = true;
            if (process)
                CloseHandle(process);
        }
        if (!any)
            return;
        Sleep(100);
    }
    for (const DWORD pid : pids) {
        if (HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, pid)) {
            TerminateProcess(process, 0);
            CloseHandle(process);
        }
    }
    Sleep(400);
}

// The payload, out of this executable's resources, onto disk for tar to read.
bool DropPayload(const std::wstring& zipPath)
{
    HRSRC resource = FindResourceW(nullptr, MAKEINTRESOURCEW(kPayloadId), RT_RCDATA);
    if (!resource)
        return false;
    HGLOBAL loaded = LoadResource(nullptr, resource);
    const void* data = loaded ? LockResource(loaded) : nullptr;
    const DWORD size = SizeofResource(nullptr, resource);
    if (!data || size == 0)
        return false;

    HANDLE file = CreateFileW(zipPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const char* bytes = static_cast<const char*>(data);
    DWORD offset = 0;
    bool ok = true;
    while (offset < size) {
        const DWORD chunk = size - offset > (1 << 20) ? (1 << 20) : size - offset;
        DWORD written = 0;
        if (!WriteFile(file, bytes + offset, chunk, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        offset += written;
    }
    CloseHandle(file);
    return ok;
}

// tar ships with Windows since 10 1803 and unwinds a zip in seconds; PowerShell covers anything
// older. Both are part of the system, so the installer needs nothing beside itself.
bool Unpack(const std::wstring& zipPath, const std::wstring& target)
{
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, ARRAYSIZE(system));

    DWORD code = 1;
    const std::wstring tar = std::wstring(system) + L"\\tar.exe";
    if (FileExists(tar) && RunHidden(Quote(tar) + L" -xf " + Quote(zipPath) + L" -C " + Quote(target), code) && code == 0)
        return true;

    const std::wstring powershell = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    if (!FileExists(powershell))
        return false;
    const std::wstring arguments = L"Expand-Archive -LiteralPath " + Quote(zipPath) + L" -DestinationPath " + Quote(target) +
                                   L" -Force";
    return RunHidden(Quote(powershell) + L" -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command " + Quote(arguments),
                     code) &&
           code == 0;
}

// Apps & features reads this. The application keeps the same entry up to date once it runs, so the
// values here match app_registration.cpp exactly.
bool WriteUninstallEntry(const std::wstring& directory, const std::wstring& exe)
{
    constexpr wchar_t kKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Atrium";
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;

    const std::pair<const wchar_t*, std::wstring> text[] = {
        {L"DisplayName", kAppName},
        {L"DisplayVersion", kVersion},
        {L"Publisher", L"Atrium contributors"},
        {L"InstallLocation", directory},
        {L"DisplayIcon", Quote(exe) + L",0"},
        {L"UninstallString", Quote(exe) + L" --uninstall"},
        {L"URLInfoAbout", L"https://github.com/3254319230-blip/atrium-desktop"},
    };
    bool ok = true;
    for (const auto& [name, value] : text) {
        ok &= RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                             DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }
    const DWORD one = 1;
    for (const wchar_t* name : {L"NoModify", L"NoRepair"})
        ok &= RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

bool MakeShortcut(const std::wstring& linkPath, const std::wstring& target, const std::wstring& workingDirectory)
{
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link))))
        return false;

    bool ok = false;
    link->SetPath(target.c_str());
    link->SetWorkingDirectory(workingDirectory.c_str());
    link->SetDescription(L"Atrium — glass over the desktop");
    link->SetIconLocation(target.c_str(), 0);
    if (IPersistFile* file = nullptr; SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file)))) {
        ok = SUCCEEDED(file->Save(linkPath.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    return ok;
}

// The two shortcuts Windows expects of an installed program: the Start menu entry, and the one on
// the desktop. The desktop path comes from the shell, so it stays right when the desktop is
// redirected to OneDrive.
bool CreateShortcuts(const std::wstring& target, const std::wstring& exe, bool desktop)
{
    bool ok = false;
    const std::wstring programs = KnownFolder(FOLDERID_Programs);
    if (!programs.empty()) {
        MakeDirectories(programs);
        ok = MakeShortcut(programs + L"\\Atrium.lnk", exe, target);
    }
    if (desktop) {
        const std::wstring desk = KnownFolder(FOLDERID_Desktop);
        if (!desk.empty())
            ok = MakeShortcut(desk + L"\\Atrium.lnk", exe, target) && ok;
    }
    return ok;
}

void Report(const std::wstring& text)
{
    if (g_window)
        PostMessageW(g_window, kMsgStatus, 0, reinterpret_cast<LPARAM>(new std::wstring(text)));
}

// The whole install, on a thread of its own so the window keeps painting.
DWORD WINAPI InstallThread(void* parameter)
{
    // The path was handed over as a heap string; take a copy and let the thread own it.
    std::wstring* owned = static_cast<std::wstring*>(parameter);
    const std::wstring target = *owned;
    delete owned;
    bool ok = true;

    Report(L"关闭正在运行的 Atrium…");
    CloseRunningAtrium();

    Report(L"准备安装目录…");
    MakeDirectories(target);

    const std::wstring zip = TempFolder() + L"\\atrium-setup-" + std::to_wstring(GetCurrentProcessId()) + L".zip";
    Report(L"释放安装文件…");
    if (!DropPayload(zip)) {
        DeleteFileW(zip.c_str());
        PostMessageW(g_window, kMsgDone, 0, 0);
        return 0;
    }

    Report(L"展开文件…");
    ok = Unpack(zip, target);
    DeleteFileW(zip.c_str());
    if (!ok) {
        PostMessageW(g_window, kMsgDone, 0, 0);
        return 0;
    }

    const std::wstring exe = target + L"\\Atrium.exe";
    if (!FileExists(exe)) {
        PostMessageW(g_window, kMsgDone, 0, 0);
        return 0;
    }

    Report(L"登记到「应用和功能」…");
    WriteUninstallEntry(target, exe);

    Report(L"创建快捷方式…");
    CreateShortcuts(target, exe, g_desktopChecked);
    if (g_desktopChecked) {
        const std::wstring desk = KnownFolder(FOLDERID_Desktop);
        g_desktopShortcutMade = !desk.empty() && FileExists(desk + L"\\Atrium.lnk");
    }

    if (g_launchChecked) {
        Report(L"启动 Atrium…");
        ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, target.c_str(), SW_SHOWNORMAL);
    }

    PostMessageW(g_window, kMsgDone, 1, 0);
    return 0;
}

// ---- window --------------------------------------------------------------

void LayOut()
{
    RECT client{};
    GetClientRect(g_window, &client);
    const int margin = 34;
    const int width = client.right - 2 * margin;
    const int buttonRow = client.bottom - 62;

    SetWindowPos(g_dir, nullptr, margin, 132, width - 108, 30, SWP_NOZORDER);
    SetWindowPos(g_browse, nullptr, margin + width - 100, 132, 100, 30, SWP_NOZORDER);
    SetWindowPos(g_desktop, nullptr, margin, 182, 240, 24, SWP_NOZORDER);
    SetWindowPos(g_launch, nullptr, margin, 212, 240, 24, SWP_NOZORDER);
    SetWindowPos(g_bar, nullptr, margin, buttonRow - 40, width, 10, SWP_NOZORDER);
    SetWindowPos(g_install, nullptr, client.right - margin - 128, buttonRow, 128, 34, SWP_NOZORDER);
    SetWindowPos(g_cancel, nullptr, client.right - margin - 128 - 12 - 96, buttonRow, 96, 34, SWP_NOZORDER);
}

// Windows' own buttons are light grey in every theme, which looks borrowed from another program
// next to a dark window. They are drawn here instead: the same dark surfaces as the window, a
// square tick for the checkboxes, and one accent-coloured button for the one that does the work.
constexpr COLORREF kFace = RGB(38, 41, 48);
constexpr COLORREF kFaceHover = RGB(48, 52, 60);
constexpr COLORREF kEdge = RGB(64, 69, 79);
constexpr COLORREF kAccent = RGB(58, 110, 189);
constexpr COLORREF kAccentHover = RGB(70, 128, 212);
constexpr COLORREF kInk = RGB(226, 231, 240);

void FillRounded(HDC dc, const RECT& rect, int radius, COLORREF fill, COLORREF edge)
{
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, edge);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void DrawTick(HDC dc, int x, int y, COLORREF ink)
{
    HPEN pen = CreatePen(PS_SOLID, 2, ink);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    MoveToEx(dc, x, y + 5, nullptr);
    LineTo(dc, x + 4, y + 9);
    LineTo(dc, x + 11, y);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

LRESULT DrawItem(HWND window, LPDRAWITEMSTRUCT item)
{
    if (!item || item->CtlType != ODT_BUTTON)
        return DefWindowProcW(window, WM_DRAWITEM, reinterpret_cast<WPARAM>(item), reinterpret_cast<LPARAM>(item));

    // Everything here is owner-drawn, so the style no longer says what a control is; the control
    // itself does.
    const bool isCheck = item->hwndItem == g_desktop || item->hwndItem == g_launch;
    const bool checked = isCheck ? (item->hwndItem == g_desktop ? g_desktopChecked : g_launchChecked) : false;
    const bool pressed = (item->itemState & ODS_SELECTED) != 0;
    const bool focused = (item->itemState & ODS_FOCUS) != 0;

    wchar_t text[128]{};
    GetWindowTextW(item->hwndItem, text, ARRAYSIZE(text));

    HDC dc = item->hDC;
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, kInk);

    if (isCheck) {
        RECT box{item->rcItem.left + 1, item->rcItem.top + 5, item->rcItem.left + 18, item->rcItem.top + 22};
        FillRounded(dc, box, 3, checked ? kAccent : kFace, checked ? kAccentHover : kEdge);
        if (checked)
            DrawTick(dc, box.left + 3, box.top + 1, RGB(255, 255, 255));
        RECT label{box.right + 10, item->rcItem.top, item->rcItem.right, item->rcItem.bottom};
        SelectObject(dc, g_bodyFont);
        DrawTextW(dc, text, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        return TRUE;
    }

    const bool primary = item->hwndItem == g_install;
    const COLORREF face = primary ? (pressed ? RGB(44, 88, 154) : kAccent) : (pressed ? RGB(30, 32, 38) : kFace);
    const COLORREF edge = primary ? (pressed ? RGB(44, 88, 154) : kAccentHover) : kEdge;
    RECT rect{item->rcItem.left, item->rcItem.top, item->rcItem.right, item->rcItem.bottom};
    if (pressed)
        OffsetRect(&rect, 0, 1);
    FillRounded(dc, rect, 8, face, edge);
    if (focused) {
        static HBRUSH focus = CreateSolidBrush(RGB(120, 160, 220));
        RECT inner{rect.left + 2, rect.top + 2, rect.right - 2, rect.bottom - 2};
        FrameRect(dc, &inner, focus);
    }
    SelectObject(dc, g_bodyFont);
    DrawTextW(dc, text, -1, &rect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    return TRUE;
}

void Paint(HWND window)
{
    PAINTSTRUCT paint{};
    HDC dc = BeginPaint(window, &paint);
    RECT client{};
    GetClientRect(window, &client);
    FillRect(dc, &client, g_background);
    SetBkMode(dc, TRANSPARENT);

    RECT title{34, 26, client.right - 34, 64};
    SelectObject(dc, g_titleFont);
    SetTextColor(dc, RGB(240, 242, 246));
    DrawTextW(dc, L"Atrium", -1, &title, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

    RECT subtitle{34, 62, client.right - 34, 84};
    SelectObject(dc, g_smallFont);
    SetTextColor(dc, RGB(148, 156, 170));
    DrawTextW(dc, L"桌面玻璃工具条 · 安装程序", -1, &subtitle, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

    RECT label{34, 110, client.right - 34, 130};
    SetTextColor(dc, RGB(196, 202, 214));
    DrawTextW(dc, L"安装位置", -1, &label, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

    RECT note{34, 246, client.right - 34, 268};
    SetTextColor(dc, RGB(120, 128, 142));
    DrawTextW(dc, L"安装到当前用户，无需管理员权限。设置与桌面布局会保留。", -1, &note, DT_LEFT | DT_SINGLELINE | DT_VCENTER);

    if (!g_status.empty()) {
        RECT status{34, client.bottom - 96, client.right - 34 - 250, client.bottom - 72};
        SetTextColor(dc, g_ok ? RGB(126, 214, 160) : RGB(170, 178, 192));
        DrawTextW(dc, g_status.c_str(), -1, &status, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    EndPaint(window, &paint);
}

void Finish(bool ok)
{
    g_working = false;
    g_ok = ok;
    g_finished = true;
    EnableWindow(g_dir, TRUE);
    EnableWindow(g_browse, TRUE);
    EnableWindow(g_desktop, TRUE);
    EnableWindow(g_launch, TRUE);
    EnableWindow(g_install, TRUE);
    SendMessageW(g_bar, PBM_SETMARQUEE, FALSE, 0);
    ShowWindow(g_bar, SW_HIDE);
    SetWindowTextW(g_install, ok ? L"完成" : L"关闭");
    g_status = ok ? (g_desktopShortcutMade ? L"安装完成，桌面上已放好 Atrium 快捷方式。"
                                           : L"安装完成。")
                   : L"安装没有完成，请重试。";
    InvalidateRect(g_window, nullptr, TRUE);
}

void Begin()
{
    if (g_working || g_finished)
        return;
    wchar_t buffer[MAX_PATH * 2]{};
    GetWindowTextW(g_dir, buffer, ARRAYSIZE(buffer));
    const std::wstring target = buffer;
    if (target.size() < 4 || !DirectoryExists(ExeDir(target))) {
        MessageBoxW(g_window, L"请填写一个有效的安装位置。", kAppName, MB_ICONINFORMATION);
        return;
    }

    g_working = true;
    g_ok = false;
    g_status = L"开始安装…";
    EnableWindow(g_dir, FALSE);
    EnableWindow(g_browse, FALSE);
    EnableWindow(g_desktop, FALSE);
    EnableWindow(g_launch, FALSE);
    EnableWindow(g_install, FALSE);
    ShowWindow(g_bar, SW_SHOW);
    SendMessageW(g_bar, PBM_SETMARQUEE, TRUE, 30);
    InvalidateRect(g_window, nullptr, TRUE);

    auto* copy = new std::wstring(target);
    HANDLE thread = CreateThread(nullptr, 0, InstallThread, copy, 0, nullptr);
    if (thread)
        CloseHandle(thread);
    else
        delete copy;
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_CREATE: {
        g_dir = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, window, (HMENU)kIdInstallDir,
                                g_instance, nullptr);
        SendMessageW(g_dir, WM_SETFONT, reinterpret_cast<WPARAM>(g_bodyFont), TRUE);
        SetWindowTextW(g_dir, DefaultInstallDir().c_str());

        g_browse = CreateWindowExW(0, L"BUTTON", L"浏览…", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, window,
                                   (HMENU)kIdBrowse, g_instance, nullptr);
        g_desktop = CreateWindowExW(0, L"BUTTON", L"创建桌面快捷方式", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, window,
                                    (HMENU)kIdDesktop, g_instance, nullptr);
        g_launch = CreateWindowExW(0, L"BUTTON", L"安装后启动 Atrium", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, window,
                                   (HMENU)kIdLaunch, g_instance, nullptr);
        SendMessageW(g_desktop, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(g_launch, BM_SETCHECK, BST_CHECKED, 0);
        for (HWND control : {g_browse, g_desktop, g_launch})
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(g_bodyFont), TRUE);

        g_bar = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD, 0, 0, 0, 0, window, (HMENU)kIdBar, g_instance, nullptr);
        g_install = CreateWindowExW(0, L"BUTTON", L"安装", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, window,
                                    (HMENU)kIdInstall, g_instance, nullptr);
        g_cancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0, 0, 0, 0, window,
                                   (HMENU)kIdCancel, g_instance, nullptr);
        for (HWND control : {g_install, g_cancel})
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(g_bodyFont), TRUE);
        LayOut();
        return 0;
    }
    case WM_SIZE:
        LayOut();
        return 0;
    case WM_PAINT:
        Paint(window);
        return 0;
    case WM_DRAWITEM:
        return DrawItem(window, reinterpret_cast<LPDRAWITEMSTRUCT>(lparam));
    case WM_KEYDOWN:
        // The owner-drawn button is no longer the window's default one, so Enter is handled here.
        if (wparam == VK_RETURN) {
            if (g_finished)
                DestroyWindow(window);
            else
                Begin();
            return 0;
        }
        break;
    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, RGB(30, 32, 38));
        SetTextColor(dc, RGB(232, 236, 243));
        static HBRUSH edit = CreateSolidBrush(RGB(30, 32, 38));
        return reinterpret_cast<LRESULT>(edit);
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, RGB(23, 24, 28));
        SetTextColor(dc, RGB(214, 220, 230));
        return reinterpret_cast<LRESULT>(g_background);
    }
    case WM_CTLCOLORBTN: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, RGB(23, 24, 28));
        return reinterpret_cast<LRESULT>(g_background);
    }
    case kMsgStatus:
        if (auto* text = reinterpret_cast<std::wstring*>(lparam)) {
            g_status = *text;
            delete text;
            InvalidateRect(g_window, nullptr, TRUE);
        }
        return 0;
    case kMsgDone:
        Finish(wparam != 0);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wparam)) {
        case kIdBrowse: {
            BROWSEINFOW info{};
            info.hwndOwner = window;
            info.lpszTitle = L"选择 Atrium 的安装位置";
            info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
            if (PIDLIST_ABSOLUTE folder = SHBrowseForFolderW(&info)) {
                wchar_t path[MAX_PATH * 2]{};
                if (SHGetPathFromIDListW(folder, path))
                    SetWindowTextW(g_dir, path);
                CoTaskMemFree(folder);
            }
            return 0;
        }
        case kIdDesktop:
        case kIdLaunch: {
            // The tick is the program's own state, not the control's.
            if (reinterpret_cast<HWND>(lparam) == g_desktop)
                g_desktopChecked = !g_desktopChecked;
            else
                g_launchChecked = !g_launchChecked;
            InvalidateRect(reinterpret_cast<HWND>(lparam), nullptr, TRUE);
            return 0;
        }
        case kIdInstall:
            // Once the install is done the same button closes the window.
            if (g_finished) {
                DestroyWindow(window);
                return 0;
            }
            Begin();
            return 0;
        case kIdCancel:
            if (!g_working)
                DestroyWindow(window);
            return 0;
        default:
            break;
        }
        return 0;
    case WM_CLOSE:
        if (!g_working)
            DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(g_ok ? 0 : 1);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

void BuildFonts()
{
    g_titleFont = CreateFontW(-34, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_bodyFont = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    g_smallFont = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

// /S with an optional /D=dir: no window, for scripted installs and for testing.
int SilentInstall(const std::wstring& target, bool desktop)
{
    CloseRunningAtrium();
    MakeDirectories(target);
    const std::wstring zip = TempFolder() + L"\\atrium-setup-" + std::to_wstring(GetCurrentProcessId()) + L".zip";
    if (!DropPayload(zip)) {
        DeleteFileW(zip.c_str());
        return 2;
    }
    const bool ok = Unpack(zip, target);
    DeleteFileW(zip.c_str());
    if (!ok)
        return 3;
    const std::wstring exe = target + L"\\Atrium.exe";
    if (!FileExists(exe))
        return 4;
    WriteUninstallEntry(target, exe);
    // A silent install is still an install: the shortcuts are what the person finds afterwards.
    CreateShortcuts(target, exe, desktop);
    return 0;
}

// Where a silent install goes, and whether it leaves a shortcut on the desktop.
struct SilentOptions {
    std::wstring target;
    bool desktop = true;
};

SilentOptions SilentOptionsFromCommandLine()
{
    SilentOptions options;
    options.target = DefaultInstallDir();
    int count = 0;
    auto* argv = CommandLineToArgvW(GetCommandLineW(), &count);
    if (argv) {
        for (int i = 1; i < count; ++i) {
            if (_wcsnicmp(argv[i], L"/D=", 3) == 0 && argv[i][3] != L'\0')
                options.target = argv[i] + 3;
            else if (_wcsicmp(argv[i], L"/NODESKTOP") == 0 || _wcsicmp(argv[i], L"--no-desktop-shortcut") == 0)
                options.desktop = false;
        }
        LocalFree(static_cast<HLOCAL>(argv));
    }
    while (options.target.size() > 3 && (options.target.back() == L'\\' || options.target.back() == L'/'))
        options.target.pop_back();
    return options;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    g_instance = instance;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);

    bool silent = false;
    if (int count = 0; auto* argv = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) {
            if (_wcsicmp(argv[i], L"/S") == 0 || _wcsicmp(argv[i], L"--silent") == 0)
                silent = true;
        }
        LocalFree(static_cast<HLOCAL>(argv));
    }
    if (silent) {
        const SilentOptions options = SilentOptionsFromCommandLine();
        return SilentInstall(options.target, options.desktop);
    }

    BuildFonts();
    g_background = CreateSolidBrush(RGB(23, 24, 28));

    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.lpfnWndProc = WindowProc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = g_background;
    cls.lpszClassName = L"AtriumSetup";
    RegisterClassExW(&cls);

    RECT size{0, 0, kWidth, kHeight};
    AdjustWindowRectEx(&size, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE, 0);
    const int width = size.right - size.left;
    const int height = size.bottom - size.top;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    g_window = CreateWindowExW(0, L"AtriumSetup", L"Atrium 安装程序", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, x, y,
                               width, height, nullptr, nullptr, instance, nullptr);
    if (!g_window)
        return 1;
    ShowWindow(g_window, SW_SHOW);
    UpdateWindow(g_window);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
