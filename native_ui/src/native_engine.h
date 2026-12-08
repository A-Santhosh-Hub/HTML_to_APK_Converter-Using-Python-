#pragma once

#include "backend.h"

#include <functional>
#include <string>
#include <vector>

namespace san {

using ReportCallback = std::function<void(const std::wstring& line)>;
using LicenseAskCallback = std::function<bool(const std::wstring& terms)>;

struct AdbDeviceInfo {
    std::wstring serial;
    std::wstring state; // "device", "unauthorized", "offline", etc.
    std::wstring model;
};

struct AndroidProjectInfo {
    bool valid = false;
    std::wstring rootDir;
    std::wstring moduleName = L"app";
    std::wstring packageId;
    std::wstring appName;
    bool hasGradlewBat = false;
    bool hasWrapperJar = false;
    bool hasLocalProperties = false;
    std::wstring summary;
};

std::string LoadEmbeddedResourceBytes(int resourceId);
std::wstring EnsureDefaultIconFile(const std::wstring& baseDir);

bool RunNativeToolsSetup(const SetupRequest& req,
                         const ReportCallback& report,
                         const LicenseAskCallback& askLicense,
                         std::wstring& outJavaPath,
                         std::wstring& outSdkPath,
                         bool& outCancelled,
                         std::wstring& outError);

bool InstallAdbPlatformToolsNative(const std::wstring& sdkPath,
                                   const std::wstring& javaPath,
                                   const ReportCallback& report,
                                   const LicenseAskCallback& askLicense,
                                   std::wstring& outError);

int RunNativeBuild(const BuildRequest& req,
                   const ReportCallback& report,
                   std::wstring& outApkOrProjectPath);

AndroidProjectInfo InspectAndroidProjectDir(const std::wstring& dir);
int RunNativeAndroidProjectBuild(const AndroidProjectBuildRequest& req,
                                 const ReportCallback& report,
                                 std::wstring& outApkPath,
                                 std::wstring& outDetectedPkg);

std::vector<AdbDeviceInfo> QueryAdbDevices(const std::wstring& adbPath);
bool InstallAndLaunchOnPhone(const std::wstring& adbPath,
                             const std::wstring& serial,
                             const std::wstring& apkPath,
                             const std::wstring& packageId,
                             const ReportCallback& report,
                             std::wstring& outError);

} // namespace san
