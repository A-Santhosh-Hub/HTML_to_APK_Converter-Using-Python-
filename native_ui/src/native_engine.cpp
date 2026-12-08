#include "native_engine.h"
#include "../res/resource.h"

#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace san {

namespace {

constexpr wchar_t kUserAgent[] = L"HTML-to-APK/1.0";
constexpr wchar_t kSdkToolsUrl[] = L"https://dl.google.com/android/repository/commandlinetools-win-15859902_latest.zip";
constexpr char kSdkToolsSha256[] = "90ae805d20434428bffcb699c290860f19bb5f66a67e6b330067e3de801fb04a";

const char* kBridgeJs = R"JS(
(function () {
  'use strict';
  if (window.top !== window || !window.AndroidNative || window.Android) return;

  var maxBytes = 16 * 1024 * 1024;
  function send(action, data, name, mime) {
    window.AndroidNative.postMessage(JSON.stringify({
      action: action, data: String(data), name: name, mime: mime
    }));
  }

  function fetchDownload(url, name) {
    return fetch(url)
      .then(function (response) { return response.blob(); })
      .then(function (blob) {
        if (blob.size > maxBytes) {
          Android.showToast('The file is too large');
          return;
        }
        var reader = new FileReader();
        reader.onload = function () {
          send('base64', reader.result, name, blob.type);
        };
        reader.onerror = function () { Android.showToast('Could not read the download'); };
        reader.readAsDataURL(blob);
      })
      .catch(function () { Android.showToast('Download failed'); });
  }

  window.Android = {
    downloadBase64: function (data, name, mime) {
      if (/^data:/i.test(data)) {
        var header = data.split(',', 1)[0];
        if (!/;base64$/i.test(header)) return fetchDownload(data, name);
        if (!mime) mime = header.slice(5).split(';', 1)[0];
      }
      send('base64', data, name, mime);
    },
    downloadText: function (data, name, mime) { send('text', data, name, mime); },
    openPreview: function (html) { send('preview', html); },
    showToast: function (message) { send('toast', message); },
    fetchDownload: fetchDownload
  };

  var originalOpen = window.open;
  window.open = function (url, target, features) {
    if (!url || url === 'about:blank') {
      var captured = '';
      return {
        document: {
          write: function (html) { captured += html; },
          writeln: function (html) { captured += html + '\n'; },
          close: function () { Android.openPreview(captured); }
        },
        close: function () {}
      };
    }
    if (String(url).indexOf('blob:') === 0) {
      fetch(url).then(function (response) { return response.text(); })
        .then(function (html) { Android.openPreview(html); })
        .catch(function () { Android.showToast('Could not open preview'); });
      return null;
    }
    return originalOpen.call(window, url, target, features);
  };

  document.addEventListener('click', function (event) {
    var target = event.target;
    var node = target.closest && target.closest('a[download]');
    if (!node || !/^(blob:|data:)/i.test(node.href)) return;
    event.preventDefault();
    fetchDownload(node.href, node.getAttribute('download') || 'download');
  }, true);

  var origAnchorClick = HTMLAnchorElement.prototype.click;
  HTMLAnchorElement.prototype.click = function () {
    if (!this.isConnected && this.hasAttribute('download') && /^(blob:|data:)/i.test(this.href || '')) {
      fetchDownload(this.href, this.getAttribute('download') || 'download');
      return;
    }
    return origAnchorClick.apply(this, arguments);
  };
})();
)JS";

std::wstring LowerStr(std::wstring s) {
    for (wchar_t& ch : s) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return s;
}

std::string LowerAsciiStr(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    return s;
}

std::wstring QuoteWinArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t bs = 0;
        while (i < arg.size() && arg[i] == L'\\') { ++bs; ++i; }
        if (i == arg.size()) { out.append(bs * 2, L'\\'); break; }
        if (arg[i] == L'\"') { out.append(bs * 2 + 1, L'\\'); out.push_back(L'\"'); }
        else { out.append(bs, L'\\'); out.push_back(arg[i]); }
    }
    out.push_back(L'\"');
    return out;
}

std::wstring NativeEnv(const wchar_t* name) {
    DWORD len = GetEnvironmentVariableW(name, nullptr, 0);
    if (len == 0) return L"";
    std::wstring out(len, L'\0');
    DWORD w = GetEnvironmentVariableW(name, out.data(), len);
    if (w == 0) return L"";
    out.resize(w);
    return out;
}

std::vector<wchar_t> MakeEnvBlock(const std::wstring& javaHome, const std::wstring& androidSdk,
                                  const std::wstring& extraJavaToolOpts = L"") {
    std::map<std::wstring, std::wstring, bool(*)(const std::wstring&, const std::wstring&)> env(
        [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });

    LPWCH raw = GetEnvironmentStringsW();
    if (raw) {
        const wchar_t* p = raw;
        while (*p) {
            std::wstring entry(p);
            p += entry.size() + 1;
            size_t eq = entry.find(L'=', 1);
            if (eq != std::wstring::npos) env[entry.substr(0, eq)] = entry.substr(eq + 1);
        }
        FreeEnvironmentStringsW(raw);
    }

    if (!javaHome.empty()) env[L"JAVA_HOME"] = javaHome;
    if (!androidSdk.empty()) {
        env[L"ANDROID_HOME"] = androidSdk;
        env[L"ANDROID_SDK_ROOT"] = androidSdk;
    }
    if (!extraJavaToolOpts.empty()) {
        auto it = env.find(L"JAVA_TOOL_OPTIONS");
        std::wstring cur = (it != env.end()) ? it->second : L"";
        if (cur.find(extraJavaToolOpts) == std::wstring::npos) {
            env[L"JAVA_TOOL_OPTIONS"] = cur.empty() ? extraJavaToolOpts : (cur + L" " + extraJavaToolOpts);
        }
    }

    std::vector<wchar_t> block;
    for (const auto& [k, v] : env) {
        std::wstring line = k + L"=" + v;
        block.insert(block.end(), line.begin(), line.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

std::wstring MakeTempStageDir(const std::wstring& parent, const wchar_t* prefix) {
    EnsureDirectoryTree(parent);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    wchar_t name[96]{};
    swprintf_s(name, L"%s%04u%02u%02u_%02u%02u%02u_%05lu",
               prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
               static_cast<unsigned long>(qpc.LowPart % 100000UL));
    std::wstring path = JoinPath(parent, name);
    EnsureDirectoryTree(path);
    return path;
}

void DeleteDirectoryRecursive(const std::wstring& dir) {
    if (!DirExists(dir)) return;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring child = JoinPath(dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                DeleteDirectoryRecursive(child);
            } else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryW(dir.c_str());
}

bool WriteBytesToFile(const std::wstring& path, const void* data, size_t size) {
    EnsureDirectoryTree(ParentDir(path));
    std::ofstream out(path, std::ios::binary | std::ios::out);
    if (!out.is_open()) return false;
    if (size > 0) out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    return out.good();
}

bool WriteTextToFile(const std::wstring& path, const std::string& text) {
    return WriteBytesToFile(path, text.data(), text.size());
}

std::string ReadWholeFileBytes(const std::wstring& path) {
    std::ifstream in(path, std::ios::binary | std::ios::in);
    if (!in.is_open()) return "";
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// ─────────────────────────────────────────────────────────────────────────────
// WinHTTP + BCrypt SHA-256 Downloader
// ─────────────────────────────────────────────────────────────────────────────
class Sha256Hasher {
public:
    Sha256Hasher() = default;
    ~Sha256Hasher() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    bool Init() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
        DWORD objLen = 0, dataLen = 0;
        if (BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &dataLen, 0) != 0) {
            return false;
        }
        obj_.resize(objLen);
        return BCryptCreateHash(alg_, &hash_, obj_.data(), objLen, nullptr, 0, 0) == 0;
    }
    bool Update(const void* data, size_t len) {
        return hash_ && BCryptHashData(hash_, const_cast<PUCHAR>(reinterpret_cast<const UCHAR*>(data)),
                                       static_cast<ULONG>(len), 0) == 0;
    }
    std::string FinishHex() {
        UCHAR digest[32]{};
        if (!hash_ || BCryptFinishHash(hash_, digest, sizeof(digest), 0) != 0) return "";
        static const char hex[] = "0123456789abcdef";
        std::string out;
        out.reserve(64);
        for (UCHAR b : digest) {
            out.push_back(hex[(b >> 4) & 0xF]);
            out.push_back(hex[b & 0xF]);
        }
        return out;
    }
private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<UCHAR> obj_;
};

bool HttpGetStream(const std::wstring& url,
                   const wchar_t* acceptHeader,
                   const std::function<bool(const void*, size_t)>& onChunk,
                   std::wstring& errOut) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = _countof(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = _countof(path);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        errOut = L"Invalid HTTPS URL.";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(kUserAgent, 4 /* WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY */,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        hSession = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSession) { errOut = L"WinHttpOpen failed."; return false; }

    WinHttpSetTimeouts(hSession, 20000, 30000, 60000, 120000);
    HINTERNET hConn = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConn) {
        WinHttpCloseHandle(hSession);
        errOut = L"Could not connect to download host.";
        return false;
    }

    const wchar_t* acceptTypes[] = {acceptHeader ? acceptHeader : L"*/*", nullptr};
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                        acceptTypes, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSession);
        errOut = L"Could not create HTTPS request.";
        return false;
    }

    DWORD redirPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redirPolicy, sizeof(redirPolicy));

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0;
        DWORD sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        if (status >= 200 && status < 300) {
            std::vector<uint8_t> buf(256 * 1024);
            ok = true;
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hReq, &avail)) { ok = false; break; }
                if (avail == 0) break;
                DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(buf.size()));
                DWORD read = 0;
                if (!WinHttpReadData(hReq, buf.data(), toRead, &read)) { ok = false; break; }
                if (read == 0) break;
                if (!onChunk(buf.data(), read)) { ok = false; break; }
            }
            if (!ok && errOut.empty()) errOut = L"Interrupted while downloading.";
        } else {
            errOut = L"HTTP request returned status " + std::to_wstring(status) + L".";
        }
    } else {
        errOut = L"Network request failed. Check internet connection.";
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSession);
    return ok;
}

