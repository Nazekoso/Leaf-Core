#include "SystemEngine.h"
#include "CpuTempEngine.h"
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <map>
#pragma comment(lib, "pdh")
#pragma comment(lib, "dxgi")

namespace SysMon {

using Microsoft::WRL::ComPtr;

bool ParseGpuInstance(const std::wstring& inst, DWORD& pid, std::wstring& engType, std::wstring& luid) {
    if (inst.rfind(L"pid_", 0) != 0) return false;
    pid = (DWORD)wcstoul(inst.c_str() + 4, nullptr, 10);
    size_t l = inst.find(L"_luid_"), ph = inst.find(L"_phys_"), et = inst.find(L"_engtype_");
    if (l == std::wstring::npos || ph == std::wstring::npos || et == std::wstring::npos || ph < l) return false;
    luid = inst.substr(l + 6, ph - l - 6);
    engType = inst.substr(et + 9);
    return true;
}

double GpuBusiest(const std::vector<std::pair<std::wstring, double>>& typeValues) {
    std::map<std::wstring, double> sum;
    for (auto& [t, v] : typeValues) sum[t] += v;
    double best = 0;
    for (auto& [t, v] : sum) best = std::max(best, v);
    return std::min(best, 100.0);
}

namespace {

// --- AMD: the driver's own ADL library (atiadlxx.dll), loaded only if present. -------------------
// Layout and sensor indices from AMD's ADL SDK (adl_structures.h / adl_defines.h).
struct AdlSensor { int supported, value; };
struct AdlPMLog { int size; AdlSensor sensors[256]; };
constexpr int kAdlTempEdge = 8;
typedef void* (__stdcall* AdlMalloc)(int);
typedef int (*AdlCreate)(AdlMalloc, int, void**);
typedef int (*AdlDestroy)(void*);
typedef int (*AdlCount)(void*, int*);
typedef int (*AdlPMLogGet)(void*, int, AdlPMLog*);
void* __stdcall AdlAlloc(int n) { return malloc((size_t)n); }

struct Adl {
    HMODULE dll = nullptr;
    void* ctx = nullptr;
    AdlDestroy destroy = nullptr;
    AdlPMLogGet pmlog = nullptr;
    int adapter = -1;
    bool tried = false;
    void Init() {
        tried = true;
        dll = LoadLibraryExW(L"atiadlxx.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return;
        auto create = (AdlCreate)GetProcAddress(dll, "ADL2_Main_Control_Create");
        destroy = (AdlDestroy)GetProcAddress(dll, "ADL2_Main_Control_Destroy");
        auto count = (AdlCount)GetProcAddress(dll, "ADL2_Adapter_NumberOfAdapters_Get");
        pmlog = (AdlPMLogGet)GetProcAddress(dll, "ADL2_New_QueryPMLogData_Get");
        if (!create || !destroy || !count || !pmlog || create(AdlAlloc, 1, &ctx) != 0) { pmlog = nullptr; return; }
        int n = 0; count(ctx, &n);
        for (int i = 0; i < n && i < 64; ++i) {
            AdlPMLog d{}; d.size = sizeof(d);
            if (pmlog(ctx, i, &d) == 0 && d.sensors[kAdlTempEdge].supported) { adapter = i; break; }
        }
    }
    int Temp() {
        if (!tried) Init();
        if (adapter < 0 || !pmlog) return -1;
        AdlPMLog d{}; d.size = sizeof(d);
        if (pmlog(ctx, adapter, &d) != 0 || !d.sensors[kAdlTempEdge].supported) return -1;
        int t = d.sensors[kAdlTempEdge].value;
        return t > 0 && t < 130 ? t : -1;   // anything else is not a real reading
    }
    ~Adl() { if (ctx && destroy) destroy(ctx); if (dll) FreeLibrary(dll); }
};

struct Counter {
    PDH_HCOUNTER h = nullptr;
    // Every instance with its value; empty when the counter is unavailable.
    std::vector<std::pair<std::wstring, double>> Read() const {
        std::vector<std::pair<std::wstring, double>> out;
        if (!h) return out;
        DWORD size = 0, n = 0;
        if (PdhGetFormattedCounterArrayW(h, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &n, nullptr) != PDH_MORE_DATA) return out;
        std::vector<BYTE> buf(size);
        auto* items = (PDH_FMT_COUNTERVALUE_ITEM_W*)buf.data();
        if (PdhGetFormattedCounterArrayW(h, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &size, &n, items) != ERROR_SUCCESS) return out;
        for (DWORD i = 0; i < n; ++i)
            if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
                out.emplace_back(items[i].szName, items[i].FmtValue.doubleValue);
        return out;
    }
};

struct ProcPrev { uint64_t create = 0, cpu = 0, io = 0; };
uint64_t Ft(const FILETIME& f) { return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime; }

}

struct Sampler::Impl {
    PDH_HQUERY q = nullptr;
    Counter cpu, gpuEng, gpuMem, diskIdle, diskRead, diskWrite;
    std::map<DWORD, ProcPrev> prev;
    uint64_t prevWall = 0;
    int ncpu = 1;
    std::wstring luid, gpuName;
    uint64_t gpuTotal = 0;
    Adl adl;
    CpuTemp::Reader cpuTemp;
    bool primed = false;

