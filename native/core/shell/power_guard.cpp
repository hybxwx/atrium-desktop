#include "shell/power_guard.h"

#include "log.h"
#include "settings.h"
#include "shell/games.h"

#include <powrprof.h>

#include <psapi.h>

#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwctype>
#include <iterator>
#include <thread>

namespace atrium {

namespace {

// A friendly name from the registry: the plan's "FriendlyName" under the PowerSchemes key.
std::wstring ReadFriendlyName(const std::wstring& guid)
{
    HKEY key = nullptr;
    const std::wstring path = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PowerSchemes\\" + guid;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return {};
    wchar_t name[256] = {};
    DWORD size = sizeof(name);
    std::wstring out;
    if (RegQueryValueExW(key, L"FriendlyName", nullptr, nullptr, reinterpret_cast<BYTE*>(name), &size) == ERROR_SUCCESS)
        out = name;
    RegCloseKey(key);
    return out;
}

// The active plan's GUID, read from the registry (the same place the plan list lives).
std::wstring ReadActiveGuid()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PowerSchemes", 0,
                      KEY_READ, &key) != ERROR_SUCCESS)
        return {};
    wchar_t guid[64] = {};
    DWORD size = sizeof(guid);
    std::wstring out;
    if (RegQueryValueExW(key, L"ActivePowerScheme", nullptr, nullptr, reinterpret_cast<BYTE*>(guid), &size) == ERROR_SUCCESS)
        out = guid;
    RegCloseKey(key);
    return out;
}

std::wstring ToLower(std::wstring s)
{
    std::ranges::transform(s, s.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    return s;
}

// Processes never trimmed: the system's own, and Atrium's.
bool IsProtectedProcess(const std::wstring& name)
{
    static const wchar_t* kProtected[] = {
        L"system", L"system idle process", L"registry", L"memory compression", L"secure system", L"csrss.exe",
        L"wininit.exe", L"winlogon.exe", L"smss.exe", L"lsass.exe", L"services.exe", L"svchost.exe", L"dwm.exe",
        L"atrium.exe", L"atrium.settings.exe", L"explorer.exe", L"taskhostw.exe", L"wmiprvse.exe", L"audiodg.exe",
        L"fontdrvhost.exe", L"spoolsv.exe", L"conhost.exe", L"ctfmon.exe", L"textinputhost.exe", L"shellexperiencehost.exe",
        L"startmenuexperiencehost.exe", L"searchhost.exe", L"searchapp.exe", L"runtimebroker.exe", L"backgroundtaskhost.exe"};
    const std::wstring lower = ToLower(name);
    return std::ranges::any_of(kProtected, [&](const wchar_t* p) { return lower == p; });
}

} // namespace

std::vector<PowerScheme> EnumeratePowerSchemes()
{
    std::vector<PowerScheme> out;
    const std::wstring active = ToLower(ReadActiveGuid());

    // PowerEnumerate(RootPowerKey, SchemeGuid, SubGroup, AccessFlags, Index, Buffer, BufferSize):
    // with the scheme and subgroup left null and ACCESS_SCHEME, it walks the plans themselves.
    for (DWORD index = 0; index < 256; ++index) {
        GUID guid{};
        DWORD size = sizeof(guid);
        if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, index, reinterpret_cast<UCHAR*>(&guid), &size) !=
            ERROR_SUCCESS)
            break;
        if (size < sizeof(guid))
            continue;

        wchar_t text[64] = {};
        if (StringFromGUID2(guid, text, 64) == 0)
            continue;

        PowerScheme scheme;
        scheme.guid = text;
        scheme.name = ReadFriendlyName(scheme.guid);
        if (scheme.name.empty())
            scheme.name = scheme.guid;
        scheme.active = ToLower(scheme.guid) == active;
        out.push_back(std::move(scheme));
    }
    return out;
}

std::wstring ActivePowerSchemeGuid()
{
    GUID* guid = nullptr;
    if (PowerGetActiveScheme(nullptr, &guid) != ERROR_SUCCESS || !guid)
        return {};
    wchar_t text[64] = {};
    if (StringFromGUID2(*guid, text, 64) == 0)
        return {};
    return text;
}