bool VerifyFileSha256(const std::wstring& path, const std::string& expectedHex) {
    std::ifstream in(path, std::ios::binary | std::ios::in);
    if (!in.is_open()) return false;
    Sha256Hasher hasher;
    if (!hasher.Init()) return false;
    std::vector<uint8_t> buf(256 * 1024);
    while (in) {
        in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        std::streamsize got = in.gcount();
        if (got > 0 && !hasher.Update(buf.data(), static_cast<size_t>(got))) return false;
    }
    return LowerAsciiStr(hasher.FinishHex()) == LowerAsciiStr(expectedHex);
}

bool DownloadCheckedNative(const std::wstring& url,
                           const std::string& expectedSha256,
                           const std::wstring& targetPath,
                           const std::wstring& label,
                           const ReportCallback& report,
                           std::wstring& errOut) {
    if (expectedSha256.size() != 64) {
        errOut = L"Publisher did not provide a valid SHA-256 for " + label + L".";
        return false;
    }

    for (int attempt = 1; attempt <= 3; ++attempt) {
        Sha256Hasher hasher;
        if (!hasher.Init()) {
            errOut = L"Could not initialize SHA-256 verifier.";
            return false;
        }

        EnsureDirectoryTree(ParentDir(targetPath));
        std::ofstream out(targetPath, std::ios::binary | std::ios::out);
        if (!out.is_open()) {
            errOut = L"Could not create download file: " + targetPath;
            return false;
        }

        if (attempt == 1) {
            report(L"Downloading " + label + L"...\n");
        } else {
            report(L"Retrying download (" + std::to_wstring(attempt) + L"/3) for " + label + L"...\n");
        }
        uint64_t received = 0;
        uint64_t nextUpdate = 20ULL * 1024 * 1024;
        bool writeFailed = false;
        std::wstring attemptErr;
        bool ok = HttpGetStream(url, L"*/*", [&](const void* data, size_t len) -> bool {
            if (!hasher.Update(data, len)) return false;
            out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
            if (!out.good()) { writeFailed = true; return false; }
            received += len;
            if (received >= nextUpdate) {
                report(L"Downloaded " + std::to_wstring(received / (1024 * 1024)) + L" MiB of " + label + L".\n");
                nextUpdate += 20ULL * 1024 * 1024;
            }
            return true;
        }, attemptErr);
        out.close();

        if (!ok) {
            DeleteFileW(targetPath.c_str());
            if (writeFailed) {
                errOut = L"Disk write error while downloading " + label + L".";
                return false;
            }
            errOut = attemptErr;
            if (attempt < 3) { Sleep(1200); continue; }
            return false;
        }

        std::string actual = LowerAsciiStr(hasher.FinishHex());
        std::string expected = LowerAsciiStr(expectedSha256);
        if (actual != expected) {
            DeleteFileW(targetPath.c_str());
            errOut = L"SHA-256 verification failed for " + label + L".";
            if (attempt < 3) { Sleep(1200); continue; }
            return false;
        }
        report(L"Verified SHA-256 for " + label + L".\n");
        return true;
    }
    return false;
}

std::wstring EnsureGradle82DistCache(const ReportCallback& report) {
    static constexpr wchar_t kGradleUrl[] = L"https://services.gradle.org/distributions/gradle-8.2-bin.zip";
    static constexpr char kGradleSha256[] = "38f66cd6eef217b4c35855bb11ea4e9fbc53594ccccb5fb82dfd317ef8c2c5a3";

    std::wstring cacheDir = JoinPath(DefaultUserDataDir(), L"gradle-cache");
    std::wstring cacheZip = JoinPath(cacheDir, L"gradle-8.2-bin.zip");
    if (NonEmptyFileExists(cacheZip) && VerifyFileSha256(cacheZip, kGradleSha256)) {
        return cacheZip;
    }

    EnsureDirectoryTree(cacheDir);
    std::wstring tmpZip = cacheZip + L".tmp";
    std::wstring err;
    if (DownloadCheckedNative(kGradleUrl, kGradleSha256, tmpZip, L"Gradle 8.2 distribution", report, err)) {
        if (MoveFileExW(tmpZip.c_str(), cacheZip.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            return cacheZip;
        }
        DeleteFileW(tmpZip.c_str());
    }
    return L"";
}

std::string MakeGradleWrapperPropsText(const std::wstring& cachedZipPath) {
    std::string distLine;
    if (!cachedZipPath.empty() && FileExists(cachedZipPath)) {
        std::string utf8 = WideToUtf8(NormalizeSlashes(cachedZipPath));
        std::string esc;
        esc.reserve(utf8.size() + 16);
        for (char ch : utf8) {
            if (ch == '\\') esc.push_back('/');
            else if (ch == ':') esc += "\\:";
            else esc.push_back(ch);
        }
        if (!esc.empty() && esc[0] != '/') esc = "/" + esc;
        distLine = "distributionUrl=file\\://" + esc + "\n";
    } else {
        distLine = "distributionUrl=https\\://services.gradle.org/distributions/gradle-8.2-bin.zip\n";
    }
    return "distributionBase=GRADLE_USER_HOME\ndistributionPath=wrapper/dists\n" +
           distLine +
           "distributionSha256Sum=38f66cd6eef217b4c35855bb11ea4e9fbc53594ccccb5fb82dfd317ef8c2c5a3\n"
           "networkTimeout=120000\n"
           "zipStoreBase=GRADLE_USER_HOME\nzipStorePath=wrapper/dists\n";
}

bool ExtractArchiveNative(const std::wstring& archivePath, const std::wstring& targetDir, std::wstring& errOut) {
    EnsureDirectoryTree(targetDir);
    auto runCmd = [](std::wstring cmd) -> int {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            return -1;
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD code = 1;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return static_cast<int>(code);
    };

    std::wstring tarExe = JoinPath(NativeEnv(L"WINDIR"), L"System32\\tar.exe");
    int rc = -1;
    if (FileExists(tarExe)) {
        rc = runCmd(QuoteWinArg(tarExe) + L" -xf " + QuoteWinArg(archivePath) + L" -C " + QuoteWinArg(targetDir));
    }
    if (rc != 0) {
        std::wstring psCmd = L"powershell.exe -NoProfile -NonInteractive -Command \"Expand-Archive -Force -LiteralPath '" +
                             archivePath + L"' -DestinationPath '" + targetDir + L"'\"";
        rc = runCmd(psCmd);
    }
    if (rc != 0) {
        errOut = L"Could not extract downloaded archive: " + FileNameOnly(archivePath);
        return false;
    }
    return true;
}

bool MoveDirWithRetries(const std::wstring& src, const std::wstring& dst) {
    for (int i = 0; i < 6; ++i) {
        if (MoveFileW(src.c_str(), dst.c_str())) return true;
        Sleep(250);
    }
    return false;
}

bool FetchTemurin17Package(std::wstring& outUrl, std::string& outSha256, std::wstring& errOut) {
    const std::wstring api = L"https://api.adoptium.net/v3/assets/latest/17/hotspot?architecture=x64&image_type=jdk&os=windows&vendor=eclipse";
    std::string json;
    if (!HttpGetStream(api, L"application/json", [&](const void* d, size_t n) {
        json.append(reinterpret_cast<const char*>(d), n);
        return json.size() < 2 * 1024 * 1024;
    }, errOut)) {
        return false;
    }

    // Scope extraction specifically to the "package": { ... } JSON object (which holds the .zip, not the .msi "installer").
    std::string searchScope = json;
    size_t pkgPos = json.find("\"package\"");
    if (pkgPos != std::string::npos) {
        size_t braceOpen = json.find('{', pkgPos);
        if (braceOpen != std::string::npos) {
            int depth = 0;
            size_t braceClose = std::string::npos;
            for (size_t i = braceOpen; i < json.size(); ++i) {
                if (json[i] == '{') ++depth;
                else if (json[i] == '}' && --depth == 0) { braceClose = i; break; }
            }
            if (braceClose != std::string::npos) {
                searchScope = json.substr(braceOpen, braceClose - braceOpen + 1);
            }
        }
    }

    std::regex linkRe("\"link\"\\s*:\\s*\"(https://[^\"]+\\.zip)\"");
    std::regex sumRe("\"checksum\"\\s*:\\s*\"([a-fA-F0-9]{64})\"");
    std::smatch mLink, mSum;
    if (!std::regex_search(searchScope, mLink, linkRe) || !std::regex_search(searchScope, mSum, sumRe)) {
        errOut = L"Eclipse Adoptium did not return a valid Java 17 .zip package for Windows x64.";
        return false;
    }
    outUrl = Utf8ToWide(mLink[1].str());
    outSha256 = mSum[1].str();
    return true;
}

bool ValidJdk17Dir(const std::wstring& home) {
    if (!FileExists(JoinPath(home, L"bin\\java.exe")) || !FileExists(JoinPath(home, L"bin\\javac.exe"))) return false;
    std::string rel = ReadWholeFileBytes(JoinPath(home, L"release"));
    return rel.find("JAVA_VERSION=\"17") != std::string::npos ||
           rel.find("JAVA_VERSION=\"18") != std::string::npos ||
           rel.find("JAVA_VERSION=\"19") != std::string::npos;
}

bool ValidSdk34Dir(const std::wstring& sdk) {
    return NonEmptyFileExists(JoinPath(sdk, L"platforms\\android-34\\android.jar")) &&
           NonEmptyFileExists(JoinPath(sdk, L"build-tools\\34.0.0\\aapt2.exe")) &&
           NonEmptyFileExists(JoinPath(sdk, L"build-tools\\34.0.0\\apksigner.bat"));
}

bool RunSdkManagerPackages(const std::wstring& managerBat,
                          const std::wstring& sdkDir,
                          const std::wstring& javaDir,
                          const std::vector<std::wstring>& packages,
                          const ReportCallback& report,
                          const LicenseAskCallback& askLicense,
                          bool& outCancelled,
                          std::wstring& errOut) {
    outCancelled = false;
    std::wstring cmd = L"cmd.exe /d /c .\\sdkmanager.bat --sdk_root=" + QuoteWinArg(sdkDir) + L" --install";
    for (const auto& pkg : packages) {
        cmd += L" " + QuoteWinArg(pkg);
    }

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE outR = nullptr, outW = nullptr, inR = nullptr, inW = nullptr;
    if (!CreatePipe(&outR, &outW, &sa, 0) || !CreatePipe(&inR, &inW, &sa, 0)) {
        if (outR) CloseHandle(outR);
        if (outW) CloseHandle(outW);
        if (inR) CloseHandle(inR);
        if (inW) CloseHandle(inW);
        errOut = L"Could not create pipes for SDK Manager.";
        return false;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inR;
    si.hStdOutput = outW;
    si.hStdError = outW;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> env = MakeEnvBlock(javaDir, sdkDir, L"-Dfile.encoding=UTF-8");
    std::wstring workDir = ParentDir(managerBat);
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                             env.data(), workDir.c_str(), &si, &pi);
    CloseHandle(outW);
    CloseHandle(inR);
    if (!ok) {
        CloseHandle(outR);
        CloseHandle(inW);
        errOut = L"Could not start sdkmanager.bat.";
        return false;
    }

    report(L"Installing Android platform, build-tools, and ADB (platform-tools)...\n");

    std::string pending;
    std::vector<std::string> licenseLines;
    bool readingLicense = false;
    std::regex licHdr("\\bLicense\\s+[\\w]+(?:-[\\w]+)+:", std::regex::icase);
    std::regex licPrompt("Accept\\?\\s*\\(y/N\\)\\s*:?(\\s|$)", std::regex::icase);

    auto processLine = [&](std::string line) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) {
            line.pop_back();
        }
        size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
        line = line.substr(start);
        if (line.empty()) {
            if (readingLicense) licenseLines.emplace_back("");
            return;
        }
        if (std::regex_search(line, licHdr)) {
            readingLicense = true;
            licenseLines.clear();
        }
        if (std::regex_search(line, licPrompt)) {
            if (licenseLines.empty()) {
                outCancelled = true;
                errOut = L"SDK Manager requested license approval without displaying terms.";
                const char* n = "n\n";
                DWORD wr = 0;
                WriteFile(inW, n, 2, &wr, nullptr);
                return;
            }
            report(L"Android SDK Manager is waiting for license approval.\n");
            std::string joined;
            for (size_t i = 0; i < licenseLines.size(); ++i) {
                if (i > 0) joined.push_back('\n');
                joined += licenseLines[i];
            }
            bool accepted = askLicense(Utf8ToWide(joined));
            const char* ans = accepted ? "y\n" : "n\n";
            DWORD wr = 0;
            WriteFile(inW, ans, 2, &wr, nullptr);
            if (!accepted) {
                outCancelled = true;
                errOut = L"SDK installation cancelled because the license was declined.";
            } else {
                report(L"Android SDK license accepted.\n");
            }
            licenseLines.clear();
            readingLicense = false;
        } else if (readingLicense) {
            licenseLines.push_back(line);
        } else {
            report(Utf8ToWide(line) + L"\n");
        }
    };

    char buf[4096];
    DWORD br = 0;
    while (ReadFile(outR, buf, sizeof(buf), &br, nullptr) && br > 0) {
        pending.append(buf, br);
        for (;;) {
            size_t nl = pending.find_first_of("\r\n");
            if (nl == std::string::npos) break;
            processLine(pending.substr(0, nl));
            size_t next = nl + 1;
            while (next < pending.size() && (pending[next] == '\r' || pending[next] == '\n')) ++next;
            pending.erase(0, next);
        }
        if (std::regex_search(pending, licPrompt)) {
            processLine(pending);
            pending.clear();
        }
    }
    if (!pending.empty()) processLine(pending);

    CloseHandle(outR);
    CloseHandle(inW);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (outCancelled) return false;
    if (exitCode != 0) {
        errOut = L"Android SDK Manager did not finish installing the required packages.";
        return false;
    }
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Native Web Project Discovery & Android Generator Helpers
// ─────────────────────────────────────────────────────────────────────────────
bool IsSupportedWebExtension(const std::wstring& filename) {
    static const std::set<std::wstring> kExts = {
        L".html", L".htm", L".css", L".js", L".mjs", L".json", L".webmanifest", L".wasm",
        L".svg", L".png", L".jpg", L".jpeg", L".gif", L".webp", L".avif", L".ico", L".bmp",
        L".woff", L".woff2", L".ttf", L".otf",
        L".mp3", L".wav", L".ogg", L".oga", L".m4a", L".mp4", L".m4v", L".webm", L".ogv", L".vtt",
        L".txt", L".csv", L".pdf", L".xml"
    };
    size_t dot = filename.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    return kExts.count(LowerStr(filename.substr(dot))) > 0;
}