    Impl() {
        SYSTEM_INFO si; GetSystemInfo(&si); ncpu = std::max(1, (int)si.dwNumberOfProcessors);
        if (PdhOpenQueryW(nullptr, 0, &q) == ERROR_SUCCESS) {
            auto add = [&](Counter& c, const wchar_t* path) { if (PdhAddEnglishCounterW(q, path, 0, &c.h) != ERROR_SUCCESS) c.h = nullptr; };
            add(cpu, L"\\Processor Information(*)\\% Processor Utility");
            add(gpuEng, L"\\GPU Engine(*)\\Utilization Percentage");
            add(gpuMem, L"\\GPU Adapter Memory(*)\\Dedicated Usage");
            add(diskIdle, L"\\PhysicalDisk(*)\\% Idle Time");
            add(diskRead, L"\\PhysicalDisk(*)\\Disk Read Bytes/sec");
            add(diskWrite, L"\\PhysicalDisk(*)\\Disk Write Bytes/sec");
        }
        // Main GPU: the hardware adapter with the most dedicated memory.
        ComPtr<IDXGIFactory1> f;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) {
            ComPtr<IDXGIAdapter1> a;
            for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i, a.Reset()) {
                DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
                if ((d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || d.DedicatedVideoMemory <= gpuTotal) continue;
                gpuTotal = d.DedicatedVideoMemory; gpuName = d.Description;
                wchar_t b[64]; swprintf_s(b, L"0x%08X_0x%08X", (unsigned)d.AdapterLuid.HighPart, (unsigned)d.AdapterLuid.LowPart);
                luid = b;
            }
        }
    }
    ~Impl() { if (q) PdhCloseQuery(q); }

    bool MainGpu(const std::wstring& inst) const {
        size_t at = inst.find(L"luid_");
        return !luid.empty() && at != std::wstring::npos && _wcsnicmp(inst.c_str() + at + 5, luid.c_str(), luid.size()) == 0;
    }

