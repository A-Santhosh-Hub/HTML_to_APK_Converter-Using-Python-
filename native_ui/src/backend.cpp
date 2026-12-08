#include "backend.h"

#include <commdlg.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <set>
#include <sstream>
#include <thread>

namespace san {

namespace {

void PostOwnedString(HWND hwnd, UINT msg, const std::wstring& str) {
    auto* copy = new std::wstring(str);
    if (!PostMessageW(hwnd, msg, 0, reinterpret_cast<LPARAM>(copy))) {
        delete copy;
    }
}

std::wstring GetEnvVar(const wchar_t* name) {
    DWORD len = GetEnvironmentVariableW(name, nullptr, 0);
    if (len == 0) return L"";
    std::wstring buf(len, L'\0');
    DWORD written = GetEnvironmentVariableW(name, buf.data(), len);
    if (written == 0) return L"";
    buf.resize(written);
    return buf;
}

std::wstring FullPathOf(const std::wstring& path) {
    if (path.empty()) return L"";
    DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed == 0) return path;
    std::wstring out(needed, L'\0');
    DWORD written = GetFullPathNameW(path.c_str(), needed, out.data(), nullptr);
    if (written == 0) return path;
    out.resize(written);
    return out;
}

std::wstring ExpandHome(const std::wstring& path) {
    if (path.empty()) return L"";
    if (path[0] == L'~' && (path.size() == 1 || path[1] == L'\\' || path[1] == L'/')) {
        std::wstring home = GetEnvVar(L"USERPROFILE");
        if (!home.empty()) {
            return home + path.substr(1);
        }
    }
    return path;
}

std::wstring LowerAscii(std::wstring s) {
    for (wchar_t& ch : s) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return s;
}

std::string ReadBytesPrefix(const std::wstring& path, size_t maxBytes, uint64_t& totalSize, bool tail) {
    totalSize = 0;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0) {
        CloseHandle(h);
        return "";
    }
    totalSize = static_cast<uint64_t>(size.QuadPart);
    size_t toRead = static_cast<size_t>(std::min<uint64_t>(totalSize, maxBytes));
    if (tail && totalSize > toRead) {
        LARGE_INTEGER pos{};
        pos.QuadPart = static_cast<LONGLONG>(totalSize - toRead);
        SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
    }
    std::string data(toRead, '\0');
    DWORD bytesRead = 0;
    if (!ReadFile(h, data.data(), static_cast<DWORD>(toRead), &bytesRead, nullptr)) {
        CloseHandle(h);
        return "";
    }
    data.resize(bytesRead);
    CloseHandle(h);
    return data;
}

std::wstring NormalizeLineEndings(std::wstring text) {
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\r') {
            out.push_back(L'\n');
            if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
        } else {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::string JsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char ch : in) {
        switch (ch) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", ch);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
        }
    }
    return out;
}

