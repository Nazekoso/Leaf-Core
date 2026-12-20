#include "CpuTempEngine.h"
#include <intrin.h>
#include <vector>

namespace CpuTemp {

namespace {
constexpr DWORD kDevType = 41394u << 16;
constexpr DWORD kIoctlLoad = kDevType | (0x821 << 2);
constexpr DWORD kIoctlExec = kDevType | (0x841 << 2);
constexpr uint32_t kThmTconCurTmp = 0x00059800;

std::wstring Brand() {
    int r[4]; char b[49] = {};
    __cpuid(r, 0x80000000);
    if ((unsigned)r[0] < 0x80000004) return {};
    for (int i = 0; i < 3; ++i) { __cpuid(r, 0x80000002 + i); memcpy(b + i * 16, r, 16); }
    std::wstring w; for (char c : b) if (c) w += (wchar_t)(unsigned char)c;
    return w;
}

bool SupportedAmd() {
    int r[4]; __cpuid(r, 0);
    char v[13] = {}; memcpy(v, &r[1], 4); memcpy(v + 4, &r[3], 4); memcpy(v + 8, &r[2], 4);
    if (strcmp(v, "AuthenticAMD") != 0) return false;
    __cpuid(r, 1);
    unsigned fam = (r[0] >> 8) & 0xF;
    if (fam == 0xF) fam += (r[0] >> 20) & 0xFF;
    return fam == 0x17 || fam == 0x19 || fam == 0x1A;
}
}

double DecodeTctl(uint32_t raw, double offset) {
    double t = (raw >> 21) * 0.125;
    if ((raw & 0x80000) || (raw & 0x30000) == 0x30000) t -= 49;
    t += offset;
    return t > 0 && t < 125 ? t : -1;
}

double TdieOffset(const std::wstring& b) {
    auto has = [&](const wchar_t* s) { return b.find(s) != std::wstring::npos; };
    if (has(L"1600X") || has(L"1700X") || has(L"1800X")) return -20;
    if (has(L"Threadripper 19") || has(L"Threadripper 29")) return -27;
    if (has(L"2700X")) return -10;
    return 0;
}

Reader::Reader() {
    if (!SupportedAmd()) return;
    HRSRC rs = FindResourceW(nullptr, L"PAWNIO_AMD17", MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    HGLOBAL rg = rs ? LoadResource(nullptr, rs) : nullptr;
    const void* blob = rg ? LockResource(rg) : nullptr;
    DWORD size = rs ? SizeofResource(nullptr, rs) : 0;
    if (!blob || !size) return;
    // Fails without PawnIO installed or without administrator rights: then "No disponible".
    HANDLE h = CreateFileW(L"\\\\?\\GLOBALROOT\\Device\\PawnIO", GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<BYTE> copy((const BYTE*)blob, (const BYTE*)blob + size);
    DWORD n = 0;
    if (!DeviceIoControl(h, kIoctlLoad, copy.data(), size, nullptr, 0, &n, nullptr)) { CloseHandle(h); return; }
    dev_ = h;
    offset_ = TdieOffset(Brand());
}

Reader::~Reader() { if (dev_ != INVALID_HANDLE_VALUE) CloseHandle(dev_); }

double Reader::Read() {
    if (!Available()) return -1;
    BYTE in[32 + 8] = {};
    memcpy(in, "ioctl_read_smn", 14);
    uint64_t addr = kThmTconCurTmp; memcpy(in + 32, &addr, 8);
    uint64_t out = 0; DWORD n = 0;
    if (!DeviceIoControl(dev_, kIoctlExec, in, sizeof(in), &out, sizeof(out), &n, nullptr) || n < sizeof(out)) return -1;
    return DecodeTctl((uint32_t)out, offset_);
}

}
