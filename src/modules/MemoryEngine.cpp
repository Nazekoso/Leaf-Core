#include "MemoryEngine.h"
#include <map>

namespace Memory {

Board ParseSmbios(const BYTE* raw, size_t size) {
    Board b;
    if (size < 8) return b;
    DWORD len; memcpy(&len, raw + 4, 4);
    const BYTE* p = raw + 8, *end = p + std::min<size_t>(len, size - 8);
    while (end - p >= 4 && p[1] >= 4 && p[1] <= end - p) {
        const BYTE type = p[0], n = p[1], *str = p + n, *s = str;
        while (end - s >= 2 && (s[0] || s[1])) ++s;   // the strings end with two zeros
        if (end - s < 2) break;
        if (type == 17 && n >= 0x15) {                // memory device: one per slot, empty ones too
            ++b.slots;
            WORD w; memcpy(&w, p + 0x0C, 2);
            uint64_t mb = w == 0xFFFF ? 0 : w & 0x8000 ? (w & 0x7FFF) / 1024 : w;
            if (w == 0x7FFF && n >= 0x20) { DWORD x; memcpy(&x, p + 0x1C, 4); mb = x & 0x7FFFFFFF; }
            if (mb) {
                std::string slot; const BYTE* q = str;
                for (int i = 1; i < p[0x10] && q < s; ++i) q += strnlen((const char*)q, s - q) + 1;
                if (p[0x10] && q < s) slot.assign((const char*)q, strnlen((const char*)q, s - q));
                b.modules.push_back({ std::wstring(slot.begin(), slot.end()), mb });
            }
        }
        if (type == 127) break;
        p = s + 2;
    }
    return b;
}

Board ReadBoard() {
    UINT n = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    std::vector<BYTE> raw(n);
    if (!n || GetSystemFirmwareTable('RSMB', 0, raw.data(), n) != n) return {};
    return ParseSmbios(raw.data(), raw.size());
}

void ReadSizes(State& s, const Board& b) {
    ULONGLONG kb = 0;
    if (GetPhysicallyInstalledSystemMemory(&kb)) s.installedMb = kb / 1024;
    else for (auto& m : b.modules) s.installedMb += m.mb;
    MEMORYSTATUSEX m{ sizeof(m) };
    if (GlobalMemoryStatusEx(&m)) s.usableMb = m.ullTotalPhys >> 20;
}

Cause Judge(const State& s) {
    if ((s.truncate && (!s.installedMb || (s.truncate >> 20) < s.installedMb)) || s.remove || s.cpus) return Cause::Limited;
    if (!s.usableMb || s.installedMb <= s.usableMb) return Cause::Fine;
    const uint64_t gone = s.installedMb - s.usableMb;
    return gone * 4 > s.installedMb && gone > 1536 ? Cause::Missing : Cause::Fine;
}

std::wstring Summary(const Board& b) {
    std::map<uint64_t, int> by; std::wstring r;
    for (auto& m : b.modules) ++by[m.mb];
    for (auto& [mb, n] : by) r += (r.empty() ? L"" : L" + ") + std::to_wstring(n) + L" \x00D7 " + FormatBytes(mb << 20);
    return r;
}

}
