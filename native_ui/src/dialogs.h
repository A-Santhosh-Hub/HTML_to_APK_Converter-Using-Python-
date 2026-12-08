#pragma once

#include "backend.h"
#include "theme.h"

namespace san {

bool ShowAdvancedDialog(HWND parent, ThemeResources& theme, AdvancedOptions& options);
bool ShowLicenseDialog(HWND parent, ThemeResources& theme, const std::wstring& terms);

} // namespace san
