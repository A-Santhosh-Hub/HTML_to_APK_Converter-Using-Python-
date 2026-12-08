#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace san {

inline constexpr wchar_t kBuilderVersion[] = L"5.1";
inline constexpr wchar_t kAppTitle[] = L"HTML to APK Builder";
inline constexpr wchar_t kPortfolioUrl[] = L"https://a-santhosh-hub.github.io/in/";
inline constexpr wchar_t kAndroidLicenseUrl[] = L"https://developer.android.com/studio#command-tools";
inline constexpr int kCompileSdk = 34;
inline constexpr wchar_t kBuildTools[] = L"34.0.0";

// Custom window messages posted from background worker threads to the main HWND.
inline constexpr UINT WM_APP_LOG_LINE = WM_APP + 101;
inline constexpr UINT WM_APP_BUILD_DONE = WM_APP + 102;
inline constexpr UINT WM_APP_SETUP_LICENSE = WM_APP + 103;
inline constexpr UINT WM_APP_SETUP_DONE = WM_APP + 104;
inline constexpr UINT WM_APP_HERO_READY = WM_APP + 105;
inline constexpr UINT WM_APP_SCAN_DONE = WM_APP + 106;
inline constexpr UINT WM_APP_ADB_DONE = WM_APP + 107;

struct HardwareProfile {
    uint64_t totalRamMb = 0;
    uint32_t cpuCores = 0;
    bool lowSpec = true;
};

struct ScanResult {
    std::wstring javaPath;
    std::wstring sdkPath;
};

struct AdvancedOptions {
    std::wstring entry;
    std::wstring icon;
    std::wstring orientation = L"auto";
    std::wstring permissions = L"auto";
    bool offline = false;
    bool spa = false;
    bool lowMemory = true;
};

struct DetectedTools {
    std::wstring javaPath;
    std::wstring sdkPath;
    bool HasJava() const { return !javaPath.empty(); }
    bool HasSdk() const { return !sdkPath.empty(); }
    bool Ready() const { return HasJava() && HasSdk(); }
};

struct HistoryEntry {
    std::wstring path;
    std::wstring filename;
    std::wstring started;
    std::wstring kind;
    std::wstring result;
};

struct BuildRequest {
    std::wstring baseDir;
    std::wstring logDir;
    std::wstring source;
    std::wstring name;
    std::wstring packageId;
    std::wstring versionName;
    std::wstring versionCode;
    std::wstring outputApk;
    std::wstring javaHome;
    std::wstring androidSdk;
    AdvancedOptions advanced;
    bool projectOnly = false;
};

struct AndroidProjectBuildRequest {
    std::wstring baseDir;
    std::wstring logDir;
    std::wstring projectDir;
    std::wstring moduleName = L"app";
    std::wstring packageId;
    std::wstring outputApk;
    std::wstring javaHome;
    std::wstring androidSdk;
    bool lowMemory = true;
};

struct BuildDonePayload {
    int exitCode = 1;
    std::wstring logFile;
    std::wstring outputPath;
    std::wstring packageId;
    bool projectOnly = false;
};

struct SetupRequest {
    std::wstring baseDir;
    std::wstring logDir;
    std::wstring destination;
    std::wstring javaOverride;
    std::wstring sdkOverride;
};

struct SetupDonePayload {
    bool ok = false;
    std::wstring destination;
    std::wstring javaPath;
    std::wstring sdkPath;
    std::wstring logFile;
    std::wstring error;
};

struct SetupLicenseSession {
    HANDLE responseEvent = nullptr;
    bool accepted = false;
    std::wstring terms;
};

std::wstring Utf8ToWide(const std::string& utf8);
std::string WideToUtf8(const std::wstring& wide);
std::vector<uint8_t> Base64Decode(const std::string& b64);

std::wstring JoinPath(const std::wstring& a, const std::wstring& b);
std::wstring ParentDir(const std::wstring& path);
std::wstring FileStem(const std::wstring& path);
std::wstring FileNameOnly(const std::wstring& path);
std::wstring NormalizeSlashes(std::wstring path);
std::wstring Trim(const std::wstring& s);
bool FileExists(const std::wstring& path);
bool DirExists(const std::wstring& path);
bool NonEmptyFileExists(const std::wstring& path);
bool EnsureDirectoryTree(const std::wstring& path);
bool IsDirWritable(const std::wstring& path);
std::wstring DefaultUserDataDir();

std::wstring FindBaseDir();
std::wstring PreferencesFilePath();
std::map<std::wstring, std::wstring> ReadPreferences();
bool SavePreferences(const std::map<std::wstring, std::wstring>& prefs, std::wstring& errOut);

DetectedTools DetectTools(const std::map<std::wstring, std::wstring>& prefs, const std::wstring& baseDir);
HardwareProfile DetectHardwareProfile();
void StartDeepToolScanThread(HWND notifyHwnd, const std::wstring& baseDir, const std::map<std::wstring, std::wstring>& prefs);
bool SyncUserEnvironmentVariables(const std::wstring& javaHome, const std::wstring& androidSdk, std::wstring& errOut);
bool AreUserEnvVarsSynced(const std::wstring& javaHome, const std::wstring& androidSdk);
bool VerifyBuiltApk(const std::wstring& apkPath, std::wstring& summaryOut);
std::wstring FindAdbExecutable(const std::wstring& sdkPath);
void StartAdbInstallThread(HWND notifyHwnd, const std::wstring& adbPath, const std::wstring& apkPath);

std::wstring IconCacheDir();
bool ConvertAnyImageToAppIcon(const std::wstring& sourceImagePath,
                              const std::wstring& outPng512Path,
                              const std::wstring& outIcoPath,
                              std::wstring& errOut);
std::wstring ExtractHtmlTitle(const std::wstring& htmlPath);
std::wstring Slugify(const std::wstring& text);
std::wstring DefaultPackage(const std::wstring& appName);
bool ValidatePackage(const std::wstring& pkg);

std::vector<HistoryEntry> ScanBuildHistory(const std::wstring& logDir);
std::wstring FindLatestDesktopLog(const std::wstring& logDir);
std::wstring ReadLogPreview(const std::wstring& path, size_t limitBytes = 256 * 1024);
std::wstring HistoryResult(const std::wstring& content);

std::wstring FindPythonExecutable();

void StartBuildThread(HWND notifyHwnd, const BuildRequest& req);
void StartAndroidProjectBuildThread(HWND notifyHwnd, const AndroidProjectBuildRequest& req);
void StartSetupThread(HWND notifyHwnd, const SetupRequest& req, SetupLicenseSession* licenseSession);

bool BrowseForFolder(HWND owner, const wchar_t* title, std::wstring& outPath);
bool BrowseForOpenFile(HWND owner, const wchar_t* title, const wchar_t* filter, std::wstring& outPath);
bool BrowseForSaveFile(HWND owner, const wchar_t* title, const wchar_t* filter,
                       const wchar_t* defaultExt, const std::wstring& initialPath, std::wstring& outPath);

bool OpenShellPath(const std::wstring& path, std::wstring& errOut);
void OpenExternalUrl(const std::wstring& url);
bool CopyTextToClipboard(HWND owner, const std::wstring& text);

} // namespace san