bool IsSkippedFile(const std::wstring& filename) {
    std::wstring low = LowerStr(filename);
    return low == L"package.json" || low == L"package-lock.json" ||
           low == L"composer.json" || low == L"composer.lock";
}

bool IsSkippedDir(const std::wstring& dirname) {
    std::wstring low = LowerStr(dirname);
    return low == L"node_modules" || low == L"__pycache__";
}

struct WebProjectData {
    std::wstring root;
    std::wstring entryRel; // forward slashes
    std::vector<std::wstring> assetsRel; // forward slashes
};

bool DiscoverWebProjectNative(const std::wstring& inputPath,
                              const std::wstring& entryOverride,
                              const std::wstring& buildDir,
                              WebProjectData& out,
                              std::wstring& errOut) {
    std::wstring normBuild = LowerStr(NormalizeSlashes(buildDir));
    std::wstring normInput = LowerStr(NormalizeSlashes(inputPath));
    if (normInput == normBuild || normInput.rfind(normBuild + L"\\", 0) == 0) {
        errOut = L"Choose input outside the generated Android project.";
        return false;
    }

    if (FileExists(inputPath)) {
        if (!entryOverride.empty()) {
            errOut = L"Start page override requires a website folder, not a single HTML file.";
            return false;
        }
        std::wstring name = FileNameOnly(inputPath);
        std::wstring low = LowerStr(name);
        if (name.empty() || name[0] == L'.' ||
            (low.rfind(L".html") != low.size() - 5 && low.rfind(L".htm") != low.size() - 4)) {
            errOut = L"Choose a visible .html or .htm file.";
            return false;
        }
        out.root = ParentDir(inputPath);
        out.entryRel = name;
        out.assetsRel = {name};
        return true;
    }

    if (!DirExists(inputPath)) {
        errOut = L"Website input does not exist: " + inputPath;
        return false;
    }
    if (normBuild == normInput || normBuild.rfind(normInput + L"\\", 0) == 0) {
        errOut = L"Choose a website folder separate from the generated Android project.";
        return false;
    }

    std::wstring entry = entryOverride.empty() ? L"index.html" : entryOverride;
    std::replace(entry.begin(), entry.end(), L'\\', L'/');
    if (entry.front() == L'/' || entry.find(L':') != std::wstring::npos || entry.find(L"..") != std::wstring::npos) {
        errOut = L"Start page must be an HTML path relative to the website folder.";
        return false;
    }

    out.root = inputPath;
    out.entryRel = entry;
    out.assetsRel.clear();

    std::set<std::wstring> casefoldSeen;
    bool entryFound = false;

    std::function<bool(const std::wstring&, const std::wstring&)> walk =
        [&](const std::wstring& absDir, const std::wstring& relPrefix) -> bool {
        std::vector<std::wstring> subdirs;
        std::vector<std::wstring> files;
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(JoinPath(absDir, L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return true;
        do {
            std::wstring name = fd.cFileName;
            if (name == L"." || name == L".." || name.empty() || name[0] == L'.') continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (!IsSkippedDir(name)) subdirs.push_back(name);
            } else {
                if (!IsSkippedFile(name) && IsSupportedWebExtension(name)) files.push_back(name);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);

        std::sort(files.begin(), files.end());
        for (const auto& f : files) {
            std::wstring rel = relPrefix.empty() ? f : (relPrefix + L"/" + f);
            std::wstring folded = LowerStr(rel);
            if (!casefoldSeen.insert(folded).second) {
                errOut = L"Website files differ only by case: " + rel;
                return false;
            }
            if (rel == entry) entryFound = true;
            out.assetsRel.push_back(rel);
        }
        std::sort(subdirs.begin(), subdirs.end());
        for (const auto& d : subdirs) {
            std::wstring rel = relPrefix.empty() ? d : (relPrefix + L"/" + d);
            if (!walk(JoinPath(absDir, d), rel)) return false;
        }
        return true;
    };

    if (!walk(inputPath, L"")) return false;
    std::wstring lowEntry = LowerStr(entry);
    bool isHtml = (lowEntry.size() >= 5 && lowEntry.rfind(L".html") == lowEntry.size() - 5) ||
                  (lowEntry.size() >= 4 && lowEntry.rfind(L".htm") == lowEntry.size() - 4);
    if (!entryFound || !isHtml) {
        errOut = L"Website entry page is missing or excluded: " + JoinPath(inputPath, entry);
        return false;
    }
    return true;
}

std::set<std::string> InspectDevicePermissionsNative(const WebProjectData& web) {
    std::set<std::string> perms;
    std::regex geoRe("\\b(?:navigator\\s*(?:\\?\\.|\\.)\\s*geolocation|getCurrentPosition\\s*\\(|watchPosition\\s*\\()");
    std::regex gumRe("\\b(?:getUserMedia|webkitGetUserMedia)\\s*\\(");
    std::regex gumSimple("^\\s*\\{\\s*((?:(?:audio|video)\\s*:\\s*(?:true|false)\\s*,\\s*)*(?:audio|video)\\s*:\\s*(?:true|false)\\s*,?)\\s*\\}\\s*\\)",
                       std::regex::icase);
    std::regex audioTrue("\\baudio\\s*:\\s*true\\b", std::regex::icase);
    std::regex videoTrue("\\bvideo\\s*:\\s*true\\b", std::regex::icase);

    for (const auto& rel : web.assetsRel) {
        std::wstring low = LowerStr(rel);
        bool isWeb = (low.size() >= 5 && low.rfind(L".html") == low.size() - 5) ||
                     (low.size() >= 4 && low.rfind(L".htm") == low.size() - 4) ||
                     (low.size() >= 3 && low.rfind(L".js") == low.size() - 3) ||
                     (low.size() >= 4 && low.rfind(L".mjs") == low.size() - 4);
        if (!isWeb) continue;

        std::string text = ReadWholeFileBytes(JoinPath(web.root, NormalizeSlashes(rel)));
        if (std::regex_search(text, geoRe)) perms.insert("location");

        for (std::sregex_iterator it(text.begin(), text.end(), gumRe), end; it != end; ++it) {
            std::string tail = text.substr(static_cast<size_t>((*it).position() + (*it).length()), 160);
            std::smatch sm;
            if (!std::regex_search(tail, sm, gumSimple)) {
                perms.insert("camera");
                perms.insert("microphone");
            } else {
                std::string body = sm[1].str();
                if (std::regex_search(body, videoTrue)) perms.insert("camera");
                if (std::regex_search(body, audioTrue)) perms.insert("microphone");
            }
        }
    }
    return perms;
}

std::string UrlQuotePath(const std::wstring& relForward) {
    std::string utf8 = WideToUtf8(relForward);
    static const char hex[] = "0123456789ABCDEF";
    std::string out = "/";
    for (unsigned char c : utf8) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~' || c == '/') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string ReplaceOnce(std::string s, const std::string& from, const std::string& to) {
    size_t pos = s.find(from);
    if (pos != std::string::npos) s.replace(pos, from.size(), to);
    return s;
}

std::string ReplaceAll(std::string s, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

std::string XmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string JsonStringEscape(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '\"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(static_cast<char>(c));
    }
    out.push_back('\"');
    return out;
}

std::string GroovyString(const std::string& s) {
    return ReplaceAll(JsonStringEscape(s), "$", "\\$");
}

bool ValidatePngIconFile(const std::wstring& path, std::wstring& errOut) {
    std::ifstream f(path, std::ios::binary | std::ios::in);
    if (!f.is_open()) {
        errOut = L"Launcher icon file could not be opened.";
        return false;
    }
    unsigned char hdr[24]{};
    f.read(reinterpret_cast<char*>(hdr), 24);
    if (f.gcount() != 24 ||
        memcmp(hdr, "\x89PNG\r\n\x1a\n", 8) != 0 ||
        memcmp(hdr + 8, "\x00\x00\x00\rIHDR", 8) != 0) {
        errOut = L"The launcher icon must be a PNG image.";
        return false;
    }
    uint32_t w = (uint32_t(hdr[16]) << 24) | (uint32_t(hdr[17]) << 16) | (uint32_t(hdr[18]) << 8) | hdr[19];
    uint32_t h = (uint32_t(hdr[20]) << 24) | (uint32_t(hdr[21]) << 16) | (uint32_t(hdr[22]) << 8) | hdr[23];
    if (w != h || w < 1 || w > 1024) {
        errOut = L"Use a square launcher icon up to 1024 by 1024 pixels.";
        return false;
    }
    return true;
}

std::string LoadTemplateBytes(const std::wstring& baseDir, const wchar_t* relPath, int resId) {
    std::wstring disk = JoinPath(baseDir, relPath);
    if (FileExists(disk)) {
        std::string b = ReadWholeFileBytes(disk);
        if (!b.empty()) return b;
    }
    return LoadEmbeddedResourceBytes(resId);
}

int ParseVersionCode(const std::wstring& codeText, const std::wstring& versionName) {
    if (!codeText.empty()) return _wtoi(codeText.c_str());
    std::wstring digits;
    for (wchar_t ch : versionName) {
        if (ch >= L'0' && ch <= L'9') digits.push_back(ch);
        if (digits.size() >= 4) break;
    }
    int v = digits.empty() ? 1 : _wtoi(digits.c_str());
    return std::max(1, v);
}

} // namespace

std::string LoadEmbeddedResourceBytes(int resourceId) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(resourceId), RT_RCDATA);
    if (!res) return "";
    HGLOBAL loaded = LoadResource(mod, res);
    if (!loaded) return "";
    DWORD size = SizeofResource(mod, res);
    const void* ptr = LockResource(loaded);
    if (!ptr || size == 0) return "";
    return std::string(reinterpret_cast<const char*>(ptr), size);
}