// Minimal strict JSON string parser for flat {"k": "v"} maps and {"ok": bool, ...} payloads.
bool ParseJsonStringAt(const std::string& src, size_t& i, std::string& out) {
    if (i >= src.size() || src[i] != '\"') return false;
    ++i;
    out.clear();
    while (i < src.size()) {
        char ch = src[i++];
        if (ch == '\"') return true;
        if (ch == '\\') {
            if (i >= src.size()) return false;
            char esc = src[i++];
            switch (esc) {
                case '\"': out.push_back('\"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 > src.size()) return false;
                    uint32_t cp = 0;
                    for (int k = 0; k < 4; ++k) {
                        char h = src[i++];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= (h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                        else return false;
                    }
                    if (cp < 0x80) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(ch);
        }
    }
    return false;
}

void SkipWs(const std::string& src, size_t& i) {
    while (i < src.size() && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' || src[i] == '\n')) ++i;
}

std::map<std::string, std::string> ParseFlatJsonMap(const std::string& src) {
    std::map<std::string, std::string> result;
    size_t i = 0;
    SkipWs(src, i);
    if (i >= src.size() || src[i] != '{') return result;
    ++i;
    while (i < src.size()) {
        SkipWs(src, i);
        if (i < src.size() && src[i] == '}') break;
        std::string key;
        if (!ParseJsonStringAt(src, i, key)) break;
        SkipWs(src, i);
        if (i >= src.size() || src[i] != ':') break;
        ++i;
        SkipWs(src, i);
        if (i < src.size() && src[i] == '\"') {
            std::string val;
            if (!ParseJsonStringAt(src, i, val)) break;
            result[key] = val;
        } else if (src.compare(i, 4, "true") == 0) {
            result[key] = "true";
            i += 4;
        } else if (src.compare(i, 5, "false") == 0) {
            result[key] = "false";
            i += 5;
        } else {
            size_t start = i;
            while (i < src.size() && src[i] != ',' && src[i] != '}') ++i;
            result[key] = src.substr(start, i - start);
        }
        SkipWs(src, i);
        if (i < src.size() && src[i] == ',') {
            ++i;
            continue;
        }
        break;
    }
    return result;
}

int ParseJdkVersion(const std::wstring& home) {
    if (home.empty()) return 0;
    if (!FileExists(JoinPath(home, L"bin\\java.exe")) || !FileExists(JoinPath(home, L"bin\\javac.exe"))) {
        return 0;
    }
    uint64_t sz = 0;
    std::string content = ReadBytesPrefix(JoinPath(home, L"release"), 8192, sz, false);
    if (content.empty()) return 0;
    const std::string key = "JAVA_VERSION=\"";
    size_t pos = content.find(key);
    while (pos != std::string::npos) {
        if (pos == 0 || content[pos - 1] == '\n' || content[pos - 1] == '\r') {
            size_t start = pos + key.size();
            int ver = 0;
            while (start < content.size() && std::isdigit(static_cast<unsigned char>(content[start]))) {
                ver = ver * 10 + (content[start] - '0');
                ++start;
            }
            return ver;
        }
        pos = content.find(key, pos + 1);
    }
    return 0;
}

bool IsSupportedJdk(const std::wstring& home) {
    int v = ParseJdkVersion(home);
    return v == 17 || v == 18 || v == 19;
}

std::vector<std::wstring> GlobJdkDirs(const std::wstring& parent) {
    std::vector<std::wstring> found;
    if (!DirExists(parent)) return found;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(parent, L"jdk*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return found;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
            found.push_back(JoinPath(parent, fd.cFileName));
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(found.rbegin(), found.rend());
    return found;
}

std::wstring FindJava(const std::wstring& managedRoot) {
    std::vector<std::wstring> candidates;
    candidates.push_back(JoinPath(managedRoot, L"jdk-17"));

    std::wstring javaHome = GetEnvVar(L"JAVA_HOME");
    if (!javaHome.empty()) candidates.push_back(javaHome);

    wchar_t javacBuf[MAX_PATH]{};
    if (SearchPathW(nullptr, L"javac.exe", nullptr, MAX_PATH, javacBuf, nullptr) > 0) {
        candidates.push_back(ParentDir(ParentDir(javacBuf)));
    }

    std::wstring pf = GetEnvVar(L"ProgramFiles");
    if (!pf.empty()) {
        for (const wchar_t* sub : {L"Java", L"Eclipse Adoptium", L"Microsoft", L"Zulu"}) {
            for (const auto& d : GlobJdkDirs(JoinPath(pf, sub))) candidates.push_back(d);
        }
        candidates.push_back(JoinPath(pf, L"Android\\Android Studio\\jbr"));
    }

    std::wstring localApp = GetEnvVar(L"LOCALAPPDATA");
    if (!localApp.empty()) {
        for (const wchar_t* sub : {L"Programs\\Eclipse Adoptium", L"Programs\\Microsoft", L"Programs\\Java"}) {
            for (const auto& d : GlobJdkDirs(JoinPath(localApp, sub))) candidates.push_back(d);
        }
    }

    for (const auto& c : candidates) {
        if (IsSupportedJdk(c)) return FullPathOf(c);
    }
    return L"";
}

bool SdkReady(const std::wstring& sdk) {
    if (sdk.empty()) return false;
    std::wstring plat = JoinPath(sdk, L"platforms\\android-34\\android.jar");
    std::wstring bt = JoinPath(sdk, L"build-tools\\34.0.0");
    return NonEmptyFileExists(plat) &&
           NonEmptyFileExists(JoinPath(bt, L"aapt2.exe")) &&
           NonEmptyFileExists(JoinPath(bt, L"apksigner.bat"));
}

std::wstring FindSdk(const std::wstring& managedRoot) {
    std::vector<std::wstring> candidates;
    candidates.push_back(JoinPath(managedRoot, L"android-sdk"));
    for (const wchar_t* env : {L"ANDROID_HOME", L"ANDROID_SDK_ROOT"}) {
        std::wstring v = GetEnvVar(env);
        if (!v.empty()) candidates.push_back(v);
    }
    std::wstring localApp = GetEnvVar(L"LOCALAPPDATA");
    if (!localApp.empty()) candidates.push_back(JoinPath(localApp, L"Android\\Sdk"));
    std::wstring home = GetEnvVar(L"USERPROFILE");
    if (!home.empty()) candidates.push_back(JoinPath(home, L"Android\\Sdk"));

    for (const auto& c : candidates) {
        if (SdkReady(c)) return FullPathOf(c);
    }
    return L"";
}

std::wstring DecodeBasicHtmlEntities(std::wstring s) {
    auto replaceAll = [&](const wchar_t* from, const wchar_t* to) {
        size_t flen = wcslen(from);
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::wstring::npos) {
            s.replace(pos, flen, to);
            pos += wcslen(to);
        }
    };
    replaceAll(L"&amp;", L"&");
    replaceAll(L"&lt;", L"<");
    replaceAll(L"&gt;", L">");
    replaceAll(L"&quot;", L"\"");
    replaceAll(L"&#39;", L"'");
    replaceAll(L"&apos;", L"'");
    replaceAll(L"&nbsp;", L" ");
    return s;
}

std::wstring QuoteArg(const std::wstring& arg) {
    bool needsQuotes = arg.empty() || arg.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes) return arg;
    std::wstring out = L"\"";
    for (size_t i = 0; i < arg.size(); ++i) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'\"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'\"');
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
        }
    }
    out.push_back(L'\"');
    return out;
}

std::wstring TimestampString() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[64]{};
    // Approximate microseconds via QueryPerformanceCounter % 1000000 so filenames stay unique.
    LARGE_INTEGER qpc{};
    QueryPerformanceCounter(&qpc);
    unsigned long us = static_cast<unsigned long>((st.wMilliseconds * 1000UL) + (qpc.LowPart % 1000UL));
    swprintf_s(buf, L"%04u%02u%02u_%02u%02u%02u_%06lu",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, us);
    return buf;
}