    Sample Take() {
        Sample s;
        if (q) PdhCollectQueryData(q);
        // CPU: Task Manager's "% Processor Utility" (can pass 100 with boost: capped for display).
        std::vector<std::pair<std::pair<int, int>, double>> cores;
        for (auto& [n, v] : cpu.Read()) {
            if (n == L"_Total") s.cpu = std::min(v, 100.0);
            else if (n.find(L'_') == std::wstring::npos) {   // "group,index"
                int g = _wtoi(n.c_str()); size_t c = n.find(L',');
                cores.push_back({ { g, c == std::wstring::npos ? 0 : _wtoi(n.c_str() + c + 1) }, std::min(v, 100.0) });
            }
        }
        std::sort(cores.begin(), cores.end());
        for (auto& c : cores) s.cores.push_back(c.second);

        MEMORYSTATUSEX ms{ sizeof(ms) };
        if (GlobalMemoryStatusEx(&ms)) { s.memTotal = ms.ullTotalPhys; s.memUsed = ms.ullTotalPhys - ms.ullAvailPhys; }
        PERFORMANCE_INFORMATION pi{ sizeof(pi) };
        if (GetPerformanceInfo(&pi, sizeof(pi))) { s.commitUsed = (uint64_t)pi.CommitTotal * pi.PageSize; s.commitLimit = (uint64_t)pi.CommitLimit * pi.PageSize; }

        // GPU: main adapter only.
        std::vector<std::pair<std::wstring, double>> types;
        std::map<DWORD, std::vector<std::pair<std::wstring, double>>> perPid;
        bool gpuData = false;
        for (auto& [n, v] : gpuEng.Read()) {
            DWORD pid; std::wstring t, l;
            if (!ParseGpuInstance(n, pid, t, l) || !MainGpu(n)) continue;
            gpuData = true;
            types.emplace_back(t, v);
            perPid[pid].emplace_back(t, v);
        }
        if (gpuData && primed) s.gpu = GpuBusiest(types);
        for (auto& [n, v] : gpuMem.Read()) if (MainGpu(n)) s.gpuMemUsed += (uint64_t)v;
        s.gpuMemTotal = gpuTotal; s.gpuName = gpuName;
        s.gpuTemp = adl.Temp();
        s.cpuTemp = cpuTemp.Read();

        auto idle = diskIdle.Read(), rd = diskRead.Read(), wr = diskWrite.Read();
        for (auto& [n, v] : idle) {
            if (n == L"_Total") continue;
            Disk d; d.name = n; d.active = std::clamp(100.0 - v, 0.0, 100.0);
            for (auto& [m, x] : rd) if (m == n) d.readBps = x;
            for (auto& [m, x] : wr) if (m == n) d.writeBps = x;
            s.disks.push_back(d);
        }
        std::sort(s.disks.begin(), s.disks.end(), [](const Disk& a, const Disk& b) { return _wtoi(a.name.c_str()) < _wtoi(b.name.c_str()); });

        // Processes: CPU and I/O as rates since the previous sample.
        FILETIME now; GetSystemTimeAsFileTime(&now);
        uint64_t wall = Ft(now), dt = prevWall ? wall - prevWall : 0;
        std::map<DWORD, ProcPrev> next;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{ sizeof(pe) };
            for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
                if (pe.th32ProcessID == 0) continue;
                Proc p; p.pid = pe.th32ProcessID; p.name = pe.szExeFile;
                if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
                    FILETIME c, e, k, u;
                    ProcPrev cur;
                    if (GetProcessTimes(h, &c, &e, &k, &u)) { cur.create = Ft(c); cur.cpu = Ft(k) + Ft(u); p.created = cur.create; }
                    BOOL crit = FALSE; if (IsProcessCritical(h, &crit)) p.critical = crit != FALSE;
                    IO_COUNTERS io; if (GetProcessIoCounters(h, &io)) cur.io = io.ReadTransferCount + io.WriteTransferCount;
                    PROCESS_MEMORY_COUNTERS_EX pm{}; pm.cb = sizeof(pm);
                    if (GetProcessMemoryInfo(h, (PROCESS_MEMORY_COUNTERS*)&pm, sizeof(pm))) p.mem = pm.PrivateUsage;
                    CloseHandle(h);
                    auto it = prev.find(p.pid);
                    if (dt && it != prev.end() && it->second.create == cur.create) {   // same process as last time
                        p.cpu = std::clamp((double)(cur.cpu - it->second.cpu) * 100.0 / ((double)dt * ncpu), 0.0, 100.0);
                        p.ioBps = (double)(cur.io - it->second.io) * 1e7 / (double)dt;
                    }
                    next[p.pid] = cur;
                }
                auto g = perPid.find(p.pid);
                if (g != perPid.end() && primed) p.gpu = GpuBusiest(g->second);
                s.procs.push_back(std::move(p));
            }
            CloseHandle(snap);
        }
        prev = std::move(next);
        prevWall = wall;
        primed = true;
        return s;
    }
};