std::wstring EnsureDefaultIconFile(const std::wstring& baseDir) {
    std::wstring diskDefault = JoinPath(baseDir, L"desktop_assets\\default-app-icon.png");
    if (FileExists(diskDefault)) return diskDefault;
    std::wstring diskFallback = JoinPath(baseDir, L"desktop_assets\\Glossy Red S-Loop Play Icon.png");
    if (FileExists(diskFallback)) return diskFallback;

    std::wstring cached = JoinPath(IconCacheDir(), L"default-app-icon.png");
    if (!NonEmptyFileExists(cached)) {
        std::string bytes = LoadEmbeddedResourceBytes(IDR_DEFAULT_ICON_PNG);
        if (!bytes.empty()) {
            WriteBytesToFile(cached, bytes.data(), bytes.size());
        }
    }
    return cached;
}

bool InstallAdbPlatformToolsNative(const std::wstring& sdkPath,
                                   const std::wstring& javaPath,
                                   const ReportCallback& report,
                                   const LicenseAskCallback& askLicense,
                                   std::wstring& outError) {
    std::wstring manager = JoinPath(sdkPath, L"cmdline-tools\\latest\\bin\\sdkmanager.bat");
    if (!FileExists(manager)) {
        outError = L"Android SDK command-line tools were not found at: " + sdkPath;
        return false;
    }
    bool cancelled = false;
    return RunSdkManagerPackages(manager, sdkPath, javaPath, {L"platform-tools"},
                                 report, askLicense, cancelled, outError);
}