bool ApplyPowerScheme(const std::wstring& guid)
{
    if (guid.empty())
        return false;
    GUID target{};
    if (FAILED(IIDFromString(guid.c_str(), &target)))
        return false;

    // Only plans this machine actually has may be chosen; that also guards a stale GUID in
    // settings.json (a plan the user has since deleted).
    for (DWORD index = 0; index < 256; ++index) {
        GUID found{};
        DWORD size = sizeof(found);
        if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, index, reinterpret_cast<UCHAR*>(&found), &size) !=
            ERROR_SUCCESS)
            return false;
        if (size < sizeof(found))
            continue;
        if (found == target)
            return PowerSetActiveScheme(nullptr, &target) == ERROR_SUCCESS;
    }
    return false;
}

namespace {

// Trim the working set of every background process that is not the game, the system or Atrium.
// Returns how much memory was given back, in MB.
double TrimBackgroundMemory(DWORD gamePid)
{
    DWORD processes[1024] = {};
    DWORD needed = 0;
    if (!EnumProcesses(processes, sizeof(processes), &needed))
        return 0.0;

    const DWORD count = std::min<DWORD>(needed / sizeof(DWORD), std::size(processes));
    double freed = 0.0;

    for (DWORD i = 0; i < count; ++i) {
        const DWORD pid = processes[i];
        if (pid == 0 || pid == gamePid)
            continue;

        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid);
        if (!process)
            continue;

        wchar_t path[MAX_PATH] = {};
        DWORD pathSize = sizeof(path) / sizeof(wchar_t);
        std::wstring name;
        if (QueryFullProcessImageNameW(process, 0, path, &pathSize))
            name = std::wstring(path).substr(std::wstring(path).find_last_of(L'\\') + 1);
        if (name.empty() || IsProtectedProcess(name))
        {
            CloseHandle(process);
            continue;
        }

        PROCESS_MEMORY_COUNTERS counters{};
        if (GetProcessMemoryInfo(process, &counters, sizeof(counters)) &&
            counters.WorkingSetSize > 64ull * 1024 * 1024) {
            const SIZE_T before = counters.WorkingSetSize;
            if (SetProcessWorkingSetSize(process, static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1))) {
                PROCESS_MEMORY_COUNTERS after{};
                if (GetProcessMemoryInfo(process, &after, sizeof(after)) && after.WorkingSetSize < before)
                    freed += double(before - after.WorkingSetSize) / (1024.0 * 1024.0);
            }
        }
        CloseHandle(process);
    }
    return freed;
}

// The two user settings that decide whether Windows records a game in the background.
constexpr wchar_t kGameConfigStore[] = L"System\\GameConfigStore";
constexpr wchar_t kGameDvrKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\GameDVR";

bool ReadDword(const wchar_t* sub, const wchar_t* name, DWORD* out)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, sub, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, size = sizeof(DWORD), value = 0;
    const bool ok = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS &&
                    type == REG_DWORD;
    RegCloseKey(key);
    if (ok && out)
        *out = value;
    return ok;
}

bool WriteDword(const wchar_t* sub, const wchar_t* name, DWORD value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, sub, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS status = RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return status == ERROR_SUCCESS;
}

// How much of the physical memory is in use, 0..100. The trim is skipped while the machine
// has memory to spare, so a quiet desktop stays quiet.
int MemoryUsePercent()
{
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status))
        return 100; // unknown: let the trim run as before rather than disabling it
    return int(status.dwMemoryLoad);
}

// [CUSTOM] Windows' own power plans have fixed GUIDs. When the user picks "auto", a game should
// move a stock plan up to the fastest one on this machine, but a plan the user tuned by hand is
// left alone — its settings are theirs and must not be overwritten.
bool IsStockScheme(const std::wstring& guid)
{
    static const wchar_t* kStock[] = {
        L"381b4222-f694-41f0-9685-ff5bb260df2e", // Balanced
        L"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c", // High performance
        L"a1841308-3541-4fab-bc81-f71556f20b4a", // Power saver
        L"e9a42b02-d5df-448d-aa00-03f14749eb61", // Ultimate performance
    };
    const std::wstring lower = ToLower(guid);
    return std::ranges::any_of(kStock, [&](const wchar_t* g) { return lower == g; });
}

