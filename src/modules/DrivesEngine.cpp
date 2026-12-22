#include "DrivesEngine.h"
#include "../core/Sys.h"
#include <winioctl.h>
#include <ntddscsi.h>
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
    if (AtaCommand(h, READ_THRESHOLDS, SMART_RCV_DRIVE_DATA, o)) DecodeAtaThresholds(((SENDCMDOUTPARAMS*)o.data())->bBuffer, out);
    if (AtaCommand(h, RETURN_SMART_STATUS, SMART_SEND_DRIVE_COMMAND, o)) {
        auto* r = (IDEREGS*)((SENDCMDOUTPARAMS*)o.data())->bBuffer;
        if (r->bCylLowReg == 0x4F && r->bCylHighReg == 0xC2) out.smartOk = 1;
        else if (r->bCylLowReg == 0xF4 && r->bCylHighReg == 0x2C) out.smartOk = 0;
    }
    return true;
}

// SATA disk behind a USB adapter: the same SMART read through SCSI/ATA translation. Read-only.
bool ReadUsbAta(HANDLE h, bool ssd, Health& out) {
    auto smart = [&](BYTE feature, uint8_t* data) {
        struct { SCSI_PASS_THROUGH_DIRECT p; ULONG align; UCHAR sense[32]; } s{};
        s.p.Length = sizeof(s.p); s.p.CdbLength = 12; s.p.SenseInfoLength = sizeof(s.sense);
        s.p.DataIn = SCSI_IOCTL_DATA_IN; s.p.DataTransferLength = 512; s.p.TimeOutValue = 5;
        s.p.DataBuffer = data; s.p.SenseInfoOffset = (ULONG)((uint8_t*)s.sense - (uint8_t*)&s);
        const UCHAR cdb[12] = { 0xA1, 4 << 1, 0x0E, feature, 1, 0, SMART_CYL_LOW, SMART_CYL_HI, 0xA0, SMART_CMD, 0, 0 };
        memcpy(s.p.Cdb, cdb, sizeof(cdb));
        DWORD n = 0;
        if (!DeviceIoControl(h, IOCTL_SCSI_PASS_THROUGH_DIRECT, &s, sizeof(s), &s, sizeof(s), &n, nullptr) || s.p.ScsiStatus) return false;
        uint8_t sum = 0; bool any = false;                 // the table carries a checksum: an adapter that answers rubbish is ignored
        for (int i = 0; i < 512; ++i) { sum = (uint8_t)(sum + data[i]); any |= data[i] != 0; }
        return any && sum == 0;
    };
    alignas(16) uint8_t d[512] = {};
    if (!smart(READ_ATTRIBUTES, d)) return false;
    DecodeAtaSmart(d, ssd, out);
    if (smart(READ_THRESHOLDS, d)) DecodeAtaThresholds(d, out);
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

// Windows' own view of a disk whose SMART cannot be read directly (SAS, RAID, some USB): its verdict and
// reliability counters. Zeros there usually mean "not reported", so they are not shown.
void ReadWindowsHealth(Wmi& w, int number, Health& h) {
    if (!w.svc) return;
    auto first = [&](const std::wstring& wql, const std::function<void(IWbemClassObject*)>& fn) {
        IEnumWbemClassObject* en = nullptr;
        if (FAILED(w.svc->ExecQuery(_bstr_t(L"WQL"), _bstr_t(wql.c_str()), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) return;
        IWbemClassObject* o = nullptr; ULONG got = 0;
        if (en->Next(10000, 1, &o, &got) == S_OK && got) { fn(o); o->Release(); }
        en->Release();
    };
    std::wstring path;
    first(L"SELECT * FROM MSFT_PhysicalDisk WHERE DeviceId='" + std::to_wstring(number) + L"'", [&](IWbemClassObject* o) {
        long s = GetLong(o, L"HealthStatus"); if (s >= 0 && s <= 2) h.windows = (int)s;
        VARIANT v; VariantInit(&v);
        if (SUCCEEDED(o->Get(L"__RELPATH", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR) path = v.bstrVal;
        VariantClear(&v); });
    if (path.empty()) return;
    first(L"ASSOCIATORS OF {" + path + L"} WHERE ResultClass=MSFT_StorageReliabilityCounter", [&](IWbemClassObject* o) {
        long t = GetLong(o, L"Temperature"), wear = GetLong(o, L"Wear"), hours = GetLong(o, L"PowerOnHours"), bad = GetLong(o, L"ReadErrorsUncorrected");
        if (h.tempC < 0 && t > 0 && t < 120) h.tempC = (int)t;
        if (wear > 0 && wear <= 100) h.lifePct = 100 - (int)wear;
        if (hours > 0) h.powerOnHours = hours;
        if (bad > 0) h.mediaErrors = bad; });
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
// WT_TEST_DRIVES_ONLY="7": the app sees nothing but that disk (a VHD), so a UI test cannot reach a real one.
bool TestDisk(int n) {
    wchar_t b[16]; if (!GetEnvironmentVariableW(L"WT_TEST_DRIVES_ONLY", b, 16)) return true;
    return _wtoi(b) == n;
}
#endif

const wchar_t* BusText(STORAGE_BUS_TYPE b) {
    switch (b) {
    case BusTypeSata: return L"SATA"; case BusTypeAta: return L"ATA"; case BusTypeNvme: return L"NVMe"; case BusTypeUsb: return L"USB";
    case BusTypeSas: return L"SAS"; case BusTypeScsi: return L"SCSI"; case BusTypeRAID: return L"RAID"; case BusTypeSd: return L"SD";
    case BusTypeMmc: return L"MMC"; case BusTypeiScsi: return L"iSCSI"; case BusTypeFibre: return L"Fibre Channel"; case BusType1394: return L"FireWire";
    case BusTypeVirtual: return L"Virtual"; case BusTypeFileBackedVirtual: return L"VHD"; case BusTypeSpaces: return L"Storage Spaces"; default: return L"";
    }
}

// Partition table and disk attributes. Data partitions are the ones Windows would give a letter to.
struct Part { uint64_t off, len; bool data; };
std::vector<Part> ReadLayout(HANDLE dev, Disk& d) {
    std::vector<Part> out;
    std::vector<uint8_t> b(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 160 * sizeof(PARTITION_INFORMATION_EX)); DWORD n = 0;
    if (DeviceIoControl(dev, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, nullptr, 0, b.data(), (DWORD)b.size(), &n, nullptr)) {
        static const GUID kData = { 0xEBD0A0A2, 0xB9E5, 0x4433, { 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 } },
            kLdmMeta = { 0x5808C8AA, 0x7E8F, 0x42E0, { 0x85, 0xD2, 0xE1, 0xE9, 0x04, 0x34, 0xCF, 0xB3 } },
            kLdmData = { 0xAF9B60A0, 0x1431, 0x4F62, { 0xBC, 0x68, 0x33, 0x11, 0x71, 0x4A, 0x69, 0xAD } },
            kSpaces = { 0xE75CAF8F, 0xF680, 0x4CEE, { 0xAF, 0xA3, 0xB0, 0x01, 0xE5, 0x6E, 0xFC, 0x2D } };
        auto* l = (DRIVE_LAYOUT_INFORMATION_EX*)b.data();
        d.gpt = l->PartitionStyle == PARTITION_STYLE_GPT ? 1 : l->PartitionStyle == PARTITION_STYLE_MBR ? 0 : -1;
        for (DWORD i = 0; i < l->PartitionCount; ++i) {
            auto& p = l->PartitionEntry[i];
            if (!p.PartitionLength.QuadPart) continue;
            bool data = false;
            if (p.PartitionStyle == PARTITION_STYLE_GPT) {
                data = IsEqualGUID(p.Gpt.PartitionType, kData) && !(p.Gpt.Attributes & (GPT_BASIC_DATA_ATTRIBUTE_HIDDEN | GPT_ATTRIBUTE_PLATFORM_REQUIRED));
                if (IsEqualGUID(p.Gpt.PartitionType, kLdmMeta) || IsEqualGUID(p.Gpt.PartitionType, kLdmData) || IsEqualGUID(p.Gpt.PartitionType, kSpaces)) d.dynamic = true;
            } else {
                BYTE t = p.Mbr.PartitionType;
                if (!t || t == 0x05 || t == 0x0F) continue;   // empty or extended container
                data = t == 0x06 || t == 0x07 || t == 0x0B || t == 0x0C || t == 0x0E;
                if (t == 0x42) d.dynamic = true;
            }
            ++d.partitions;
            out.push_back({ (uint64_t)p.StartingOffset.QuadPart, (uint64_t)p.PartitionLength.QuadPart, data });
        }
    }
    GET_DISK_ATTRIBUTES at{};
    if (DeviceIoControl(dev, IOCTL_DISK_GET_DISK_ATTRIBUTES, nullptr, 0, &at, sizeof(at), &n, nullptr)) {
        d.offline = (at.Attributes & DISK_ATTRIBUTE_OFFLINE) ? 1 : 0;
        d.readOnly = (at.Attributes & DISK_ATTRIBUTE_READ_ONLY) ? 1 : 0;
    }
    return out;
}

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
    h.readTB = (double)Le(p + 32, 8) * 512000.0 / 1e12;
    h.powerCycles = (int64_t)Le(p + 112, 8);
    h.powerOnHours = (int64_t)Le(p + 128, 8);
    h.unsafeStops = (int64_t)Le(p + 144, 8);
    h.errorLog = (int64_t)Le(p + 176, 8);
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
        h.attrs.push_back({ id, cur, a[4], -1, raw });
        switch (id) {
        case 5: h.reallocated = (int64_t)(raw & 0xFFFFFFFF); break;
        case 9: h.powerOnHours = (int64_t)(raw & 0xFFFFFFFF); break;
        case 12: h.powerCycles = (int64_t)(raw & 0xFFFFFFFF); break;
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

void DecodeAtaThresholds(const uint8_t* d, Health& h) {
    for (int i = 0; i < 30; ++i) {
        const uint8_t* a = d + 2 + i * 12;
        if (a[0]) for (auto& x : h.attrs) if (x.id == a[0]) x.threshold = a[1];
    }
}

const wchar_t* AttrName(int id) {   // i18n-table
    switch (id) {
    case 1: return L"Errores de lectura";
    case 3: return L"Tiempo de arranque del motor";
    case 4: return L"Arranques del motor";
    case 5: return L"Sectores reasignados";
    case 7: return L"Errores de búsqueda";
    case 9: return L"Horas de uso";
    case 10: return L"Reintentos de arranque";
    case 12: return L"Encendidos";
    case 177: case 231: case 233: return L"Desgaste";
    case 179: return L"Bloques de reserva usados";
    case 181: return L"Fallos de programación";
    case 182: return L"Fallos de borrado";
    case 183: return L"Errores de conexión SATA";
    case 184: return L"Errores de extremo a extremo";
    case 187: return L"Errores no corregidos";
    case 188: return L"Órdenes sin respuesta";
    case 190: case 194: return L"Temperatura";
    case 191: return L"Golpes detectados";
    case 192: case 235: return L"Apagados inesperados";
    case 193: return L"Aparcados del cabezal";
    case 195: return L"Errores corregidos";
    case 196: return L"Reasignaciones";
    case 197: return L"Sectores pendientes";
    case 198: return L"Sectores ilegibles";
    case 199: return L"Errores del cable";
    case 241: return L"Datos escritos";
    case 242: return L"Datos leídos";
    default: return nullptr;   // end-table
    }
}

Assessment Assess(Kind kind, const Health& h) {
    Assessment a;
    if (!h.source && h.tempC < 0 && h.windows < 0) return a;   // nothing reliable: Unknown
    a.state = State::Good;
    auto bad = [&](const wchar_t* r) { a.state = State::Bad; a.reasons.push_back(r); };
    auto watch = [&](const wchar_t* r) { if (a.state == State::Good) a.state = State::Watch; a.reasons.push_back(r); };
    if (h.windows == 2) bad(L"Windows marca la unidad como dañada.");
    if (h.windows == 1) watch(L"Windows recomienda vigilar la unidad.");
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
    std::vector<std::vector<Part>> parts;
    for (int n = 0; n < 64; ++n) {
        std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(n);
        Handle h(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        Handle hr(h.ok() ? INVALID_HANDLE_VALUE : CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
        HANDLE dev = h.ok() ? h.h : hr.h;
        if (dev == INVALID_HANDLE_VALUE) continue;
        Disk d; d.number = n;
#ifdef WT_TEST_HOOKS
        if (!TestDisk(n)) continue;
#endif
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
            d.bus = BusText(bus);
            d.removable = sd->RemovableMedia || bus == BusTypeSd || bus == BusTypeMmc;
            d.fileBacked = bus == BusTypeFileBackedVirtual;
            if (sd->SerialNumberOffset) d.serial = FromAnsi((const char*)b.data() + sd->SerialNumberOffset);
            if (sd->ProductRevisionOffset) d.firmware = FromAnsi((const char*)b.data() + sd->ProductRevisionOffset);
        }
        d.vendor = VendorOf(d.model);
        bool seek = true, seekKnown = false;
        if (QueryProp(dev, StorageDeviceSeekPenaltyProperty, b)) { seek = ((DEVICE_SEEK_PENALTY_DESCRIPTOR*)b.data())->IncursSeekPenalty != FALSE; seekKnown = true; }
        if (bus == BusTypeNvme) d.kind = Kind::NvmeSsd;
        else if (seekKnown) d.kind = seek ? Kind::Hdd : (bus == BusTypeSata || bus == BusTypeAta ? Kind::SataSsd : Kind::OtherSsd);
        GET_LENGTH_INFORMATION len{}; DWORD got = 0;
        if (DeviceIoControl(dev, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &len, sizeof(len), &got, nullptr)) d.size = (uint64_t)len.Length.QuadPart;
        if (QueryProp(dev, StorageAccessAlignmentProperty, b)) {
            auto* al = (STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR*)b.data();
            if (al->BytesPerLogicalSector) d.logicalSector = al->BytesPerLogicalSector;
            if (al->BytesPerPhysicalSector) d.physicalSector = al->BytesPerPhysicalSector;
        }
        if (QueryProp(dev, StorageDeviceTrimProperty, b)) d.trim = ((DEVICE_TRIM_DESCRIPTOR*)b.data())->TrimEnabled ? 1 : 0;
        auto layout = ReadLayout(dev, d);
        if (h.ok()) {
            bool ssd = d.kind != Kind::Hdd;
            if (bus == BusTypeNvme) ReadNvme(dev, d.h);
            else if (bus == BusTypeSata || bus == BusTypeAta) ReadAta(dev, ssd, d.h);
            else if (d.usb && !d.removable) ReadUsbAta(dev, ssd, d.h);
        }
        if (d.h.tempC < 0 && QueryProp(dev, StorageDeviceTemperatureProperty, b)) {
            auto* td = (STORAGE_TEMPERATURE_DATA_DESCRIPTOR*)b.data();
            if (td->InfoCount > 0 && td->TemperatureInfo[0].Temperature > 0 && td->TemperatureInfo[0].Temperature < 120) d.h.tempC = td->TemperatureInfo[0].Temperature;
        }
        if (d.size) { out.push_back(std::move(d)); parts.push_back(std::move(layout)); }
    }
    if (std::any_of(out.begin(), out.end(), [](const Disk& d) { return !d.h.source && !d.fileBacked; })) {
        Com com;
        Wmi w(L"ROOT\\Microsoft\\Windows\\Storage");
        for (auto& d : out) if (!d.h.source && !d.fileBacked) ReadWindowsHealth(w, d.number, d.h);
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
            std::wstring dev = VolumeKey(v);
            Handle vh(CreateFileW(dev.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
            int disk = -1;
            if (vh.ok()) {
                std::vector<uint8_t> eb(sizeof(VOLUME_DISK_EXTENTS) + 8 * sizeof(DISK_EXTENT)); DWORD n = 0;
                if (DeviceIoControl(vh.h, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, eb.data(), (DWORD)eb.size(), &n, nullptr)) {
                    auto* e = (VOLUME_DISK_EXTENTS*)eb.data();
                    if (e->NumberOfDiskExtents) {
                        disk = (int)e->Extents[0].DiskNumber;
                        v.offset = (uint64_t)e->Extents[0].StartingOffset.QuadPart; v.length = (uint64_t)e->Extents[0].ExtentLength.QuadPart;
                        v.spanned = e->NumberOfDiskExtents > 1;
                    }
                }
                ULONG dirty = 0;
                if (DeviceIoControl(vh.h, FSCTL_IS_VOLUME_DIRTY, nullptr, 0, &dirty, sizeof(dirty), &n, nullptr)) v.dirty = (dirty & VOLUME_IS_DIRTY) ? 1 : 0;
            }
            wchar_t label[MAX_PATH] = {}, fs[64] = {};
            if (GetVolumeInformationW(name, label, MAX_PATH, nullptr, nullptr, nullptr, fs, 64)) { v.label = label; v.fs = fs; }
            else {
                DWORD e = GetLastError();
                v.locked = e == 0x80310000;   // FVE_E_LOCKED_VOLUME
                // While somebody has the volume open (vh, here) an unrecognised one answers INVALID_PARAMETER instead.
                v.raw = e == ERROR_UNRECOGNIZED_VOLUME || e == ERROR_INVALID_PARAMETER || e == ERROR_FILE_CORRUPT || e == ERROR_DISK_CORRUPT;
            }
            ULARGE_INTEGER fr{}, tot{};
            if (GetDiskFreeSpaceExW(name, &fr, &tot, nullptr)) { v.total = tot.QuadPart; v.free = fr.QuadPart; }
            v.system = v.letter && towupper(win[0]) == v.letter;
            for (size_t i = 0; i < out.size(); ++i) {
                if (out[i].number != disk) continue;
                if (v.letter) out[i].vols.push_back(v);
                else if (std::any_of(parts[i].begin(), parts[i].end(), [&](const Part& p) { return p.data && p.off == v.offset; })) out[i].noLetter.push_back(v);
                break;
            }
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

ChkResult CheckOnly(const Volume& v, const std::atomic<bool>* cancel, const std::function<void(float)>& progress) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) { Sleep(400); return { true, false, 0 }; }
#endif
    Sys::ProcResult p = Sys::Run(Sys::WindowsDir() + L"\\System32\\chkdsk.exe", std::wstring(1, v.letter) + L":",
        [&](const std::wstring& l, bool) { float f = Sys::ParsePercent(l); if (f >= 0 && progress) progress(f / 100); }, cancel, 0);
    return { p.started && !p.cancelled, false, p.exitCode };
}

ChkResult Chkdsk(const Volume& v, bool surface, const std::function<void(float)>& progress) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) { for (int i = 0; i <= 10; ++i) { Sleep(120); if (progress) progress(i / 10.f); } return { true, v.system, 1 }; }
#endif
    ChkResult r;
    if (v.system) {   // Win32_Volume.Chkdsk: 1 = in use, scheduled for the next restart
        Com com;
        Wmi w(L"ROOT\\CIMV2");
        IWbemClassObject* out = nullptr;
        HRESULT hr = w.Call(w.PathOf(std::wstring(L"SELECT * FROM Win32_Volume WHERE DriveLetter='") + v.letter + L":'"), L"Win32_Volume", L"Chkdsk",
            { { L"FixErrors", true }, { L"VigorousIndexCheck", true }, { L"SkipFolderCycle", false }, { L"ForceDismount", false }, { L"RecoverBadSectors", surface }, { L"OkToRunAtBootUp", true } }, &out);
        if (FAILED(hr) || !out) { r.code = (DWORD)hr; return r; }
        long ret = GetLong(out, L"ReturnValue"); out->Release();
        r.ran = ret == 0 || ret == 1; r.scheduled = ret == 1; r.code = ret == 0 || ret == 1 ? 0 : (DWORD)ret;
        return r;
    }
    Sys::ProcResult p = Sys::Run(Sys::WindowsDir() + L"\\System32\\chkdsk.exe", std::wstring(1, v.letter) + (surface ? L": /r /x" : L": /f /x"),
        [&](const std::wstring& l, bool) { float f = Sys::ParsePercent(l); if (f >= 0 && progress) progress(f / 100); }, nullptr, 0);
    r.ran = p.started; r.code = p.started ? p.exitCode : p.startError;
    return r;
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