bool RunNativeToolsSetup(const SetupRequest& req,
                         const ReportCallback& report,
                         const LicenseAskCallback& askLicense,
                         std::wstring& outJavaPath,
                         std::wstring& outSdkPath,
                         bool& outCancelled,
                         std::wstring& outError) {
    outCancelled = false;
    std::wstring root = req.destination;
    EnsureDirectoryTree(root);

    if (!EnsureDirectoryTree(root) || !IsDirWritable(root)) {
        outError = L"Cannot write to tool installation folder (check permissions or choose a user folder): " + root;
        return false;
    }

    std::wstring staging = MakeTempStageDir(root, L".setup-");
    auto cleanup = [&]() { DeleteDirectoryRecursive(staging); };

    report(L"Tool installation location: " + root + L"\n");

    // 1. Java 17
    std::wstring java = req.javaOverride;
    if (java.empty() || !ValidJdk17Dir(java)) {
        std::wstring managedJdk = JoinPath(root, L"jdk-17");
        if (ValidJdk17Dir(managedJdk)) {
            java = managedJdk;
        } else {
            if (DirExists(managedJdk)) {
                DeleteDirectoryRecursive(managedJdk);
            }
            std::wstring jdkUrl;
            std::string jdkSha;
            if (!FetchTemurin17Package(jdkUrl, jdkSha, outError)) {
                cleanup();
                return false;
            }
            std::wstring archive = JoinPath(staging, L"jdk.zip");
            if (!DownloadCheckedNative(jdkUrl, jdkSha, archive, L"Temurin JDK 17", report, outError)) {
                cleanup();
                return false;
            }
            std::wstring extracted = JoinPath(staging, L"java");
            if (!ExtractArchiveNative(archive, extracted, outError)) {
                cleanup();
                return false;
            }
            DeleteFileW(archive.c_str());

            std::wstring foundJdk;
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW(JoinPath(extracted, L"*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
                        wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
                        std::wstring cand = JoinPath(extracted, fd.cFileName);
                        if (ValidJdk17Dir(cand)) { foundJdk = cand; break; }
                    }
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            if (foundJdk.empty() || !MoveDirWithRetries(foundJdk, managedJdk)) {
                cleanup();
                outError = L"Could not install the extracted JDK 17 folder into: " + managedJdk;
                return false;
            }
            java = managedJdk;
        }
    }

    // 2. Android SDK + Command-line tools + Platform 34 + Build Tools 34.0.0 + platform-tools (ADB)
    std::wstring sdk = req.sdkOverride;
    if (sdk.empty() || !ValidSdk34Dir(sdk)) {
        std::wstring managedSdk = JoinPath(root, L"android-sdk");
        if (!ValidSdk34Dir(managedSdk)) {
            std::wstring cmdlineLatest = JoinPath(managedSdk, L"cmdline-tools\\latest");
            std::wstring managerBat = JoinPath(cmdlineLatest, L"bin\\sdkmanager.bat");
            if (!FileExists(managerBat)) {
                if (DirExists(cmdlineLatest)) {
                    DeleteDirectoryRecursive(cmdlineLatest);
                }
                std::wstring archive = JoinPath(staging, L"sdk-tools.zip");
                if (!DownloadCheckedNative(kSdkToolsUrl, kSdkToolsSha256, archive,
                                           L"Android command-line tools", report, outError)) {
                    cleanup();
                    return false;
                }
                std::wstring extracted = JoinPath(staging, L"sdk");
                if (!ExtractArchiveNative(archive, extracted, outError)) {
                    cleanup();
                    return false;
                }
                DeleteFileW(archive.c_str());

                std::wstring srcCmd = JoinPath(extracted, L"cmdline-tools");
                if (!FileExists(JoinPath(srcCmd, L"bin\\sdkmanager.bat"))) {
                    if (FileExists(JoinPath(extracted, L"bin\\sdkmanager.bat"))) {
                        srcCmd = extracted;
                    } else {
                        cleanup();
                        outError = L"SDK Manager was missing from the verified command-line tools archive.";
                        return false;
                    }
                }
                EnsureDirectoryTree(ParentDir(cmdlineLatest));
                if (!MoveDirWithRetries(srcCmd, cmdlineLatest)) {
                    cleanup();
                    outError = L"Could not move Android command-line tools into place: " + cmdlineLatest;
                    return false;
                }
            }

            if (!RunSdkManagerPackages(managerBat, managedSdk, java,
                                       {L"platforms;android-34", L"build-tools;34.0.0", L"platform-tools"},
                                       report, askLicense, outCancelled, outError)) {
                cleanup();
                return false;
            }
            if (!ValidSdk34Dir(managedSdk)) {
                cleanup();
                outError = L"Android SDK Manager did not finish installing the required packages.";
                return false;
            }
        }
        sdk = managedSdk;
    }

    cleanup();
    EnsureGradle82DistCache(report);
    outJavaPath = java;
    outSdkPath = sdk;
    report(L"Android build tools (JDK 17, SDK 34, ADB, Gradle 8.2) are ready.\n");
    return true;
}

int RunNativeBuild(const BuildRequest& req,
                   const ReportCallback& report,
                   std::wstring& outApkOrProjectPath) {
    std::wstring buildDir = JoinPath(req.baseDir, L"build\\android_project");
    outApkOrProjectPath = req.projectOnly ? buildDir : req.outputApk;

    std::wstring err;
    WebProjectData web;
    if (!DiscoverWebProjectNative(req.source, req.advanced.entry, buildDir, web, err)) {
        report(L"[ERROR] " + err + L"\n");
        return 1;
    }

    if (!req.projectOnly) {
        std::wstring normOut = LowerStr(NormalizeSlashes(req.outputApk));
        std::wstring normBuild = LowerStr(NormalizeSlashes(buildDir));
        if (normOut.size() < 4 || normOut.rfind(L".apk") != normOut.size() - 4 ||
            normOut == normBuild || normOut.rfind(normBuild + L"\\", 0) == 0) {
            report(L"[ERROR] Output path must be an .apk file outside build/android_project.\n");
            return 1;
        }
    }

    std::wstring iconPath = req.advanced.icon;
    if (iconPath.empty() || !FileExists(iconPath)) {
        iconPath = EnsureDefaultIconFile(req.baseDir);
    }
    if (!iconPath.empty() && !ValidatePngIconFile(iconPath, err)) {
        report(L"[ERROR] " + err + L"\n");
        return 1;
    }

    if (!ValidatePackage(req.packageId)) {
        report(L"[ERROR] Use a valid Android package ID such as com.yourname.appname.\n");
        return 1;
    }

    int versionCode = ParseVersionCode(req.versionCode, req.versionName);
    if (versionCode < 1 || versionCode > 2100000000) {
        report(L"[ERROR] Version code must be between 1 and 2100000000.\n");
        return 1;
    }

    // Resolve permissions
    std::set<std::string> detectedPerms = InspectDevicePermissionsNative(web);
    std::set<std::string> finalPerms;
    std::wstring permMode = LowerStr(Trim(req.advanced.permissions));
    if (permMode.empty() || permMode == L"auto") {
        finalPerms = detectedPerms;
    } else if (permMode == L"none") {
        finalPerms.clear();
    } else {
        std::wstringstream ss(permMode);
        std::wstring tok;
        while (std::getline(ss, tok, L',')) {
            std::string p = WideToUtf8(Trim(tok));
            if (p == "camera" || p == "microphone" || p == "location") {
                finalPerms.insert(p);
            } else if (!p.empty()) {
                report(L"[ERROR] Invalid permission option: use auto, none, or camera,microphone,location.\n");
                return 1;
            }
        }
    }

    report(L"=== STEP 1: Preparing Android project ===\n");
    std::wstring buildParent = ParentDir(buildDir);
    std::wstring stagingRoot = MakeTempStageDir(buildParent, L".android-project-");
    std::wstring proj = JoinPath(stagingRoot, L"project");
    std::string pkgUtf8 = WideToUtf8(req.packageId);
    std::wstring pkgRel = req.packageId;
    std::replace(pkgRel.begin(), pkgRel.end(), L'.', L'\\');

    std::wstring javaDir = JoinPath(proj, L"app\\src\\main\\java\\" + pkgRel);
    EnsureDirectoryTree(javaDir);
    EnsureDirectoryTree(JoinPath(proj, L"app\\src\\main\\res\\drawable"));
    EnsureDirectoryTree(JoinPath(proj, L"app\\src\\main\\res\\layout"));
    EnsureDirectoryTree(JoinPath(proj, L"app\\src\\main\\res\\values"));
    EnsureDirectoryTree(JoinPath(proj, L"app\\src\\main\\res\\xml"));
    EnsureDirectoryTree(JoinPath(proj, L"app\\src\\main\\assets\\site"));
    EnsureDirectoryTree(JoinPath(proj, L"gradle\\wrapper"));

    // Write Java sources
    struct TplInfo { const wchar_t* name; const wchar_t* relDisk; int resId; };
    const TplInfo javas[] = {
        {L"MainActivity.java", L"android_template\\MainActivity.java", IDR_TPL_MAIN_JAVA},
        {L"WebPermissions.java", L"android_template\\WebPermissions.java", IDR_TPL_PERMS_JAVA},
        {L"WebFileChooser.java", L"android_template\\WebFileChooser.java", IDR_TPL_CHOOSER_JAVA},
        {L"CaptureFileProvider.java", L"android_template\\CaptureFileProvider.java", IDR_TPL_CAPTURE_JAVA},
    };
    std::string entryJson = JsonStringEscape(UrlQuotePath(web.entryRel));
    for (const auto& j : javas) {
        std::string src = LoadTemplateBytes(req.baseDir, j.relDisk, j.resId);
        if (src.empty()) {
            DeleteDirectoryRecursive(stagingRoot);
            report(L"[ERROR] Missing Android template resource: " + std::wstring(j.name) + L"\n");
            return 1;
        }
        src = ReplaceOnce(src, "package com.example.webapp.template;", "package " + pkgUtf8 + ";");
        if (wcscmp(j.name, L"MainActivity.java") == 0) {
            src = ReplaceOnce(src, "\"__APP_ENTRY_PATH__\"", entryJson);
            src = ReplaceOnce(src, "/* SPA_FALLBACK */ false", req.advanced.spa ? "true" : "false");
            src = ReplaceOnce(src, "/* NETWORK_ENABLED */ true", req.advanced.offline ? "false" : "true");
        } else if (wcscmp(j.name, L"WebPermissions.java") == 0) {
            src = ReplaceOnce(src, "/* CAMERA */ false", finalPerms.count("camera") ? "true" : "false");
            src = ReplaceOnce(src, "/* MICROPHONE */ false", finalPerms.count("microphone") ? "true" : "false");
            src = ReplaceOnce(src, "/* LOCATION */ false", finalPerms.count("location") ? "true" : "false");
        }
        WriteTextToFile(JoinPath(javaDir, j.name), src);
    }

    // AndroidManifest.xml
    std::string manifest = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                           "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\">\n";
    if (!req.advanced.offline) {
        manifest += "    <uses-permission android:name=\"android.permission.INTERNET\" />\n";
    }
    if (finalPerms.count("camera")) {
        manifest += "    <uses-permission android:name=\"android.permission.CAMERA\" />\n";
    }
    if (finalPerms.count("microphone")) {
        manifest += "    <uses-permission android:name=\"android.permission.RECORD_AUDIO\" />\n";
    }
    if (finalPerms.count("location")) {
        manifest += "    <uses-permission android:name=\"android.permission.ACCESS_COARSE_LOCATION\" />\n";
        manifest += "    <uses-permission android:name=\"android.permission.ACCESS_FINE_LOCATION\" />\n";
    }
    if (finalPerms.count("camera")) {
        manifest += "    <uses-feature android:name=\"android.hardware.camera\" android:required=\"false\" />\n";
        manifest += "    <uses-feature android:name=\"android.hardware.camera.autofocus\" android:required=\"false\" />\n";
        manifest += "    <uses-feature android:name=\"android.hardware.camera.front\" android:required=\"false\" />\n";
    }
    if (finalPerms.count("microphone")) {
        manifest += "    <uses-feature android:name=\"android.hardware.microphone\" android:required=\"false\" />\n";
    }
    if (finalPerms.count("location")) {
        manifest += "    <uses-feature android:name=\"android.hardware.location\" android:required=\"false\" />\n";
        manifest += "    <uses-feature android:name=\"android.hardware.location.gps\" android:required=\"false\" />\n";
        manifest += "    <uses-feature android:name=\"android.hardware.location.network\" android:required=\"false\" />\n";
    }
    std::string orientAttr;
    if (req.advanced.orientation == L"portrait" || req.advanced.orientation == L"landscape") {
        orientAttr = "            android:screenOrientation=\"" + WideToUtf8(req.advanced.orientation) + "\"\n";
    }
    manifest +=
        "\n    <application\n"
        "        android:allowBackup=\"true\"\n"
        "        android:icon=\"@drawable/ic_launcher\"\n"
        "        android:label=\"@string/app_name\"\n"
        "        android:supportsRtl=\"true\"\n"
        "        android:theme=\"@style/AppTheme\"\n"
        "        android:usesCleartextTraffic=\"false\"\n"
        "        android:networkSecurityConfig=\"@xml/network_security_config\">\n\n"
        "        <activity\n"
        "            android:name=\".MainActivity\"\n"
        "            android:exported=\"true\"\n"
        + orientAttr +
        "            android:windowSoftInputMode=\"adjustResize\"\n"
        "            android:configChanges=\"orientation|screenSize|keyboardHidden|keyboard\">\n"
        "            <intent-filter>\n"
        "                <action android:name=\"android.intent.action.MAIN\" />\n"
        "                <category android:name=\"android.intent.category.LAUNCHER\" />\n"
        "            </intent-filter>\n"
        "        </activity>\n\n"
        "        <provider\n"
        "            android:name=\".CaptureFileProvider\"\n"
        "            android:authorities=\"${applicationId}.webcapture\"\n"
        "            android:exported=\"false\"\n"
        "            android:grantUriPermissions=\"true\">\n"
        "            <meta-data android:name=\"android.support.FILE_PROVIDER_PATHS\"\n"
        "                android:resource=\"@xml/web_capture_paths\" />\n"
        "        </provider>\n"
        "    </application>\n\n</manifest>\n";
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\AndroidManifest.xml"), manifest);

    // Icon & Resources
    if (!iconPath.empty() && FileExists(iconPath)) {
        std::wstring iconDir = JoinPath(proj, L"app\\src\\main\\res\\drawable-nodpi");
        EnsureDirectoryTree(iconDir);
        CopyFileW(iconPath.c_str(), JoinPath(iconDir, L"ic_launcher.png").c_str(), FALSE);
    }
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\res\\layout\\activity_main.xml"),
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<RelativeLayout xmlns:android=\"http://schemas.android.com/apk/res/android\"\n"
        "    android:layout_width=\"match_parent\"\n    android:layout_height=\"match_parent\">\n\n"
        "    <WebView\n        android:id=\"@+id/webview\"\n"
        "        android:layout_width=\"match_parent\"\n        android:layout_height=\"match_parent\" />\n\n"
        "</RelativeLayout>\n");
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\res\\values\\styles.xml"),
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<resources>\n"
        "    <style name=\"AppTheme\" parent=\"Theme.AppCompat.Light.NoActionBar\">\n"
        "        <item name=\"colorPrimary\">#2196F3</item>\n"
        "        <item name=\"colorPrimaryDark\">#1976D2</item>\n"
        "        <item name=\"colorAccent\">#03DAC5</item>\n"
        "        <item name=\"android:windowBackground\">@android:color/white</item>\n"
        "    </style>\n</resources>\n");
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\res\\values\\colors.xml"),
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<resources>\n"
        "    <color name=\"ic_launcher_background\">#2196F3</color>\n</resources>\n");
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\res\\xml\\network_security_config.xml"),
        "<network-security-config><base-config cleartextTrafficPermitted=\"false\" /></network-security-config>\n");
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\res\\xml\\web_capture_paths.xml"),
        "<paths><cache-path name=\"web_capture\" path=\"web-capture/\" /></paths>\n");

    std::string appNameEsc = XmlEscape(ReplaceAll(ReplaceAll(WideToUtf8(req.name), "\\", "\\\\"), "\"", "\\\""));
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\res\\values\\strings.xml"),
        "<resources><string name=\"app_name\">\"" + appNameEsc + "\"</string></resources>\n");

    // Gradle files
    std::string verNameUtf8 = WideToUtf8(req.versionName);
    WriteTextToFile(JoinPath(proj, L"app\\build.gradle"),
        "plugins {\n    id 'com.android.application'\n}\n\nandroid {\n"
        "    compileSdk 34\n    buildToolsVersion \"34.0.0\"\n"
        "    namespace '" + pkgUtf8 + "'\n\n    defaultConfig {\n"
        "        applicationId \"" + pkgUtf8 + "\"\n"
        "        minSdk 24\n        targetSdk 34\n"
        "        versionCode " + std::to_string(versionCode) + "\n"
        "        versionName " + GroovyString(verNameUtf8) + "\n"
        "        multiDexEnabled true\n    }\n\n"
        "    buildTypes {\n        release {\n            minifyEnabled false\n"
        "            proguardFiles getDefaultProguardFile('proguard-android-optimize.txt'), 'proguard-rules.pro'\n"
        "        }\n        debug {\n            debuggable true\n        }\n    }\n\n"
        "    compileOptions {\n        sourceCompatibility JavaVersion.VERSION_1_8\n"
        "        targetCompatibility JavaVersion.VERSION_1_8\n    }\n\n"
        "    packagingOptions {\n        resources {\n            excludes += ['/META-INF/**']\n        }\n    }\n}\n\n"
        "dependencies {\n"
        "    implementation 'androidx.appcompat:appcompat:1.6.1'\n"
        "    implementation 'com.google.android.material:material:1.11.0'\n"
        "    implementation 'androidx.webkit:webkit:1.9.0'\n"
        "    implementation 'androidx.core:core:1.12.0'\n"
        "    implementation 'androidx.multidex:multidex:2.0.1'\n}\n");

    std::wstring projTitle = req.name;
    for (wchar_t& ch : projTitle) {
        if (wcschr(L"\\/:<>\"?*|", ch)) ch = L'_';
    }
    WriteTextToFile(JoinPath(proj, L"settings.gradle"),
        "pluginManagement {\n    repositories {\n        google()\n        mavenCentral()\n        gradlePluginPortal()\n    }\n}\n"
        "dependencyResolutionManagement {\n    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)\n"
        "    repositories {\n        google()\n        mavenCentral()\n    }\n}\n"
        "rootProject.name = " + GroovyString(WideToUtf8(projTitle)) + "\ninclude ':app'\n");

    WriteTextToFile(JoinPath(proj, L"build.gradle"),
        "plugins {\n    id 'com.android.application' version '8.2.2' apply false\n}\n");

    std::string gradleProps = req.advanced.lowMemory
        ? "org.gradle.jvmargs=-Xmx1024m -XX:MaxMetaspaceSize=384m -Dfile.encoding=UTF-8\n"
          "org.gradle.workers.max=1\norg.gradle.parallel=false\norg.gradle.vfs.watch=false\n"
        : "org.gradle.jvmargs=-Xmx2048m -Dfile.encoding=UTF-8\n";
    gradleProps += "android.useAndroidX=true\nandroid.enableJetifier=true\n";
    WriteTextToFile(JoinPath(proj, L"gradle.properties"), gradleProps);

    WriteTextToFile(JoinPath(proj, L"app\\proguard-rules.pro"),
        "-keep class * extends android.webkit.WebViewClient { *; }\n"
        "-keep class * extends android.webkit.WebChromeClient { *; }\n");

    std::wstring cachedGradleZip = req.projectOnly ? L"" : EnsureGradle82DistCache(report);
    WriteTextToFile(JoinPath(proj, L"gradle\\wrapper\\gradle-wrapper.properties"),
                    MakeGradleWrapperPropsText(cachedGradleZip));

    std::string gw = LoadTemplateBytes(req.baseDir, L"android_template\\gradle\\gradlew", IDR_TPL_GRADLEW);
    std::string gwb = LoadTemplateBytes(req.baseDir, L"android_template\\gradle\\gradlew.bat", IDR_TPL_GRADLEW_BAT);
    std::string gwj = LoadTemplateBytes(req.baseDir, L"android_template\\gradle\\gradle-wrapper.jar", IDR_TPL_WRAPPER_JAR);
    WriteBytesToFile(JoinPath(proj, L"gradlew"), gw.data(), gw.size());
    WriteBytesToFile(JoinPath(proj, L"gradlew.bat"), gwb.data(), gwb.size());
    WriteBytesToFile(JoinPath(proj, L"gradle\\wrapper\\gradle-wrapper.jar"), gwj.data(), gwj.size());

    // Copy website assets + bridge.js
    for (const auto& rel : web.assetsRel) {
        std::wstring srcFile = JoinPath(web.root, NormalizeSlashes(rel));
        std::wstring dstFile = JoinPath(proj, L"app\\src\\main\\assets\\site\\" + NormalizeSlashes(rel));
        EnsureDirectoryTree(ParentDir(dstFile));
        if (!CopyFileW(srcFile.c_str(), dstFile.c_str(), FALSE)) {
            DeleteDirectoryRecursive(stagingRoot);
            report(L"[ERROR] Could not copy website asset: " + rel + L"\n");
            return 1;
        }
    }
    WriteTextToFile(JoinPath(proj, L"app\\src\\main\\assets\\bridge.js"), kBridgeJs);
    report(L"Bundled " + std::to_wstring(web.assetsRel.size()) + L" website file(s). Start page: " + web.entryRel + L"\n");

    // Swap staged project into build/android_project
    std::wstring prevDir = JoinPath(stagingRoot, L"previous");
    if (DirExists(buildDir)) {
        if (!MoveFileW(buildDir.c_str(), prevDir.c_str())) {
            DeleteDirectoryRecursive(stagingRoot);
            report(L"[ERROR] The generated Android project is in use. Close Android Studio and retry.\n");
            return 1;
        }
    }
    if (!MoveFileW(proj.c_str(), buildDir.c_str())) {
        if (DirExists(prevDir)) MoveFileW(prevDir.c_str(), buildDir.c_str());
        DeleteDirectoryRecursive(stagingRoot);
        report(L"[ERROR] Could not publish generated Android project.\n");
        return 1;
    }
    DeleteDirectoryRecursive(stagingRoot);

    if (req.projectOnly) {
        report(L"Open in Android Studio: " + buildDir + L"\n");
        return 0;
    }

    report(L"=== STEP 2: Compiling APK with Gradle ===\n");
    std::wstring cmd = L"cmd.exe /d /c .\\gradlew.bat --no-daemon --no-watch-fs assembleDebug --stacktrace";
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hR = nullptr, hW = nullptr;
    HANDLE hNullIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!CreatePipe(&hR, &hW, &sa, 0)) {
        if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
        report(L"[ERROR] Could not create output pipe for Gradle.\n");
        return 1;
    }
    SetHandleInformation(hR, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hNullIn;
    si.hStdOutput = hW;
    si.hStdError = hW;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> env = MakeEnvBlock(req.javaHome, req.androidSdk);
    BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                  env.data(), buildDir.c_str(), &si, &pi);
    CloseHandle(hW);
    if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
    if (!started) {
        CloseHandle(hR);
        report(L"[ERROR] Could not start gradlew.bat. Check Java 17 and Android SDK setup.\n");
        return 1;
    }

    std::string pending;
    char buf[4096];
    DWORD br = 0;
    while (ReadFile(hR, buf, sizeof(buf), &br, nullptr) && br > 0) {
        pending.append(buf, br);
        size_t pos = 0;
        for (;;) {
            size_t nl = pending.find('\n', pos);
            if (nl == std::string::npos) break;
            std::string line = pending.substr(pos, nl - pos + 1);
            pos = nl + 1;
            line.erase(std::remove(line.begin(), line.end(), '\r'), line.end());
            report(Utf8ToWide(line));
        }
        if (pos > 0) pending.erase(0, pos);
    }
    if (!pending.empty()) report(Utf8ToWide(pending));

    CloseHandle(hR);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD gradleExit = 1;
    GetExitCodeProcess(pi.hProcess, &gradleExit);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (gradleExit != 0) {
        report(L"[ERROR] Gradle build FAILED.\n");
        return 1;
    }

    std::wstring builtApk = JoinPath(buildDir, L"app\\build\\outputs\\apk\\debug\\app-debug.apk");
    if (!FileExists(builtApk)) {
        report(L"[ERROR] Gradle completed without producing app-debug.apk.\n");
        return 1;
    }

    EnsureDirectoryTree(ParentDir(req.outputApk));
    std::wstring tmpOut = req.outputApk + L".tmp";
    if (!CopyFileW(builtApk.c_str(), tmpOut.c_str(), FALSE) ||
        !MoveFileExW(tmpOut.c_str(), req.outputApk.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpOut.c_str());
        report(L"[ERROR] Could not write output APK to: " + req.outputApk + L"\n");
        return 1;
    }

    WIN32_FILE_ATTRIBUTE_DATA attr{};
    double kb = 0.0;
    if (GetFileAttributesExW(req.outputApk.c_str(), GetFileExInfoStandard, &attr)) {
        uint64_t bytes = (static_cast<uint64_t>(attr.nFileSizeHigh) << 32) | attr.nFileSizeLow;
        kb = static_cast<double>(bytes) / 1024.0;
    }
    wchar_t doneLine[512]{};
    swprintf_s(doneLine, L"APK -> %s (%.1f KB)\n", req.outputApk.c_str(), kb);
    report(doneLine);
    return 0;
}