// The fastest plan this machine actually has, best first. Only plans present in the machine's
// list are returned; checking presence here has no side effect on the plan in force.
std::wstring FastestStockScheme()
{
    static const wchar_t* kFast[] = {
        L"e9a42b02-d5df-448d-aa00-03f14749eb61", // Ultimate performance
        L"8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c", // High performance
    };
    auto present = [](const wchar_t* want) {
        const std::wstring target = ToLower(want);
        for (const auto& scheme : EnumeratePowerSchemes())
            if (ToLower(scheme.guid) == target) return true;
        return false;
    };
    for (const wchar_t* g : kFast)
        if (present(g)) return g;
    return {};
}

// Battery power means "away from the wall": following the machine picks the eco tier then.
bool OnBattery()
{
    SYSTEM_POWER_STATUS status{};
    if (!GetSystemPowerStatus(&status))
        return false;
    return status.BatteryFlag != 128 && status.ACLineStatus == 0;
}

// The process whose window is in front, or 0. Not the game in particular: the memory upkeep
// keeps whatever the user is working in whole.
DWORD ForegroundPid()
{
    HWND foreground = GetForegroundWindow();
    if (!foreground)
        return 0;
    HWND root = GetAncestor(foreground, GA_ROOT);
    DWORD pid = 0;
    GetWindowThreadProcessId(root ? root : foreground, &pid);
    return pid == GetCurrentProcessId() ? 0 : pid;
}

// The process in front that is a game, or 0.
//
// Two ways to be one. Filling the screen (exclusive full screen, or borderless) is a game without
// having to know its name. A game run in a window — with its caption, not filling anything — is
// recognised by what Windows' Game Bar and the stores' library folders say about it
// (games.h IsGameWindow), as long as its window owns most of the screen: a launcher, an updater
// or a small helper window of the same program is then not mistaken for the game itself.
DWORD GameInFrontPid()
{
    HWND foreground = GetForegroundWindow();
    if (!foreground)
        return 0;
    HWND root = GetAncestor(foreground, GA_ROOT);
    if (!root || IsIconic(root))
        return 0;

    MONITORINFO monitor{};
    if (!GetMonitorInfoW(MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST), &monitor))
        return 0;

    RECT window{};
    if (!GetWindowRect(root, &window))
        return 0;

    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(root, GWL_STYLE));
    const bool zoomed = IsZoomed(root) != FALSE;
    bool game = IsFullscreenGameBounds(window, monitor.rcMonitor, style, zoomed);

    if (!game && IsGameWindow(root)) {
        const long long monW = monitor.rcMonitor.right - monitor.rcMonitor.left;
        const long long monH = monitor.rcMonitor.bottom - monitor.rcMonitor.top;
        const long long winW = window.right - window.left;
        const long long winH = window.bottom - window.top;
        // Half the screen or more: the game itself, not a side window of it.
        game = monW > 0 && monH > 0 && winW > 0 && winH > 0 && winW * winH * 2 >= monW * monH;
    }
    if (!game)
        return 0;

    DWORD pid = 0;
    GetWindowThreadProcessId(root, &pid);
    return pid;
}

} // namespace

GameKeeper::~GameKeeper() { Stop(); }

void GameKeeper::Configure(const std::wstring& powerSchemeGuid, bool trimMemory, double trimIntervalSeconds,
                           bool boostPriority, bool disableDvr, bool autoTier, int memoryThreshold)
{
    scheme_ = powerSchemeGuid;
    trim_ = trimMemory;
    interval_ = std::clamp(trimIntervalSeconds, 30.0, 1800.0);
    memoryThreshold_ = std::clamp(memoryThreshold, 30, 95);
    boost_ = boostPriority;
    dvr_ = disableDvr;
    autoTier_ = autoTier;
    if (wake_)
        SetEvent(wake_);
}

