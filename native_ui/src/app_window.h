#pragma once

#include "backend.h"
#include "theme.h"

#include <deque>
#include <map>
#include <string>
#include <vector>

namespace san {

enum class NavPage {
    Project,
    AndroidProject,
    BuildTools,
    BuildHistory,
    Settings
};

struct HitTarget {
    int id = 0;
    D2D1_RECT_F rect{};
    bool handCursor = true;
};

class BuilderWindow {
public:
    BuilderWindow() = default;
    ~BuilderWindow();

    bool Create(HINSTANCE hInstance, int nCmdShow);
    HWND Hwnd() const { return hwnd_; }
    bool HandleAccelerator(const MSG& msg);

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void InitState();
    void CreateChildControls();
    void UpdateEditFontsAndColors();
    void UpdateChildVisibility();
    void Layout();
    void Paint(HDC targetDc);

    void ShowPage(NavPage page);
    void SetTheme(ThemeMode mode);
    void PersistPreferences();
    void UseSource(const std::wstring& path);
    void PromptAppIcon();
    void RefreshIconPreview();
    void ImportCustomIcon();
    void ResetDefaultIcon();
    void UpdateSourceHint();
    void UpdateExportMode();
    void RefreshTools();
    void OfferSetup();
    void PromptQuickSetup(bool buildAfterSetup);
    void TriggerPcScan(bool buildAfterIfReady, bool offerQuickSetupIfMissing);
    void OnScanDone(const ScanResult& res);
    void EnsureEnvVarsSynced(bool announce);
    void TestOnPhone();
    void RefreshHistory();
    void PreviewHistory(size_t index);
    void ShowLiveLog();
    void AppendLiveLog(const std::wstring& text);
    void ReplaceConsoleLines(const std::vector<std::wstring>& lines);
    void AppendConsoleLine(const std::wstring& line);

    void StartBuild();
    void RefreshAndroidProjectInfo();
    void StartAndroidProjectBuild();
    void OnBuildDone(const BuildDonePayload& payload);
    void ApplyToolSettings(bool install);
    void OnSetupLicense(SetupLicenseSession* session);
    void OnSetupDone(const SetupDonePayload& payload);

    void OnClick(int id);
    int HitTest(float x, float y) const;
    float DipsX(int px) const { return static_cast<float>(px) * 96.0f / static_cast<float>(dpi_); }
    int Px(float dips) const { return MulDiv(static_cast<int>(dips + 0.5f), static_cast<int>(dpi_), 96); }

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    UINT dpi_ = 96;
    ThemeResources theme_;
    D2DBackbuffer backbuffer_;
    ID2D1Bitmap* brandBitmap_ = nullptr;
    ID2D1Bitmap* iconPreviewBitmap_ = nullptr;
    std::wstring iconPreviewLoadedPath_;
    HMODULE richEditLib_ = nullptr;
    HFONT editFont_ = nullptr;
    HFONT monoFont_ = nullptr;
    HBRUSH fieldBrush_ = nullptr;
    HBRUSH consoleBrush_ = nullptr;

    std::wstring baseDir_;
    std::wstring inputDir_;
    std::wstring buildDir_;
    std::wstring outputDir_;
    std::wstring logDir_;
    std::map<std::wstring, std::wstring> preferences_;

    NavPage page_ = NavPage::Project;
    bool projectOnly_ = false;
    bool acceptedLicense_ = false;
    bool running_ = false;
    bool installing_ = false;
    bool scanning_ = false;
    bool testingAdb_ = false;
    bool autoBuildAfterSetup_ = false;
    bool autoBuildAfterScan_ = false;
    bool pendingOfferQuickSetup_ = false;
    bool envVarsSynced_ = false;
    float progressPhase_ = 0.0f;

    HardwareProfile hardware_;
    AdvancedOptions advanced_;
    DetectedTools detected_;
    SetupLicenseSession licenseSession_;

    std::wstring sourceHint_;
    std::wstring toolBadgeText_;
    std::wstring detectedToolsText_;
    std::wstring logTitle_ = L"Live output";
    std::wstring logHint_ = L"Gradle and setup messages appear here.";
    std::wstring statusText_ = L"Ready to build";
    std::wstring detailText_ = L"Choose a website folder or a single HTML file.";
    std::wstring defaultIconPath_;
    std::wstring customIconLabel_;
    std::wstring customIcoPath_;
    std::wstring lastLog_;
    std::wstring previewPath_;
    std::wstring lastOutput_;
    std::wstring lastBuiltApk_;
    std::wstring lastBuiltPackage_;
    std::wstring adbPath_;
    std::wstring androidModule_;
    std::wstring androidPkg_;
    std::wstring androidInfoLine_ = L"Choose any Android Studio or GitHub Gradle project folder.";
    bool androidValid_ = false;
    bool autoBuildAndroidAfterSetup_ = false;
    std::wstring historyInfo_ = L"Your build and setup logs will appear here.";