// ─────────────────────────────────────────────────────────────────────────────
// ADB Device Detection, Install & Auto-Launch
// ─────────────────────────────────────────────────────────────────────────────
static int RunCommandCapture(const std::wstring& cmdLine, std::string& outText, DWORD timeoutMs = 15000) {
    std::wstring mutableCmd = cmdLine;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hR = nullptr, hW = nullptr;
    HANDLE hNullIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!CreatePipe(&hR, &hW, &sa, 0)) {
        if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
        return -1;
    }
    SetHandleInformation(hR, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hNullIn;
    si.hStdOutput = hW;
    si.hStdError = hW;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(hW);
        CloseHandle(hR);
        if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
        return -1;
    }
    CloseHandle(hW);
    if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);

    auto drainPipe = [&]() {
        DWORD avail = 0;
        while (PeekNamedPipe(hR, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            char buf[2048];
            DWORD toRead = (std::min)(avail, static_cast<DWORD>(sizeof(buf)));
            DWORD br = 0;
            if (!ReadFile(hR, buf, toRead, &br, nullptr) || br == 0) break;
            outText.append(buf, br);
        }
    };

    ULONGLONG startTick = GetTickCount64();
    for (;;) {
        DWORD wait = WaitForSingleObject(pi.hProcess, 40);
        drainPipe();
        if (wait == WAIT_OBJECT_0) break;
        if (GetTickCount64() - startTick >= timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1000);
            drainPipe();
            break;
        }
    }
    CloseHandle(hR);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

