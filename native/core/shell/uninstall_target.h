// [CUSTOM] Turn a dropped shortcut / file into the executable it stands for, so the uninstaller
// can find the program. Shared by the dock's bin, the launchpad and the settings app's drop targets.
#pragma once

#include <string>

namespace atrium {

// `path` may be a .lnk, an .url, or an executable. Returns the exe path it points to, or empty.
std::wstring UninstallTargetFromPath(const std::wstring& path);

} // namespace atrium
