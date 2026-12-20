#include "DrivesEngine.h"
#include "../core/Sys.h"
#include <winioctl.h>
#include <wbemidl.h>
#include <comdef.h>
#include <algorithm>
#include <map>
#pragma comment(lib, "wbemuuid.lib")

namespace Drives {

namespace {

struct Handle {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE x) : h(x) {}
    ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
};

std::wstring Trim(std::wstring s) {
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\0')) s.pop_back();
    size_t i = 0; while (i < s.size() && s[i] == L' ') ++i;
    return s.substr(i);
}
std::wstring FromAnsi(const char* p) { std::wstring r; while (p && *p) r += (wchar_t)(unsigned char)*p++; return Trim(r); }

bool QueryProp(HANDLE h, STORAGE_PROPERTY_ID id, std::vector<uint8_t>& out) {
    STORAGE_PROPERTY_QUERY q{}; q.PropertyId = id; q.QueryType = PropertyStandardQuery;
    out.assign(4096, 0); DWORD n = 0;
    return DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), out.data(), (DWORD)out.size(), &n, nullptr) && n >= 8;
}

uint64_t Le(const uint8_t* p, int bytes) { uint64_t v = 0; for (int i = bytes - 1; i >= 0; --i) v = (v << 8) | p[i]; return v; }

bool ReadNvme(HANDLE h, Health& out) {
    const DWORD len = 512;
    std::vector<uint8_t> buf(FIELD_OFFSET(STORAGE_PROPERTY_QUERY, AdditionalParameters) + sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) + len);
    auto* q = (STORAGE_PROPERTY_QUERY*)buf.data();
    auto* d = (STORAGE_PROTOCOL_SPECIFIC_DATA*)q->AdditionalParameters;
    q->PropertyId = StorageDeviceProtocolSpecificProperty; q->QueryType = PropertyStandardQuery;
    d->ProtocolType = ProtocolTypeNvme; d->DataType = NVMeDataTypeLogPage;
    d->ProtocolDataRequestValue = 2;   // NVME_LOG_PAGE_HEALTH_INFO
    d->ProtocolDataRequestSubValue = 0;
    d->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA); d->ProtocolDataLength = len;
    DWORD n = 0;
    if (!DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, buf.data(), (DWORD)buf.size(), buf.data(), (DWORD)buf.size(), &n, nullptr)) return false;
    auto* desc = (STORAGE_PROTOCOL_DATA_DESCRIPTOR*)buf.data();
    if (desc->Version != sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) || desc->Size != sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR)) return false;
    auto* rd = &desc->ProtocolSpecificData;
    if (rd->ProtocolDataOffset < sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) || rd->ProtocolDataLength < len) return false;
    const uint8_t* log = (const uint8_t*)rd + rd->ProtocolDataOffset;
    if (log + len > buf.data() + buf.size()) return false;
    DecodeNvmeHealth(log, out);
    return true;
}

bool AtaCommand(HANDLE h, BYTE feature, DWORD ioctl, std::vector<uint8_t>& out) {
    SENDCMDINPARAMS in{}; in.cBufferSize = 512;
    in.irDriveRegs.bFeaturesReg = feature; in.irDriveRegs.bSectorCountReg = 1; in.irDriveRegs.bSectorNumberReg = 1;
    in.irDriveRegs.bCylLowReg = SMART_CYL_LOW; in.irDriveRegs.bCylHighReg = SMART_CYL_HI;
    in.irDriveRegs.bDriveHeadReg = 0xA0; in.irDriveRegs.bCommandReg = SMART_CMD;
    out.assign(sizeof(SENDCMDOUTPARAMS) + 512, 0); DWORD n = 0;
    return DeviceIoControl(h, ioctl, &in, sizeof(in) - 1, out.data(), (DWORD)out.size(), &n, nullptr) != FALSE;
}

bool ReadAta(HANDLE h, bool ssd, Health& out) {
    std::vector<uint8_t> o;
    if (!AtaCommand(h, READ_ATTRIBUTES, SMART_RCV_DRIVE_DATA, o)) return false;
    DecodeAtaSmart(((SENDCMDOUTPARAMS*)o.data())->bBuffer, ssd, out);
    if (AtaCommand(h, RETURN_SMART_STATUS, SMART_SEND_DRIVE_COMMAND, o)) {
        auto* r = (IDEREGS*)((SENDCMDOUTPARAMS*)o.data())->bBuffer;
        if (r->bCylLowReg == 0x4F && r->bCylHighReg == 0xC2) out.smartOk = 1;
        else if (r->bCylLowReg == 0xF4 && r->bCylHighReg == 0x2C) out.smartOk = 0;
    }
    return true;
}