std::vector<AdbDeviceInfo> QueryAdbDevices(const std::wstring& adbPath) {
    std::vector<AdbDeviceInfo> devices;
    if (adbPath.empty() || !FileExists(adbPath)) return devices;
    std::string raw;
    if (RunCommandCapture(QuoteWinArg(adbPath) + L" devices -l", raw, 8000) != 0) return devices;

    std::istringstream ss(raw);
    std::string line;
    while (std::getline(ss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line.rfind("List of devices", 0) == 0 || line[0] == '*') continue;
        std::istringstream ls(line);
        std::string serial, state;
        if (!(ls >> serial >> state)) continue;
        std::string model;
        std::string tok;
        while (ls >> tok) {
            if (tok.rfind("model:", 0) == 0) {
                model = tok.substr(6);
                std::replace(model.begin(), model.end(), '_', ' ');
            }
        }
        devices.push_back(AdbDeviceInfo{Utf8ToWide(serial), Utf8ToWide(state), Utf8ToWide(model)});
    }
    return devices;
}

bool InstallAndLaunchOnPhone(const std::wstring& adbPath,
                             const std::wstring& serial,
                             const std::wstring& apkPath,
                             const std::wstring& packageId,
                             const ReportCallback& report,
                             std::wstring& outError) {
    if (adbPath.empty() || !FileExists(adbPath)) {
        outError = L"ADB (platform-tools) was not found.";
        return false;
    }
    std::wstring devFlag = serial.empty() ? L"" : (L" -s " + QuoteWinArg(serial));

    report(L"Installing APK onto phone...\n");
    std::string installOut;
    int instCode = RunCommandCapture(
        QuoteWinArg(adbPath) + devFlag + L" install -r -d " + QuoteWinArg(apkPath),
        installOut, 60000);
    if (!installOut.empty()) report(Utf8ToWide(installOut) + L"\n");
    if (instCode != 0 || installOut.find("Failure [") != std::string::npos ||
        installOut.find("INSTALL_FAILED") != std::string::npos) {
        outError = L"ADB install failed. Check USB cable, phone storage, or uninstall older app.";
        return false;
    }

    report(L"Launching " + packageId + L" on your phone...\n");
    std::string launchOut;
    int launchCode = RunCommandCapture(
        QuoteWinArg(adbPath) + devFlag + L" shell am start -n " + QuoteWinArg(packageId + L"/.MainActivity"),
        launchOut, 15000);
    if (launchCode != 0 || launchOut.find("Error") != std::string::npos) {
        launchOut.clear();
        launchCode = RunCommandCapture(
            QuoteWinArg(adbPath) + devFlag + L" shell monkey -p " + QuoteWinArg(packageId) +
            L" -c android.intent.category.LAUNCHER 1",
            launchOut, 15000);
    }
    if (!launchOut.empty()) report(Utf8ToWide(launchOut) + L"\n");
    if (launchCode != 0) {
        outError = L"APK installed, but could not launch MainActivity automatically.";
        return false;
    }
    report(L"App launched on phone! Capturing initial device logs...\n");
    std::string logcatOut;
    RunCommandCapture(
        QuoteWinArg(adbPath) + devFlag + L" logcat -d -t 25 -s chromium:I AndroidRuntime:E WebView:I",
        logcatOut, 8000);
    if (!logcatOut.empty()) report(Utf8ToWide(logcatOut) + L"\n");
    return true;
}

namespace {

bool HasGradleRootFiles(const std::wstring& dir) {
    return FileExists(JoinPath(dir, L"settings.gradle")) ||
           FileExists(JoinPath(dir, L"settings.gradle.kts")) ||
           FileExists(JoinPath(dir, L"build.gradle")) ||
           FileExists(JoinPath(dir, L"build.gradle.kts")) ||
           FileExists(JoinPath(dir, L"app\\build.gradle")) ||
           FileExists(JoinPath(dir, L"app\\build.gradle.kts"));
}

std::wstring UnwrapSingleGitHubRoot(const std::wstring& dir) {
    if (!DirExists(dir) || HasGradleRootFiles(dir)) return dir;
    std::vector<std::wstring> subdirs;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            subdirs.push_back(JoinPath(dir, fd.cFileName));
            if (subdirs.size() > 2) break;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (subdirs.size() == 1 && HasGradleRootFiles(subdirs[0])) {
        return subdirs[0];
    }
    return dir;
}

std::string ReadGradleScript(const std::wstring& moduleDir) {
    std::string g = ReadWholeFileBytes(JoinPath(moduleDir, L"build.gradle"));
    if (!g.empty()) return g;
    return ReadWholeFileBytes(JoinPath(moduleDir, L"build.gradle.kts"));
}

std::wstring FindBuiltApkInTree(const std::wstring& dir) {
    if (!DirExists(dir)) return L"";
    std::wstring fallbackUnsigned;
    std::vector<std::wstring> dirs{dir};
    while (!dirs.empty()) {
        std::wstring cur = dirs.back();
        dirs.pop_back();
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(JoinPath(cur, L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = JoinPath(cur, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                dirs.push_back(p);
            } else {
                std::wstring lower = LowerStr(fd.cFileName);
                if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, L".apk") == 0) {
                    if (lower.find(L"unsigned") == std::wstring::npos &&
                        lower.find(L"androidtest") == std::wstring::npos) {
                        FindClose(h);
                        return p;
                    }
                    if (fallbackUnsigned.empty()) fallbackUnsigned = p;
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return fallbackUnsigned;
}

std::string EscapeLocalPropertiesPath(const std::wstring& p) {
    std::string u = WideToUtf8(p);
    std::string out;
    out.reserve(u.size() + 8);
    for (char ch : u) {
        if (ch == '\\' || ch == ':') out.push_back('\\');
        out.push_back(ch);
    }
    return out;
}

bool LocalPropertiesPointsToValidDir(const std::wstring& propsPath) {
    std::string raw = ReadWholeFileBytes(propsPath);
    if (raw.empty()) return false;
    std::istringstream ss(raw);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("sdk.dir=", 0) == 0) {
            std::string val = line.substr(8);
            std::string unesc;
            for (size_t i = 0; i < val.size(); ++i) {
                if (val[i] == '\\' && i + 1 < val.size()) {
                    unesc.push_back(val[i + 1]);
                    ++i;
                } else {
                    unesc.push_back(val[i]);
                }
            }
            return DirExists(Utf8ToWide(unesc));
        }
    }
    return false;
}

} // namespace

AndroidProjectInfo InspectAndroidProjectDir(const std::wstring& rawDir) {
    AndroidProjectInfo info{};
    std::wstring dir = Trim(rawDir);
    if (dir.empty() || !DirExists(dir)) {
        info.summary = L"Choose an existing Android Studio or GitHub Gradle project folder.";
        return info;
    }

    dir = UnwrapSingleGitHubRoot(dir);
    info.rootDir = dir;
    info.hasGradlewBat = FileExists(JoinPath(dir, L"gradlew.bat"));
    info.hasWrapperJar = NonEmptyFileExists(JoinPath(dir, L"gradle\\wrapper\\gradle-wrapper.jar"));
    info.hasLocalProperties = FileExists(JoinPath(dir, L"local.properties"));

    // Locate Android app module folder
    std::wstring moduleDir;
    if (FileExists(JoinPath(dir, L"app\\build.gradle")) || FileExists(JoinPath(dir, L"app\\build.gradle.kts"))) {
        info.moduleName = L"app";
        moduleDir = JoinPath(dir, L"app");
    } else if (FileExists(JoinPath(dir, L"src\\main\\AndroidManifest.xml")) &&
               (FileExists(JoinPath(dir, L"build.gradle")) || FileExists(JoinPath(dir, L"build.gradle.kts")))) {
        info.moduleName.clear();
        moduleDir = dir;
    } else {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW(JoinPath(dir, L"*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
                if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
                std::wstring cand = JoinPath(dir, fd.cFileName);
                if (FileExists(JoinPath(cand, L"src\\main\\AndroidManifest.xml")) &&
                    (FileExists(JoinPath(cand, L"build.gradle")) || FileExists(JoinPath(cand, L"build.gradle.kts")))) {
                    info.moduleName = fd.cFileName;
                    moduleDir = cand;
                    break;
                }
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }

    if (moduleDir.empty() && !HasGradleRootFiles(dir)) {
        info.summary = L"Not a Gradle Android project (missing build.gradle / settings.gradle).";
        return info;
    }

    info.valid = true;
    std::wstring scanDir = moduleDir.empty() ? dir : moduleDir;
    std::string script = ReadGradleScript(scanDir);
    std::smatch m;
    std::regex appIdRe(R"(applicationId\s*(?:=|\()?\s*["']([A-Za-z0-9_.]+)["'])");
    std::regex nsRe(R"(namespace\s*(?:=|\()?\s*["']([A-Za-z0-9_.]+)["'])");
    std::string manifestXml = ReadWholeFileBytes(JoinPath(scanDir, L"src\\main\\AndroidManifest.xml"));
    std::regex pkgXmlRe(R"(package\s*=\s*["']([A-Za-z0-9_.]+)["'])");

