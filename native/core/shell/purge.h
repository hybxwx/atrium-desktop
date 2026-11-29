// [CUSTOM] The one place that deletes on the user's behalf when an uninstall is cleaned up.
//
// The settings app works out what should go, writes the list to a file and starts the core with
// `--purge <list>` under UAC. Everything destructive happens here, in one process, with one log:
//
//   * every registry key is exported to a .reg file BEFORE it is removed, so the whole cleanup can
//     be undone by double-clicking the backup;
//   * files and folders go to the Recycle Bin, never away for good;
//   * nothing is deleted without being named in the list, so a bad guess upstream stays visible
//     instead of turning into a silent sweep.
#pragma once

#include <string>

namespace atrium {

// Runs the plan in `listPath`. Writes the outcome next to it (same name, `.result` added) and
// returns true when every line went through. Safe to call from a command-line entry with nothing
// else of the app started.
bool RunPurgePlan(const std::wstring& listPath);

} // namespace atrium