// ---- WMI (Storage Management API) ----
struct Com {
    bool init = false;
    Com() { init = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
    ~Com() { if (init) CoUninitialize(); }
};

struct Wmi {
    IWbemServices* svc = nullptr;
    explicit Wmi(const wchar_t* ns) {
        IWbemLocator* loc = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)&loc))) return;
        if (SUCCEEDED(loc->ConnectServer(_bstr_t(ns), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc)))
            CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        loc->Release();
    }
    ~Wmi() { if (svc) svc->Release(); }
    // __PATH of the first instance the query returns.
    std::wstring PathOf(const std::wstring& wql) {
        std::wstring r;
        IEnumWbemClassObject* en = nullptr;
        if (!svc || FAILED(svc->ExecQuery(_bstr_t(L"WQL"), _bstr_t(wql.c_str()), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) return r;
        IWbemClassObject* o = nullptr; ULONG got = 0;
        if (en->Next(WBEM_INFINITE, 1, &o, &got) == S_OK && got) {
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(o->Get(L"__PATH", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR) r = v.bstrVal;
            VariantClear(&v); o->Release();
        }
        en->Release();
        return r;
    }
    // Calls `method` on the instance with Boolean inputs; returns the out-parameters object.
    HRESULT Call(const std::wstring& path, const wchar_t* cls, const wchar_t* method,
                 const std::vector<std::pair<const wchar_t*, bool>>& in, IWbemClassObject** out) {
        *out = nullptr;
        if (!svc || path.empty()) return E_FAIL;
        IWbemClassObject* c = nullptr, *def = nullptr, *args = nullptr;
        HRESULT hr = svc->GetObject(_bstr_t(cls), 0, nullptr, &c, nullptr);
        if (SUCCEEDED(hr)) hr = c->GetMethod(method, 0, &def, nullptr);
        if (SUCCEEDED(hr) && def) {
            hr = def->SpawnInstance(0, &args);
            for (auto& [name, val] : in) if (SUCCEEDED(hr)) { VARIANT v; VariantInit(&v); v.vt = VT_BOOL; v.boolVal = val ? VARIANT_TRUE : VARIANT_FALSE; hr = args->Put(name, 0, &v, 0); }
        }
        if (SUCCEEDED(hr)) hr = svc->ExecMethod(_bstr_t(path.c_str()), _bstr_t(method), 0, nullptr, args, out, nullptr);
        if (args) args->Release(); if (def) def->Release(); if (c) c->Release();
        return hr;
    }
};
long GetLong(IWbemClassObject* o, const wchar_t* name, long def = -1) {
    VARIANT v; VariantInit(&v); long r = def;
    if (o && SUCCEEDED(o->Get(name, 0, &v, nullptr, nullptr)) && v.vt != VT_NULL && v.vt != VT_EMPTY && SUCCEEDED(VariantChangeType(&v, &v, 0, VT_I4))) r = v.lVal;
    VariantClear(&v); return r;
}

std::wstring VolumeKey(const Volume& v) {   // "\\?\Volume{guid}" without the trailing backslash
    std::wstring p = v.guidPath; if (!p.empty() && p.back() == L'\\') p.pop_back(); return p;
}

#ifdef WT_TEST_HOOKS
// Dry run for the UI tests: WT_TEST_DRIVES_DRYRUN="D=7,E=13" makes the scan of D: ask for a spot fix,
// E: for an offline repair; nothing touches the disks.
bool DryRun() { wchar_t b[8]; return GetEnvironmentVariableW(L"WT_TEST_DRIVES_DRYRUN", b, 8) != 0; }
int DryScan(wchar_t letter) {
    wchar_t b[256]; if (!GetEnvironmentVariableW(L"WT_TEST_DRIVES_DRYRUN", b, 256)) return 4;
    std::wstring s = b;
    for (size_t i = 0; i + 2 < s.size(); ++i) if (towupper(s[i]) == towupper(letter) && s[i + 1] == L'=') return _wtoi(s.c_str() + i + 2);
    return 4;
}
#endif

}   // namespace

std::wstring VendorOf(const std::wstring& model0) {
    std::wstring m; for (wchar_t c : model0) m += (wchar_t)towupper(c);
    static const std::pair<const wchar_t*, const wchar_t*> kV[] = {
        { L"SAMSUNG", L"Samsung" }, { L"WDC", L"Western Digital" }, { L"WD ", L"Western Digital" }, { L"WESTERN DIGITAL", L"Western Digital" },
        { L"SANDISK", L"SanDisk" }, { L"SEAGATE", L"Seagate" }, { L"ST", L"Seagate" }, { L"TOSHIBA", L"Toshiba" }, { L"KIOXIA", L"Kioxia" },
        { L"CRUCIAL", L"Crucial" }, { L"CT", L"Crucial" }, { L"MICRON", L"Micron" }, { L"KINGSTON", L"Kingston" }, { L"INTEL", L"Intel" },
        { L"HGST", L"HGST" }, { L"HITACHI", L"Hitachi" }, { L"SK HYNIX", L"SK hynix" }, { L"HYNIX", L"SK hynix" }, { L"ADATA", L"ADATA" },
        { L"CORSAIR", L"Corsair" }, { L"SABRENT", L"Sabrent" }, { L"TEAM", L"Team Group" }, { L"PNY", L"PNY" }, { L"LEXAR", L"Lexar" },
        { L"PATRIOT", L"Patriot" }, { L"GIGABYTE", L"Gigabyte" }, { L"MSI", L"MSI" }, { L"SILICON POWER", L"Silicon Power" } };
    std::wstring s = m;
    if (s.rfind(L"NVME ", 0) == 0) s = s.substr(5);
    for (auto& [k, v] : kV) {
        size_t n = wcslen(k);
        if (s.compare(0, n, k) == 0) {
            if ((wcscmp(k, L"ST") == 0 || wcscmp(k, L"CT") == 0) && !(s.size() > n && iswdigit(s[n]))) continue;   // ST1000..., CT500...
            return v;
        }
    }
    if (m.find(L"SAMSUNG") != std::wstring::npos) return L"Samsung";
    if (m.find(L"WD BLACK") != std::wstring::npos || m.find(L"WDC") != std::wstring::npos) return L"Western Digital";
    return L"";
}

const wchar_t* KindText(Kind k) {   // i18n-table
    switch (k) {
    case Kind::Hdd: return L"Disco duro (HDD)";
    case Kind::SataSsd: return L"SSD SATA";
    case Kind::NvmeSsd: return L"SSD NVMe";
    case Kind::OtherSsd: return L"SSD";
    default: return L"Tipo desconocido";   // end-table
    }
}

void DecodeNvmeHealth(const uint8_t* p, Health& h) {
    h.source = true;
    h.critical = p[0];
    int k = (int)Le(p + 1, 2);
    if (k > 200 && k < 400) h.tempC = k - 273;
    if (p[3] <= 100) h.sparePct = p[3];
    if (p[4] <= 100) h.spareThreshold = p[4];
    h.lifePct = std::max(0, 100 - (int)p[5]);   // Percentage Used may exceed 100
    double units = (double)Le(p + 48, 8);       // data units written, 1000 x 512 bytes each
    h.writtenTB = units * 512000.0 / 1e12;
    h.powerOnHours = (int64_t)Le(p + 128, 8);
    h.mediaErrors = (int64_t)Le(p + 160, 8);
}

void DecodeAtaSmart(const uint8_t* d, bool ssd, Health& h) {
    h.source = true;
    int life = -1, lifePrio = 99;
    for (int i = 0; i < 30; ++i) {
        const uint8_t* a = d + 2 + i * 12;
        int id = a[0]; if (!id) continue;
        int cur = a[3];
        uint64_t raw = Le(a + 5, 6);
        switch (id) {
        case 5: h.reallocated = (int64_t)(raw & 0xFFFFFFFF); break;
        case 9: h.powerOnHours = (int64_t)(raw & 0xFFFFFFFF); break;
        case 194: if (h.tempC < 0 && (raw & 0xFF) > 0 && (raw & 0xFF) < 100) h.tempC = (int)(raw & 0xFF); break;
        case 190: if (h.tempC < 0 && (raw & 0xFF) > 0 && (raw & 0xFF) < 100) h.tempC = (int)(raw & 0xFF); break;
        case 197: h.pending = (int64_t)(raw & 0xFFFFFFFF); break;
        case 198: h.uncorrectable = (int64_t)(raw & 0xFFFFFFFF); break;
        case 241: if (ssd) h.writtenTB = (double)raw * 512.0 / 1e12; break;   // total LBAs written (512-byte units)
        default: break;
        }
        // Remaining-life attributes, normalised 100 -> 0 (most specific first).
        if (ssd && cur > 0 && cur <= 100) {
            int prio = id == 231 ? 0 : id == 233 ? 1 : id == 177 ? 2 : id == 202 ? 3 : id == 169 ? 4 : 99;
            if (prio < lifePrio) { lifePrio = prio; life = cur; }
        }
    }
    if (life >= 0) h.lifePct = life;
}

Assessment Assess(Kind kind, const Health& h) {
    Assessment a;
    if (!h.source && h.tempC < 0) return a;   // nothing reliable: Unknown
    a.state = State::Good;
    auto bad = [&](const wchar_t* r) { a.state = State::Bad; a.reasons.push_back(r); };
    auto watch = [&](const wchar_t* r) { if (a.state == State::Good) a.state = State::Watch; a.reasons.push_back(r); };
    if (h.smartOk == 0) bad(L"La unidad informa de un fallo inminente (SMART).");
    if (h.critical > 0) {
        if (h.critical & 0x04) bad(L"La unidad informa de que su fiabilidad está degradada.");
        if (h.critical & 0x08) bad(L"La unidad se ha puesto en modo de solo lectura.");
        if (h.critical & 0x01) bad(L"La reserva de bloques de repuesto está por debajo del mínimo.");
        if (h.critical & 0x02) watch(L"La unidad ha superado su temperatura de trabajo.");
    }
    if (h.pending > 0 || h.uncorrectable > 0) bad(L"Hay sectores que no se pueden leer.");
    if (h.reallocated > 0) { if (h.reallocated >= 50) bad(L"Muchos sectores dañados se han sustituido por otros de reserva."); else watch(L"Algunos sectores dañados se han sustituido por otros de reserva."); }
    if (h.mediaErrors > 0) watch(L"La unidad ha registrado errores de lectura o escritura.");
    if (h.lifePct >= 0) { if (h.lifePct <= 5) bad(L"La vida útil estimada está casi agotada."); else if (h.lifePct <= 20) watch(L"Queda poca vida útil estimada."); }
    if (h.sparePct >= 0 && h.spareThreshold >= 0 && h.sparePct <= h.spareThreshold + 5 && !(h.critical > 0 && (h.critical & 0x01))) watch(L"Quedan pocos bloques de repuesto.");
    int hot = kind == Kind::Hdd ? 55 : 70;
    if (h.tempC >= hot) watch(L"La temperatura es alta.");
    return a;
}

std::vector<Disk> List() {
    std::vector<Disk> out;
    for (int n = 0; n < 32; ++n) {
        std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(n);
        Handle h(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        Handle hr(h.ok() ? INVALID_HANDLE_VALUE : CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        HANDLE dev = h.ok() ? h.h : hr.h;
        if (dev == INVALID_HANDLE_VALUE) continue;
        Disk d; d.number = n;
        std::vector<uint8_t> b;
        STORAGE_BUS_TYPE bus = BusTypeUnknown;
        if (QueryProp(dev, StorageDeviceProperty, b)) {
            auto* sd = (STORAGE_DEVICE_DESCRIPTOR*)b.data();
            std::wstring vendor = sd->VendorIdOffset ? FromAnsi((const char*)b.data() + sd->VendorIdOffset) : L"";
            std::wstring prod = sd->ProductIdOffset ? FromAnsi((const char*)b.data() + sd->ProductIdOffset) : L"";
            if (vendor == L"NVMe" || vendor == L"ATA" || vendor.empty()) d.model = prod; else d.model = vendor + L" " + prod;
            if (d.model.rfind(L"NVMe ", 0) == 0) d.model = d.model.substr(5);
            bus = sd->BusType;
            d.usb = bus == BusTypeUsb;
        }
        d.vendor = VendorOf(d.model);
        bool seek = true, seekKnown = false;
        if (QueryProp(dev, StorageDeviceSeekPenaltyProperty, b)) { seek = ((DEVICE_SEEK_PENALTY_DESCRIPTOR*)b.data())->IncursSeekPenalty != FALSE; seekKnown = true; }
        if (bus == BusTypeNvme) d.kind = Kind::NvmeSsd;
        else if (seekKnown) d.kind = seek ? Kind::Hdd : (bus == BusTypeSata || bus == BusTypeAta ? Kind::SataSsd : Kind::OtherSsd);
        GET_LENGTH_INFORMATION len{}; DWORD got = 0;
        if (DeviceIoControl(dev, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &len, sizeof(len), &got, nullptr)) d.size = (uint64_t)len.Length.QuadPart;
        if (h.ok()) {
            bool ssd = d.kind != Kind::Hdd;
            if (bus == BusTypeNvme) ReadNvme(dev, d.h);
            else if (bus == BusTypeSata || bus == BusTypeAta) ReadAta(dev, ssd, d.h);
        }
        if (d.h.tempC < 0 && QueryProp(dev, StorageDeviceTemperatureProperty, b)) {
            auto* td = (STORAGE_TEMPERATURE_DATA_DESCRIPTOR*)b.data();
            if (td->InfoCount > 0 && td->TemperatureInfo[0].Temperature > 0 && td->TemperatureInfo[0].Temperature < 120) d.h.tempC = td->TemperatureInfo[0].Temperature;
        }
        if (d.size) out.push_back(std::move(d));
    }
    // Lettered volumes, each under the disk that holds its first extent.
    wchar_t win[MAX_PATH] = L"C"; GetWindowsDirectoryW(win, MAX_PATH);
    wchar_t name[MAX_PATH];
    HANDLE f = FindFirstVolumeW(name, MAX_PATH);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            Volume v; v.guidPath = name;
            wchar_t paths[512] = {}; DWORD len = 0;
            if (GetVolumePathNamesForVolumeNameW(name, paths, 512, &len))
                for (wchar_t* p = paths; *p; p += wcslen(p) + 1) if (wcslen(p) == 3 && p[1] == L':') { v.letter = (wchar_t)towupper(p[0]); break; }
            if (!v.letter) continue;
            std::wstring dev = VolumeKey(v);
            Handle vh(CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
            int disk = -1;
            if (vh.ok()) {
                std::vector<uint8_t> eb(sizeof(VOLUME_DISK_EXTENTS) + 8 * sizeof(DISK_EXTENT)); DWORD n = 0;
                if (DeviceIoControl(vh.h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, eb.data(), (DWORD)eb.size(), &n, nullptr)) {
                    auto* e = (VOLUME_DISK_EXTENTS*)eb.data();
                    if (e->NumberOfDiskExtents) disk = (int)e->Extents[0].DiskNumber;
                }
                ULONG dirty = 0;
                if (DeviceIoControl(vh.h, FSCTL_IS_VOLUME_DIRTY, nullptr, 0, &dirty, sizeof(dirty), &n, nullptr)) v.dirty = (dirty & VOLUME_IS_DIRTY) ? 1 : 0;
            }
            wchar_t label[MAX_PATH] = {}, fs[64] = {};
            if (GetVolumeInformationW(name, label, MAX_PATH, nullptr, nullptr, nullptr, fs, 64)) { v.label = label; v.fs = fs; }
            ULARGE_INTEGER fr{}, tot{};
            if (GetDiskFreeSpaceExW(name, &fr, &tot, nullptr)) { v.total = tot.QuadPart; v.free = fr.QuadPart; }
            v.system = towupper(win[0]) == v.letter;
            for (auto& d : out) if (d.number == disk) { d.vols.push_back(v); break; }
        } while (FindNextVolumeW(f, name, MAX_PATH));
        FindVolumeClose(f);
    }
    for (auto& d : out) std::sort(d.vols.begin(), d.vols.end(), [](const Volume& a, const Volume& b) { return a.letter < b.letter; });
    // System disk first, then by number.
    std::stable_sort(out.begin(), out.end(), [](const Disk& a, const Disk& b) {
        bool sa = std::any_of(a.vols.begin(), a.vols.end(), [](auto& v) { return v.system; });
        bool sb = std::any_of(b.vols.begin(), b.vols.end(), [](auto& v) { return v.system; });
        return sa != sb ? sa : a.number < b.number; });
    return out;
}

bool ScanClean(int s) { return s == 0 || s == 4; }
bool NeedsRepair(int s) { return s == 6 || s == 7 || s == 13; }

namespace {
RepairResult RunRepair(const Volume& v, bool spotFix) {
    RepairResult r;
#ifdef WT_TEST_HOOKS
    if (DryRun()) {
        static std::wstring fixed;   // letters "repaired" in this dry run: their next scan is clean
        Sleep(1200); r.ok = true;
        if (spotFix) { fixed += v.letter; r.status = 1; }
        else r.status = fixed.find(v.letter) != std::wstring::npos ? 4 : DryScan(v.letter);
        return r;
    }
#endif
    Com com;
    Wmi w(L"ROOT\\Microsoft\\Windows\\Storage");
    std::wstring key = VolumeKey(v) + L"\\";
    std::wstring wql = L"SELECT * FROM MSFT_Volume WHERE Path='";
    for (wchar_t c : key) { if (c == L'\\' || c == L'\'') wql += L'\\'; wql += c; }
    wql += L"'";
    std::wstring path = w.PathOf(wql);
    IWbemClassObject* out = nullptr;
    HRESULT hr = w.Call(path, L"MSFT_Volume", L"Repair", { { L"OfflineScanAndFix", false }, { L"Scan", !spotFix }, { L"SpotFix", spotFix } }, &out);
    if (FAILED(hr) || !out) { r.error = (DWORD)hr; return r; }
    long ret = GetLong(out, L"ReturnValue");
    r.status = (int)GetLong(out, L"Output");
    out->Release();
    r.ok = ret == 0; r.error = ret == 0 ? 0 : (DWORD)ret;
    return r;
}
}

RepairResult Scan(const Volume& v) { return RunRepair(v, false); }
RepairResult SpotFix(const Volume& v) { return RunRepair(v, true); }

DWORD ScheduleBootCheck(const Volume& v) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) return 0;
#endif
    std::wstring sys = Sys::WindowsDir() + L"\\System32\\fsutil.exe";
    std::wstring arg = std::wstring(L"dirty set ") + v.letter + L":";
    Sys::ProcResult p = Sys::Run(sys, arg, [](const std::wstring&, bool) {}, nullptr, 30000);
    return !p.started ? (p.startError ? p.startError : ERROR_GEN_FAILURE) : p.exitCode;
}

