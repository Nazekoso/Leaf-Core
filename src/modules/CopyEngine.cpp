#include "CopyEngine.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include <aclapi.h>
#include <sddl.h>
#include <algorithm>

namespace Copies {

std::string Hex(const void* p, size_t n) {
    static const char d[] = "0123456789abcdef"; std::string s;
    for (size_t i = 0; i < n; ++i) { BYTE b = ((const BYTE*)p)[i]; s += d[b >> 4]; s += d[b & 15]; }
    return s;
}
std::string Hex(const std::wstring& s) { return Hex(s.data(), s.size() * 2); }
bool Unhex(const std::string& s, std::vector<BYTE>& out) {
    auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    out.clear();
    if (s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) { int a = v(s[i]), b = v(s[i + 1]); if (a < 0 || b < 0) return false; out.push_back((BYTE)(a * 16 + b)); }
    return true;
}
std::wstring Wide(const std::vector<BYTE>& b) { return std::wstring((const wchar_t*)b.data(), b.size() / 2); }

bool ReadFields(const std::string& text, Fields& out) {
    for (size_t i = 0; i < text.size();) {
        size_t n = text.find('\n', i), q = text.find('=', i);
        if (n == std::string::npos || q == std::string::npos || q > n) return false;
        out[text.substr(i, q - i)] = text.substr(q + 1, n - q - 1);
        i = n + 1;
    }
    return true;
}

std::wstring Dir(const wchar_t* sub) { std::wstring d = Settings::Dir(); return d.empty() ? d : d + L"\\" + sub; }

bool ReadAll(HANDLE h, std::vector<BYTE>& out) {
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > (8 << 20)) return false;
    out.resize((size_t)sz.QuadPart); DWORD n = 0;
    return ReadFile(h, out.data(), (DWORD)out.size(), &n, nullptr) && n == out.size();
}

// A copy that is put back with administrator rights must have been written with them: the folder is
// the user's, and any program of theirs could leave a file there.
static bool AdminOnly(HANDLE h) {
    PSID owner = nullptr; PACL acl = nullptr; PSECURITY_DESCRIPTOR sd = nullptr;
    if (GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &acl, nullptr, &sd) != ERROR_SUCCESS) return false;
    auto admin = [](PSID s) { return IsWellKnownSid(s, WinBuiltinAdministratorsSid) || IsWellKnownSid(s, WinLocalSystemSid); };
    bool ok = owner && acl && admin(owner);
    for (DWORD i = 0; ok && i < acl->AceCount; ++i) {
        ACCESS_ALLOWED_ACE* a = nullptr;
        if (!GetAce(acl, i, (void**)&a)) ok = false;
        else if (a->Header.AceType == ACCESS_ALLOWED_ACE_TYPE) ok = admin(&a->SidStart) || !(a->Mask & (FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL));
        else if (a->Header.AceType != ACCESS_DENIED_ACE_TYPE) ok = false;
    }
    LocalFree(sd);
    return ok;
}

DWORD Load(const std::wstring& file, std::string& text, bool& trusted) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ | READ_CONTROL, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    std::vector<BYTE> b;
    DWORD r = ReadAll(h, b) ? 0 : ERROR_FILE_CORRUPT;
    text.assign((const char*)b.data(), b.size());
    trusted = !r && AdminOnly(h);
    CloseHandle(h);
    return r;
}

DWORD Save(const wchar_t* sub, const wchar_t* ext, const std::string& s, bool admin, std::wstring& file) {
    std::wstring dir = Dir(sub);
    if (dir.empty()) return ERROR_PATH_NOT_FOUND;
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return GetLastError();
    SECURITY_ATTRIBUTES sa{ sizeof(sa) }; PSECURITY_DESCRIPTOR sd = nullptr;
    if (admin && Sys::IsElevated()) {
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"O:BAD:P(A;;FA;;;BA)(A;;FA;;;SY)(A;;FR;;;AU)", SDDL_REVISION_1, &sd, nullptr)) return GetLastError();
        sa.lpSecurityDescriptor = sd;
    }
    SYSTEMTIME t; GetLocalTime(&t);
    HANDLE h = INVALID_HANDLE_VALUE; DWORD err = 0;
    for (int i = 0; i < 100; ++i) {
        wchar_t n[64]; swprintf_s(n, L"\\%04d%02d%02d-%02d%02d%02d-%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, i);
        file = dir + n + ext;
        h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, sd ? &sa : nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        err = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (err != ERROR_FILE_EXISTS) break;
    }
    if (sd) LocalFree(sd);
    if (err) return err;
    DWORD n = 0;
    if (!WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr) || n != s.size() || !FlushFileBuffers(h)) { err = GetLastError(); if (!err) err = ERROR_WRITE_FAULT; }
    CloseHandle(h);
    std::string back; bool trusted = false;
    if (!err && (err = Load(file, back, trusted)) == 0 && back != s) err = ERROR_CRC;
    if (err) DeleteFileW(file.c_str());
    return err;
}

std::vector<std::wstring> List(const wchar_t* sub, const wchar_t* ext) {
    std::vector<std::wstring> out;
    std::wstring dir = Dir(sub);
    WIN32_FIND_DATAW f;
    HANDLE h = dir.empty() ? INVALID_HANDLE_VALUE : FindFirstFileW((dir + L"\\*" + ext).c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return out;
    do out.push_back(dir + L"\\" + f.cFileName); while (FindNextFileW(h, &f));
    FindClose(h);
    std::sort(out.rbegin(), out.rend());
    return out;
}

std::wstring Now() {
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t w[32]; swprintf_s(w, L"%04d-%02d-%02d %02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    return w;
}

std::wstring Mark(const std::wstring& what) {
    uint64_t h = 1469598103934665603ull;
    for (wchar_t c : what) { h ^= (uint16_t)c; h *= 1099511628211ull; }
    wchar_t b[20]; swprintf_s(b, L"%016llx;", (unsigned long long)h);
    return b;
}
bool Marked(const wchar_t* key, const std::wstring& what) { return Settings::Get(key).find(Mark(what)) != std::wstring::npos; }
bool SetMarked(const wchar_t* key, const std::wstring& what, bool on) {
    std::wstring v = Settings::Get(key), m = Mark(what);
    if (size_t k = v.find(m); k != std::wstring::npos) v.erase(k, m.size());
    if (on) v += m;
    return Settings::Set(key, v);
}

bool Security(const std::wstring& text) {
    std::wstring l = text; for (auto& c : l) c = (wchar_t)towlower(c);
    for (auto* k : { L"bitdefender", L"kaspersky", L"\\eset", L"eset ", L"avast", L"\\avg", L"avg ", L"norton", L"mcafee", L"malwarebytes", L"sophos", L"trend micro", L"defender",
                     L"securityhealth", L"antivirus", L"crowdstrike", L"sentinelone", L"avira", L"f-secure", L"panda security" })
        if (l.find(k) != std::wstring::npos) return true;
    return false;
}

}