void GameKeeper::Start()
{
    if (thread_)
        return;
    stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!stop_ || !wake_)
        return;
    thread_ = CreateThread(nullptr, 0,
                           [](LPVOID p) -> DWORD {
                               static_cast<GameKeeper*>(p)->Run();
                               return 0;
                           },
                           this, 0, nullptr);
}

void GameKeeper::RestoreForGameEnd()
{
    if (gameProcess_) {
        if (previousPriority_)
            SetPriorityClass(gameProcess_, previousPriority_);
        CloseHandle(gameProcess_);
        gameProcess_ = nullptr;
        previousPriority_ = 0;
        Log(L"game: priority put back");
    }
    if (dvrApplied_) {
        if (dvrHadEnabled_)
            WriteDword(kGameConfigStore, L"GameDVR_Enabled", dvrEnabledBefore_);
        if (dvrHadCapture_)
            WriteDword(kGameDvrKey, L"AppCaptureEnabled", dvrCaptureBefore_);
        dvrApplied_ = false;
        Log(L"game: game recording put back");
    }
}

void GameKeeper::Stop()
{
    if (!thread_)
        return;
    SetEvent(stop_);
    if (wake_)
        SetEvent(wake_);
    WaitForSingleObject(thread_, 2000);
    // A game still in front when Atrium stops must not be left at High with recording off.
    RestoreForGameEnd();
    CloseHandle(thread_);
    thread_ = nullptr;
    if (stop_)
    {
        CloseHandle(stop_);
        stop_ = nullptr;
    }
    if (wake_)
    {
        CloseHandle(wake_);
        wake_ = nullptr;
    }
}

