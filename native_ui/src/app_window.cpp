#include "app_window.h"
#include "dialogs.h"
#include "native_engine.h"
#include "../res/resource.h"

#include <commctrl.h>
#include <richedit.h>
#include <shellapi.h>

#include <algorithm>
#include <sstream>
#include <thread>

namespace san {

namespace {

enum HitId {
    kHitNone = 0,
    kHitBrandLink,
    kHitFooterLink,
    kHitNavProject,
    kHitNavAndroid,
    kHitNavTools,
    kHitNavHistory,
    kHitNavSettings,
    kHitSegLight,
    kHitSegDark,
    kHitBadge,

    kHitSourceBrowse,
    kHitChooseFolder,
    kHitChooseHtml,
    kHitBuildType,
    kHitAdvanced,
    kHitChooseIcon,
    kHitDefaultIcon,
    kHitOutputBrowse,
    kHitBuildBtn,

    kHitAndDirBrowse,
    kHitAndChoose,
    kHitAndOpenFolder,
    kHitAndOutBrowse,
    kHitAndBuildBtn,

    kHitJavaBrowse,
    kHitSdkBrowse,
    kHitManagedBrowse,
    kHitReadLicense,
    kHitAcceptLicense,
    kHitDownloadTools,
    kHitScanPc,
    kHitUsePaths,

    kHitHistoryTable,
    kHitHistoryRefresh,
    kHitHistoryFolder,

    kHitSetLight,
    kHitSetDark,
    kHitSetLowMem,

    kHitOpenLog,
    kHitCopyLog,
    kHitReturnLive,
    kHitTestPhone,
    kHitOpenOutput,
};

constexpr UINT_PTR kTimerOfferSetup = 1;
constexpr UINT_PTR kTimerProgress = 2;

constexpr float kHistoryHeaderH = 30.0f;
constexpr float kHistoryRowH = 34.0f;

std::wstring GetCtrlText(HWND hwnd) {
    if (!hwnd) return L"";
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return L"";
    std::wstring out(len + 1, L'\0');
    GetWindowTextW(hwnd, out.data(), len + 1);
    out.resize(len);
    return out;
}

HFONT CreateUiFont(const std::wstring& family, UINT dpi, int pt) {
    int height = -MulDiv(pt, static_cast<int>(dpi), 72);
    return CreateFontW(height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family.c_str());
}

bool ContainsCi(const std::wstring& hay, const wchar_t* needle) {
    return hay.find(needle) != std::wstring::npos;
}

} // namespace

BuilderWindow::~BuilderWindow() {
    if (licenseSession_.responseEvent) {
        CloseHandle(licenseSession_.responseEvent);
        licenseSession_.responseEvent = nullptr;
    }
    if (brandBitmap_) { brandBitmap_->Release(); brandBitmap_ = nullptr; }
    if (iconPreviewBitmap_) { iconPreviewBitmap_->Release(); iconPreviewBitmap_ = nullptr; }
    backbuffer_.Reset();
    if (editFont_) { DeleteObject(editFont_); editFont_ = nullptr; }
    if (monoFont_) { DeleteObject(monoFont_); monoFont_ = nullptr; }
    if (fieldBrush_) { DeleteObject(fieldBrush_); fieldBrush_ = nullptr; }
    if (consoleBrush_) { DeleteObject(consoleBrush_); consoleBrush_ = nullptr; }
    if (richEditLib_) { FreeLibrary(richEditLib_); richEditLib_ = nullptr; }
}

bool BuilderWindow::Create(HINSTANCE hInstance, int nCmdShow) {
    hInstance_ = hInstance;
    if (!theme_.Initialize()) return false;
    richEditLib_ = LoadLibraryW(L"msftedit.dll");

    InitState();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = BuilderWindow::WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                             GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"SanStudioHtmlToApkWindow";
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_ACCEPTFILES,
        wc.lpszClassName,
        kAppTitle,
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1200, 780,
        nullptr, nullptr, hInstance, this);

    if (!hwnd_) return false;