std::vector<wchar_t> BuildProcessEnvironmentBlock(const std::wstring& javaHome, const std::wstring& androidSdk) {
    std::map<std::wstring, std::wstring, bool (*)(const std::wstring&, const std::wstring&)> env(
        [](const std::wstring& a, const std::wstring& b) {
            return _wcsicmp(a.c_str(), b.c_str()) < 0;
        });

    LPWCH raw = GetEnvironmentStringsW();
    if (raw) {
        const wchar_t* p = raw;
        while (*p) {
            std::wstring entry(p);
            p += entry.size() + 1;
            size_t eq = entry.find(L'=', 1);
            if (eq != std::wstring::npos) {
                env[entry.substr(0, eq)] = entry.substr(eq + 1);
            }
        }
        FreeEnvironmentStringsW(raw);
    }

    env[L"PYTHONIOENCODING"] = L"utf-8";
    if (!javaHome.empty()) env[L"JAVA_HOME"] = javaHome;
    if (!androidSdk.empty()) {
        env[L"ANDROID_HOME"] = androidSdk;
        env[L"ANDROID_SDK_ROOT"] = androidSdk;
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

bool ParseDesktopLogFilename(const std::wstring& name, bool& isSetup, std::wstring& formattedTime) {
    // desktop_[setup_]YYYYMMDD_HHMMSS_ffffff.log
    if (name.rfind(L"desktop_", 0) != 0) return false;
    const std::wstring ext = L".log";
    if (name.size() < ext.size() || name.compare(name.size() - ext.size(), ext.size(), ext) != 0) return false;

    std::wstring stem = name.substr(8, name.size() - 8 - ext.size());
    isSetup = false;
    if (stem.rfind(L"setup_", 0) == 0) {
        isSetup = true;
        stem = stem.substr(6);
    }
    // Expect YYYYMMDD_HHMMSS_ffffff (22 chars)
    if (stem.size() != 22 || stem[8] != L'_' || stem[15] != L'_') return false;
    for (size_t i = 0; i < stem.size(); ++i) {
        if (i == 8 || i == 15) continue;
        if (!iswdigit(stem[i])) return false;
    }

    int month = _wtoi(stem.substr(4, 2).c_str());
    int day = _wtoi(stem.substr(6, 2).c_str());
    int hour = _wtoi(stem.substr(9, 2).c_str());
    int minute = _wtoi(stem.substr(11, 2).c_str());
    static const wchar_t* kMonths[] = {
        L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun",
        L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"
    };
    if (month < 1 || month > 12 || day < 1 || day > 31) return false;
    wchar_t buf[32]{};
    swprintf_s(buf, L"%02d %s %02d:%02d", day, kMonths[month - 1], hour, minute);
    formattedTime = buf;
    return true;
}

} // namespace

std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return L"";
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return L"";
    std::wstring out(needed, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return "";
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return "";
    std::string out(needed, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::vector<uint8_t> Base64Decode(const std::string& b64) {
    static const int8_t kTable[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    };
    std::vector<uint8_t> out;
    uint32_t val = 0;
    int valb = -8;
    for (unsigned char c : b64) {
        int8_t d = kTable[c];
        if (d == -1) {
            if (c == '=') break;
            continue;
        }
        val = (val << 6) + static_cast<uint32_t>(d);
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

std::wstring NormalizeSlashes(std::wstring path) {
    std::replace(path.begin(), path.end(), L'/', L'\\');
    return path;
}

std::wstring JoinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return NormalizeSlashes(b);
    if (b.empty()) return NormalizeSlashes(a);
    std::wstring left = NormalizeSlashes(a);
    std::wstring right = NormalizeSlashes(b);
    if (left.back() == L'\\') left.pop_back();
    if (!right.empty() && right.front() == L'\\') right.erase(right.begin());
    return left + L"\\" + right;
}

std::wstring ParentDir(const std::wstring& path) {
    std::wstring p = NormalizeSlashes(path);
    while (p.size() > 3 && p.back() == L'\\') p.pop_back();
    size_t pos = p.find_last_of(L'\\');
    if (pos == std::wstring::npos) return L"";
    if (pos == 2 && p[1] == L':') return p.substr(0, 3);
    return p.substr(0, pos);
}

std::wstring FileNameOnly(const std::wstring& path) {
    std::wstring p = NormalizeSlashes(path);
    size_t pos = p.find_last_of(L'\\');
    return (pos == std::wstring::npos) ? p : p.substr(pos + 1);
}

std::wstring FileStem(const std::wstring& path) {
    std::wstring name = FileNameOnly(path);
    size_t dot = name.find_last_of(L'.');
    return (dot == std::wstring::npos || dot == 0) ? name : name.substr(0, dot);
}

std::wstring Trim(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && iswspace(s[start])) ++start;
    size_t end = s.size();
    while (end > start && iswspace(s[end - 1])) --end;
    return s.substr(start, end - start);
}

bool FileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

bool NonEmptyFileExists(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    return data.nFileSizeHigh > 0 || data.nFileSizeLow > 0;
}

bool EnsureDirectoryTree(const std::wstring& path) {
    if (path.empty()) return false;
    if (DirExists(path)) return true;
    int rc = SHCreateDirectoryExW(nullptr, path.c_str(), nullptr);
    return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

std::wstring FindBaseDir() {
    wchar_t exePath[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::wstring dir = ParentDir(exePath);
    for (int i = 0; i < 4 && !dir.empty(); ++i) {
        if (FileExists(JoinPath(dir, L"converter.py"))) return dir;
        dir = ParentDir(dir);
    }
    wchar_t cwd[MAX_PATH]{};
    if (GetCurrentDirectoryW(MAX_PATH, cwd) > 0 && FileExists(JoinPath(cwd, L"converter.py"))) {
        return cwd;
    }
    return ParentDir(exePath);
}

std::wstring PreferencesFilePath() {
    std::wstring base = GetEnvVar(L"LOCALAPPDATA");
    if (base.empty()) base = JoinPath(GetEnvVar(L"USERPROFILE"), L".config");
    return JoinPath(JoinPath(base, L"HtmlToApkBuilder"), L"desktop.json");
}

std::map<std::wstring, std::wstring> ReadPreferences() {
    std::map<std::wstring, std::wstring> out;
    uint64_t total = 0;
    std::string raw = ReadBytesPrefix(PreferencesFilePath(), 128 * 1024, total, false);
    if (raw.empty()) return out;
    for (const auto& [k, v] : ParseFlatJsonMap(raw)) {
        out[Utf8ToWide(k)] = Utf8ToWide(v);
    }
    return out;
}

bool SavePreferences(const std::map<std::wstring, std::wstring>& prefs, std::wstring& errOut) {
    std::wstring path = PreferencesFilePath();
    std::wstring parent = ParentDir(path);
    if (!EnsureDirectoryTree(parent)) {
        errOut = L"Could not create preferences directory.";
        return false;
    }

    std::string json = "{\n";
    size_t idx = 0;
    for (const auto& [k, v] : prefs) {
        json += "  \"" + JsonEscape(WideToUtf8(k)) + "\": \"" + JsonEscape(WideToUtf8(v)) + "\"";
        if (++idx < prefs.size()) json += ",";
        json += "\n";
    }
    json += "}\n";

    std::wstring tempPath = path + L".tmp";
    HANDLE h = CreateFileW(tempPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        errOut = L"Could not write preferences file.";
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != json.size() || !MoveFileExW(tempPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tempPath.c_str());
        errOut = L"Could not save preferences file.";
        return false;
    }
    return true;
}

DetectedTools DetectTools(const std::map<std::wstring, std::wstring>& prefs, const std::wstring& baseDir) {
    std::wstring managed = JoinPath(baseDir, L".toolchain");
    auto itRoot = prefs.find(L"managed_root");
    if (itRoot != prefs.end() && !itRoot->second.empty()) {
        managed = ExpandHome(itRoot->second);
    }

    std::wstring java;
    auto itJava = prefs.find(L"java");
    if (itJava != prefs.end() && !itJava->second.empty()) {
        std::wstring candidate = FullPathOf(ExpandHome(itJava->second));
        if (IsSupportedJdk(candidate)) java = candidate;
    } else {
        java = FindJava(managed);
    }

    std::wstring sdk;
    auto itSdk = prefs.find(L"sdk");
    if (itSdk != prefs.end() && !itSdk->second.empty()) {
        std::wstring candidate = FullPathOf(ExpandHome(itSdk->second));
        if (SdkReady(candidate)) sdk = candidate;
    } else {
        sdk = FindSdk(managed);
    }
    return DetectedTools{java, sdk};
}

std::wstring ExtractHtmlTitle(const std::wstring& htmlPath) {
    uint64_t total = 0;
    std::string raw = ReadBytesPrefix(htmlPath, 64 * 1024, total, false);
    if (raw.empty()) return L"";
    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    size_t open = lower.find("<title");
    if (open == std::string::npos) return L"";
    size_t gt = lower.find('>', open);
    if (gt == std::string::npos) return L"";
    size_t close = lower.find("</title>", gt + 1);
    if (close == std::string::npos) return L"";

    std::wstring title = DecodeBasicHtmlEntities(Utf8ToWide(raw.substr(gt + 1, close - (gt + 1))));
    // Collapse whitespace.
    std::wstring collapsed;
    bool inWs = true;
    for (wchar_t ch : title) {
        if (iswspace(ch)) {
            if (!inWs && !collapsed.empty()) {
                collapsed.push_back(L' ');
                inWs = true;
            }
        } else {
            collapsed.push_back(ch);
            inWs = false;
        }
    }
    if (!collapsed.empty() && collapsed.back() == L' ') collapsed.pop_back();
    return collapsed;
}

std::wstring Slugify(const std::wstring& text) {
    std::wstring cleaned;
    for (wchar_t ch : LowerAscii(text)) {
        if ((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9')) {
            cleaned.push_back(ch);
        }
    }
    if (cleaned.size() > 30) cleaned.resize(30);
    if (!cleaned.empty() && cleaned[0] >= L'0' && cleaned[0] <= L'9') {
        return L"app" + cleaned;
    }
    return cleaned.empty() ? L"myapp" : cleaned;
}

bool ValidatePackage(const std::wstring& pkg) {
    static const std::set<std::wstring> kReserved = {
        L"abstract", L"assert", L"boolean", L"break", L"byte", L"case", L"catch", L"char",
        L"class", L"const", L"continue", L"default", L"do", L"double", L"else", L"enum",
        L"extends", L"false", L"final", L"finally", L"float", L"for", L"goto", L"if",
        L"implements", L"import", L"instanceof", L"int", L"interface", L"long", L"native",
        L"new", L"null", L"package", L"private", L"protected", L"public", L"return",
        L"short", L"static", L"strictfp", L"super", L"switch", L"synchronized", L"this",
        L"throw", L"throws", L"transient", L"true", L"try", L"void", L"volatile", L"while",
    };

    std::vector<std::wstring> parts;
    size_t start = 0;
    while (start <= pkg.size()) {
        size_t dot = pkg.find(L'.', start);
        if (dot == std::wstring::npos) {
            parts.push_back(pkg.substr(start));
            break;
        }
        parts.push_back(pkg.substr(start, dot - start));
        start = dot + 1;
    }
    if (parts.size() < 2) return false;
    for (const auto& part : parts) {
        if (part.empty()) return false;
        if (!(part[0] >= L'a' && part[0] <= L'z')) return false;
        for (size_t i = 1; i < part.size(); ++i) {
            wchar_t ch = part[i];
            if (!((ch >= L'a' && ch <= L'z') || (ch >= L'0' && ch <= L'9') || ch == L'_')) {
                return false;
            }
        }
        if (kReserved.count(part)) return false;
    }
    return true;
}

std::wstring DefaultPackage(const std::wstring& appName) {
    std::wstring slug = Slugify(appName);
    std::wstring pkg = L"com.santhosh." + slug;
    return ValidatePackage(pkg) ? pkg : (L"com.santhosh.app" + slug);
}

std::wstring ReadLogPreview(const std::wstring& path, size_t limitBytes) {
    uint64_t total = 0;
    std::string raw = ReadBytesPrefix(path, limitBytes, total, true);
    if (raw.empty()) return L"";
    std::wstring text = NormalizeLineEndings(Utf8ToWide(raw));
    if (total > limitBytes) {
        size_t nl = text.find(L'\n');
        std::wstring tail = (nl != std::wstring::npos) ? text.substr(nl + 1) : text;
        return L"[Showing the end of this log. Open the file for the full output.]\n\n" + tail;
    }
    return text;
}

std::wstring HistoryResult(const std::wstring& content) {
    // Look for last "Desktop result: <val>" line.
    const std::wstring prefix = L"Desktop result: ";
    std::wstring found;
    size_t pos = 0;
    while (pos < content.size()) {
        size_t nl = content.find(L'\n', pos);
        std::wstring line = (nl == std::wstring::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
        if (line.rfind(prefix, 0) == 0) {
            found = Trim(line.substr(prefix.size()));
        }
        if (nl == std::wstring::npos) break;
        pos = nl + 1;
    }
    if (!found.empty()) return found;
    if (content.find(L"[ERROR]") != std::wstring::npos ||
        content.find(L"BUILD FAILED") != std::wstring::npos ||
        content.find(L"error:") != std::wstring::npos) {
        return L"Failed";
    }
    if (content.find(L"Android build tools are ready.") != std::wstring::npos) return L"Tools ready";
    if (content.find(L"APK ->") != std::wstring::npos) return L"APK built";
    if (content.find(L"Open in Android Studio:") != std::wstring::npos) return L"Project generated";
    return L"Incomplete";
}

std::vector<HistoryEntry> ScanBuildHistory(const std::wstring& logDir) {
    std::vector<HistoryEntry> entries;
    if (!DirExists(logDir)) return entries;

    std::vector<std::wstring> filenames;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(logDir, L"desktop_*.log").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                filenames.push_back(fd.cFileName);
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    std::sort(filenames.rbegin(), filenames.rend());
    if (filenames.size() > 60) filenames.resize(60);

    for (const auto& name : filenames) {
        bool isSetup = false;
        std::wstring started;
        if (!ParseDesktopLogFilename(name, isSetup, started)) continue;
        std::wstring full = JoinPath(logDir, name);
        std::wstring preview = ReadLogPreview(full, 16384);
        entries.push_back(HistoryEntry{
            full,
            name,
            started,
            isSetup ? L"Tool setup" : L"Build",
            HistoryResult(preview)
        });
    }
    return entries;
}

std::wstring FindLatestDesktopLog(const std::wstring& logDir) {
    if (!DirExists(logDir)) return L"";
    std::wstring best;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(JoinPath(logDir, L"desktop_*.log").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                if (best.empty() || wcscmp(fd.cFileName, best.c_str()) > 0) {
                    best = fd.cFileName;
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return best.empty() ? L"" : JoinPath(logDir, best);
}

std::wstring FindPythonExecutable() {
    wchar_t buf[MAX_PATH]{};
    if (SearchPathW(nullptr, L"python.exe", nullptr, MAX_PATH, buf, nullptr) > 0) {
        std::wstring p(buf);
        // Skip Windows Store alias stub if a real installation exists, though if Store stub is the only one check size.
        if (LowerAscii(p).find(L"\\windowsapps\\python.exe") == std::wstring::npos || NonEmptyFileExists(p)) {
            if (LowerAscii(p).find(L"\\windowsapps\\") == std::wstring::npos) return p;
        }
    }

    std::wstring localApp = GetEnvVar(L"LOCALAPPDATA");
    if (!localApp.empty()) {
        std::wstring pyRoot = JoinPath(localApp, L"Programs\\Python");
        if (DirExists(pyRoot)) {
            std::vector<std::wstring> dirs;
            WIN32_FIND_DATAW fd{};
            HANDLE h = FindFirstFileW(JoinPath(pyRoot, L"Python3*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                        dirs.push_back(JoinPath(pyRoot, fd.cFileName));
                    }
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            std::sort(dirs.rbegin(), dirs.rend());
            for (const auto& d : dirs) {
                std::wstring exe = JoinPath(d, L"python.exe");
                if (FileExists(exe)) return exe;
            }
        }
    }

    if (SearchPathW(nullptr, L"py.exe", nullptr, MAX_PATH, buf, nullptr) > 0) {
        return buf;
    }
    return L"";
}

void StartBuildThread(HWND notifyHwnd, const BuildRequest& req) {
    std::thread([notifyHwnd, req]() {
        EnsureDirectoryTree(req.logDir);
        std::wstring logFile = JoinPath(req.logDir, L"desktop_" + TimestampString() + L".log");
        std::string utf8Log;

        std::ofstream logStream(logFile, std::ios::binary | std::ios::out);
        std::wstring savedLog = logStream.is_open() ? logFile : L"";

        auto writeLog = [&](const std::string& bytes) {
            if (logStream.is_open()) {
                logStream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                logStream.flush();
            }
        };

        int exitCode = 1;
        std::wstring python = FindPythonExecutable();
        if (python.empty()) {
            std::wstring err = L"Could not run or log the build: Python 3.10 or later was not found on PATH.\n";
            PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, err);
            writeLog(WideToUtf8(err));
        } else {
            std::vector<std::wstring> args;
            if (LowerAscii(FileNameOnly(python)) == L"py.exe") {
                args.push_back(L"-3");
            }
            args.push_back(L"-u");
            args.push_back(JoinPath(req.baseDir, L"converter.py"));
            args.push_back(L"--input"); args.push_back(req.source);
            args.push_back(L"--name"); args.push_back(req.name);
            args.push_back(L"--package"); args.push_back(req.packageId);
            args.push_back(L"--version-name"); args.push_back(req.versionName);
            if (!req.versionCode.empty()) {
                args.push_back(L"--version-code"); args.push_back(req.versionCode);
            }
            if (!req.advanced.entry.empty()) {
                args.push_back(L"--entry"); args.push_back(req.advanced.entry);
            }
            if (!req.advanced.icon.empty()) {
                args.push_back(L"--icon"); args.push_back(req.advanced.icon);
            }
            if (!req.advanced.orientation.empty()) {
                args.push_back(L"--orientation"); args.push_back(req.advanced.orientation);
            }
            if (!req.advanced.permissions.empty()) {
                args.push_back(L"--permissions"); args.push_back(req.advanced.permissions);
            }
            if (req.advanced.offline) args.push_back(L"--offline");
            if (req.advanced.spa) args.push_back(L"--spa");
            if (req.advanced.lowMemory) args.push_back(L"--low-memory");
            if (req.projectOnly) {
                args.push_back(L"--project-only");
            } else {
                args.push_back(L"--output"); args.push_back(req.outputApk);
            }

            std::wstring cmdLine = QuoteArg(python);
            for (const auto& a : args) {
                cmdLine += L" " + QuoteArg(a);
            }

            SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
            HANDLE hRead = nullptr, hWrite = nullptr;
            HANDLE hNullIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                         &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (CreatePipe(&hRead, &hWrite, &sa, 0)) {
                SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

                STARTUPINFOW si{};
                si.cb = sizeof(si);
                si.dwFlags = STARTF_USESTDHANDLES;
                si.hStdInput = hNullIn;
                si.hStdOutput = hWrite;
                si.hStdError = hWrite;

                PROCESS_INFORMATION pi{};
                std::vector<wchar_t> envBlock = BuildProcessEnvironmentBlock(
                    req.projectOnly ? L"" : req.javaHome,
                    req.projectOnly ? L"" : req.androidSdk);

                BOOL created = CreateProcessW(
                    nullptr, cmdLine.data(), nullptr, nullptr, TRUE,
                    CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                    envBlock.data(), req.baseDir.c_str(), &si, &pi);

                CloseHandle(hWrite);
                if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);

                if (!created) {
                    CloseHandle(hRead);
                    std::wstring err = L"Could not run or log the build: CreateProcess failed.\n";
                    PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, err);
                    writeLog(WideToUtf8(err));
                } else {
                    std::string pending;
                    char buffer[4096];
                    DWORD bytesRead = 0;
                    while (ReadFile(hRead, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
                        pending.append(buffer, bytesRead);
                        size_t pos = 0;
                        while (true) {
                            size_t nl = pending.find('\n', pos);
                            if (nl == std::string::npos) break;
                            std::string rawLine = pending.substr(pos, nl - pos + 1);
                            pos = nl + 1;
                            // Normalize CRLF -> LF for log display.
                            std::string clean;
                            clean.reserve(rawLine.size());
                            for (char ch : rawLine) {
                                if (ch != '\r') clean.push_back(ch);
                            }
                            writeLog(clean);
                            PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, Utf8ToWide(clean));
                        }
                        if (pos > 0) pending.erase(0, pos);
                    }
                    if (!pending.empty()) {
                        writeLog(pending);
                        PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, Utf8ToWide(pending));
                    }
                    CloseHandle(hRead);
                    WaitForSingleObject(pi.hProcess, INFINITE);
                    DWORD dwExit = 1;
                    GetExitCodeProcess(pi.hProcess, &dwExit);
                    exitCode = static_cast<int>(dwExit);
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);

                    std::string outcome = (exitCode != 0) ? "Failed"
                        : (req.projectOnly ? "Project generated" : "APK built");
                    writeLog("Desktop result: " + outcome + "\n");
                }
            } else {
                if (hNullIn != INVALID_HANDLE_VALUE) CloseHandle(hNullIn);
                std::wstring err = L"Could not run or log the build: pipe creation failed.\n";
                PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, err);
                writeLog(WideToUtf8(err));
            }
        }

        auto* done = new BuildDonePayload{
            exitCode,
            savedLog,
            req.projectOnly ? JoinPath(req.baseDir, L"build\\android_project") : req.outputApk,
            req.projectOnly
        };
        if (!PostMessageW(notifyHwnd, WM_APP_BUILD_DONE, 0, reinterpret_cast<LPARAM>(done))) {
            delete done;
        }
    }).detach();
}

void StartSetupThread(HWND notifyHwnd, const SetupRequest& req, SetupLicenseSession* licenseSession) {
    std::thread([notifyHwnd, req, licenseSession]() {
        EnsureDirectoryTree(req.logDir);
        std::wstring logFile = JoinPath(req.logDir, L"desktop_setup_" + TimestampString() + L".log");
        std::ofstream logStream(logFile, std::ios::binary | std::ios::out);
        std::wstring savedLog = logStream.is_open() ? logFile : L"";

        auto writeLog = [&](const std::string& bytes) {
            if (logStream.is_open()) {
                logStream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                logStream.flush();
            }
        };

        auto* done = new SetupDonePayload{};
        done->destination = req.destination;
        done->logFile = savedLog;

        std::wstring python = FindPythonExecutable();
        if (python.empty()) {
            done->error = L"Python 3.10 or later is required to download Android build tools.";
            std::wstring line = L"[ERROR] " + done->error + L"\n";
            writeLog(WideToUtf8(line));
            PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, line);
            PostMessageW(notifyHwnd, WM_APP_SETUP_DONE, 0, reinterpret_cast<LPARAM>(done));
            return;
        }

        std::vector<std::wstring> args;
        if (LowerAscii(FileNameOnly(python)) == L"py.exe") args.push_back(L"-3");
        args.push_back(L"-u");
        args.push_back(JoinPath(req.baseDir, L"toolchain.py"));
        args.push_back(L"--desktop-setup");
        args.push_back(L"--destination"); args.push_back(req.destination);
        if (!req.javaOverride.empty()) {
            args.push_back(L"--java"); args.push_back(req.javaOverride);
        }
        if (!req.sdkOverride.empty()) {
            args.push_back(L"--sdk"); args.push_back(req.sdkOverride);
        }

        std::wstring cmdLine = QuoteArg(python);
        for (const auto& a : args) cmdLine += L" " + QuoteArg(a);

        SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE outRead = nullptr, outWrite = nullptr;
        HANDLE inRead = nullptr, inWrite = nullptr;
        if (CreatePipe(&outRead, &outWrite, &sa, 0) && CreatePipe(&inRead, &inWrite, &sa, 0)) {
            SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
            SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = inRead;
            si.hStdOutput = outWrite;
            si.hStdError = outWrite;

            PROCESS_INFORMATION pi{};
            std::vector<wchar_t> envBlock = BuildProcessEnvironmentBlock(L"", L"");
            BOOL created = CreateProcessW(
                nullptr, cmdLine.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                envBlock.data(), req.baseDir.c_str(), &si, &pi);

            CloseHandle(outWrite);
            CloseHandle(inRead);

            if (!created) {
                CloseHandle(outRead);
                CloseHandle(inWrite);
                done->error = L"Could not start tool setup process.";
                std::wstring line = L"[ERROR] " + done->error + L"\n";
                writeLog(WideToUtf8(line));
                PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, line);
            } else {
                const std::string licPrefix = "__SDK_LICENSE_B64__:";
                const std::string resPrefix = "__SETUP_RESULT__:";
                std::string pending;
                char buffer[4096];
                DWORD bytesRead = 0;

                auto handleLine = [&](std::string line) {
                    line.erase(std::remove(line.begin(), line.end(), '\r'), line.end());
                    if (line.rfind(licPrefix, 0) == 0) {
                        std::string b64 = line.substr(licPrefix.size());
                        if (!b64.empty() && b64.back() == '\n') b64.pop_back();
                        std::vector<uint8_t> raw = Base64Decode(b64);
                        std::string termsUtf8(raw.begin(), raw.end());
                        licenseSession->terms = Utf8ToWide(termsUtf8);
                        licenseSession->accepted = false;
                        ResetEvent(licenseSession->responseEvent);
                        PostMessageW(notifyHwnd, WM_APP_SETUP_LICENSE, 0, reinterpret_cast<LPARAM>(licenseSession));
                        WaitForSingleObject(licenseSession->responseEvent, INFINITE);
                        const char* reply = licenseSession->accepted ? "y\n" : "n\n";
                        DWORD written = 0;
                        WriteFile(inWrite, reply, 2, &written, nullptr);
                    } else if (line.rfind(resPrefix, 0) == 0) {
                        auto parsed = ParseFlatJsonMap(line.substr(resPrefix.size()));
                        done->ok = (parsed["ok"] == "true");
                        done->javaPath = Utf8ToWide(parsed["java"]);
                        done->sdkPath = Utf8ToWide(parsed["sdk"]);
                        done->error = Utf8ToWide(parsed["error"]);
                        std::string outcome = done->ok ? "Tools ready"
                            : (parsed["cancelled"] == "true" ? "Cancelled" : "Failed");
                        writeLog("Desktop result: " + outcome + "\n");
                    } else {
                        writeLog(line);
                        PostOwnedString(notifyHwnd, WM_APP_LOG_LINE, Utf8ToWide(line));
                    }
                };

                while (ReadFile(outRead, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
                    pending.append(buffer, bytesRead);
                    size_t pos = 0;
                    while (true) {
                        size_t nl = pending.find('\n', pos);
                        if (nl == std::string::npos) break;
                        handleLine(pending.substr(pos, nl - pos + 1));
                        pos = nl + 1;
                    }
                    if (pos > 0) pending.erase(0, pos);
                }
                if (!pending.empty()) handleLine(pending);

                CloseHandle(outRead);
                CloseHandle(inWrite);
                WaitForSingleObject(pi.hProcess, INFINITE);
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
        } else {
            if (outRead) CloseHandle(outRead);
            if (outWrite) CloseHandle(outWrite);
            if (inRead) CloseHandle(inRead);
            if (inWrite) CloseHandle(inWrite);
            done->error = L"Could not create pipes for tool setup.";
        }

        if (!PostMessageW(notifyHwnd, WM_APP_SETUP_DONE, 0, reinterpret_cast<LPARAM>(done))) {
            delete done;
        }
    }).detach();
}

bool BrowseForFolder(HWND owner, const wchar_t* title, std::wstring& outPath) {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) {
        return false;
    }
    DWORD options = 0;
    dlg->GetOptions(&options);
    dlg->SetOptions(options | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);
    if (title) dlg->SetTitle(title);

    bool ok = false;
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR psz = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                outPath = psz;
                CoTaskMemFree(psz);
                ok = true;
            }
            item->Release();
        }
    }
    dlg->Release();
    return ok;
}

