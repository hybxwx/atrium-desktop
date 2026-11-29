// Power plans and the game keeper: what Atrium does while a game is in front.
//
// The power plan is never hard-coded. The plans the machine actually has are enumerated through
// powrprof (PowerEnumerate), so a vendor's own plan (AMD's, Intel's, a tuning suite's) is offered
// like any other, and the plan that was active before is restored when the game ends.
//
// The memory upkeep is Mem Reduct's idea, done only while a game is in front: the working sets of
// the background processes are trimmed so the memory goes back to the game. The game itself, the
// system processes and Atrium are never touched.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace atrium {

struct Settings;

// One power plan on this machine.
struct PowerScheme {
    std::wstring guid;      // the plan's GUID, e.g. 381b4222-...
    std::wstring name;      // its name as Windows shows it
    bool active = false;    // it is the plan in force right now
};

// Every power plan the machine has, the active one flagged. Empty on failure.
std::vector<PowerScheme> EnumeratePowerSchemes();

// The GUID of the plan in force right now, or an empty string.
std::wstring ActivePowerSchemeGuid();

// Switch to the plan with this GUID. Returns false (and leaves the plan alone) on failure.
bool ApplyPowerScheme(const std::wstring& guid);

// The keeper: while a game holds the screen it applies the chosen plan and trims the background's
// working sets; when the game is over it puts the plan back. It sleeps between rounds, so it costs
// almost nothing while idle.
class GameKeeper {
public:
    ~GameKeeper();

    // The plan to use while a game is in front (empty: leave the system's plan alone), whether to
    // trim the background's memory and how often (seconds), and whether to raise the game's
    // priority and turn Windows' game recording off for the duration.
    void Configure(const std::wstring& powerSchemeGuid, bool trimMemory, double trimIntervalSeconds,
                   bool boostPriority, bool disableDvr, bool autoTier, int memoryThreshold);
    void Start();
    void Stop();

private:
    void Run();
    // Everything a game session changed, put back. Safe to call twice.
    void RestoreForGameEnd();

    HANDLE wake_ = nullptr;     // set to wake the loop early (a setting changed)
    HANDLE stop_ = nullptr;     // set to end the loop
    HANDLE thread_ = nullptr;
    std::wstring scheme_;       // the plan to use in a game
    bool trim_ = false;
    double     interval_ = 120.0;
    int memoryThreshold_ = 75;  // skip the trim while memory use is under this percent
    bool boost_ = false;        // raise the game's process priority while it is in front
    bool dvr_ = false;          // turn Windows' game recording off while a game is in front
    bool autoTier_ = false;     // let the machine decide: battery at rest, mains in a game
    bool trimNow_ = false;      // what this game session actually uses (auto may override trim_)
    std::wstring restoreScheme_; // the plan that was active when the game started
    bool switched_ = false;     // a plan was switched and is owed a restore
    DWORD gamePid_ = 0;         // the game in front, as it was last seen
    // The game's process, kept open so its priority class can be put back.
    HANDLE gameProcess_ = nullptr;
    DWORD previousPriority_ = 0;
    // Game DVR / Game Bar background capture, as it was before Atrium turned it off.
    bool dvrApplied_ = false;
    bool dvrHadEnabled_ = false;
    bool dvrHadCapture_ = false;
    DWORD dvrEnabledBefore_ = 1;
    DWORD dvrCaptureBefore_ = 1;
};

// Hands the one game keeper its settings and makes sure it is running. Called from ApplySettings,
// so it covers the start of the core as well as every later change.
void ApplyGameKeeperSettings(const Settings& s);

} // namespace atrium
