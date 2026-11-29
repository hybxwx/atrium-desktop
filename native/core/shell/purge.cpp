#include "shell/purge.h"

#include "log.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

namespace atrium {

namespace {

// The plan is a small line protocol rather than JSON: it only ever travels between the settings
// app and this file in one go, and a line of tab-separated fields cannot be got wrong.
//   BACKUP<TAB>dir            where the .reg backups go
//   REG<TAB>full key path     remove (exported first)
//   PATH<TAB>full path        recycle
constexpr wchar_t kBackup[] = L"BACKUP";
constexpr wchar_t kReg[] = L"REG";
constexpr wchar_t kPath[] = L"PATH";
constexpr int kMaxDepth = 24;

std::wstring ReadAll(const std::wstring& path)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};

    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > (8 << 20)) {
        CloseHandle(file);
        return {};
    }

    std::string bytes(size_t(size.QuadPart), '\0');
    DWORD read = 0;
    const BOOL ok = ReadFile(file, bytes.data(), DWORD(bytes.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok)
        return {};
    bytes.resize(read);

    // Encoding.Unicode on the other side: UTF-16LE behind a BOM.
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF &&
        static_cast<unsigned char>(bytes[1]) == 0xFE)
        return std::wstring(reinterpret_cast<const wchar_t*>(bytes.data() + 2), (bytes.size() - 2) / 2);

    std::size_t skip = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF)
        skip = 3;
    const int wide = MultiByteToWideChar(CP_UTF8, 0, bytes.data() + skip, int(bytes.size() - skip), nullptr, 0);
    if (wide <= 0)
        return {};
    std::wstring text(size_t(wide), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, bytes.data() + skip, int(bytes.size() - skip), text.data(), wide);
    return text;
}

