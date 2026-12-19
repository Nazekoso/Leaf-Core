#include "Settings.h"
#include <shlobj.h>
#include <fstream>
#include <sstream>

namespace {
std::wstring g_override;

std::wstring ReadFileUtf8(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    std::string data;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (1 << 20)) {
        data.resize((size_t)sz.QuadPart);
        DWORD rd = 0;
        if (!ReadFile(h, data.data(), (DWORD)data.size(), &rd, nullptr)) rd = 0;
        data.resize(rd);
    }
    CloseHandle(h);
    if (data.size() >= 3 && (uint8_t)data[0] == 0xEF && (uint8_t)data[1] == 0xBB && (uint8_t)data[2] == 0xBF) data.erase(0, 3);
    return Utf8ToWide(data);
}

bool WriteFileAtomic(const std::wstring& path, const std::wstring& text) {
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string utf8(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), utf8.data(), n, nullptr, nullptr);
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    BOOL ok = WriteFile(h, utf8.data(), (DWORD)utf8.size(), &wr, nullptr) && wr == utf8.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    // Replace in one step so a crash never leaves a half-written exclusion list.
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(tmp.c_str()); return false; }
    return true;
}

std::wstring Trim(std::wstring s) {
    size_t a = s.find_first_not_of(L" \t\r\n"), b = s.find_last_not_of(L" \t\r\n");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}
}

namespace Settings {

void OverrideDir(const std::wstring& dir) { g_override = dir; }

std::wstring Dir() {
    if (!g_override.empty()) { CreateDirectoryW(g_override.c_str(), nullptr); return g_override; }
    PWSTR p = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &p))) dir = p;
    CoTaskMemFree(p);
    if (dir.empty()) return {};
    std::wstring old = dir + L"\\WindowsToolkit";
    dir += L"\\LeafCore";
    // First run of Leaf Core: copy the Windows Toolkit preferences once. The old folder is never modified.
    if (CreateDirectoryW(dir.c_str(), nullptr))
        for (const wchar_t* f : { L"\\settings.ini", L"\\exclusions.txt" })
            CopyFileW((old + f).c_str(), (dir + f).c_str(), TRUE);
    return dir;
}

std::wstring Get(const std::wstring& key) {
    std::wstring d = Dir();
    if (d.empty()) return {};
    std::wistringstream in(ReadFileUtf8(d + L"\\settings.ini"));
    for (std::wstring line; std::getline(in, line);) {
        line = Trim(line);
        if (line.size() > key.size() && line.compare(0, key.size(), key) == 0 && line[key.size()] == L'=') return Trim(line.substr(key.size() + 1));
    }
    return {};
}

bool Set(const std::wstring& key, const std::wstring& value) {
    std::wstring d = Dir();
    if (d.empty()) return false;
    // Rewrite settings.ini keeping every other line; an empty value removes the key.
    std::wistringstream in(ReadFileUtf8(d + L"\\settings.ini"));
    std::wstring out;
    for (std::wstring line; std::getline(in, line);) {
        std::wstring t = Trim(line);
        if (t.empty() || (t.size() > key.size() && t.compare(0, key.size(), key) == 0 && t[key.size()] == L'=')) continue;
        out += t + L"\n";
    }
    if (!value.empty()) out += key + L"=" + value + L"\n";
    return WriteFileAtomic(d + L"\\settings.ini", out);
}

std::wstring GetTheme() {
    std::wstring v = Get(L"theme");
    return v == L"light" || v == L"dark" ? v : L"";
}

void SetTheme(const std::wstring& v) { Set(L"theme", v); }

IdSet LoadExclusions() {
    IdSet ids;
    std::wstring d = Dir();
    if (d.empty()) return ids;
    std::wistringstream in(ReadFileUtf8(d + L"\\exclusions.txt"));
    for (std::wstring line; std::getline(in, line);) {
        line = Trim(line);
        if (!line.empty() && line[0] != L'#') ids.insert(line);
    }
    return ids;
}

bool SaveExclusions(const IdSet& ids) {
    std::wstring d = Dir();
    if (d.empty()) return false;
    std::wstring text = L"# Leaf Core: apps blocked from updates (WinGet ids, or arp:... for apps without one)\n";
    for (auto& id : ids) text += id + L"\n";
    return WriteFileAtomic(d + L"\\exclusions.txt", text);
}

}