void GameKeeper::Run()
{
    ULONGLONG lastTrim = 0;

    for (;;) {
        // A short poll so a game coming or going is noticed at once. The memory upkeep keeps its
        // own, much longer clock: this loop only decides when it is due.
        if (WaitForSingleObject(stop_, 3000) == WAIT_OBJECT_0)
            break;
        if (wake_ && WaitForSingleObject(wake_, 0) == WAIT_OBJECT_0)
            ResetEvent(wake_);

        // The power plan follows a game; the memory upkeep follows whatever is in front.
        const DWORD gamePid = GameInFrontPid();
        if (gamePid != 0) {
            if (gamePid_ != gamePid) {
                // A new game: remember the plan in force so it can go back afterwards.
                gamePid_ = gamePid;
                switched_ = false;
                Log(L"game: a full-screen app is in front (pid %lu); plan %s", gamePid,
                    scheme_.empty() ? L"left alone" : scheme_.c_str());
                // Which plan, if any, to use in this game:
                //   empty        - leave the plan alone
                //   "auto"       - a stock plan goes up to the fastest one here; a custom plan is kept
                //   a GUID       - the plan the user picked
                std::wstring target = scheme_ == L"none" ? std::wstring{} : scheme_; // explicit "leave alone"
                if (scheme_ == L"auto") {
                    const std::wstring active = ActivePowerSchemeGuid();
                    if (!IsStockScheme(active)) {
                        target.clear(); // a hand-tuned plan: never overwrite it
                        Log(L"game: the active plan is custom; left alone");
                    } else {
                        target = FastestStockScheme();
                        if (target.empty()) {
                            Log(L"game: no faster stock plan here; left alone");
                        } else if (ToLower(target) == ToLower(active)) {
                            target.clear(); // already the fastest, nothing to switch or restore
                        }
                    }
                }
                if (!target.empty()) {
                    restoreScheme_ = ActivePowerSchemeGuid();
                    if (!restoreScheme_.empty() && ToLower(restoreScheme_) != ToLower(target)) {
                        if (ApplyPowerScheme(target)) {
                            switched_ = true;
                            Log(L"game: power plan switched to %s (was %s)", target.c_str(), restoreScheme_.c_str());
                        } else {
                            Log(L"game: could not switch to the plan %s; left as it was", target.c_str());
                        }
                    }
                }
                // What this session runs with. Following the machine, a game on mains gets the
                // performance knobs; on battery it stays quiet. Otherwise the stored switches.
                bool wantBoost = boost_, wantDvr = dvr_;
                trimNow_ = trim_;
                if (autoTier_) {
                    if (OnBattery()) {
                        wantBoost = wantDvr = false, trimNow_ = false;
                        Log(L"auto: on battery, the game is left at rest");
                    } else {
                        wantBoost = wantDvr = true, trimNow_ = false;
                        Log(L"auto: on mains, the game gets the performance knobs");
                    }
                }
                // The game's own priority and Windows' background recording, for as long as it is
                // in front. Both are put back when it goes.
                if (wantBoost) {
                    if (HANDLE process = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, gamePid)) {
                        const DWORD cls = GetPriorityClass(process);
                        if (cls != 0 && SetPriorityClass(process, HIGH_PRIORITY_CLASS)) {
                            gameProcess_ = process;
                            previousPriority_ = cls;
                            Log(L"game: pid %lu priority raised to High (was 0x%lX)", gamePid, cls);
                        } else {
                            Log(L"game: could not raise the priority of pid %lu (%lu)", gamePid, GetLastError());
                            CloseHandle(process);
                        }
                    } else {
                        Log(L"game: could not open pid %lu for its priority (%lu)", gamePid, GetLastError());
                    }
                }
                if (wantDvr) {
                    dvrHadEnabled_ = ReadDword(kGameConfigStore, L"GameDVR_Enabled", &dvrEnabledBefore_);
                    dvrHadCapture_ = ReadDword(kGameDvrKey, L"AppCaptureEnabled", &dvrCaptureBefore_);
                    WriteDword(kGameConfigStore, L"GameDVR_Enabled", 0);
                    WriteDword(kGameDvrKey, L"AppCaptureEnabled", 0);
                    dvrApplied_ = true;
                    Log(L"game: game recording turned off");
                }
            }
        } else if (gamePid_ != 0) {
            // The game is over: put the plan back.
            gamePid_ = 0;
            Log(L"game: the game has gone; putting the plan back");
            if (switched_ && !restoreScheme_.empty() && ApplyPowerScheme(restoreScheme_))
                Log(L"game: power plan restored to %s", restoreScheme_.c_str());
            switched_ = false;
            restoreScheme_.clear();
            trimNow_ = false;
            RestoreForGameEnd();
        }

        // [CUSTOM] The app in front is the one kept whole — a game, an editor, a browser, whatever
        // the user is working in. Everything behind it hands its memory back.
        if (trimNow_ && GetTickCount64() - lastTrim >= ULONGLONG(interval_ * 1000.0)) {
            lastTrim = GetTickCount64();
            const int use = MemoryUsePercent();
            if (use < memoryThreshold_) {
                Log(L"memory: skipped, use %d%% is under the %d%% threshold", use, memoryThreshold_);
            } else if (const DWORD front = ForegroundPid(); front != 0) {
                const double freed = TrimBackgroundMemory(front);
                Log(L"memory: freed %.1f MB at %d%% use; the app in front (pid %lu) keeps its own", freed, use, front);
            }
        }
    }
}

} // namespace atrium

namespace atrium {

void ApplyGameKeeperSettings(const Settings& s)
{
    static GameKeeper keeper;
    static bool announced = false;
    keeper.Configure(s.gamePowerScheme, s.gameMemoryTrim, s.gameTrimInterval, s.gameBoostPriority, s.gameDisableDvr, s.perfAuto,
                     s.trimMemoryThreshold);
    keeper.Start();
    if (!announced) {
        announced = true;
        Log(L"game: keeper started (plan '%s', memory trim %s every %.0fs, priority boost %s, recording off %s, auto %s)",
            s.gamePowerScheme.c_str(), s.gameMemoryTrim ? L"on" : L"off", s.gameTrimInterval,
            s.gameBoostPriority ? L"on" : L"off", s.gameDisableDvr ? L"on" : L"off", s.perfAuto ? L"on" : L"off");
    }
}

} // namespace atrium