void WriteAll(const std::wstring& path, const std::wstring& text)
{
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    // The backups are read by regedit, which expects UTF-16 with a BOM.
    const wchar_t bom = 0xFEFF;
    DWORD written = 0;
    WriteFile(file, &bom, sizeof(bom), &written, nullptr);
    WriteFile(file, text.data(), DWORD(text.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(file);
}

std::vector<std::wstring> SplitLines(const std::wstring& text)
{
    std::vector<std::wstring> lines;
    std::wstring line;
    for (const wchar_t c : text) {
        if (c == L'\r')
            continue;
        if (c == L'\n') {
            if (!line.empty())
                lines.push_back(line);
            line.clear();
            continue;
        }
        line.push_back(c);
    }
    if (!line.empty())
        lines.push_back(line);
    return lines;
}

std::vector<std::wstring> Fields(const std::wstring& line)
{
    std::vector<std::wstring> out;
    std::wstring field;
    for (const wchar_t c : line) {
        if (c == L'\t') {
            out.push_back(field);
            field.clear();
            continue;
        }
        field.push_back(c);
    }
    out.push_back(field);
    return out;
}

std::wstring Lower(std::wstring s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return s;
}

std::wstring Expand(const std::wstring& path)
{
    wchar_t buffer[MAX_PATH * 2]{};
    if (ExpandEnvironmentStringsW(path.c_str(), buffer, ARRAYSIZE(buffer)) == 0)
        return path;
    return buffer;
}

std::wstring TrimTrailingSlash(std::wstring path)
{
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/'))
        path.pop_back();
    return path;
}

bool SamePath(const std::wstring& a, const std::wstring& b)
{
    return !a.empty() && !b.empty() && Lower(TrimTrailingSlash(a)) == Lower(TrimTrailingSlash(b));
}

std::wstring Env(const wchar_t* name)
{
    wchar_t buffer[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(name, buffer, ARRAYSIZE(buffer));
    return n > 0 && n < ARRAYSIZE(buffer) ? std::wstring(buffer, n) : std::wstring();
}

// A last line of defence, independent of what the caller worked out: whatever the list says, these
// are never deleted. A wrong guess upstream then costs nothing.
bool SafeToDelete(const std::wstring& raw)
{
    const std::wstring path = TrimTrailingSlash(Expand(raw));
    if (path.size() < 8)
        return false;
    if (path.size() <= 3 && path[1] == L':')
        return false; // a drive root
    if (path.size() == 3 && path[2] == L'\\')
        return false;

    const std::wstring lower = Lower(path);
    const wchar_t* roots[] = {L"WINDIR",     L"SystemRoot", L"ProgramFiles", L"ProgramFiles(x86)", L"ProgramData",
                              L"LOCALAPPDATA", L"APPDATA",   L"USERPROFILE", L"PUBLIC",           L"SystemDrive"};
    for (const wchar_t* name : roots) {
        const std::wstring value = Env(name);
        if (!value.empty() && SamePath(lower, value))
            return false;
    }

    // The shell's own folders, which a name match can reach all too easily.
    const wchar_t* shellFolders[] = {L"USERPROFILE\\Desktop", L"USERPROFILE\\Documents", L"USERPROFILE\\Downloads",
                                     L"USERPROFILE\\Pictures", L"USERPROFILE\\Videos", L"USERPROFILE\\Music",
                                     L"USERPROFILE\\AppData", L"USERPROFILE\\AppData\\Local",
                                     L"USERPROFILE\\AppData\\Roaming", L"USERPROFILE\\AppData\\LocalLow"};
    for (const wchar_t* relative : shellFolders) {
        std::wstring expanded = relative;
        const std::size_t cut = expanded.find(L'\\');
        expanded = Env(expanded.substr(0, cut).c_str()) + expanded.substr(cut);
        if (!expanded.empty() && SamePath(lower, expanded))
            return false;
    }

    // A direct child of Windows is always a system folder.
    const std::wstring windows = Lower(Env(L"WINDIR"));
    if (!windows.empty() && lower.rfind(windows + L"\\", 0) == 0) {
        const std::wstring rest = lower.substr(windows.size() + 1);
        if (rest.find(L'\\') == std::wstring::npos)
            return false;
    }

    // Atrium itself: cleaning up something else must not take the shell down with it.
    wchar_t self[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, self, ARRAYSIZE(self)) > 0) {
        const std::wstring selfDir = Lower(std::wstring(self).substr(0, std::wstring(self).find_last_of(L'\\')));
        if (!selfDir.empty() && (lower == selfDir || lower.rfind(selfDir + L"\\", 0) == 0))
            return false;
    }
    // The tool's own backup folder, which sits next to what is being cleaned.
    return lower.find(L"\\atrium-uninstall-backup") == std::wstring::npos;
}

bool SafeRegistryKey(const std::wstring& raw)
{
    const std::wstring key = Lower(raw);
    const bool hklm = key.rfind(L"hkey_local_machine\\", 0) == 0;
    const bool hkcu = key.rfind(L"hkey_current_user\\", 0) == 0;
    if (!hklm && !hkcu)
        return false;
    const std::wstring rest = key.substr(key.find(L'\\') + 1);
    // At least SOFTWARE\<something>: never the hive, never SOFTWARE itself.
    const std::size_t first = rest.find(L'\\');
    if (first == std::wstring::npos || first + 1 >= rest.size())
        return false;
    const std::wstring tail = rest.substr(first + 1);
    if (tail.find_first_not_of(L'\\') == std::wstring::npos)
        return false;
    // The uninstall bookkeeping itself is never a leftover.
    if (tail.rfind(L"microsoft\\windows\\currentversion\\", 0) == 0 || tail == L"microsoft\\windows")
        return false;
    return true;
}

struct RegPath {
    HKEY root = nullptr;
    std::wstring sub;
};

bool ParseRegPath(const std::wstring& full, RegPath& out)
{
    static const struct {
        const wchar_t* name;
        HKEY root;
    } kRoots[] = {
        {L"HKEY_LOCAL_MACHINE", HKEY_LOCAL_MACHINE}, {L"HKEY_CURRENT_USER", HKEY_CURRENT_USER},
        {L"HKEY_CLASSES_ROOT", HKEY_CLASSES_ROOT},   {L"HKEY_USERS", HKEY_USERS},
        {L"HKEY_CURRENT_CONFIG", HKEY_CURRENT_CONFIG},
    };
    for (const auto& entry : kRoots) {
        const std::size_t n = wcslen(entry.name);
        if (_wcsnicmp(full.c_str(), entry.name, n) != 0)
            continue;
        if (full.size() == n) {
            out.root = entry.root;
            out.sub.clear();
            return true;
        }
        if (full[n] != L'\\')
            continue;
        out.root = entry.root;
        out.sub = full.substr(n + 1);
        return true;
    }
    return false;
}

std::wstring EscapeRegString(const std::wstring& text)
{
    std::wstring out;
    for (const wchar_t c : text) {
        if (c == L'\\' || c == L'"')
            out.push_back(L'\\');
        out.push_back(c);
    }
    return out;
}

std::wstring HexBytes(const unsigned char* bytes, std::size_t count)
{
    std::wstring out;
    wchar_t pair[4]{};
    for (std::size_t i = 0; i < count; ++i) {
        if (i)
            out.push_back(L',');
        swprintf_s(pair, L"%02x", unsigned(bytes[i]));
        out += pair;
    }
    return out;
}

// One value in regedit's own syntax, so the backup imports as what it was. The types that have no
// shorthand (expandable and multi-line strings, binary) go out as hex, which regedit reads back
// with the right type instead of turning them into a plain string.
void AppendValue(std::wstring& out, const wchar_t* label, DWORD type, const unsigned char* data, DWORD bytes)
{
    switch (type) {
    case REG_SZ: {
        const std::size_t chars = bytes / sizeof(wchar_t);
        const std::wstring text(reinterpret_cast<const wchar_t*>(data), chars > 0 ? chars - 1 : 0);
        out += std::wstring(label) + L"=\"" + EscapeRegString(text) + L"\"\r\n";
        return;
    }
    case REG_EXPAND_SZ:
        out += std::wstring(label) + L"=hex(2):" + HexBytes(data, bytes) + L"\r\n";
        return;
    case REG_MULTI_SZ:
        out += std::wstring(label) + L"=hex(7):" + HexBytes(data, bytes) + L"\r\n";
        return;
    case REG_DWORD: {
        DWORD value = 0;
        if (bytes >= sizeof(value))
            memcpy(&value, data, sizeof(value));
        wchar_t text[32]{};
        swprintf_s(text, L"dword:%08x", value);
        out += std::wstring(label) + L"=" + text + L"\r\n";
        return;
    }
    case REG_QWORD:
        out += std::wstring(label) + L"=hex(b):" + HexBytes(data, bytes) + L"\r\n";
        return;
    case REG_NONE:
        out += std::wstring(label) + L"=hex(0):" + HexBytes(data, bytes) + L"\r\n";
        return;
    default:
        out += std::wstring(label) + L"=hex:" + HexBytes(data, bytes) + L"\r\n";
        return;
    }
}

void AppendKey(HKEY parent, const std::wstring& relative, const std::wstring& display, int depth, std::wstring& out)
{
    if (depth > kMaxDepth)
        return;
    HKEY key = nullptr;
    if (RegOpenKeyExW(parent, relative.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return;

    out += L"[" + display + L"]\r\n";

    // Values first: regedit reads a key's own values before the subkeys below it.
    DWORD index = 0;
    std::vector<unsigned char> data(4096);
    for (;;) {
        std::vector<wchar_t> name(1024);
        DWORD nameLen = DWORD(name.size());
        DWORD type = 0;
        DWORD got = DWORD(data.size());
        LONG rc = RegEnumValueW(key, index, name.data(), &nameLen, nullptr, &type, data.data(), &got);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_MORE_DATA) {
            // The value is bigger than the buffer: grow it and ask again, same index.
            data.resize(size_t(got) + 64);
            nameLen = DWORD(name.size());
            got = DWORD(data.size());
            rc = RegEnumValueW(key, index, name.data(), &nameLen, nullptr, &type, data.data(), &got);
        }
        if (rc != ERROR_SUCCESS)
            break;

        const std::wstring label =
            nameLen == 0 ? L"@" : L"\"" + EscapeRegString(std::wstring(name.data(), nameLen)) + L"\"";
        AppendValue(out, label.c_str(), type, data.data(), got);
        ++index;
    }
    out += L"\r\n";

    DWORD child = 0;
    for (;;) {
        std::vector<wchar_t> name(1024);
        DWORD len = DWORD(name.size());
        if (RegEnumKeyExW(key, child, name.data(), &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
            break;
        const std::wstring childName(name.data(), len);
        AppendKey(key, childName, display + L"\\" + childName, depth + 1, out);
        ++child;
    }
    RegCloseKey(key);
}

// The key's whole tree to a .reg file. This is the undo button, so it is written before anything
// is removed and a failure here stops the removal.
bool ExportKey(const std::wstring& full, const std::wstring& file)
{
    RegPath path;
    if (!ParseRegPath(full, path) || path.sub.empty())
        return false;

    std::wstring text = L"Windows Registry Editor Version 5.00\r\n\r\n";
    const std::wstring before = text;
    AppendKey(path.root, path.sub, full, 0, text);
    if (text == before)
        return false; // the key could not be opened: no backup, so no delete

    WriteAll(file, text);
    return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring BackupName(std::wstring key, int index)
{
    for (wchar_t& c : key) {
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' || c == L'?' || c == L'"' || c == L'<' || c == L'>' ||
            c == L'|')
            c = L'_';
    }
    if (key.size() > 90)
        key = key.substr(key.size() - 90);
    return L"reg-" + std::to_wstring(index) + L"-" + key + L".reg";
}

// One folder or file to the Recycle Bin. Done singly so one locked entry cannot sink the rest.
bool RecycleOne(const std::wstring& path, DWORD& code)
{
    std::wstring list = path;
    list.push_back(L'\0');
    list.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = list.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    code = DWORD(SHFileOperationW(&op));
    return code == 0 && !op.fAnyOperationsAborted;
}

} // namespace

bool RunPurgePlan(const std::wstring& listPath)
{
    const std::wstring text = ReadAll(listPath);
    if (text.empty()) {
        Log(L"purge: the list could not be read (%s)", listPath.c_str());
        return false;
    }

    std::vector<std::wstring> keys;
    std::vector<std::wstring> paths;
    std::wstring backupDir;
    for (const std::wstring& line : SplitLines(text)) {
        const std::vector<std::wstring> fields = Fields(line);
        if (fields.size() < 2 || fields[1].empty())
            continue;
        if (fields[0] == kBackup)
            backupDir = Expand(fields[1]);
        else if (fields[0] == kReg)
            keys.push_back(fields[1]);
        else if (fields[0] == kPath)
            paths.push_back(fields[1]);
    }

    if (backupDir.empty()) {
        // A cleanup with nowhere to put the backups does not run: undoing it would be impossible.
        Log(L"purge: no backup folder in the list; nothing was deleted");
        return false;
    }
    CreateDirectoryW(backupDir.c_str(), nullptr);

    // COM for the Recycle Bin, and only for it.
    const bool comReady = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));

    std::wstring result = L"BACKUP\t" + backupDir + L"\n";
    int regOk = 0, regFail = 0, pathOk = 0, pathFail = 0;

    for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::wstring& key = keys[i];
        if (!SafeRegistryKey(key)) {
            result += L"REG\tSKIP\t" + key + L"\tprotected key\n";
            ++regFail;
            continue;
        }
        const std::wstring backup = backupDir + L"\\" + BackupName(key, int(i));
        if (!ExportKey(key, backup)) {
            result += L"REG\tFAIL\t" + key + L"\tno backup, so nothing was removed\n";
            Log(L"purge: %s was left alone; its backup could not be written", key.c_str());
            ++regFail;
            continue;
        }
        RegPath path;
        ParseRegPath(key, path);
        const LONG rc = RegDeleteTreeW(path.root, path.sub.c_str());
        if (rc != ERROR_SUCCESS) {
            result += L"REG\tFAIL\t" + key + L"\tWindows refused (" + std::to_wstring(rc) + L")\n";
            Log(L"purge: %s could not be deleted (err %ld); backup is at %s", key.c_str(), rc, backup.c_str());
            ++regFail;
            continue;
        }
        result += L"REG\tOK\t" + key + L"\n";
        Log(L"purge: registry key removed, backup kept: %s", key.c_str());
        ++regOk;
    }

    for (const std::wstring& raw : paths) {
        const std::wstring path = TrimTrailingSlash(Expand(raw));
        if (!SafeToDelete(path)) {
            result += L"PATH\tSKIP\t" + path + L"\tprotected path\n";
            ++pathFail;
            continue;
        }
        DWORD code = 1;
        if (!RecycleOne(path, code)) {
            result += L"PATH\tFAIL\t" + path + L"\tstill in use\n";
            Log(L"purge: %s could not go to the Recycle Bin (0x%04lX)", path.c_str(), code);
            ++pathFail;
            continue;
        }
        result += L"PATH\tOK\t" + path + L"\n";
        ++pathOk;
    }

    if (comReady)
        CoUninitialize();

    result += L"SUMMARY\t" + std::to_wstring(regOk) + L"\t" + std::to_wstring(regFail) + L"\t" +
              std::to_wstring(pathOk) + L"\t" + std::to_wstring(pathFail) + L"\n";
    WriteAll(listPath + L".result", result);

    Log(L"purge: done - %d key(s) removed, %d left; %d path(s) recycled, %d left. Backups in %s", regOk, regFail,
        pathOk, pathFail, backupDir.c_str());
    return regFail == 0 && pathFail == 0;
}

} // namespace atrium