    if (std::regex_search(script, m, appIdRe)) {
        info.packageId = Utf8ToWide(m[1].str());
    } else if (std::regex_search(script, m, nsRe)) {
        info.packageId = Utf8ToWide(m[1].str());
    } else if (std::regex_search(manifestXml, m, pkgXmlRe)) {
        info.packageId = Utf8ToWide(m[1].str());
    }

    std::string stringsXml = ReadWholeFileBytes(JoinPath(scanDir, L"src\\main\\res\\values\\strings.xml"));
    std::regex appNameRe(R"(<string\s+name\s*=\s*["']app_name["'][^>]*>([^<]+)</string>)");
    if (std::regex_search(stringsXml, m, appNameRe)) {
        info.appName = Trim(Utf8ToWide(m[1].str()));
    }
    if (info.appName.empty()) info.appName = FileNameOnly(dir);

    std::wstring modLabel = info.moduleName.empty() ? L"(root)" : info.moduleName;
    info.summary = L"Detected module: " + modLabel +
                   (info.packageId.empty() ? L"" : (L"  •  " + info.packageId)) +
                   ((info.hasGradlewBat && info.hasWrapperJar) ? L"  •  Gradle wrapper OK" : L"  •  Will add Gradle wrapper");
    return info;
}

int RunNativeAndroidProjectBuild(const AndroidProjectBuildRequest& req,
                                 const ReportCallback& report,
                                 std::wstring& outApkPath,
                                 std::wstring& outDetectedPkg) {
    AndroidProjectInfo info = InspectAndroidProjectDir(req.projectDir);
    if (!info.valid) {
        report(L"[ERROR] " + info.summary + L"\n");
        return 1;
    }

    std::wstring projDir = info.rootDir;
    outDetectedPkg = !info.packageId.empty() ? info.packageId : req.packageId;

    if (req.javaHome.empty() || req.androidSdk.empty()) {
        report(L"[ERROR] JDK 17 and Android SDK must be configured before compiling.\n");
        return 1;
    }

    report(L"=== STEP 1: Preparing imported Android project ===\n");
    report(L"Project folder: " + projDir + L"\n");
    if (!outDetectedPkg.empty()) report(L"Application ID: " + outDetectedPkg + L"\n");

    // Ensure local.properties points to the user's real Android SDK path (many GitHub repos include someone else's sdk.dir)
    std::wstring localProps = JoinPath(projDir, L"local.properties");
    if (!LocalPropertiesPointsToValidDir(localProps)) {
        WriteTextToFile(localProps, "sdk.dir=" + EscapeLocalPropertiesPath(req.androidSdk) + "\n");
        report(L"Configured local.properties with your Android SDK path.\n");
    }

    // Bootstrap Gradle wrapper files from embedded resources if a GitHub repo omitted gradlew
    if (!FileExists(JoinPath(projDir, L"gradlew.bat")) ||
        !NonEmptyFileExists(JoinPath(projDir, L"gradle\\wrapper\\gradle-wrapper.jar"))) {
        std::string gw = LoadTemplateBytes(req.baseDir, L"android_template\\gradle\\gradlew", IDR_TPL_GRADLEW);
        std::string gwb = LoadTemplateBytes(req.baseDir, L"android_template\\gradle\\gradlew.bat", IDR_TPL_GRADLEW_BAT);
        std::string gwj = LoadTemplateBytes(req.baseDir, L"android_template\\gradle\\gradle-wrapper.jar", IDR_TPL_WRAPPER_JAR);
        EnsureDirectoryTree(JoinPath(projDir, L"gradle\\wrapper"));
        if (!FileExists(JoinPath(projDir, L"gradlew")) && !gw.empty()) {
            WriteBytesToFile(JoinPath(projDir, L"gradlew"), gw.data(), gw.size());
        }
        if (!FileExists(JoinPath(projDir, L"gradlew.bat")) && !gwb.empty()) {
            WriteBytesToFile(JoinPath(projDir, L"gradlew.bat"), gwb.data(), gwb.size());
        }
        if (!NonEmptyFileExists(JoinPath(projDir, L"gradle\\wrapper\\gradle-wrapper.jar")) && !gwj.empty()) {
            WriteBytesToFile(JoinPath(projDir, L"gradle\\wrapper\\gradle-wrapper.jar"), gwj.data(), gwj.size());
        }
        if (!FileExists(JoinPath(projDir, L"gradle\\wrapper\\gradle-wrapper.properties"))) {
            WriteTextToFile(JoinPath(projDir, L"gradle\\wrapper\\gradle-wrapper.properties"),
                            MakeGradleWrapperPropsText(EnsureGradle82DistCache(report)));
        }
        report(L"Added portable Gradle wrapper files for this project.\n");
    }

    report(L"=== STEP 2: Compiling Android project with Gradle ===\n");
    std::wstring task = info.moduleName.empty() ? L"assembleDebug" : (L":" + info.moduleName + L":assembleDebug");
    std::wstring cmd = L"cmd.exe /d /c .\\gradlew.bat --no-daemon " + task + L" --stacktrace";
    if (req.lowMemory) {
        cmd += L" --no-watch-fs --max-workers=1";
    }

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hR = nullptr, hW = nullptr;
    HANDLE hNullIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (!CreatePipe(&hR, &hW, &sa, 0)) {
        if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
        report(L"[ERROR] Could not create output pipe for Gradle.\n");
        return 1;
    }
    SetHandleInformation(hR, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = hNullIn;
    si.hStdOutput = hW;
    si.hStdError = hW;

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> env = MakeEnvBlock(req.javaHome, req.androidSdk);
    BOOL started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                  env.data(), projDir.c_str(), &si, &pi);
    CloseHandle(hW);
    if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
    if (!started) {
        CloseHandle(hR);
        report(L"[ERROR] Could not start gradlew.bat in " + projDir + L"\n");
        return 1;
    }

    std::string pending;
    char buf[4096];
    DWORD br = 0;
    while (ReadFile(hR, buf, sizeof(buf), &br, nullptr) && br > 0) {
        pending.append(buf, br);
        size_t pos = 0;
        for (;;) {
            size_t nl = pending.find('\n', pos);
            if (nl == std::string::npos) break;
            std::string line = pending.substr(pos, nl - pos + 1);
            pos = nl + 1;
            line.erase(std::remove(line.begin(), line.end(), '\r'), line.end());
            report(Utf8ToWide(line));
        }
        if (pos > 0) pending.erase(0, pos);
    }
    if (!pending.empty()) report(Utf8ToWide(pending));

    CloseHandle(hR);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD gradleExit = 1;
    GetExitCodeProcess(pi.hProcess, &gradleExit);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (gradleExit != 0) {
        report(L"[ERROR] Gradle build FAILED. Review the compiler errors above.\n");
        return 1;
    }

    std::wstring modDir = info.moduleName.empty() ? projDir : JoinPath(projDir, info.moduleName);
    std::wstring builtApk = FindBuiltApkInTree(JoinPath(modDir, L"build\\outputs\\apk\\debug"));
    if (builtApk.empty()) {
        builtApk = FindBuiltApkInTree(JoinPath(modDir, L"build\\outputs\\apk"));
    }
    if (builtApk.empty()) {
        report(L"[ERROR] Gradle succeeded, but no debug .apk file was found under build/outputs/apk.\n");
        return 1;
    }

    std::wstring destApk = req.outputApk;
    if (destApk.empty()) {
        destApk = JoinPath(req.baseDir, L"output\\" + FileNameOnly(projDir) + L".apk");
    }
    EnsureDirectoryTree(ParentDir(destApk));
    std::wstring tmpOut = destApk + L".tmp";
    if (!CopyFileW(builtApk.c_str(), tmpOut.c_str(), FALSE) ||
        !MoveFileExW(tmpOut.c_str(), destApk.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpOut.c_str());
        report(L"[ERROR] Could not copy APK to: " + destApk + L"\n");
        return 1;
    }

    outApkPath = destApk;
    WIN32_FILE_ATTRIBUTE_DATA attr{};
    double kb = 0.0;
    if (GetFileAttributesExW(destApk.c_str(), GetFileExInfoStandard, &attr)) {
        uint64_t bytes = (static_cast<uint64_t>(attr.nFileSizeHigh) << 32) | attr.nFileSizeLow;
        kb = static_cast<double>(bytes) / 1024.0;
    }
    wchar_t doneLine[512]{};
    swprintf_s(doneLine, L"APK -> %s (%.1f KB)\n", destApk.c_str(), kb);
    report(doneLine);
    return 0;
}

} // namespace san
