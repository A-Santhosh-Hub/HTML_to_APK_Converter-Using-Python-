#pragma once

#include "backend.h"
#include "theme.h"

namespace san {

enum class QuickSetupAction {
    Cancel,
    AutoInstall,
    ScanPc,
    ManualPage
};

struct QuickSetupParams {
    HardwareProfile hardware;
    bool hasJava = false;
    bool hasSdk = false;
    bool buildAfterSetup = false;
    std::wstring destination;
    bool acceptedLicense = false;
};

struct AppIconDialogParams {
    std::wstring appName;
    std::wstring defaultPngPath;
    std::wstring customPngPath;
    std::wstring customIcoPath;
    std::wstring sourceLabel;
    bool usingDefault = true;
};

bool ShowAdvancedDialog(HWND parent, ThemeResources& theme, AdvancedOptions& options);
bool ShowLicenseDialog(HWND parent, ThemeResources& theme, const std::wstring& terms);
QuickSetupAction ShowQuickSetupDialog(HWND parent, ThemeResources& theme, QuickSetupParams& params);
bool ShowAppIconDialog(HWND parent, ThemeResources& theme, AppIconDialogParams& params);

} // namespace san