bool BrowseForOpenFile(HWND owner, const wchar_t* title, const wchar_t* filter, std::wstring& outPath) {
    wchar_t buf[MAX_PATH * 2]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = _countof(buf);
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        outPath = buf;
        return true;
    }
    return false;
}

bool BrowseForSaveFile(HWND owner, const wchar_t* title, const wchar_t* filter,
                       const wchar_t* defaultExt, const std::wstring& initialPath, std::wstring& outPath) {
    wchar_t buf[MAX_PATH * 2]{};
    std::wstring filename = FileNameOnly(initialPath);
    wcsncpy_s(buf, filename.c_str(), _TRUNCATE);
    std::wstring initDir = ParentDir(initialPath);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = _countof(buf);
    ofn.lpstrInitialDir = DirExists(initDir) ? initDir.c_str() : nullptr;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = defaultExt;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        outPath = buf;
        return true;
    }
    return false;
}

bool OpenShellPath(const std::wstring& path, std::wstring& errOut) {
    if (path.empty()) return false;
    HINSTANCE res = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        errOut = L"Could not open: " + path;
        return false;
    }
    return true;
}

void OpenExternalUrl(const std::wstring& url) {
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem) {
        CloseClipboard();
        return false;
    }
    void* locked = GlobalLock(mem);
    if (locked) {
        memcpy(locked, text.c_str(), bytes);
        GlobalUnlock(mem);
        SetClipboardData(CF_UNICODETEXT, mem);
    } else {
        GlobalFree(mem);
    }
    CloseClipboard();
    return true;
}

} // namespace san
