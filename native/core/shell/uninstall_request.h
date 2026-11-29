// [CUSTOM] Ask the settings app's uninstaller to open on a given program.
#pragma once

#include <string>

namespace atrium {

// Open the uninstaller on the executable `target` (already resolved).
void RequestUninstallTarget(const std::wstring& target);

} // namespace atrium
