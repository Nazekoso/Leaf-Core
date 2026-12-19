#include "UpdaterEngine.h"
#include "../core/Lang.h"
#include "../core/Sys.h"

namespace Updater {

namespace {
int CellWidth(wchar_t c) {
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0xA4CF && c != 0x303F) || (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6))
        return 2;
    if (c >= 0xDC00 && c <= 0xDFFF) return 0;   // low surrogate: counted with its high half
    return 1;
}

std::wstring Trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
}

// Characters whose starting cell lies in [c0, c1).
std::wstring Slice(const std::wstring& line, int c0, int c1) {
    std::wstring out;
    int col = 0;
    for (wchar_t ch : line) {
        if (col >= c0 && col < c1) out += ch;
        else if (CellWidth(ch) == 0 && !out.empty() && col - 1 >= c0 && col - 1 < c1) out += ch;
        col += CellWidth(ch);
    }
    return Trim(out);
}

bool IsDashLine(const std::wstring& s) {
    if (s.size() < 10) return false;
    for (wchar_t c : s) if (c != L'-') return false;
    return true;
}

std::wstring LastSegment(const std::wstring& line) {
    // Spinner frames and progress bars are drawn with '\r'; keep what is finally visible.
    size_t p = line.find_last_of(L'\r');
    return p == std::wstring::npos ? line : line.substr(p + 1);
}
}

bool IsValidId(const std::wstring& id) {
    if (id.empty() || id.size() > 128 || id[0] == L'-' || id[0] == L'.') return false;
    for (wchar_t c : id)
        if (!(iswalnum(c) && c < 128) && c != L'.' && c != L'-' && c != L'_' && c != L'+') return false;
    return true;
}

std::vector<Package> ParseUpgradeTable(const std::vector<std::wstring>& raw) {
    std::vector<std::wstring> lines;
    for (auto& l : raw) lines.push_back(LastSegment(l));
    std::vector<Package> out;
    int table = 0;
    for (size_t i = 1; i < lines.size(); ++i) {
        if (!IsDashLine(lines[i])) continue;
        const std::wstring& header = lines[i - 1];
        std::vector<int> starts;
        int col = 0;
        wchar_t prev = L' ';
        for (wchar_t ch : header) {
            if (ch != L' ' && prev == L' ') starts.push_back(col);
            prev = ch;
            col += CellWidth(ch);
        }
        if (starts.size() < 4) continue;   // Name, Id, Version, Available[, Source]
        starts.push_back(1 << 20);
        for (size_t j = i + 1; j < lines.size(); ++j) {
            const std::wstring& row = lines[j];
            if (Trim(row).empty() || IsDashLine(row)) break;
            Package p;
            p.name = Slice(row, starts[0], starts[1]);
            p.id = Slice(row, starts[1], starts[2]);
            p.installed = Slice(row, starts[2], starts[3]);
            p.available = Slice(row, starts[3], starts[4]);
            if (starts.size() > 5) p.source = Slice(row, starts[4], starts[5]);
            if (p.id.empty() || p.available.empty()) break;   // footer such as "N actualizaciones disponibles."
            // A row whose id cell contains spaces means the columns did not line up: unusable.
            p.valid = IsValidId(p.id) && p.id.find(L'\x2026') == std::wstring::npos;
            p.explicitTarget = table > 0;
            out.push_back(std::move(p));
        }
        ++table;
    }
    return out;
}

ScanResult Scan(const std::atomic<bool>* cancel, DWORD timeoutMs) {
    ScanResult r;
    std::vector<std::wstring> lines;
    auto pr = Sys::Run(L"winget.exe", L"upgrade --accept-source-agreements --disable-interactivity",
        [&](const std::wstring& l, bool overwrite) { if (!overwrite) lines.push_back(l); }, cancel, timeoutMs);
    if (!pr.started) {
        r.startError = pr.startError;
        r.wingetMissing = pr.startError == ERROR_FILE_NOT_FOUND || pr.startError == ERROR_PATH_NOT_FOUND;
        return r;
    }
    r.exitCode = pr.exitCode;
    r.cancelled = pr.cancelled; r.timedOut = pr.timedOut;
    if (r.cancelled || r.timedOut) return r;   // partial output: never act on it
    r.packages = ParseUpgradeTable(lines);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        std::wstring s = Trim(LastSegment(*it));
        if (s.size() > 3) { r.lastLine = s; break; }
    }
    return r;
}

UpgradeResult Upgrade(const Package& p, const std::function<void(const std::wstring&)>& onLine,
                      const std::atomic<bool>* cancel, DWORD timeoutMs) {
    UpgradeResult r;
    if (!p.valid || !IsValidId(p.id)) { r.startError = ERROR_INVALID_PARAMETER; return r; }
    std::wstring args = L"upgrade --id \"" + p.id + L"\" --exact --silent --accept-package-agreements --accept-source-agreements --disable-interactivity";
    if (IsValidId(p.source)) args += L" --source \"" + p.source + L"\"";
    auto pr = Sys::Run(L"winget.exe", args, [&](const std::wstring& l, bool) {
        std::wstring s = Trim(LastSegment(l));
        // Skip spinner frames; keep human-readable status lines.
        if (s.size() > 2) { r.lastLine = s; if (onLine) onLine(s); }
    }, cancel, timeoutMs);
    r.started = pr.started;
    r.cancelled = pr.cancelled; r.timedOut = pr.timedOut;
    r.startError = pr.startError;
    r.exitCode = pr.exitCode;
    return r;
}

std::wstring DescribeExit(DWORD code) {   // text only: in the interface language when it is shown
    wchar_t hex[24]; swprintf_s(hex, L" (0x%08X)", code);
    switch (code) {
    case 0: return T(L"Completado");
    case 0x8A15002B: return std::wstring(T(L"No hay una actualización aplicable")) + hex;
    case 0x8A150011: return std::wstring(T(L"El hash del instalador no coincide")) + hex;
    case 0x8A150014: return std::wstring(T(L"Paquete no encontrado")) + hex;
    case 0x8A150019: return std::wstring(T(L"Requiere permisos de administrador")) + hex;
    case 0x8A150109: return std::wstring(T(L"Se requiere reiniciar para terminar")) + hex;
    case 0x8A150101: return std::wstring(T(L"La aplicación está en uso")) + hex;
    case 0x8A150102: return std::wstring(T(L"Ya hay otra instalación en curso")) + hex;
    }
    wchar_t b[32]; swprintf_s(b, L"0x%08X", code);
    return Lang::Fmt(T(L"Error {0}"), { b });
}

}