    std::deque<std::wstring> liveLog_;
    std::vector<HistoryEntry> historyEntries_;
    int selectedHistory_ = -1;
    float historyScroll_ = 0.0f;

    // Native child controls
    HWND editSource_ = nullptr;
    HWND editName_ = nullptr;
    HWND editPackage_ = nullptr;
    HWND editVersion_ = nullptr;
    HWND editCode_ = nullptr;
    HWND editOutput_ = nullptr;

    HWND editJava_ = nullptr;
    HWND editSdk_ = nullptr;
    HWND editManaged_ = nullptr;

    HWND editAndDir_ = nullptr;
    HWND editAndOut_ = nullptr;

    HWND richLog_ = nullptr;

    // Layout rects (in DIPs)
    D2D1_RECT_F rRail_{};
    D2D1_RECT_F rBrandLink_{};
    D2D1_RECT_F rNav_[5]{};
    D2D1_RECT_F rWave_{};
    D2D1_RECT_F rSegLight_{};
    D2D1_RECT_F rSegDark_{};
    D2D1_RECT_F rFooterLink_{};

    D2D1_RECT_F rHeader_{};
    D2D1_RECT_F rBadge_{};
    D2D1_RECT_F rLeftCard_{};
    D2D1_RECT_F rRightCard_{};

    // Project page rects
    D2D1_RECT_F rSourceBox_{};
    D2D1_RECT_F rSourceBrowse_{};
    D2D1_RECT_F rChooseFolder_{};
    D2D1_RECT_F rChooseHtml_{};
    D2D1_RECT_F rNameBox_{};
    D2D1_RECT_F rPackageBox_{};
    D2D1_RECT_F rVersionBox_{};
    D2D1_RECT_F rCodeBox_{};
    D2D1_RECT_F rIconPreview_{};
    D2D1_RECT_F rChooseIconBtn_{};
    D2D1_RECT_F rDefaultIconBtn_{};
    D2D1_RECT_F rBuildTypeDrop_{};
    D2D1_RECT_F rAdvancedBtn_{};
    D2D1_RECT_F rOutputBox_{};
    D2D1_RECT_F rOutputBrowse_{};
    D2D1_RECT_F rBuildBtn_{};

    // Android project page rects
    D2D1_RECT_F rAndDirBox_{};
    D2D1_RECT_F rAndDirBrowse_{};
    D2D1_RECT_F rAndChooseBtn_{};
    D2D1_RECT_F rAndOpenFolderBtn_{};
    D2D1_RECT_F rAndInfoCard_{};
    D2D1_RECT_F rAndOutBox_{};
    D2D1_RECT_F rAndOutBrowse_{};
    D2D1_RECT_F rAndBuildBtn_{};

    // Tools page rects
    float yToolsSub_ = 0.0f;
    float yToolsHint_ = 0.0f;
    float yToolsEnv_ = 0.0f;
    float yToolsDiv_ = 0.0f;
    float yToolsAutoHdr_ = 0.0f;
    D2D1_RECT_F rJavaBox_{};
    D2D1_RECT_F rJavaBrowse_{};
    D2D1_RECT_F rSdkBox_{};
    D2D1_RECT_F rSdkBrowse_{};
    D2D1_RECT_F rManagedBox_{};
    D2D1_RECT_F rManagedBrowse_{};
    D2D1_RECT_F rReadLicense_{};
    D2D1_RECT_F rAcceptLicense_{};
    D2D1_RECT_F rDownloadTools_{};
    D2D1_RECT_F rScanPc_{};
    D2D1_RECT_F rUsePaths_{};

    // History page rects
    D2D1_RECT_F rHistoryTable_{};
    D2D1_RECT_F rHistoryRefresh_{};
    D2D1_RECT_F rHistoryFolder_{};

    // Settings page rects
    D2D1_RECT_F rSetLight_{};
    D2D1_RECT_F rSetDark_{};
    D2D1_RECT_F rSetLowMem_{};

    // Output panel rects
    D2D1_RECT_F rOpenLog_{};
    D2D1_RECT_F rCopyLog_{};
    D2D1_RECT_F rWell_{};
    D2D1_RECT_F rReturnLive_{};
    D2D1_RECT_F rConsoleBox_{};
    D2D1_RECT_F rStatusCard_{};
    D2D1_RECT_F rTestPhone_{};
    D2D1_RECT_F rOpenOutput_{};
    D2D1_RECT_F rProgressBar_{};

    std::vector<HitTarget> hitTargets_;
    int hoverId_ = 0;
    int pressedId_ = 0;
    bool suppressSourceEvent_ = false;
};

} // namespace san
