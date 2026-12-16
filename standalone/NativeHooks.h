#pragma once

#include "core/ChatConfig.h"
#include <string>

namespace standalone {

struct HookInstallReport {
    bool        autoCloseReady  = false;
    bool        chatStateReady  = false;
    bool        addMessageReady = false;
    bool        renderReady     = false;
    std::string summary;
};

// Resolve native hooks inside the host Minecraft.Windows.exe image and install them via MinHook.
// Safe to call in non-Minecraft test hosts: unresolved hooks are skipped without crashing.
HookInstallReport installNativeHooks(javachat::ChatConfig const& cfg) noexcept;

// Safely disable and remove all installed hooks (waits for in-flight detours).
void uninstallNativeHooks() noexcept;

} // namespace standalone