int DaysSinceOptimized(const Volume& v) {
    std::wstring key = VolumeKey(v);
    size_t b = key.find(L"Volume{"); if (b == std::wstring::npos) return -1;
    std::wstring sub = L"SOFTWARE\\Microsoft\\Dfrg\\Statistics\\" + key.substr(b);
    SYSTEMTIME st{}; DWORD sz = sizeof(st);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, sub.c_str(), L"LastRunTime", RRF_RT_REG_BINARY, nullptr, &st, &sz) != ERROR_SUCCESS || st.wYear < 2000) return -1;
    FILETIME ft, now; if (!SystemTimeToFileTime(&st, &ft)) return -1;
    GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER a{ { ft.dwLowDateTime, ft.dwHighDateTime } }, c{ { now.dwLowDateTime, now.dwHighDateTime } };
    if (c.QuadPart < a.QuadPart) return 0;
    return (int)((c.QuadPart - a.QuadPart) / (10000000ull * 86400));
}

int DefragRecommended(const Volume& v) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) { Sleep(600); return 1; }
#endif
    Com com;
    Wmi w(L"ROOT\\CIMV2");
    std::wstring wql = std::wstring(L"SELECT * FROM Win32_Volume WHERE DriveLetter='") + v.letter + L":'";
    IWbemClassObject* out = nullptr;
    if (FAILED(w.Call(w.PathOf(wql), L"Win32_Volume", L"DefragAnalysis", {}, &out)) || !out) return -1;
    long ret = GetLong(out, L"ReturnValue"), rec = GetLong(out, L"DefragRecommended", -1);
    out->Release();
    return ret == 0 ? (rec ? 1 : 0) : -1;
}

namespace {
DWORD RunDefrag(const Volume& v, const wchar_t* sw, const std::atomic<bool>* cancel) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) { for (int i = 0; i < 15 && !(cancel && *cancel); ++i) Sleep(100); return 0; }
#endif
    std::wstring exe = Sys::WindowsDir() + L"\\System32\\defrag.exe";
    std::wstring arg = std::wstring(1, v.letter) + L": " + sw;
    Sys::ProcResult p = Sys::Run(exe, arg, [](const std::wstring&, bool) {}, cancel, 0);
    if (!p.started) return p.startError ? p.startError : ERROR_GEN_FAILURE;
    if (p.cancelled) return ERROR_CANCELLED;
    return p.exitCode;
}
}
DWORD ReTrim(const Volume& v, const std::atomic<bool>* cancel) { return RunDefrag(v, L"/L /U", cancel); }
DWORD Defrag(const Volume& v, const std::atomic<bool>* cancel) { return RunDefrag(v, L"/D /U", cancel); }

}