namespace {
// Core Windows processes: ending any of them crashes or locks the session, whatever flags they carry.
bool CoreSystemName(const std::wstring& n) {
    static const wchar_t* names[] = { L"System", L"Registry", L"Memory Compression", L"Secure System", L"smss.exe", L"csrss.exe",
        L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe", L"lsaiso.exe", L"svchost.exe", L"dwm.exe", L"fontdrvhost.exe",
        L"LsaIso.exe", L"MsMpEng.exe", L"MpDefenderCoreService.exe", L"NisSrv.exe", L"SecurityHealthService.exe", L"sgrmbroker.exe" };
    for (auto* x : names) if (_wcsicmp(n.c_str(), x) == 0) return true;
    return false;
}
std::wstring BaseName(const std::wstring& path) { size_t k = path.find_last_of(L"\\/"); return k == std::wstring::npos ? path : path.substr(k + 1); }
}

const wchar_t* EndBlockReason(const Proc& p) {
    if (p.pid <= 4) return L"Proceso del núcleo de Windows: no se puede finalizar.";
    if (p.pid == GetCurrentProcessId()) return L"Es Leaf Core: ciérralo desde su ventana.";
    if (p.critical) return L"Windows lo marca como proceso crítico: finalizarlo detendría el sistema.";
    if (CoreSystemName(p.name)) return L"Proceso esencial de Windows: Leaf Core no lo finaliza.";
    if (!p.created) return L"Windows protege este proceso: no se puede consultar ni finalizar.";
    return nullptr;
}

DWORD EndProcess(DWORD pid, uint64_t created) {
    if (pid <= 4 || pid == GetCurrentProcessId() || !created) return ERROR_PROCESS_IS_PROTECTED;
    HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!h) {
        DWORD e = GetLastError();
        if (e == ERROR_INVALID_PARAMETER) return ERROR_NOT_FOUND;   // no such process any more
        if (e == ERROR_ACCESS_DENIED) {   // still there? say "protected" only if it cannot even be queried
            HANDLE q = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!q) return ERROR_PROCESS_IS_PROTECTED;
            CloseHandle(q);
        }
        return e;
    }
    // Re-check everything here: this also runs in the elevated helper started for this one operation.
    DWORD r = 0;
    FILETIME c, x, k, u;
    wchar_t path[MAX_PATH * 2]; DWORD n = ARRAYSIZE(path);
    BOOL crit = FALSE;
    if (!GetProcessTimes(h, &c, &x, &k, &u) || Ft(c) != created) r = ERROR_NOT_FOUND;   // the PID now belongs to another process
    else if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) r = ERROR_NOT_FOUND;            // already ended
    else if (!IsProcessCritical(h, &crit) || crit) r = ERROR_PROCESS_IS_PROTECTED;
    else if (!QueryFullProcessImageNameW(h, 0, path, &n) || CoreSystemName(BaseName(path))) r = ERROR_PROCESS_IS_PROTECTED;
    else if (!TerminateProcess(h, 1)) r = GetLastError();
    else WaitForSingleObject(h, 3000);
    CloseHandle(h);
    return r;
}

Sampler::Sampler() : p_(new Impl) {}
Sampler::~Sampler() { delete p_; }
Sample Sampler::Take() { return p_->Take(); }

}