    dpi_ = GetDpiForWindow(hwnd_);
    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    int targetW = Px(1200.0f);
    int targetH = Px(780.0f);
    int posX = CW_USEDEFAULT;
    int posY = CW_USEDEFAULT;
    if (GetMonitorInfoW(mon, &mi)) {
        int workW = mi.rcWork.right - mi.rcWork.left;
        int workH = mi.rcWork.bottom - mi.rcWork.top;
        targetW = std::min(targetW, std::max(Px(980.0f), workW - Px(32.0f)));
        targetH = std::min(targetH, std::max(Px(675.0f), workH - Px(24.0f)));
        posX = mi.rcWork.left + std::max(0, (workW - targetW) / 2);
        posY = mi.rcWork.top + std::max(0, (workH - targetH) / 2);
        SetWindowPos(hwnd_, nullptr, posX, posY, targetW, targetH, SWP_NOZORDER | SWP_NOACTIVATE);
    } else {
        SetWindowPos(hwnd_, nullptr, 0, 0, targetW, targetH, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    UpdateEditFontsAndColors();
    Layout();
    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    SetTimer(hwnd_, kTimerOfferSetup, 10, nullptr);
    return true;
}

void BuilderWindow::InitState() {
    baseDir_ = FindBaseDir();
    bool baseWritable = IsDirWritable(baseDir_);
    std::wstring userRoot = DefaultUserDataDir();

    inputDir_ = JoinPath(baseDir_, L"input_project");
    buildDir_ = JoinPath(baseWritable ? baseDir_ : userRoot, L"build\\android_project");
    outputDir_ = JoinPath(baseWritable ? baseDir_ : userRoot, L"output");
    logDir_ = JoinPath(baseWritable ? baseDir_ : userRoot, L"logs");
    defaultIconPath_ = EnsureDefaultIconFile(baseDir_);

    preferences_ = ReadPreferences();
    if (preferences_[L"managed_root"].empty() || !IsDirWritable(preferences_[L"managed_root"])) {
        preferences_[L"managed_root"] = JoinPath(baseWritable ? baseDir_ : userRoot, L".toolchain");
    }
    hardware_ = DetectHardwareProfile();
    auto itTheme = preferences_.find(L"theme");
    ThemeMode mode = (itTheme != preferences_.end() && itTheme->second == L"light") ? ThemeMode::Light : ThemeMode::Dark;
    theme_.SetTheme(mode);

    auto itLow = preferences_.find(L"low_memory");
    advanced_.lowMemory = (itLow == preferences_.end()) ? true : (itLow->second == L"on");
    toolBadgeText_ = L"Checking tools...";
    detectedToolsText_ = L"Checking JDK and SDK...";
    licenseSession_.responseEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

void BuilderWindow::CreateChildControls() {
    auto mkEdit = [&](const std::wstring& text, bool readonly = false, DWORD extra = 0) {
        DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | (readonly ? ES_READONLY : 0) | extra;
        HWND e = CreateWindowExW(0, L"EDIT", text.c_str(), style, 0, 0, 100, 22, hwnd_, nullptr, hInstance_, nullptr);
        return e;
    };

    editSource_ = mkEdit(DirExists(inputDir_) ? inputDir_ : L"");
    editName_ = mkEdit(L"");
    editPackage_ = mkEdit(L"");
    editVersion_ = mkEdit(L"1.0");
    editCode_ = mkEdit(L"");
    editOutput_ = mkEdit(JoinPath(outputDir_, L"app.apk"));

    auto prefOr = [&](const wchar_t* k, const std::wstring& fallback) {
        auto it = preferences_.find(k);
        return (it != preferences_.end() && !it->second.empty()) ? it->second : fallback;
    };
    editJava_ = mkEdit(prefOr(L"java", L""));
    editSdk_ = mkEdit(prefOr(L"sdk", L""));
    editManaged_ = mkEdit(prefOr(L"managed_root", JoinPath(DefaultUserDataDir(), L"toolchain")));

    editAndDir_ = mkEdit(L"");
    editAndOut_ = mkEdit(JoinPath(outputDir_, L"android-project.apk"));

    const wchar_t* logClass = richEditLib_ ? MSFTEDIT_CLASS : L"EDIT";
    richLog_ = CreateWindowExW(0, logClass, L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
        0, 0, 100, 100, hwnd_, nullptr, hInstance_, nullptr);

    UpdateEditFontsAndColors();
    if (DirExists(inputDir_)) {
        UseSource(inputDir_);
    } else {
        UpdateSourceHint();
    }
    AppendLiveLog(L"Waiting for a build or tool setup.\n");
    UpdateChildVisibility();
}

void BuilderWindow::UpdateEditFontsAndColors() {
    if (editFont_) DeleteObject(editFont_);
    if (monoFont_) DeleteObject(monoFont_);
    if (fieldBrush_) DeleteObject(fieldBrush_);
    if (consoleBrush_) DeleteObject(consoleBrush_);

    editFont_ = CreateUiFont(theme_.BodyFontName(), dpi_, 10);
    monoFont_ = CreateUiFont(theme_.MonoFontName(), dpi_, 10);
    const Palette& c = theme_.Colors();
    fieldBrush_ = CreateSolidBrush(c.field.ref);
    consoleBrush_ = CreateSolidBrush(c.console.ref);

    HWND edits[] = {editSource_, editName_, editPackage_, editVersion_, editCode_, editOutput_,
                    editJava_, editSdk_, editManaged_, editAndDir_, editAndOut_};
    for (HWND e : edits) {
        if (e) SendMessageW(e, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), TRUE);
    }

    if (richLog_) {
        SendMessageW(richLog_, WM_SETFONT, reinterpret_cast<WPARAM>(monoFont_), TRUE);
        if (richEditLib_) {
            SendMessageW(richLog_, EM_SETBKGNDCOLOR, 0, static_cast<LPARAM>(c.console.ref));
            CHARFORMAT2W cf{};
            cf.cbSize = sizeof(cf);
            cf.dwMask = CFM_COLOR | CFM_FACE | CFM_SIZE;
            cf.crTextColor = c.ink.ref;
            cf.yHeight = 10 * 20;
            wcsncpy_s(cf.szFaceName, theme_.MonoFontName().c_str(), _TRUNCATE);
            SendMessageW(richLog_, EM_SETCHARFORMAT, SCF_DEFAULT, reinterpret_cast<LPARAM>(&cf));
            // Re-color currently shown lines on theme change.
            if (!previewPath_.empty()) {
                PreviewHistory(static_cast<size_t>(selectedHistory_));
            } else {
                std::vector<std::wstring> lines(liveLog_.begin(), liveLog_.end());
                ReplaceConsoleLines(lines);
            }
        }
    }
    theme_.ApplyWindowTitleBarTheme(hwnd_);
}

void BuilderWindow::UpdateChildVisibility() {
    bool isProj = (page_ == NavPage::Project);
    bool isAnd = (page_ == NavPage::AndroidProject);
    bool isTools = (page_ == NavPage::BuildTools);

    auto show = [](HWND h, bool vis) {
        if (h) ShowWindow(h, vis ? SW_SHOW : SW_HIDE);
    };
    show(editSource_, isProj);
    show(editName_, isProj);
    show(editPackage_, isProj);
    show(editVersion_, isProj);
    show(editCode_, isProj);
    show(editOutput_, isProj);

    show(editAndDir_, isAnd);
    show(editAndOut_, isAnd);

    show(editJava_, isTools);
    show(editSdk_, isTools);
    show(editManaged_, isTools);
}

void BuilderWindow::Layout() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    float w = std::max(600.0f, DipsX(rc.right));
    float h = std::max(450.0f, DipsX(rc.bottom));

    const float railW = 193.0f;
    rRail_ = D2D1::RectF(0.0f, 0.0f, railW, h);
    rBrandLink_ = D2D1::RectF(14.0f, 20.0f, railW - 14.0f, 68.0f);

    float navY = 90.0f;
    for (int i = 0; i < 5; ++i) {
        rNav_[i] = D2D1::RectF(12.0f, navY + i * 40.0f, railW - 12.0f, navY + i * 40.0f + 35.0f);
    }

    float bottomStart = h - 104.0f;
    rWave_ = D2D1::RectF(0.0f, navY + 5 * 40.0f + 6.0f, railW, bottomStart - 6.0f);
    float segW = (railW - 32.0f) * 0.5f;
    rSegLight_ = D2D1::RectF(16.0f, bottomStart + 3.0f, 16.0f + segW, bottomStart + 33.0f);
    rSegDark_ = D2D1::RectF(16.0f + segW, bottomStart + 3.0f, railW - 16.0f, bottomStart + 33.0f);
    rFooterLink_ = D2D1::RectF(94.0f, h - 34.0f, railW - 14.0f, h - 14.0f);

    // Content shell
    float sx = railW + 20.0f;
    float sw = w - sx - 20.0f;
    bool compact = (h < 740.0f);
    float headerH = compact ? 74.0f : 78.0f;
    rHeader_ = D2D1::RectF(sx, 14.0f, sx + sw, 14.0f + headerH);
    rBadge_ = D2D1::RectF(sx + sw - 212.0f, 24.0f, sx + sw, 56.0f);

    float topCards = rHeader_.bottom + 8.0f;
    float bottomCards = h - 18.0f;
    float gap = 12.0f;
    float leftW = std::max(350.0f, (sw - gap) * 0.50f);
    rLeftCard_ = D2D1::RectF(sx, topCards, sx + leftW, bottomCards);
    rRightCard_ = D2D1::RectF(sx + leftW + gap, topCards, sx + sw, bottomCards);

    // Project page inside rLeftCard_
    float lx = rLeftCard_.left + 16.0f;
    float lr = rLeftCard_.right - 16.0f;
    float lw = lr - lx;
    float py = rLeftCard_.top + 14.0f;

    float ySource = py + (compact ? 26.0f : 42.0f);
    rSourceBox_ = D2D1::RectF(lx, ySource, lr - 94.0f, ySource + 32.0f);
    rSourceBrowse_ = D2D1::RectF(lr - 88.0f, ySource, lr, ySource + 32.0f);

    float yChooser = rSourceBox_.bottom + (compact ? 22.0f : 24.0f);
    rChooseFolder_ = D2D1::RectF(lx, yChooser, lx + 142.0f, yChooser + 32.0f);
    rChooseHtml_ = D2D1::RectF(lx + 150.0f, yChooser, lx + 286.0f, yChooser + 32.0f);

    float sep1 = rChooseFolder_.bottom + (compact ? 7.0f : 9.0f);
    float colW = (lw - 10.0f) * 0.5f;
    float yName = sep1 + 5.0f + (compact ? 42.0f : 58.0f);
    rNameBox_ = D2D1::RectF(lx, yName, lx + colW, yName + 32.0f);
    rPackageBox_ = D2D1::RectF(lx + colW + 10.0f, yName, lr, yName + 32.0f);

    float yVer = yName + (compact ? 52.0f : 58.0f);
    rVersionBox_ = D2D1::RectF(lx, yVer, lx + colW, yVer + 32.0f);
    rCodeBox_ = D2D1::RectF(lx + colW + 10.0f, yVer, lr, yVer + 32.0f);

    float yIcon = rVersionBox_.bottom + (compact ? 8.0f : 10.0f);
    rIconPreview_ = D2D1::RectF(lx, yIcon, lx + 46.0f, yIcon + 46.0f);
    rDefaultIconBtn_ = D2D1::RectF(lr - 76.0f, yIcon + 7.0f, lr, yIcon + 39.0f);
    rChooseIconBtn_ = D2D1::RectF(rDefaultIconBtn_.left - 108.0f, yIcon + 7.0f, rDefaultIconBtn_.left - 6.0f, yIcon + 39.0f);

    float sep2 = rIconPreview_.bottom + (compact ? 8.0f : 10.0f);
    float yKind = sep2 + 5.0f + (compact ? 42.0f : 58.0f);
    rBuildTypeDrop_ = D2D1::RectF(lx, yKind, lx + colW, yKind + 32.0f);
    rAdvancedBtn_ = D2D1::RectF(lr - std::min(168.0f, colW), yKind, lr, yKind + 32.0f);

    float yOut = yKind + (compact ? 52.0f : 58.0f);
    rOutputBox_ = D2D1::RectF(lx, yOut, lr - 94.0f, yOut + 32.0f);
    rOutputBrowse_ = D2D1::RectF(lr - 88.0f, yOut, lr, yOut + 32.0f);

    float yBuild = rLeftCard_.bottom - 52.0f;
    rBuildBtn_ = D2D1::RectF(lx, yBuild, lx + colW, yBuild + 38.0f);

    // Android project page inside rLeftCard_
    float ay = rLeftCard_.top + 66.0f;
    rAndDirBox_ = D2D1::RectF(lx, ay, lr - 94.0f, ay + 33.0f);
    rAndDirBrowse_ = D2D1::RectF(lr - 88.0f, ay, lr, ay + 33.0f);
    ay += 44.0f;
    rAndChooseBtn_ = D2D1::RectF(lx, ay, lx + 178.0f, ay + 34.0f);
    rAndOpenFolderBtn_ = D2D1::RectF(lx + 188.0f, ay, lx + 338.0f, ay + 34.0f);
    ay += 48.0f;
    rAndInfoCard_ = D2D1::RectF(lx, ay, lr, ay + 122.0f);
    ay = rAndInfoCard_.bottom + 36.0f;
    rAndOutBox_ = D2D1::RectF(lx, ay, lr - 94.0f, ay + 33.0f);
    rAndOutBrowse_ = D2D1::RectF(lr - 88.0f, ay, lr, ay + 33.0f);
    rAndBuildBtn_ = D2D1::RectF(lx, yBuild, lx + std::min(256.0f, lw), yBuild + 38.0f);

    // Build tools page inside rLeftCard_ (strictly sequential top-down flow)
    float ty = rLeftCard_.top + 14.0f;
    ty += 26.0f; // Heading "Tool locations"
    yToolsSub_ = ty;
    ty += 26.0f; // "Platform 34..." + detectedToolsText_

    ty += 20.0f; // "Existing JDK folder" label
    rJavaBox_ = D2D1::RectF(lx, ty, lr - 94.0f, ty + 33.0f);
    rJavaBrowse_ = D2D1::RectF(lr - 88.0f, ty, lr, ty + 33.0f);
    ty += 41.0f;

    ty += 20.0f; // "Existing Android SDK folder" label
    rSdkBox_ = D2D1::RectF(lx, ty, lr - 94.0f, ty + 33.0f);
    rSdkBrowse_ = D2D1::RectF(lr - 88.0f, ty, lr, ty + 33.0f);
    ty += 41.0f;

    ty += 20.0f; // "Download missing tools to" label
    rManagedBox_ = D2D1::RectF(lx, ty, lr - 94.0f, ty + 33.0f);
    rManagedBrowse_ = D2D1::RectF(lr - 88.0f, ty, lr, ty + 33.0f);
    ty += 40.0f;

    yToolsHint_ = ty;
    ty += 18.0f;
    yToolsEnv_ = ty;
    ty += 22.0f;
    yToolsDiv_ = ty;
    ty += 12.0f;
    yToolsAutoHdr_ = ty;
    ty += 28.0f;

    rReadLicense_ = D2D1::RectF(lx, ty, lx + 196.0f, ty + 34.0f);
    ty += 42.0f;
    rAcceptLicense_ = D2D1::RectF(lx, ty, lr, ty + 26.0f);

    float yToolsBtn = std::max(ty + 34.0f, rLeftCard_.bottom - 54.0f);
    float btnGap = 8.0f;
    float availBtnW = lw - btnGap * 2.0f;
    float wDl = std::floor(availBtnW * 0.44f);
    float wScan = std::floor(availBtnW * 0.23f);
    rDownloadTools_ = D2D1::RectF(lx, yToolsBtn, lx + wDl, yToolsBtn + 38.0f);
    rScanPc_ = D2D1::RectF(rDownloadTools_.right + btnGap, yToolsBtn, rDownloadTools_.right + btnGap + wScan, yToolsBtn + 38.0f);
    rUsePaths_ = D2D1::RectF(rScanPc_.right + btnGap, yToolsBtn, lr, yToolsBtn + 38.0f);

    // History page inside rLeftCard_
    rHistoryTable_ = D2D1::RectF(lx, rLeftCard_.top + 50.0f, lr, rLeftCard_.bottom - 94.0f);
    rHistoryRefresh_ = D2D1::RectF(lx, rLeftCard_.bottom - 52.0f, lx + 94.0f, rLeftCard_.bottom - 16.0f);
    rHistoryFolder_ = D2D1::RectF(lr - 150.0f, rLeftCard_.bottom - 52.0f, lr, rLeftCard_.bottom - 16.0f);

    // Settings page inside rLeftCard_
    rSetLight_ = D2D1::RectF(lx, rLeftCard_.top + 52.0f, lx + 92.0f, rLeftCard_.top + 88.0f);
    rSetDark_ = D2D1::RectF(lx + 100.0f, rLeftCard_.top + 52.0f, lx + 192.0f, rLeftCard_.top + 88.0f);
    rSetLowMem_ = D2D1::RectF(lx, rLeftCard_.top + 158.0f, lr, rLeftCard_.top + 184.0f);

    // Output panel inside rRightCard_
    float rx = rRightCard_.left + 14.0f;
    float rr = rRightCard_.right - 14.0f;
    float ry = rRightCard_.top + 14.0f;
    rCopyLog_ = D2D1::RectF(rr - 80.0f, ry - 2.0f, rr, ry + 32.0f);
    rOpenLog_ = D2D1::RectF(rr - 208.0f, ry - 2.0f, rr - 86.0f, ry + 32.0f);

    bool working = (running_ || installing_ || scanning_ || testingAdb_);
    bool showTestBtn = !lastBuiltApk_.empty();
    bool stackStatusButtons = showTestBtn && ((rr - rx) < 560.0f);
    float statusH = stackStatusButtons ? (working ? 118.0f : 102.0f) : (working ? 82.0f : 66.0f);
    rStatusCard_ = D2D1::RectF(rx, rRightCard_.bottom - 14.0f - statusH, rr, rRightCard_.bottom - 14.0f);
    if (stackStatusButtons) {
        float btnTop = rStatusCard_.top + 56.0f;
        rOpenOutput_ = D2D1::RectF(rStatusCard_.right - 138.0f, btnTop,
                                   rStatusCard_.right - 10.0f, btnTop + 34.0f);
        rTestPhone_ = D2D1::RectF(rOpenOutput_.left - 138.0f, btnTop,
                                  rOpenOutput_.left - 8.0f, btnTop + 34.0f);
    } else {
        rOpenOutput_ = D2D1::RectF(rStatusCard_.right - 138.0f, rStatusCard_.top + 14.0f,
                                   rStatusCard_.right - 10.0f, rStatusCard_.top + 50.0f);
        rTestPhone_ = showTestBtn
            ? D2D1::RectF(rOpenOutput_.left - 136.0f, rStatusCard_.top + 14.0f, rOpenOutput_.left - 8.0f, rStatusCard_.top + 50.0f)
            : D2D1::RectF(rOpenOutput_.left, rStatusCard_.top + 14.0f, rOpenOutput_.left, rStatusCard_.top + 50.0f);
    }
    rProgressBar_ = D2D1::RectF(rStatusCard_.left + 10.0f, rStatusCard_.bottom - 14.0f,
                                rStatusCard_.right - 10.0f, rStatusCard_.bottom - 7.0f);

    rWell_ = D2D1::RectF(rx, ry + 42.0f, rr, rStatusCard_.top - 30.0f);
    rReturnLive_ = D2D1::RectF(rWell_.right - 118.0f, rWell_.top + 6.0f, rWell_.right - 8.0f, rWell_.top + 32.0f);
    rConsoleBox_ = D2D1::RectF(rWell_.left + 8.0f, rWell_.top + 38.0f, rWell_.right - 8.0f, rWell_.bottom - 8.0f);

    // Move native child EDIT controls
    auto placeIconEdit = [&](HWND edit, const D2D1_RECT_F& box, float leftPad = 32.0f) {
        if (!edit) return;
        MoveWindow(edit,
                   Px(box.left + leftPad),
                   Px(box.top + 8.0f),
                   std::max(20, Px((box.right - box.left) - leftPad - 8.0f)),
                   std::max(16, Px((box.bottom - box.top) - 16.0f)),
                   TRUE);
    };

    placeIconEdit(editSource_, rSourceBox_, 32.0f);
    placeIconEdit(editName_, rNameBox_, 32.0f);
    placeIconEdit(editPackage_, rPackageBox_, 32.0f);
    placeIconEdit(editVersion_, rVersionBox_, 32.0f);
    placeIconEdit(editCode_, rCodeBox_, 32.0f);
    placeIconEdit(editOutput_, rOutputBox_, 32.0f);

    placeIconEdit(editJava_, rJavaBox_, 10.0f);
    placeIconEdit(editSdk_, rSdkBox_, 10.0f);
    placeIconEdit(editManaged_, rManagedBox_, 10.0f);

    placeIconEdit(editAndDir_, rAndDirBox_, 32.0f);
    placeIconEdit(editAndOut_, rAndOutBox_, 32.0f);

    if (richLog_) {
        MoveWindow(richLog_,
                   Px(rConsoleBox_.left + 6.0f),
                   Px(rConsoleBox_.top + 6.0f),
                   std::max(40, Px((rConsoleBox_.right - rConsoleBox_.left) - 12.0f)),
                   std::max(40, Px((rConsoleBox_.bottom - rConsoleBox_.top) - 12.0f)),
                   TRUE);
    }

    // Build hit target table for mouse clicks & hover
    hitTargets_.clear();
    hitTargets_.push_back({kHitBrandLink, rBrandLink_, true});
    hitTargets_.push_back({kHitFooterLink, rFooterLink_, true});
    hitTargets_.push_back({kHitNavProject, rNav_[0], true});
    hitTargets_.push_back({kHitNavAndroid, rNav_[1], true});
    hitTargets_.push_back({kHitNavTools, rNav_[2], true});
    hitTargets_.push_back({kHitNavHistory, rNav_[3], true});
    hitTargets_.push_back({kHitNavSettings, rNav_[4], true});
    hitTargets_.push_back({kHitSegLight, rSegLight_, true});
    hitTargets_.push_back({kHitSegDark, rSegDark_, true});
    hitTargets_.push_back({kHitBadge, rBadge_, true});

    if (page_ == NavPage::Project) {
        hitTargets_.push_back({kHitSourceBrowse, rSourceBrowse_, true});
        hitTargets_.push_back({kHitChooseFolder, rChooseFolder_, true});
        hitTargets_.push_back({kHitChooseHtml, rChooseHtml_, true});
        hitTargets_.push_back({kHitChooseIcon, rChooseIconBtn_, true});
        if (!advanced_.icon.empty()) hitTargets_.push_back({kHitDefaultIcon, rDefaultIconBtn_, true});
        hitTargets_.push_back({kHitBuildType, rBuildTypeDrop_, true});
        hitTargets_.push_back({kHitAdvanced, rAdvancedBtn_, true});
        if (!projectOnly_) hitTargets_.push_back({kHitOutputBrowse, rOutputBrowse_, true});
        if (!working) hitTargets_.push_back({kHitBuildBtn, rBuildBtn_, true});
    } else if (page_ == NavPage::AndroidProject) {
        hitTargets_.push_back({kHitAndDirBrowse, rAndDirBrowse_, true});
        hitTargets_.push_back({kHitAndChoose, rAndChooseBtn_, true});
        if (DirExists(Trim(GetCtrlText(editAndDir_)))) {
            hitTargets_.push_back({kHitAndOpenFolder, rAndOpenFolderBtn_, true});
        }
        hitTargets_.push_back({kHitAndOutBrowse, rAndOutBrowse_, true});
        if (!working) hitTargets_.push_back({kHitAndBuildBtn, rAndBuildBtn_, true});
    } else if (page_ == NavPage::BuildTools) {
        hitTargets_.push_back({kHitJavaBrowse, rJavaBrowse_, true});
        hitTargets_.push_back({kHitSdkBrowse, rSdkBrowse_, true});
        hitTargets_.push_back({kHitManagedBrowse, rManagedBrowse_, true});
        hitTargets_.push_back({kHitReadLicense, rReadLicense_, true});
        hitTargets_.push_back({kHitAcceptLicense, rAcceptLicense_, true});
        if (!working) {
            hitTargets_.push_back({kHitDownloadTools, rDownloadTools_, true});
            hitTargets_.push_back({kHitScanPc, rScanPc_, true});
            hitTargets_.push_back({kHitUsePaths, rUsePaths_, true});
        }
    } else if (page_ == NavPage::BuildHistory) {
        hitTargets_.push_back({kHitHistoryTable, rHistoryTable_, true});
        hitTargets_.push_back({kHitHistoryRefresh, rHistoryRefresh_, true});
        if (DirExists(logDir_)) hitTargets_.push_back({kHitHistoryFolder, rHistoryFolder_, true});
    } else if (page_ == NavPage::Settings) {
        hitTargets_.push_back({kHitSetLight, rSetLight_, true});
        hitTargets_.push_back({kHitSetDark, rSetDark_, true});
        hitTargets_.push_back({kHitSetLowMem, rSetLowMem_, true});
    }

    if ((!previewPath_.empty() || !lastLog_.empty()) && (!working || !previewPath_.empty())) {
        hitTargets_.push_back({kHitOpenLog, rOpenLog_, true});
    }
    hitTargets_.push_back({kHitCopyLog, rCopyLog_, true});
    if (!previewPath_.empty()) {
        hitTargets_.push_back({kHitReturnLive, rReturnLive_, true});
    }
    if (!lastBuiltApk_.empty() && !working) {
        hitTargets_.push_back({kHitTestPhone, rTestPhone_, true});
    }
    if (!lastOutput_.empty()) {
        hitTargets_.push_back({kHitOpenOutput, rOpenOutput_, true});
    }
}

void BuilderWindow::Paint(HDC targetDc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int pxW = std::max<int>(1, rc.right);
    int pxH = std::max<int>(1, rc.bottom);
    ID2D1DCRenderTarget* rt_ = backbuffer_.Begin(theme_.D2DFactory(), pxW, pxH, dpi_);
    if (!rt_) return;

    const Palette& c = theme_.Colors();
    rt_->Clear(c.canvas.d2d);

    // 1. Left Rail
    {
        ID2D1SolidColorBrush* b = nullptr;
        if (SUCCEEDED(rt_->CreateSolidColorBrush(c.rail.d2d, &b))) {
            rt_->FillRectangle(rRail_, b);
            b->Release();
        }
    }

    theme_.DrawWaveBackground(rt_, rWave_);

    if (!brandBitmap_ && !defaultIconPath_.empty() && FileExists(defaultIconPath_)) {
        brandBitmap_ = theme_.LoadSquareBitmapFromFile(rt_, defaultIconPath_, 96);
    }
    D2D1_RECT_F brandBox{14.0f, 22.0f, 55.0f, 63.0f};
    if (brandBitmap_) {
        rt_->DrawBitmap(brandBitmap_, brandBox);
    } else {
        theme_.DrawSanStudioMark(rt_, brandBox);
    }
    theme_.DrawTextLine(rt_, L"SanStudio", theme_.BrandFont(),
                        D2D1::RectF(63.0f, 20.0f, rRail_.right - 10.0f, 44.0f),
                        hoverId_ == kHitBrandLink ? c.link.d2d : c.ink.d2d);
    theme_.DrawTextLine(rt_, L"APK Builder", theme_.BodySmallFont(),
                        D2D1::RectF(63.0f, 44.0f, rRail_.right - 10.0f, 64.0f), c.muted.d2d);

    struct NavDef { NavPage page; const wchar_t* label; IconId icon; int id; };
    const NavDef navs[] = {
        {NavPage::Project, L"HTML to APK", IconId::Folder, kHitNavProject},
        {NavPage::AndroidProject, L"Android project", IconId::Code, kHitNavAndroid},
        {NavPage::BuildTools, L"Build tools", IconId::Tools, kHitNavTools},
        {NavPage::BuildHistory, L"Build history", IconId::Clock, kHitNavHistory},
        {NavPage::Settings, L"Settings", IconId::Settings, kHitNavSettings},
    };
    for (int i = 0; i < 5; ++i) {
        ButtonVisual bv{};
        bv.rect = rNav_[i];
        bv.label = navs[i].label;
        bv.icon = navs[i].icon;
        bv.hasIcon = true;
        bv.navStyle = true;
        bv.selected = (page_ == navs[i].page);
        bv.hovered = (hoverId_ == navs[i].id);
        bv.pressed = (pressedId_ == navs[i].id);
        theme_.DrawButton(rt_, bv);
    }

    // Theme segment container
    D2D1_RECT_F segWrap{13.0f, rSegLight_.top - 3.0f, rRail_.right - 13.0f, rSegLight_.bottom + 3.0f};
    theme_.DrawRoundedBox(rt_, segWrap, 10.0f, c.rail.d2d, c.line.d2d, 1.0f);
    {
        ButtonVisual lightSeg{rSegLight_, L"Light", IconId::Sun, true, true, hoverId_ == kHitSegLight,
                              pressedId_ == kHitSegLight, false, false, false, theme_.Mode() == ThemeMode::Light, false, true};
        ButtonVisual darkSeg{rSegDark_, L"Dark", IconId::Moon, true, true, hoverId_ == kHitSegDark,
                             pressedId_ == kHitSegDark, false, false, false, theme_.Mode() == ThemeMode::Dark, false, true};
        theme_.DrawButton(rt_, lightSeg);
        theme_.DrawButton(rt_, darkSeg);
    }

    // Divider + Footer
    {
        ID2D1SolidColorBrush* lineB = nullptr;
        if (SUCCEEDED(rt_->CreateSolidColorBrush(c.line.d2d, &lineB))) {
            float dy = rSegLight_.bottom + 12.0f;
            rt_->DrawLine(D2D1::Point2F(13.0f, dy), D2D1::Point2F(rRail_.right - 13.0f, dy), lineB, 1.0f);
            lineB->Release();
        }
    }
    theme_.DrawTextLine(rt_, std::wstring(L"Version ") + kBuilderVersion, theme_.BodySmallFont(),
                        D2D1::RectF(14.0f, rSegLight_.bottom + 18.0f, rRail_.right - 14.0f, rSegLight_.bottom + 36.0f),
                        c.muted.d2d);
    theme_.DrawTextLine(rt_, L"Developed By ", theme_.BodySmallFont(),
                        D2D1::RectF(14.0f, rFooterLink_.top, rFooterLink_.left, rFooterLink_.bottom), c.muted.d2d);
    theme_.DrawTextLine(rt_, L"SanStudio", theme_.LinkFont(),
                        rFooterLink_, hoverId_ == kHitFooterLink ? c.ink.d2d : c.link.d2d);

    // 2. Top Header
    const wchar_t* titleMain = L"";
    const wchar_t* titleAccent = L"";
    const wchar_t* subtitle = L"";
    switch (page_) {
        case NavPage::Project:
            titleMain = L"Build an ";
            titleAccent = L"Android App";
            subtitle = L"Package a website folder or HTML file into an APK.";
            break;
        case NavPage::AndroidProject:
            titleMain = L"Android ";
            titleAccent = L"Project -> APK";
            subtitle = L"Import a GitHub or Android Studio project, inspect errors, and run on your phone.";
            break;
        case NavPage::BuildTools:
            titleMain = L"Android build tools";
            subtitle = L"Install or select the SDK and JDK used by the converter.";
            break;
        case NavPage::BuildHistory:
            titleMain = L"Build history";
            subtitle = L"Review APK builds, project exports, and SDK setup runs.";
            break;
        case NavPage::Settings:
            titleMain = L"Settings";
            subtitle = L"Choose how the workspace looks and builds.";
            break;
    }

    float titleX = rHeader_.left;
    float titleY = rHeader_.top + 6.0f;
    if (wcslen(titleAccent) > 0) {
        // Measure "Build an " cleanly
        IDWriteTextLayout* tl = nullptr;
        float mainW = 148.0f;
        if (SUCCEEDED(theme_.DWriteFactory()->CreateTextLayout(
                titleMain, static_cast<UINT32>(wcslen(titleMain)), theme_.TitleFont(), 400.0f, 60.0f, &tl))) {
            DWRITE_TEXT_METRICS m{};
            tl->GetMetrics(&m);
            mainW = m.widthIncludingTrailingWhitespace;
            tl->Release();
        }
        theme_.DrawTextLine(rt_, titleMain, theme_.TitleFont(),
                            D2D1::RectF(titleX, titleY, titleX + mainW + 6.0f, titleY + 42.0f), c.ink.d2d,
                            DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
        theme_.DrawTextLine(rt_, titleAccent, theme_.TitleFont(),
                            D2D1::RectF(titleX + mainW, titleY, rHeader_.right - 224.0f, titleY + 42.0f),
                            c.link.d2d);
    } else {
        theme_.DrawTextLine(rt_, titleMain, theme_.TitleFont(),
                            D2D1::RectF(titleX, titleY, rHeader_.right - 224.0f, titleY + 42.0f), c.ink.d2d);
    }
    theme_.DrawTextLine(rt_, subtitle, theme_.BodyFont(),
                        D2D1::RectF(titleX, titleY + 42.0f, rHeader_.right - 224.0f, titleY + 64.0f), c.muted.d2d);

    float hDips = DipsX(rc.bottom);
    bool compact = (hDips < 740.0f);

    D2D1_COLOR_F badgeBg = (installing_ || scanning_) ? c.surface.d2d : (detected_.Ready() ? c.successBg.d2d : c.warningBg.d2d);
    D2D1_COLOR_F badgeFg = (installing_ || scanning_) ? c.ink.d2d : (detected_.Ready() ? c.success.d2d : c.warning.d2d);
    theme_.DrawBadge(rt_, rBadge_, toolBadgeText_, badgeBg, badgeFg, !(installing_ || scanning_) && detected_.Ready());

    // 3. Main Cards
    theme_.DrawRoundedBox(rt_, rLeftCard_, 13.0f, c.panel.d2d, c.line.d2d, 1.0f);
    theme_.DrawRoundedBox(rt_, rRightCard_, 13.0f, c.panel.d2d, c.line.d2d, 1.0f);

    auto drawSectionHeading = [&](float x, float y, IconId icon, const wchar_t* title, const wchar_t* desc) {
        theme_.DrawIcon(rt_, icon, D2D1::RectF(x, y + 3.0f, x + 24.0f, y + 27.0f), c.link.d2d, 1.85f);
        theme_.DrawTextLine(rt_, title, theme_.HeadingFont(),
                            D2D1::RectF(x + 32.0f, y, rLeftCard_.right - 16.0f, y + 22.0f), c.ink.d2d);
        if (!compact && desc && wcslen(desc) > 0) {
            theme_.DrawTextLine(rt_, desc, theme_.BodySmallFont(),
                                D2D1::RectF(x + 32.0f, y + 21.0f, rLeftCard_.right - 16.0f, y + 38.0f), c.muted.d2d);
        }
    };

    auto drawIconFieldBox = [&](const D2D1_RECT_F& r, HWND edit, IconId icon, bool showIcon = true) {
        bool focused = (edit && GetFocus() == edit);
        theme_.DrawRoundedBox(rt_, r, 6.0f, c.field.d2d, focused ? c.accent.d2d : c.line.d2d, 1.0f);
        if (showIcon) {
            theme_.DrawIcon(rt_, icon, D2D1::RectF(r.left + 8.0f, r.top + 8.0f, r.left + 25.0f, r.top + 25.0f),
                            c.muted.d2d, 1.7f);
        }
    };

    float lx = rLeftCard_.left + 16.0f;
    float lr = rLeftCard_.right - 16.0f;
    bool working = (running_ || installing_ || scanning_ || testingAdb_);

    if (page_ == NavPage::Project) {
        float py = rLeftCard_.top + 14.0f;
        drawSectionHeading(lx, py, IconId::Link, L"Website", L"Folders include linked scripts, styles, and images.");
        drawIconFieldBox(rSourceBox_, editSource_, IconId::Folder);
        theme_.DrawButton(rt_, ButtonVisual{rSourceBrowse_, L"Browse", IconId::Folder, true, true,
                                            hoverId_ == kHitSourceBrowse, pressedId_ == kHitSourceBrowse});
        theme_.DrawTextLine(rt_, sourceHint_, theme_.BodySmallFont(),
                            D2D1::RectF(lx, rSourceBox_.bottom + 3.0f, lr, rSourceBox_.bottom + 21.0f), c.muted.d2d);
        theme_.DrawButton(rt_, ButtonVisual{rChooseFolder_, L"Choose folder", IconId::Folder, true, true,
                                            hoverId_ == kHitChooseFolder, pressedId_ == kHitChooseFolder, false, true});
        theme_.DrawButton(rt_, ButtonVisual{rChooseHtml_, L"Choose HTML", IconId::Code, true, true,
                                            hoverId_ == kHitChooseHtml, pressedId_ == kHitChooseHtml});

        float sep1 = rChooseFolder_.bottom + 8.0f;
        {
            ID2D1SolidColorBrush* lb = nullptr;
            if (SUCCEEDED(rt_->CreateSolidColorBrush(c.line.d2d, &lb))) {
                rt_->DrawLine(D2D1::Point2F(lx, sep1), D2D1::Point2F(lr, sep1), lb, 1.0f);
                lb->Release();
            }
        }
        drawSectionHeading(lx, sep1 + 6.0f, IconId::Layers, L"App identity", L"Set the app name and package used by Android.");
        theme_.DrawTextLine(rt_, L"App name", theme_.BodyFont(),
                            D2D1::RectF(rNameBox_.left, rNameBox_.top - 20.0f, rNameBox_.right, rNameBox_.top - 2.0f), c.ink.d2d);
        theme_.DrawTextLine(rt_, L"Package ID", theme_.BodyFont(),
                            D2D1::RectF(rPackageBox_.left, rPackageBox_.top - 20.0f, rPackageBox_.right, rPackageBox_.top - 2.0f), c.ink.d2d);
        drawIconFieldBox(rNameBox_, editName_, IconId::Rocket);
        drawIconFieldBox(rPackageBox_, editPackage_, IconId::Package);

        theme_.DrawTextLine(rt_, L"Version name", theme_.BodyFont(),
                            D2D1::RectF(rVersionBox_.left, rVersionBox_.top - 20.0f, rVersionBox_.right, rVersionBox_.top - 2.0f), c.ink.d2d);
        theme_.DrawTextLine(rt_, L"Version code (optional)", theme_.BodyFont(),
                            D2D1::RectF(rCodeBox_.left, rCodeBox_.top - 20.0f, rCodeBox_.right, rCodeBox_.top - 2.0f), c.ink.d2d);
        drawIconFieldBox(rVersionBox_, editVersion_, IconId::File);
        drawIconFieldBox(rCodeBox_, editCode_, IconId::Code);

        // App icon live preview row (reuse brandBitmap_ when using default icon)
        {
            bool isCustom = (!advanced_.icon.empty() && FileExists(advanced_.icon));
            ID2D1Bitmap* shownBmp = nullptr;
            if (isCustom) {
                if (advanced_.icon != iconPreviewLoadedPath_) {
                    if (iconPreviewBitmap_) { iconPreviewBitmap_->Release(); iconPreviewBitmap_ = nullptr; }
                    iconPreviewBitmap_ = theme_.LoadSquareBitmapFromFile(rt_, advanced_.icon, 96);
                    iconPreviewLoadedPath_ = advanced_.icon;
                }
                shownBmp = iconPreviewBitmap_;
            } else {
                shownBmp = brandBitmap_;
            }
            theme_.DrawRoundedBox(rt_, rIconPreview_, 10.0f, c.field.d2d, c.line.d2d, 1.0f);
            if (shownBmp) {
                D2D1_RECT_F padIcon{
                    rIconPreview_.left + 3.0f, rIconPreview_.top + 3.0f,
                    rIconPreview_.right - 3.0f, rIconPreview_.bottom - 3.0f
                };
                rt_->DrawBitmap(shownBmp, padIcon);
            }
            float textLeft = rIconPreview_.right + 10.0f;
            float textRight = rChooseIconBtn_.left - 8.0f;
            theme_.DrawTextLine(rt_, L"App icon", theme_.BodyBoldFont(),
                                D2D1::RectF(textLeft, rIconPreview_.top + 4.0f, textRight, rIconPreview_.top + 24.0f),
                                c.ink.d2d);
            std::wstring sub = isCustom
                ? (customIconLabel_.empty() ? FileNameOnly(advanced_.icon) : customIconLabel_)
                : L"Default SanStudio icon";
            theme_.DrawTextLine(rt_, sub, theme_.BodySmallFont(),
                                D2D1::RectF(textLeft, rIconPreview_.top + 24.0f, textRight, rIconPreview_.top + 42.0f),
                                isCustom ? c.success.d2d : c.muted.d2d);
            theme_.DrawButton(rt_, ButtonVisual{rChooseIconBtn_, L"Choose icon", IconId::Folder, false, true,
                                                hoverId_ == kHitChooseIcon, pressedId_ == kHitChooseIcon});
            theme_.DrawButton(rt_, ButtonVisual{rDefaultIconBtn_, L"Default", IconId::Check, false, isCustom,
                                                hoverId_ == kHitDefaultIcon, pressedId_ == kHitDefaultIcon});
        }

        float sep2 = rIconPreview_.bottom + (compact ? 8.0f : 10.0f);
        {
            ID2D1SolidColorBrush* lb = nullptr;
            if (SUCCEEDED(rt_->CreateSolidColorBrush(c.line.d2d, &lb))) {
                rt_->DrawLine(D2D1::Point2F(lx, sep2), D2D1::Point2F(lr, sep2), lb, 1.0f);
                lb->Release();
            }
        }
        drawSectionHeading(lx, sep2 + 5.0f, IconId::Package, L"Export", L"Choose an APK or an Android Studio project.");
        theme_.DrawTextLine(rt_, L"Build type", theme_.BodyFont(),
                            D2D1::RectF(rBuildTypeDrop_.left, rBuildTypeDrop_.top - 20.0f, rBuildTypeDrop_.right, rBuildTypeDrop_.top - 2.0f),
                            c.ink.d2d);
        ButtonVisual drop{};
        drop.rect = rBuildTypeDrop_;
        drop.label = projectOnly_ ? L"Android Studio project" : L"Android APK";
        drop.dropdownStyle = true;
        drop.hovered = (hoverId_ == kHitBuildType);
        theme_.DrawButton(rt_, drop);

        theme_.DrawButton(rt_, ButtonVisual{rAdvancedBtn_, L"Advanced options", IconId::Settings, true, true,
                                            hoverId_ == kHitAdvanced, pressedId_ == kHitAdvanced});

        theme_.DrawTextLine(rt_, projectOnly_ ? L"Android Studio project location" : L"APK output file",
                            theme_.BodyFont(),
                            D2D1::RectF(rOutputBox_.left, rOutputBox_.top - 20.0f, lr, rOutputBox_.top - 2.0f), c.ink.d2d);
        drawIconFieldBox(rOutputBox_, editOutput_, IconId::File);
        theme_.DrawButton(rt_, ButtonVisual{rOutputBrowse_, L"Browse", IconId::Folder, true, !projectOnly_,
                                            hoverId_ == kHitOutputBrowse, pressedId_ == kHitOutputBrowse});

        ButtonVisual buildBtn{};
        buildBtn.rect = rBuildBtn_;
        buildBtn.label = projectOnly_ ? L"Generate project" : L"Build APK";
        buildBtn.icon = IconId::Rocket;
        buildBtn.hasIcon = true;
        buildBtn.enabled = !working;
        buildBtn.gradient = true;
        buildBtn.hovered = (hoverId_ == kHitBuildBtn);
        buildBtn.pressed = (pressedId_ == kHitBuildBtn);
        theme_.DrawButton(rt_, buildBtn);

        theme_.DrawTextLine(rt_, L"Ctrl+Enter to build", theme_.BodySmallFont(),
                            D2D1::RectF(rBuildBtn_.right + 8.0f, rBuildBtn_.top, lr, rBuildBtn_.bottom),
                            c.muted.d2d, DWRITE_TEXT_ALIGNMENT_TRAILING);
    } else if (page_ == NavPage::AndroidProject) {
        float ay = rLeftCard_.top + 14.0f;
        drawSectionHeading(lx, ay, IconId::Code, L"Import Android / GitHub project",
                           L"Open any Gradle Android project folder to compile and test on mobile.");
        drawIconFieldBox(rAndDirBox_, editAndDir_, IconId::Folder);
        theme_.DrawButton(rt_, ButtonVisual{rAndDirBrowse_, L"Browse", IconId::Folder, true, true,
                                            hoverId_ == kHitAndDirBrowse, pressedId_ == kHitAndDirBrowse});

        theme_.DrawButton(rt_, ButtonVisual{rAndChooseBtn_, L"Choose Android project", IconId::Folder, true, true,
                                            hoverId_ == kHitAndChoose, pressedId_ == kHitAndChoose, false, true});
        bool hasAndDir = DirExists(Trim(GetCtrlText(editAndDir_)));
        theme_.DrawButton(rt_, ButtonVisual{rAndOpenFolderBtn_, L"Open folder", IconId::External, true, hasAndDir,
                                            hoverId_ == kHitAndOpenFolder, pressedId_ == kHitAndOpenFolder});

        theme_.DrawRoundedBox(rt_, rAndInfoCard_, 10.0f, c.surface.d2d,
                                 androidValid_ ? c.success.d2d : c.line.d2d, 1.0f);
        D2D1_RECT_F badgeR{rAndInfoCard_.left + 12.0f, rAndInfoCard_.top + 12.0f, rAndInfoCard_.left + 150.0f, rAndInfoCard_.top + 36.0f};
        theme_.DrawBadge(rt_, badgeR,
                         androidValid_ ? L"Gradle Project" : L"Select Project",
                         androidValid_ ? c.successBg.d2d : c.warningBg.d2d,
                         androidValid_ ? c.success.d2d : c.warning.d2d,
                         androidValid_);
        theme_.DrawTextLine(rt_, androidPkg_.empty() ? L"Package auto-detected on load" : androidPkg_,
                            theme_.BodySmallBoldFont(),
                            D2D1::RectF(badgeR.right + 10.0f, rAndInfoCard_.top + 12.0f, rAndInfoCard_.right - 12.0f, rAndInfoCard_.top + 36.0f),
                            c.ink.d2d);
        theme_.DrawTextLine(rt_, androidInfoLine_, theme_.BodySmallFont(),
                            D2D1::RectF(rAndInfoCard_.left + 12.0f, rAndInfoCard_.top + 44.0f, rAndInfoCard_.right - 12.0f, rAndInfoCard_.top + 64.0f),
                            androidValid_ ? c.ink.d2d : c.muted.d2d);
        theme_.DrawTextLine(rt_, L"Missing local.properties or Gradle wrapper files are configured automatically.",
                            theme_.BodySmallFont(),
                            D2D1::RectF(rAndInfoCard_.left + 12.0f, rAndInfoCard_.top + 68.0f, rAndInfoCard_.right - 12.0f, rAndInfoCard_.top + 88.0f),
                            c.muted.d2d);
        theme_.DrawTextLine(rt_, L"Java, Kotlin, XML & Gradle errors appear live in Build output -> right.",
                            theme_.BodySmallFont(),
                            D2D1::RectF(rAndInfoCard_.left + 12.0f, rAndInfoCard_.top + 92.0f, rAndInfoCard_.right - 12.0f, rAndInfoCard_.top + 112.0f),
                            c.muted.d2d);

        theme_.DrawTextLine(rt_, L"APK output file", theme_.BodyFont(),
                            D2D1::RectF(rAndOutBox_.left, rAndOutBox_.top - 22.0f, lr, rAndOutBox_.top - 2.0f), c.ink.d2d);
        drawIconFieldBox(rAndOutBox_, editAndOut_, IconId::File);
        theme_.DrawButton(rt_, ButtonVisual{rAndOutBrowse_, L"Browse", IconId::Folder, true, true,
                                            hoverId_ == kHitAndOutBrowse, pressedId_ == kHitAndOutBrowse});

        ButtonVisual andBtn{};
        andBtn.rect = rAndBuildBtn_;
        andBtn.label = L"Build APK & Run on Phone";
        andBtn.icon = IconId::Rocket;
        andBtn.hasIcon = true;
        andBtn.enabled = !working;
        andBtn.gradient = true;
        andBtn.hovered = (hoverId_ == kHitAndBuildBtn);
        andBtn.pressed = (pressedId_ == kHitAndBuildBtn);
        theme_.DrawButton(rt_, andBtn);

        theme_.DrawTextLine(rt_, L"Ctrl+Enter to build", theme_.BodySmallFont(),
                            D2D1::RectF(rAndBuildBtn_.right + 8.0f, rAndBuildBtn_.top, lr, rAndBuildBtn_.bottom),
                            c.muted.d2d, DWRITE_TEXT_ALIGNMENT_TRAILING);
    } else if (page_ == NavPage::BuildTools) {
        theme_.DrawTextLine(rt_, L"Tool locations", theme_.HeadingFont(),
                            D2D1::RectF(lx, rLeftCard_.top + 14.0f, lr, rLeftCard_.top + 38.0f), c.ink.d2d);
        float midX = lx + (lr - lx) * 0.50f;
        theme_.DrawTextLine(rt_, std::wstring(L"Platform 34, Build Tools ") + kBuildTools, theme_.BodySmallFont(),
                            D2D1::RectF(lx, yToolsSub_, midX - 4.0f, yToolsSub_ + 18.0f), c.muted.d2d);
        theme_.DrawTextLine(rt_, detectedToolsText_, theme_.BodySmallFont(),
                            D2D1::RectF(midX + 4.0f, yToolsSub_, lr, yToolsSub_ + 18.0f),
                            detected_.Ready() ? c.success.d2d : c.warning.d2d, DWRITE_TEXT_ALIGNMENT_TRAILING);

        auto drawToolRow = [&](const wchar_t* label, const D2D1_RECT_F& box, const D2D1_RECT_F& browse, HWND edit, int hitId) {
            theme_.DrawTextLine(rt_, label, theme_.BodyFont(),
                                D2D1::RectF(box.left, box.top - 20.0f, box.right, box.top - 2.0f), c.ink.d2d);
            drawIconFieldBox(box, edit, IconId::Folder, false);
            theme_.DrawButton(rt_, ButtonVisual{browse, L"Browse", IconId::Folder, false, true,
                                                hoverId_ == hitId, pressedId_ == hitId});
        };
        drawToolRow(L"Existing JDK folder", rJavaBox_, rJavaBrowse_, editJava_, kHitJavaBrowse);
        drawToolRow(L"Existing Android SDK folder", rSdkBox_, rSdkBrowse_, editSdk_, kHitSdkBrowse);
        drawToolRow(L"Download missing tools to", rManagedBox_, rManagedBrowse_, editManaged_, kHitManagedBrowse);

        theme_.DrawTextLine(rt_, L"Leave existing paths blank to detect installed tools automatically.",
                            theme_.BodySmallFont(),
                            D2D1::RectF(lx, yToolsHint_, lr, yToolsHint_ + 18.0f), c.muted.d2d);
        if (detected_.Ready()) {
            theme_.DrawTextLine(rt_,
                                envVarsSynced_
                                    ? L"User env vars synced: JAVA_HOME, ANDROID_HOME, ANDROID_SDK_ROOT"
                                    : L"User env vars will sync when saved.",
                                theme_.BodySmallFont(),
                                D2D1::RectF(lx, yToolsEnv_, lr, yToolsEnv_ + 18.0f),
                                envVarsSynced_ ? c.success.d2d : c.muted.d2d);
        }
        {
            ID2D1SolidColorBrush* lb = nullptr;
            if (SUCCEEDED(rt_->CreateSolidColorBrush(c.line.d2d, &lb))) {
                rt_->DrawLine(D2D1::Point2F(lx, yToolsDiv_), D2D1::Point2F(lr, yToolsDiv_), lb, 1.0f);
                lb->Release();
            }
        }
        theme_.DrawTextLine(rt_, L"Automatic setup", theme_.HeadingFont(),
                            D2D1::RectF(lx, yToolsAutoHdr_, lr, yToolsAutoHdr_ + 24.0f), c.ink.d2d);
        theme_.DrawButton(rt_, ButtonVisual{rReadLicense_, L"Read Android SDK license", IconId::External, false, true,
                                            hoverId_ == kHitReadLicense, pressedId_ == kHitReadLicense});
        theme_.DrawCheckbox(rt_, rAcceptLicense_, L"I accept the Android SDK license for these downloads.",
                            acceptedLicense_, hoverId_ == kHitAcceptLicense);
        theme_.DrawButton(rt_, ButtonVisual{rDownloadTools_, L"Download missing tools", IconId::Tools, false, !working,
                                            hoverId_ == kHitDownloadTools, pressedId_ == kHitDownloadTools, false, true});
        theme_.DrawButton(rt_, ButtonVisual{rScanPc_, L"Scan PC", IconId::Folder, false, !working,
                                            hoverId_ == kHitScanPc, pressedId_ == kHitScanPc});
        theme_.DrawButton(rt_, ButtonVisual{rUsePaths_, L"Use these paths", IconId::Check, false, !working,
                                            hoverId_ == kHitUsePaths, pressedId_ == kHitUsePaths});
    } else if (page_ == NavPage::BuildHistory) {
        theme_.DrawTextLine(rt_, L"Recent runs", theme_.HeadingFont(),
                            D2D1::RectF(lx, rLeftCard_.top + 14.0f, lr, rLeftCard_.top + 38.0f), c.ink.d2d);
        theme_.DrawRoundedBox(rt_, rHistoryTable_, 8.0f, c.field.d2d, c.line.d2d, 1.0f);

        float tw = rHistoryTable_.right - rHistoryTable_.left;
        float col1 = rHistoryTable_.left + tw * 0.40f;
        float col2 = rHistoryTable_.left + tw * 0.66f;
        D2D1_RECT_F hdr{rHistoryTable_.left + 1.0f, rHistoryTable_.top + 1.0f,
                        rHistoryTable_.right - 1.0f, rHistoryTable_.top + kHistoryHeaderH};
        theme_.DrawRoundedBox(rt_, hdr, 6.0f, c.surface.d2d, D2D1::ColorF(0, 0, 0, 0), 0.0f);
        theme_.DrawTextLine(rt_, L"Started", theme_.BodySmallBoldFont(),
                            D2D1::RectF(rHistoryTable_.left + 10.0f, hdr.top, col1, hdr.bottom), c.ink.d2d);
        theme_.DrawTextLine(rt_, L"Run", theme_.BodySmallBoldFont(),
                            D2D1::RectF(col1 + 6.0f, hdr.top, col2, hdr.bottom), c.ink.d2d);
        theme_.DrawTextLine(rt_, L"Result", theme_.BodySmallBoldFont(),
                            D2D1::RectF(col2 + 6.0f, hdr.top, rHistoryTable_.right - 10.0f, hdr.bottom), c.ink.d2d);

        D2D1_RECT_F bodyClip{rHistoryTable_.left + 1.0f, hdr.bottom, rHistoryTable_.right - 1.0f, rHistoryTable_.bottom - 1.0f};
        rt_->PushAxisAlignedClip(bodyClip, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        for (size_t i = 0; i < historyEntries_.size(); ++i) {
            float ry = bodyClip.top + i * kHistoryRowH - historyScroll_;
            if (ry + kHistoryRowH < bodyClip.top || ry > bodyClip.bottom) continue;
            D2D1_RECT_F rowR{bodyClip.left, ry, bodyClip.right, ry + kHistoryRowH};
            if (static_cast<int>(i) == selectedHistory_) {
                ID2D1SolidColorBrush* sb = nullptr;
                if (SUCCEEDED(rt_->CreateSolidColorBrush(c.selected.d2d, &sb))) {
                    rt_->FillRectangle(rowR, sb);
                    sb->Release();
                }
            }
            theme_.DrawTextLine(rt_, historyEntries_[i].started, theme_.BodySmallFont(),
                                D2D1::RectF(rowR.left + 10.0f, rowR.top, col1, rowR.bottom), c.ink.d2d);
            theme_.DrawTextLine(rt_, historyEntries_[i].kind, theme_.BodySmallFont(),
                                D2D1::RectF(col1 + 6.0f, rowR.top, col2, rowR.bottom), c.ink.d2d);
            D2D1_COLOR_F resColor = c.ink.d2d;
            if (historyEntries_[i].result == L"Failed" || historyEntries_[i].result == L"Cancelled") resColor = c.error.d2d;
            else if (historyEntries_[i].result == L"APK built" || historyEntries_[i].result == L"Tools ready" ||
                     historyEntries_[i].result == L"Project generated") resColor = c.success.d2d;
            theme_.DrawTextLine(rt_, historyEntries_[i].result, theme_.BodySmallFont(),
                                D2D1::RectF(col2 + 6.0f, rowR.top, rowR.right - 10.0f, rowR.bottom), resColor);
        }
        rt_->PopAxisAlignedClip();

        theme_.DrawTextLine(rt_, historyInfo_, theme_.BodySmallFont(),
                            D2D1::RectF(lx, rHistoryTable_.bottom + 8.0f, lr, rHistoryTable_.bottom + 28.0f), c.muted.d2d);
        theme_.DrawButton(rt_, ButtonVisual{rHistoryRefresh_, L"Refresh", IconId::Clock, false, true,
                                            hoverId_ == kHitHistoryRefresh, pressedId_ == kHitHistoryRefresh});
        theme_.DrawButton(rt_, ButtonVisual{rHistoryFolder_, L"Open logs folder", IconId::Folder, false, DirExists(logDir_),
                                            hoverId_ == kHitHistoryFolder, pressedId_ == kHitHistoryFolder});
    } else if (page_ == NavPage::Settings) {
        theme_.DrawTextLine(rt_, L"Appearance", theme_.HeadingFont(),
                            D2D1::RectF(lx, rLeftCard_.top + 14.0f, lr, rLeftCard_.top + 38.0f), c.ink.d2d);
        theme_.DrawButton(rt_, ButtonVisual{rSetLight_, L"Light", IconId::Sun, true, true,
                                            hoverId_ == kHitSetLight, pressedId_ == kHitSetLight});
        theme_.DrawButton(rt_, ButtonVisual{rSetDark_, L"Dark", IconId::Moon, true, true,
                                            hoverId_ == kHitSetDark, pressedId_ == kHitSetDark});
        {
            ID2D1SolidColorBrush* lb = nullptr;
            if (SUCCEEDED(rt_->CreateSolidColorBrush(c.line.d2d, &lb))) {
                float sy = rSetLight_.bottom + 18.0f;
                rt_->DrawLine(D2D1::Point2F(lx, sy), D2D1::Point2F(lr, sy), lb, 1.0f);
                lb->Release();
            }
        }
        theme_.DrawTextLine(rt_, L"Build defaults", theme_.HeadingFont(),
                            D2D1::RectF(lx, rSetLight_.bottom + 32.0f, lr, rSetLight_.bottom + 56.0f), c.ink.d2d);
        theme_.DrawCheckbox(rt_, rSetLowMem_, L"Use low-memory builds by default",
                            advanced_.lowMemory, hoverId_ == kHitSetLowMem);
        theme_.DrawTextLine(rt_, L"Uses a 1 GiB Gradle heap and 1 worker (disables parallel builds).", theme_.BodySmallFont(),
                            D2D1::RectF(lx, rSetLowMem_.bottom + 6.0f, lr, rSetLowMem_.bottom + 24.0f), c.muted.d2d);
        {
            double gb = static_cast<double>(hardware_.totalRamMb) / 1024.0;
            wchar_t hwLine[160]{};
            swprintf_s(hwLine, L"Detected system: %.1f GB RAM, %u CPU cores%s",
                       gb, hardware_.cpuCores,
                       hardware_.lowSpec ? L" (low-spec preset recommended)" : L"");
            theme_.DrawTextLine(rt_, hwLine, theme_.BodySmallFont(),
                                D2D1::RectF(lx, rSetLowMem_.bottom + 28.0f, lr, rSetLowMem_.bottom + 46.0f), c.link.d2d);
        }
    }

    // 4. Right Build Output Panel
    float rx = rRightCard_.left + 14.0f;
    float ry = rRightCard_.top + 14.0f;
    theme_.DrawIcon(rt_, IconId::Terminal, D2D1::RectF(rx, ry + 3.0f, rx + 24.0f, ry + 27.0f), c.link.d2d, 1.85f);
    theme_.DrawTextLine(rt_, L"Build output", theme_.HeadingFont(),
                        D2D1::RectF(rx + 32.0f, ry, rOpenLog_.left - 8.0f, ry + 28.0f), c.ink.d2d);

    bool logEnabled = (!previewPath_.empty() || !lastLog_.empty()) && (!working || !previewPath_.empty());
    theme_.DrawButton(rt_, ButtonVisual{rOpenLog_, L"Open log file", IconId::File, true, logEnabled,
                                        hoverId_ == kHitOpenLog, pressedId_ == kHitOpenLog});
    theme_.DrawButton(rt_, ButtonVisual{rCopyLog_, L"Copy", IconId::Copy, true, true,
                                        hoverId_ == kHitCopyLog, pressedId_ == kHitCopyLog});

    theme_.DrawRoundedBox(rt_, rWell_, 9.0f, c.field.d2d, c.line.d2d, 1.0f);
    theme_.DrawIcon(rt_, IconId::Terminal,
                    D2D1::RectF(rWell_.left + 10.0f, rWell_.top + 11.0f, rWell_.left + 26.0f, rWell_.top + 27.0f),
                    c.success.d2d, 1.75f);
    theme_.DrawTextLine(rt_, logTitle_, theme_.BodyBoldFont(),
                        D2D1::RectF(rWell_.left + 32.0f, rWell_.top + 6.0f, rReturnLive_.left - 8.0f, rWell_.top + 32.0f),
                        c.ink.d2d);
    if (!previewPath_.empty()) {
        theme_.DrawButton(rt_, ButtonVisual{rReturnLive_, L"Return to live", IconId::Terminal, false, true,
                                            hoverId_ == kHitReturnLive, pressedId_ == kHitReturnLive});
    }
    theme_.DrawRoundedBox(rt_, rConsoleBox_, 10.0f, c.console.d2d, c.line.d2d, 1.0f);

    theme_.DrawTextLine(rt_, logHint_, theme_.BodySmallFont(),
                        D2D1::RectF(rx, rWell_.bottom + 6.0f, rRightCard_.right - 14.0f, rStatusCard_.top - 4.0f),
                        c.muted.d2d);

    theme_.DrawRoundedBox(rt_, rStatusCard_, 9.0f, c.field.d2d, c.line.d2d, 1.0f);
    theme_.DrawIcon(rt_, IconId::Package,
                    D2D1::RectF(rStatusCard_.left + 10.0f, rStatusCard_.top + 18.0f, rStatusCard_.left + 35.0f, rStatusCard_.top + 43.0f),
                    c.success.d2d, 1.85f);
    bool stacked = (!lastBuiltApk_.empty() &&
                    ((rStatusCard_.right - rStatusCard_.left) < 560.0f));
    float statusRight = stacked
        ? (rStatusCard_.right - 12.0f)
        : (!lastBuiltApk_.empty() ? rTestPhone_.left : rOpenOutput_.left);
    theme_.DrawTextLine(rt_, statusText_, theme_.BodyBoldFont(),
                        D2D1::RectF(rStatusCard_.left + 44.0f, rStatusCard_.top + 10.0f, statusRight - 8.0f, rStatusCard_.top + 32.0f),
                        c.ink.d2d);
    theme_.DrawTextLine(rt_, detailText_, theme_.BodySmallFont(),
                        D2D1::RectF(rStatusCard_.left + 44.0f, rStatusCard_.top + 32.0f, statusRight - 8.0f, rStatusCard_.top + 54.0f),
                        c.muted.d2d);
    if (!lastBuiltApk_.empty()) {
        theme_.DrawButton(rt_, ButtonVisual{rTestPhone_, L"Run on phone", IconId::Rocket, false, !working,
                                            hoverId_ == kHitTestPhone, pressedId_ == kHitTestPhone});
    }
    theme_.DrawButton(rt_, ButtonVisual{rOpenOutput_, L"Open output", IconId::External, true, !lastOutput_.empty(),
                                        hoverId_ == kHitOpenOutput, pressedId_ == kHitOpenOutput});

    if (working) {
        theme_.DrawRoundedBox(rt_, rProgressBar_, 3.5f, c.line.d2d, D2D1::ColorF(0, 0, 0, 0), 0.0f);
        float pw = rProgressBar_.right - rProgressBar_.left;
        float segW = pw * 0.30f;
        float pos = (pw + segW) * progressPhase_ - segW;
        D2D1_RECT_F active{
            std::max(rProgressBar_.left, rProgressBar_.left + pos),
            rProgressBar_.top,
            std::min(rProgressBar_.right, rProgressBar_.left + pos + segW),
            rProgressBar_.bottom
        };
        if (active.right > active.left) {
            theme_.DrawRoundedBox(rt_, active, 3.5f, c.accent.d2d, D2D1::ColorF(0, 0, 0, 0), 0.0f);
        }
    }

    backbuffer_.EndAndBlit(targetDc);
}

void BuilderWindow::ShowPage(NavPage page) {
    NavPage previous = page_;
    page_ = page;
    UpdateChildVisibility();
    Layout();
    if (page == NavPage::BuildHistory) {
        RefreshHistory();
    } else if (previous == NavPage::BuildHistory && !previewPath_.empty()) {
        ShowLiveLog();
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::SetTheme(ThemeMode mode) {
    if (theme_.Mode() == mode) return;
    theme_.SetTheme(mode);
    preferences_[L"theme"] = (mode == ThemeMode::Dark) ? L"dark" : L"light";
    UpdateEditFontsAndColors();
    PersistPreferences();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::PersistPreferences() {
    std::wstring err;
    if (!SavePreferences(preferences_, err)) {
        AppendLiveLog(L"[ERROR] Could not save preferences: " + err + L"\n");
    }
}

void BuilderWindow::UseSource(const std::wstring& path) {
    suppressSourceEvent_ = true;
    SetWindowTextW(editSource_, path.c_str());
    suppressSourceEvent_ = false;

    std::wstring entry = DirExists(path) ? JoinPath(path, L"index.html") : path;
    std::wstring title = FileExists(entry) ? ExtractHtmlTitle(entry) : L"";
    if (title.empty()) title = FileStem(path);
    SetWindowTextW(editName_, title.c_str());
    SetWindowTextW(editPackage_, DefaultPackage(title).c_str());
    advanced_.entry.clear();
    UpdateSourceHint();
}

void BuilderWindow::RefreshIconPreview() {
    iconPreviewLoadedPath_.clear();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::ImportCustomIcon() {
    std::wstring picked;
    if (!BrowseForOpenFile(
            hwnd_,
            L"Choose an app icon image",
            L"Image files (*.png;*.jpg;*.jpeg;*.ico;*.webp;*.bmp;*.gif)\0*.png;*.jpg;*.jpeg;*.ico;*.webp;*.bmp;*.gif\0All files (*.*)\0*.*\0",
            picked)) {
        return;
    }
    std::wstring cacheDir = IconCacheDir();
    std::wstring outPng = JoinPath(cacheDir, L"app_icon.png");
    std::wstring outIco = JoinPath(cacheDir, L"app_icon.ico");
    std::wstring err;
    if (!ConvertAnyImageToAppIcon(picked, outPng, outIco, err)) {
        MessageBoxW(hwnd_, err.c_str(), L"Icon conversion", MB_OK | MB_ICONERROR);
        return;
    }
    advanced_.icon = outPng;
    customIcoPath_ = outIco;
    customIconLabel_ = FileNameOnly(picked) + L" (PNG + .ICO)";
    AppendLiveLog(L"Converted app icon to 512x512 PNG and multi-size .ICO: " + outIco + L"\n");
    RefreshIconPreview();
}

void BuilderWindow::ResetDefaultIcon() {
    advanced_.icon.clear();
    customIcoPath_.clear();
    customIconLabel_.clear();
    RefreshIconPreview();
}

void BuilderWindow::PromptAppIcon() {
    AppIconDialogParams params{};
    params.appName = Trim(GetCtrlText(editName_));
    params.defaultPngPath = defaultIconPath_;
    params.customPngPath = advanced_.icon;
    params.customIcoPath = customIcoPath_;
    params.sourceLabel = customIconLabel_;
    params.usingDefault = advanced_.icon.empty();

    if (ShowAppIconDialog(hwnd_, theme_, params)) {
        if (params.usingDefault) {
            ResetDefaultIcon();
        } else {
            advanced_.icon = params.customPngPath;
            customIcoPath_ = params.customIcoPath;
            customIconLabel_ = params.sourceLabel + L" (PNG + .ICO)";
            AppendLiveLog(L"App icon ready (PNG + .ICO): " + customIcoPath_ + L"\n");
            RefreshIconPreview();
        }
    }
}

void BuilderWindow::UpdateSourceHint() {
    std::wstring val = Trim(GetCtrlText(editSource_));
    if (val.empty()) {
        sourceHint_ = L"Choose a website folder or a single HTML file.";
    } else if (DirExists(val)) {
        std::wstring entry = advanced_.entry.empty() ? L"index.html" : advanced_.entry;
        sourceHint_ = FileExists(JoinPath(val, entry))
            ? (L"Entry page: " + entry)
            : L"Choose the entry page under Advanced options.";
    } else if (FileExists(val)) {
        std::wstring lower = val;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
        if ((lower.size() >= 5 && lower.compare(lower.size() - 5, 5, L".html") == 0) ||
            (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, L".htm") == 0)) {
            sourceHint_ = L"Single HTML file";
        } else {
            sourceHint_ = L"Website source was not found.";
        }
    } else {
        sourceHint_ = L"Website source was not found.";
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::UpdateExportMode() {
    if (projectOnly_) {
        SetWindowTextW(editOutput_, buildDir_.c_str());
        SendMessageW(editOutput_, EM_SETREADONLY, TRUE, 0);
    } else {
        SetWindowTextW(editOutput_, JoinPath(outputDir_, L"app.apk").c_str());
        SendMessageW(editOutput_, EM_SETREADONLY, FALSE, 0);
    }
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::RefreshTools() {
    detected_ = DetectTools(preferences_, baseDir_);
    adbPath_ = detected_.HasSdk() ? FindAdbExecutable(detected_.sdkPath) : FindAdbExecutable(L"");
    envVarsSynced_ = detected_.Ready() && AreUserEnvVarsSynced(detected_.javaPath, detected_.sdkPath);
    if (installing_) {
        toolBadgeText_ = L"Installing Android tools";
    } else if (scanning_) {
        toolBadgeText_ = L"Scanning PC for tools";
    } else if (detected_.Ready()) {
        toolBadgeText_ = L"Android tools ready";
    } else {
        toolBadgeText_ = L"Android tools need setup";
    }

    if (detected_.Ready()) {
        detectedToolsText_ = L"JDK and SDK detected";
    } else if (detected_.HasJava()) {
        detectedToolsText_ = L"JDK detected. Android SDK needed.";
    } else if (detected_.HasSdk()) {
        detectedToolsText_ = L"SDK detected. JDK needed.";
    } else {
        detectedToolsText_ = L"JDK and SDK needed.";
    }
    if (editJava_) {
        std::wstring cue = detected_.HasJava() ? (L"Auto-detected: " + detected_.javaPath) : L"Auto-detect or browse JDK 17 folder";
        SendMessageW(editJava_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
    }
    if (editSdk_) {
        std::wstring cue = detected_.HasSdk() ? (L"Auto-detected: " + detected_.sdkPath) : L"Auto-detect or browse Android SDK folder";
        SendMessageW(editSdk_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::EnsureEnvVarsSynced(bool announce) {
    if (!detected_.Ready()) return;
    if (AreUserEnvVarsSynced(detected_.javaPath, detected_.sdkPath)) {
        envVarsSynced_ = true;
        return;
    }
    std::wstring err;
    if (SyncUserEnvironmentVariables(detected_.javaPath, detected_.sdkPath, err)) {
        envVarsSynced_ = true;
        if (announce) {
            AppendLiveLog(L"Synced user environment variables (JAVA_HOME, ANDROID_HOME, ANDROID_SDK_ROOT).\n");
        }
    } else if (announce) {
        AppendLiveLog(L"[ERROR] " + err + L"\n");
    }
}

void BuilderWindow::TriggerPcScan(bool buildAfterIfReady, bool offerQuickSetupIfMissing) {
    if (running_ || installing_ || scanning_) return;
    scanning_ = true;
    autoBuildAfterScan_ = buildAfterIfReady;
    pendingOfferQuickSetup_ = offerQuickSetupIfMissing;
    RefreshTools();
    statusText_ = L"Scanning PC for tools";
    detailText_ = L"Checking C:\\, D:\\, Downloads, and installed SDK/JDK folders...";
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    StartDeepToolScanThread(hwnd_, baseDir_, preferences_);
}

void BuilderWindow::OnScanDone(const ScanResult& res) {
    scanning_ = false;
    bool updated = false;
    if (!res.javaPath.empty() && preferences_[L"java"] != res.javaPath) {
        preferences_[L"java"] = res.javaPath;
        SetWindowTextW(editJava_, res.javaPath.c_str());
        updated = true;
    }
    if (!res.sdkPath.empty() && preferences_[L"sdk"] != res.sdkPath) {
        preferences_[L"sdk"] = res.sdkPath;
        SetWindowTextW(editSdk_, res.sdkPath.c_str());
        updated = true;
    }
    if (updated) {
        std::wstring err;
        SavePreferences(preferences_, err);
    }
    RefreshTools();
    if (detected_.Ready()) {
        EnsureEnvVarsSynced(updated);
        statusText_ = L"Android tools ready";
        detailText_ = updated
            ? L"Found Java & Android SDK automatically and synced environment variables."
            : L"Ready to build your APK.";
        if (updated) {
            AppendLiveLog(L"Auto-detected JDK (" + detected_.javaPath + L") and SDK (" + detected_.sdkPath + L").\n");
        }
        bool shouldBuild = autoBuildAfterScan_;
        autoBuildAfterScan_ = false;
        pendingOfferQuickSetup_ = false;
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (shouldBuild) StartBuild();
        return;
    }

    bool shouldOffer = pendingOfferQuickSetup_;
    bool buildAfter = autoBuildAfterScan_;
    autoBuildAfterScan_ = false;
    pendingOfferQuickSetup_ = false;
    statusText_ = L"Android tools need setup";
    detailText_ = L"Click Build APK or use Build tools to auto-download Java & Android SDK.";
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (shouldOffer) {
        PromptQuickSetup(buildAfter);
    }
}

void BuilderWindow::PromptQuickSetup(bool buildAfterSetup) {
    if (running_ || installing_ || scanning_) return;
    QuickSetupParams params{};
    params.hardware = hardware_;
    params.hasJava = detected_.HasJava();
    params.hasSdk = detected_.HasSdk();
    params.buildAfterSetup = buildAfterSetup;
    params.destination = preferences_[L"managed_root"].empty()
        ? JoinPath(DefaultUserDataDir(), L"toolchain")
        : preferences_[L"managed_root"];
    params.acceptedLicense = acceptedLicense_;

    QuickSetupAction act = ShowQuickSetupDialog(hwnd_, theme_, params);
    acceptedLicense_ = params.acceptedLicense;
    if (!params.destination.empty()) {
        SetWindowTextW(editManaged_, params.destination.c_str());
    }

    if (act == QuickSetupAction::ScanPc) {
        TriggerPcScan(buildAfterSetup, true);
    } else if (act == QuickSetupAction::ManualPage) {
        ShowPage(NavPage::BuildTools);
    } else if (act == QuickSetupAction::AutoInstall) {
        autoBuildAfterSetup_ = buildAfterSetup;
        ApplyToolSettings(true);
    }
}

void BuilderWindow::OfferSetup() {
    if (!running_ && !installing_ && !scanning_) {
        if (detected_.Ready()) {
            EnsureEnvVarsSynced(false);
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else {
            TriggerPcScan(false, true);
        }
    }
}

void BuilderWindow::RefreshHistory() {
    std::wstring prevSel = previewPath_;
    historyEntries_ = ScanBuildHistory(logDir_);
    selectedHistory_ = -1;
    historyScroll_ = 0.0f;
    for (size_t i = 0; i < historyEntries_.size(); ++i) {
        if (!prevSel.empty() && historyEntries_[i].path == prevSel) {
            selectedHistory_ = static_cast<int>(i);
            break;
        }
    }
    historyInfo_ = historyEntries_.empty()
        ? L"Your build and setup logs will appear here."
        : L"Select a run to preview its log.";
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::PreviewHistory(size_t index) {
    if (index >= historyEntries_.size()) return;
    selectedHistory_ = static_cast<int>(index);
    const auto& entry = historyEntries_[index];
    std::wstring content = ReadLogPreview(entry.path);
    previewPath_ = entry.path;
    logTitle_ = L"Saved log";
    logHint_ = entry.filename;

    std::vector<std::wstring> lines;
    std::wstringstream ss(content);
    std::wstring line;
    while (std::getline(ss, line, L'\n')) {
        lines.push_back(line + L"\n");
    }
    ReplaceConsoleLines(lines);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::ShowLiveLog() {
    previewPath_.clear();
    logTitle_ = L"Live output";
    logHint_ = L"Gradle and setup messages appear here.";
    std::vector<std::wstring> lines(liveLog_.begin(), liveLog_.end());
    ReplaceConsoleLines(lines);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::AppendLiveLog(const std::wstring& text) {
    liveLog_.push_back(text);
    while (liveLog_.size() > 4000) liveLog_.pop_front();
    if (previewPath_.empty()) {
        AppendConsoleLine(text);
    }
}

void BuilderWindow::ReplaceConsoleLines(const std::vector<std::wstring>& lines) {
    if (!richLog_) return;
    SendMessageW(richLog_, WM_SETREDRAW, FALSE, 0);
    SetWindowTextW(richLog_, L"");
    for (const auto& line : lines) {
        AppendConsoleLine(line);
    }
    SendMessageW(richLog_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(richLog_, nullptr, TRUE);
    SendMessageW(richLog_, WM_VSCROLL, SB_BOTTOM, 0);
}

void BuilderWindow::AppendConsoleLine(const std::wstring& line) {
    if (!richLog_) return;
    const Palette& c = theme_.Colors();
    COLORREF color = c.ink.ref;
    if (ContainsCi(line, L"BUILD FAILED") || ContainsCi(line, L"[ERROR]") ||
        line.rfind(L"Could not", 0) == 0 || line.rfind(L"error:", 0) == 0) {
        color = c.error.ref;
    } else if (ContainsCi(line, L"BUILD SUCCESSFUL") || ContainsCi(line, L"APK ->") ||
               ContainsCi(line, L"Android build tools are ready.")) {
        color = c.success.ref;
    }

    int len = GetWindowTextLengthW(richLog_);
    SendMessageW(richLog_, EM_SETSEL, len, len);
    if (richEditLib_) {
        CHARFORMAT2W cf{};
        cf.cbSize = sizeof(cf);
        cf.dwMask = CFM_COLOR;
        cf.crTextColor = color;
        SendMessageW(richLog_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&cf));
    }
    // Convert \n -> \r\n for RichEdit
    std::wstring crlf;
    crlf.reserve(line.size() + 4);
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == L'\n' && (i == 0 || line[i - 1] != L'\r')) crlf.push_back(L'\r');
        crlf.push_back(line[i]);
    }
    SendMessageW(richLog_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(crlf.c_str()));
    SendMessageW(richLog_, WM_VSCROLL, SB_BOTTOM, 0);
}

void BuilderWindow::StartBuild() {
    if (running_ || installing_ || scanning_ || testingAdb_) return;
    RefreshTools();
    if (!projectOnly_ && !detected_.Ready()) {
        PromptQuickSetup(true);
        return;
    }

    BuildRequest req{};
    req.baseDir = baseDir_;
    req.logDir = logDir_;
    req.source = Trim(GetCtrlText(editSource_));
    req.name = Trim(GetCtrlText(editName_));
    req.packageId = Trim(GetCtrlText(editPackage_));
    req.versionName = Trim(GetCtrlText(editVersion_));
    req.versionCode = Trim(GetCtrlText(editCode_));
    req.outputApk = Trim(GetCtrlText(editOutput_));
    req.advanced = advanced_;
    if (req.advanced.icon.empty() && FileExists(defaultIconPath_)) {
        req.advanced.icon = defaultIconPath_;
    }
    req.projectOnly = projectOnly_;
    req.javaHome = detected_.javaPath;
    req.androidSdk = detected_.sdkPath;

    auto failCheck = [&](const std::wstring& msg) {
        statusText_ = L"Check build setup";
        detailText_ = msg;
        AppendLiveLog(L"[ERROR] " + msg + L"\n");
        InvalidateRect(hwnd_, nullptr, FALSE);
    };

    if (req.source.empty()) { failCheck(L"Choose a website folder or HTML file."); return; }
    if (req.name.empty() || req.packageId.empty() || req.versionName.empty()) {
        failCheck(L"Enter an app name, package ID, and version name.");
        return;
    }
    if (!req.projectOnly) {
        if (req.outputApk.empty()) { failCheck(L"Choose an output path for the APK."); return; }
        if (req.outputApk.size() < 2 || (req.outputApk[1] != L':' && req.outputApk[0] != L'\\')) {
            req.outputApk = JoinPath(baseDir_, req.outputApk);
        }
    }

    running_ = true;
    lastOutput_.clear();
    lastBuiltApk_.clear();
    lastBuiltPackage_ = req.packageId;
    statusText_ = L"Building";
    detailText_ = L"Follow progress in the build log.";
    liveLog_.clear();
    ShowLiveLog();
    progressPhase_ = 0.0f;
    SetTimer(hwnd_, kTimerProgress, 35, nullptr);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);

    StartBuildThread(hwnd_, req);
}

void BuilderWindow::RefreshAndroidProjectInfo() {
    std::wstring dir = Trim(GetCtrlText(editAndDir_));
    AndroidProjectInfo info = InspectAndroidProjectDir(dir);
    androidValid_ = info.valid;
    androidModule_ = info.moduleName;
    androidPkg_ = info.packageId;
    androidInfoLine_ = info.summary;
    if (info.valid) {
        std::wstring stem = Slugify(info.appName.empty() ? FileNameOnly(info.rootDir) : info.appName);
        if (stem.empty()) stem = L"android-project";
        SetWindowTextW(editAndOut_, JoinPath(outputDir_, stem + L".apk").c_str());
    }
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void BuilderWindow::StartAndroidProjectBuild() {
    if (running_ || installing_ || scanning_ || testingAdb_) return;
    RefreshTools();
    if (!detected_.Ready()) {
        autoBuildAndroidAfterSetup_ = true;
        PromptQuickSetup(false);
        return;
    }

    std::wstring dir = Trim(GetCtrlText(editAndDir_));
    AndroidProjectInfo info = InspectAndroidProjectDir(dir);
    if (!info.valid) {
        statusText_ = L"Check Android project";
        detailText_ = info.summary;
        AppendLiveLog(L"[ERROR] " + info.summary + L"\n");
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    std::wstring outApk = Trim(GetCtrlText(editAndOut_));
    if (outApk.empty()) {
        outApk = JoinPath(outputDir_, FileNameOnly(info.rootDir) + L".apk");
        SetWindowTextW(editAndOut_, outApk.c_str());
    }
    if (outApk.size() < 2 || (outApk[1] != L':' && outApk[0] != L'\\')) {
        outApk = JoinPath(baseDir_, outApk);
    }

    AndroidProjectBuildRequest req{};
    req.baseDir = baseDir_;
    req.logDir = logDir_;
    req.projectDir = info.rootDir;
    req.moduleName = info.moduleName;
    req.packageId = info.packageId;
    req.outputApk = outApk;
    req.javaHome = detected_.javaPath;
    req.androidSdk = detected_.sdkPath;
    req.lowMemory = advanced_.lowMemory;

    running_ = true;
    lastOutput_.clear();
    lastBuiltApk_.clear();
    lastBuiltPackage_ = info.packageId;
    statusText_ = L"Compiling Android project";
    detailText_ = L"Watch Build output for Gradle errors or APK status.";
    liveLog_.clear();
    ShowLiveLog();
    progressPhase_ = 0.0f;
    SetTimer(hwnd_, kTimerProgress, 35, nullptr);
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);

    StartAndroidProjectBuildThread(hwnd_, req);
}

void BuilderWindow::OnBuildDone(const BuildDonePayload& payload) {
    running_ = false;
    KillTimer(hwnd_, kTimerProgress);
    if (!payload.logFile.empty()) lastLog_ = payload.logFile;
    if (!payload.packageId.empty()) lastBuiltPackage_ = payload.packageId;
    if (payload.exitCode == 0 && !payload.outputPath.empty() &&
        (FileExists(payload.outputPath) || DirExists(payload.outputPath))) {
        statusText_ = payload.projectOnly ? L"Project generated" : L"APK built successfully";
        if (payload.projectOnly) {
            detailText_ = payload.outputPath;
            lastOutput_ = payload.outputPath;
            lastBuiltApk_.clear();
        } else {
            lastOutput_ = ParentDir(payload.outputPath);
            lastBuiltApk_ = payload.outputPath;
            std::wstring verifyMsg;
            VerifyBuiltApk(payload.outputPath, verifyMsg);
            AppendLiveLog(verifyMsg + L"\n");
            detailText_ = verifyMsg;
        }
        adbPath_ = FindAdbExecutable(detected_.sdkPath);
    } else {
        statusText_ = L"Build failed";
        detailText_ = L"Review the build log for the error and its context.";
        lastBuiltApk_.clear();
    }
    if (page_ == NavPage::BuildHistory) RefreshHistory();
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (payload.exitCode == 0 && !payload.projectOnly && FileExists(lastBuiltApk_)) {
        PhoneRunnerParams params{};
        params.apkPath = lastBuiltApk_;
        params.packageId = lastBuiltPackage_.empty() ? DefaultPackage(Trim(GetCtrlText(editName_))) : lastBuiltPackage_;
        params.appName = Trim(GetCtrlText(editName_));
        params.sdkPath = detected_.sdkPath;
        params.javaPath = detected_.javaPath;
        params.adbPath = adbPath_;
        params.autoLaunchWhenConnected = true;
        params.logSinkHwnd = hwnd_;
        bool launched = ShowPhoneRunnerDialog(hwnd_, theme_, params);
        if (!params.adbPath.empty()) adbPath_ = params.adbPath;
        if (launched) {
            statusText_ = L"Installed & launched on phone";
            detailText_ = L"App is running on your connected Android device.";
            Layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void BuilderWindow::TestOnPhone() {
    if (running_ || installing_ || scanning_ || testingAdb_) return;
    if (lastBuiltApk_.empty() || !FileExists(lastBuiltApk_)) return;
    PhoneRunnerParams params{};
    params.apkPath = lastBuiltApk_;
    params.packageId = lastBuiltPackage_.empty() ? DefaultPackage(Trim(GetCtrlText(editName_))) : lastBuiltPackage_;
    params.appName = Trim(GetCtrlText(editName_));
    params.sdkPath = detected_.sdkPath;
    params.javaPath = detected_.javaPath;
    params.adbPath = !adbPath_.empty() ? adbPath_ : FindAdbExecutable(detected_.sdkPath);
    params.autoLaunchWhenConnected = false;
    params.logSinkHwnd = hwnd_;
    bool launched = ShowPhoneRunnerDialog(hwnd_, theme_, params);
    if (!params.adbPath.empty()) adbPath_ = params.adbPath;
    if (launched) {
        statusText_ = L"Installed & launched on phone";
        detailText_ = L"App is running on your connected Android device.";
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void BuilderWindow::ApplyToolSettings(bool install) {
    if (install && (running_ || installing_)) return;
    std::map<std::wstring, std::wstring> next = preferences_;
    next[L"java"] = Trim(GetCtrlText(editJava_));
    next[L"sdk"] = Trim(GetCtrlText(editSdk_));
    std::wstring managed = Trim(GetCtrlText(editManaged_));
    if (managed.empty()) {
        managed = IsDirWritable(baseDir_) ? JoinPath(baseDir_, L".toolchain")
                                          : JoinPath(DefaultUserDataDir(), L"toolchain");
    }
    if (install && !IsDirWritable(managed)) {
        std::wstring fallbackUser = JoinPath(DefaultUserDataDir(), L"toolchain");
        std::wstring prompt =
            L"Windows blocked write permission in:\n" + managed + L"\n\n"
            L"Choose Yes to install tools automatically into your user folder (no Administrator needed):\n" +
            fallbackUser + L"\n\n"
            L"Choose No to relaunch HtmlToApkBuilder as Administrator.";
        int choice = MessageBoxW(hwnd_, prompt.c_str(), L"Folder permission needed", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (choice == IDYES) {
            managed = fallbackUser;
            SetWindowTextW(editManaged_, managed.c_str());
        } else if (choice == IDNO) {
            wchar_t exePath[MAX_PATH]{};
            GetModuleFileNameW(nullptr, exePath, MAX_PATH);
            HINSTANCE res = ShellExecuteW(hwnd_, L"runas", exePath, nullptr, nullptr, SW_SHOWNORMAL);
            if (reinterpret_cast<INT_PTR>(res) > 32) {
                PostQuitMessage(0);
            }
            return;
        } else {
            return;
        }
    }
    next[L"managed_root"] = managed;

    if (install) {
        DetectedTools check = DetectTools(next, baseDir_);
        if (!check.Ready() && !check.HasSdk() && !acceptedLicense_) {
            MessageBoxW(hwnd_, L"Review and accept the Android SDK license to continue.",
                        L"Android SDK license", MB_OK | MB_ICONINFORMATION);
            return;
        }
    }

    std::wstring err;
    if (!SavePreferences(next, err)) {
        MessageBoxW(hwnd_, err.c_str(), L"Could not save build tools", MB_OK | MB_ICONERROR);
        return;
    }
    preferences_ = std::move(next);
    RefreshTools();

    if (detected_.Ready()) {
        EnsureEnvVarsSynced(true);
        statusText_ = L"Android tools ready";
        detailText_ = L"Open Project to build your APK.";
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (install) {
        installing_ = true;
        RefreshTools();
        statusText_ = L"Setting up Android tools";
        detailText_ = L"Follow setup progress in the build log.";
        liveLog_.clear();
        ShowLiveLog();
        progressPhase_ = 0.0f;
        SetTimer(hwnd_, kTimerProgress, 35, nullptr);
        Layout();
        InvalidateRect(hwnd_, nullptr, FALSE);

        SetupRequest req{};
        req.baseDir = baseDir_;
        req.logDir = logDir_;
        req.destination = preferences_[L"managed_root"];
        req.javaOverride = preferences_[L"java"];
        req.sdkOverride = preferences_[L"sdk"];
        StartSetupThread(hwnd_, req, &licenseSession_);
    } else {
        statusText_ = L"Android tools need setup";
        detailText_ = L"Choose installed tools or download what is missing.";
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void BuilderWindow::OnSetupLicense(SetupLicenseSession* session) {
    if (!session) return;
    session->accepted = ShowLicenseDialog(hwnd_, theme_, session->terms);
    SetEvent(session->responseEvent);
}

void BuilderWindow::OnSetupDone(const SetupDonePayload& payload) {
    installing_ = false;
    KillTimer(hwnd_, kTimerProgress);
    if (!payload.logFile.empty()) lastLog_ = payload.logFile;
    if (payload.ok && !payload.javaPath.empty() && !payload.sdkPath.empty()) {
        preferences_[L"managed_root"] = payload.destination;
        preferences_[L"java"] = payload.javaPath;
        preferences_[L"sdk"] = payload.sdkPath;
        SetWindowTextW(editJava_, payload.javaPath.c_str());
        SetWindowTextW(editSdk_, payload.sdkPath.c_str());
        SetWindowTextW(editManaged_, payload.destination.c_str());
        std::wstring err;
        if (!SavePreferences(preferences_, err)) {
            AppendLiveLog(L"[ERROR] Tools installed, but preferences could not be saved: " + err + L"\n");
        }
        RefreshTools();
        EnsureEnvVarsSynced(true);
        statusText_ = L"Android tools ready";
        detailText_ = L"Choose your website and build an APK.";
    } else {
        autoBuildAfterSetup_ = false;
        statusText_ = L"Tool setup did not finish";
        detailText_ = payload.error.empty() ? L"Review the setup log and retry from Build tools." : payload.error;
        RefreshTools();
        if (!payload.error.empty() && payload.error.find(L"cancelled") == std::wstring::npos) {
            MessageBoxW(hwnd_, payload.error.c_str(), L"Android tool setup failed", MB_OK | MB_ICONWARNING);
        }
    }
    if (page_ == NavPage::BuildHistory) RefreshHistory();
    Layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (payload.ok && autoBuildAndroidAfterSetup_) {
        autoBuildAndroidAfterSetup_ = false;
        ShowPage(NavPage::AndroidProject);
        StartAndroidProjectBuild();
    } else if (payload.ok && autoBuildAfterSetup_) {
        autoBuildAfterSetup_ = false;
        ShowPage(NavPage::Project);
        StartBuild();
    } else {
        autoBuildAfterSetup_ = false;
        autoBuildAndroidAfterSetup_ = false;
    }
}

int BuilderWindow::HitTest(float x, float y) const {
    for (auto it = hitTargets_.rbegin(); it != hitTargets_.rend(); ++it) {
        if (x >= it->rect.left && x <= it->rect.right && y >= it->rect.top && y <= it->rect.bottom) {
            return it->id;
        }
    }
    return kHitNone;
}

void BuilderWindow::OnClick(int id) {
    switch (id) {
        case kHitBrandLink:
        case kHitFooterLink:
            OpenExternalUrl(kPortfolioUrl);
            break;
        case kHitNavProject: ShowPage(NavPage::Project); break;
        case kHitNavAndroid: ShowPage(NavPage::AndroidProject); break;
        case kHitNavTools:
        case kHitBadge:
            ShowPage(NavPage::BuildTools);
            break;
        case kHitNavHistory: ShowPage(NavPage::BuildHistory); break;
        case kHitNavSettings: ShowPage(NavPage::Settings); break;
        case kHitSegLight:
        case kHitSetLight:
            SetTheme(ThemeMode::Light);
            break;
        case kHitSegDark:
        case kHitSetDark:
            SetTheme(ThemeMode::Dark);
            break;
        case kHitSourceBrowse:
        case kHitChooseFolder: {
            std::wstring p;
            if (BrowseForFolder(hwnd_, L"Choose the built website folder", p)) {
                UseSource(p);
                PromptAppIcon();
            }
            break;
        }
        case kHitChooseHtml: {
            std::wstring p;
            if (BrowseForOpenFile(hwnd_, L"Choose an HTML file", L"HTML files (*.html;*.htm)\0*.html;*.htm\0", p)) {
                UseSource(p);
                PromptAppIcon();
            }
            break;
        }
        case kHitChooseIcon:
            ImportCustomIcon();
            break;
        case kHitDefaultIcon:
            ResetDefaultIcon();
            break;
        case kHitBuildType: {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING | (!projectOnly_ ? MF_CHECKED : 0), 1, L"Android APK");
            AppendMenuW(menu, MF_STRING | (projectOnly_ ? MF_CHECKED : 0), 2, L"Android Studio project");
            POINT pt{Px(rBuildTypeDrop_.left), Px(rBuildTypeDrop_.bottom)};
            ClientToScreen(hwnd_, &pt);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
            DestroyMenu(menu);
            if (cmd == 1 || cmd == 2) {
                projectOnly_ = (cmd == 2);
                UpdateExportMode();
            }
            break;
        }
        case kHitAdvanced:
            if (ShowAdvancedDialog(hwnd_, theme_, advanced_)) {
                UpdateSourceHint();
                RefreshIconPreview();
            }
            break;
        case kHitOutputBrowse: {
            std::wstring p;
            if (BrowseForSaveFile(hwnd_, L"Choose the APK output file", L"Android APK (*.apk)\0*.apk\0",
                                  L"apk", GetCtrlText(editOutput_), p)) {
                SetWindowTextW(editOutput_, p.c_str());
            }
            break;
        }
        case kHitBuildBtn:
            StartBuild();
            break;
        case kHitAndDirBrowse:
        case kHitAndChoose: {
            std::wstring p;
            if (BrowseForFolder(hwnd_, L"Choose Android Studio or GitHub project folder", p)) {
                suppressSourceEvent_ = true;
                SetWindowTextW(editAndDir_, p.c_str());
                suppressSourceEvent_ = false;
                RefreshAndroidProjectInfo();
            }
            break;
        }
        case kHitAndOpenFolder: {
            std::wstring p = Trim(GetCtrlText(editAndDir_));
            std::wstring err;
            if (!p.empty() && !OpenShellPath(p, err)) {
                MessageBoxW(hwnd_, err.c_str(), L"Open project folder", MB_OK | MB_ICONERROR);
            }
            break;
        }
        case kHitAndOutBrowse: {
            std::wstring p;
            if (BrowseForSaveFile(hwnd_, L"Choose the APK output file", L"Android APK (*.apk)\0*.apk\0",
                                  L"apk", GetCtrlText(editAndOut_), p)) {
                SetWindowTextW(editAndOut_, p.c_str());
            }
            break;
        }
        case kHitAndBuildBtn:
            StartAndroidProjectBuild();
            break;
        case kHitJavaBrowse: {
            std::wstring p;
            if (BrowseForFolder(hwnd_, L"Existing JDK folder", p)) SetWindowTextW(editJava_, p.c_str());
            break;
        }
        case kHitSdkBrowse: {
            std::wstring p;
            if (BrowseForFolder(hwnd_, L"Existing Android SDK folder", p)) SetWindowTextW(editSdk_, p.c_str());
            break;
        }
        case kHitManagedBrowse: {
            std::wstring p;
            if (BrowseForFolder(hwnd_, L"Download missing tools to", p)) SetWindowTextW(editManaged_, p.c_str());
            break;
        }
        case kHitReadLicense:
            OpenExternalUrl(kAndroidLicenseUrl);
            break;
        case kHitAcceptLicense:
            acceptedLicense_ = !acceptedLicense_;
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;
        case kHitDownloadTools:
            ApplyToolSettings(true);
            break;
        case kHitScanPc:
            TriggerPcScan(false, false);
            break;
        case kHitUsePaths:
            ApplyToolSettings(false);
            break;
        case kHitHistoryRefresh:
            RefreshHistory();
            break;
        case kHitHistoryFolder: {
            std::wstring err;
            if (!OpenShellPath(logDir_, err)) MessageBoxW(hwnd_, err.c_str(), L"Open logs folder", MB_OK | MB_ICONERROR);
            break;
        }
        case kHitSetLowMem:
            advanced_.lowMemory = !advanced_.lowMemory;
            preferences_[L"low_memory"] = advanced_.lowMemory ? L"on" : L"off";
            PersistPreferences();
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;
        case kHitOpenLog: {
            std::wstring target = !previewPath_.empty() ? previewPath_ : lastLog_;
            std::wstring err;
            if (!target.empty() && !OpenShellPath(target, err)) {
                MessageBoxW(hwnd_, err.c_str(), L"Could not open file", MB_OK | MB_ICONERROR);
            }
            break;
        }
        case kHitCopyLog: {
            std::wstring text = GetCtrlText(richLog_);
            if (!text.empty() && CopyTextToClipboard(hwnd_, text)) {
                logHint_ = L"Copied output to the clipboard.";
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        }
        case kHitReturnLive:
            ShowLiveLog();
            break;
        case kHitTestPhone:
            TestOnPhone();
            break;
        case kHitOpenOutput: {
            std::wstring err;
            if (!lastOutput_.empty() && !OpenShellPath(lastOutput_, err)) {
                MessageBoxW(hwnd_, err.c_str(), L"Could not open output", MB_OK | MB_ICONERROR);
            }
            break;
        }
    }
}

bool BuilderWindow::HandleAccelerator(const MSG& msg) {
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if (page_ == NavPage::AndroidProject) {
            StartAndroidProjectBuild();
        } else {
            ShowPage(NavPage::Project);
            StartBuild();
        }
        return true;
    }
    return false;
}

LRESULT CALLBACK BuilderWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<BuilderWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_CREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<BuilderWindow*>(cs->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (self) return self->HandleMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT BuilderWindow::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            dpi_ = GetDpiForWindow(hwnd_);
            CreateChildControls();
            Layout();
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = Px(980.0f);
            mmi->ptMinTrackSize.y = Px(675.0f);
            return 0;
        }

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wParam);
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            UpdateEditFontsAndColors();
            Layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_SIZE:
            Layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC: {
            HWND target = reinterpret_cast<HWND>(lParam);
            HDC hdc = reinterpret_cast<HDC>(wParam);
            const Palette& c = theme_.Colors();
            if (target == richLog_) {
                SetTextColor(hdc, c.ink.ref);
                SetBkColor(hdc, c.console.ref);
                return reinterpret_cast<LRESULT>(consoleBrush_);
            }
            SetTextColor(hdc, c.ink.ref);
            SetBkColor(hdc, c.field.ref);
            return reinterpret_cast<LRESULT>(fieldBrush_);
        }

        case WM_COMMAND:
            if (reinterpret_cast<HWND>(lParam) == editSource_ && HIWORD(wParam) == EN_CHANGE && !suppressSourceEvent_) {
                UpdateSourceHint();
            } else if (reinterpret_cast<HWND>(lParam) == editAndDir_ && HIWORD(wParam) == EN_CHANGE && !suppressSourceEvent_) {
                RefreshAndroidProjectInfo();
            } else if (HIWORD(wParam) == EN_SETFOCUS || HIWORD(wParam) == EN_KILLFOCUS) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;

        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&tme);
            float x = DipsX(static_cast<short>(LOWORD(lParam)));
            float y = DipsX(static_cast<short>(HIWORD(lParam)));
            int hit = HitTest(x, y);
            if (hit != hoverId_) {
                hoverId_ = hit;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (hoverId_ != 0) {
                hoverId_ = 0;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && hoverId_ != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_LBUTTONDOWN: {
            float x = DipsX(static_cast<short>(LOWORD(lParam)));
            float y = DipsX(static_cast<short>(HIWORD(lParam)));
            pressedId_ = HitTest(x, y);
            if (pressedId_ == kHitHistoryTable && page_ == NavPage::BuildHistory) {
                float bodyTop = rHistoryTable_.top + kHistoryHeaderH;
                if (y >= bodyTop) {
                    int idx = static_cast<int>((y - bodyTop + historyScroll_) / kHistoryRowH);
                    if (idx >= 0 && idx < static_cast<int>(historyEntries_.size())) {
                        PreviewHistory(static_cast<size_t>(idx));
                    }
                }
            }
            SetFocus(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            float x = DipsX(static_cast<short>(LOWORD(lParam)));
            float y = DipsX(static_cast<short>(HIWORD(lParam)));
            int hit = HitTest(x, y);
            int down = pressedId_;
            pressedId_ = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (hit != 0 && hit == down && hit != kHitHistoryTable) {
                OnClick(hit);
            }
            return 0;
        }

        case WM_MOUSEWHEEL: {
            if (page_ == NavPage::BuildHistory && !historyEntries_.empty()) {
                POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
                ScreenToClient(hwnd_, &pt);
                float x = DipsX(pt.x);
                float y = DipsX(pt.y);
                if (x >= rHistoryTable_.left && x <= rHistoryTable_.right &&
                    y >= rHistoryTable_.top && y <= rHistoryTable_.bottom) {
                    int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                    float maxScroll = std::max(0.0f, historyEntries_.size() * kHistoryRowH -
                                                     ((rHistoryTable_.bottom - rHistoryTable_.top) - kHistoryHeaderH));
                    historyScroll_ = std::clamp(historyScroll_ - (delta / 120.0f) * kHistoryRowH, 0.0f, maxScroll);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                }
            }
            break;
        }

        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wParam);
            wchar_t pathBuf[MAX_PATH * 2]{};
            if (DragQueryFileW(drop, 0, pathBuf, _countof(pathBuf)) > 0) {
                AndroidProjectInfo ap = InspectAndroidProjectDir(pathBuf);
                if (ap.valid) {
                    suppressSourceEvent_ = true;
                    SetWindowTextW(editAndDir_, pathBuf);
                    suppressSourceEvent_ = false;
                    RefreshAndroidProjectInfo();
                    ShowPage(NavPage::AndroidProject);
                } else {
                    UseSource(pathBuf);
                    ShowPage(NavPage::Project);
                    PromptAppIcon();
                }
            }
            DragFinish(drop);
            return 0;
        }

        case WM_TIMER:
            if (wParam == kTimerOfferSetup) {
                KillTimer(hwnd_, kTimerOfferSetup);
                if (lastLog_.empty()) lastLog_ = FindLatestDesktopLog(logDir_);
                RefreshTools();
                OfferSetup();
                return 0;
            }
            if (wParam == kTimerProgress) {
                progressPhase_ += 0.025f;
                if (progressPhase_ > 1.0f) progressPhase_ = 0.0f;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_APP_LOG_LINE: {
            auto* line = reinterpret_cast<std::wstring*>(lParam);
            if (line) {
                AppendLiveLog(*line);
                delete line;
            }
            return 0;
        }

        case WM_APP_BUILD_DONE: {
            auto* payload = reinterpret_cast<BuildDonePayload*>(lParam);
            if (payload) {
                OnBuildDone(*payload);
                delete payload;
            }
            return 0;
        }

        case WM_APP_SETUP_LICENSE: {
            auto* sess = reinterpret_cast<SetupLicenseSession*>(lParam);
            OnSetupLicense(sess);
            return 0;
        }

        case WM_APP_SETUP_DONE: {
            auto* payload = reinterpret_cast<SetupDonePayload*>(lParam);
            if (payload) {
                OnSetupDone(*payload);
                delete payload;
            }
            return 0;
        }

        case WM_APP_SCAN_DONE: {
            auto* res = reinterpret_cast<ScanResult*>(lParam);
            if (res) {
                OnScanDone(*res);
                delete res;
            }
            return 0;
        }

        case WM_APP_ADB_DONE: {
            testingAdb_ = false;
            KillTimer(hwnd_, kTimerProgress);
            if (wParam == 0) {
                statusText_ = L"Installed on Android device";
                detailText_ = L"APK installed cleanly via ADB.";
            } else {
                statusText_ = L"Device test not completed";
                detailText_ = L"Connect a phone with USB debugging enabled or open the APK folder.";
            }
            Layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_CLOSE:
            if (running_ || installing_ || scanning_ || testingAdb_) {
                MessageBoxW(hwnd_, L"Keep this window open until the current operation finishes.",
                            L"Work in progress", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            Paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace san
