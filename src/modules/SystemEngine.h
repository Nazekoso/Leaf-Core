#pragma once
#include "../core/Common.h"
#include <vector>

// Monitor del sistema: one sample of CPU, memory, GPU, disks and processes. Same sources as Task
// Manager (PDH counters, Toolhelp + process times). Read-only.
namespace SysMon {

struct Disk { std::wstring name; double active = 0, readBps = 0, writeBps = 0; };
struct Proc {
    DWORD pid = 0;
    std::wstring name;
    double cpu = 0;          // % of the whole machine
    uint64_t mem = 0;        // private bytes
    double ioBps = 0;        // read + write transfer (disk, network, devices)
    double gpu = -1;         // % of the main GPU, -1 = no data
    uint64_t created = 0;    // creation time (FILETIME); 0 = Windows does not let Leaf Core query it
    bool critical = false;   // Windows marks it critical: ending it stops the system
};
struct Sample {
    double cpu = 0;                        // %
    std::vector<double> cores;             // % per logical processor
    uint64_t memUsed = 0, memTotal = 0, commitUsed = 0, commitLimit = 0;
    double gpu = -1;                       // % (busiest engine type), -1 = no data
    uint64_t gpuMemUsed = 0, gpuMemTotal = 0;
    int gpuTemp = -1;                      // °C, -1 = not available
    double cpuTemp = -1;                   // °C (Tctl/Tdie via PawnIO), -1 = not available
    std::wstring gpuName;
    std::vector<Disk> disks;
    std::vector<Proc> procs;
};

class Sampler {
public:
    Sampler();
    ~Sampler();
    // Call about once per second from one worker thread. The first call only primes the
    // counters (rates need two readings): its result has no rates yet.
    Sample Take();
private:
    struct Impl;
    Impl* p_;
};

// Why Leaf Core refuses to end this process (Spanish text key), or nullptr when it may be ended.
// Covers Windows' critical processes, the core system processes by name, protected or
// unqueryable processes and Leaf Core itself.
const wchar_t* EndBlockReason(const Proc& p);
// Ends the process only if `pid` is still the same process (same creation time) and nothing in
// EndBlockReason applies, checked again here. 0 on success; ERROR_NOT_FOUND if it already ended;
// ERROR_ACCESS_DENIED if Windows refuses; ERROR_PROCESS_IS_PROTECTED if it is protected/critical.
DWORD EndProcess(DWORD pid, uint64_t created);

// For the selftest: "pid_1234_luid_0x0_0x1A2B_phys_0_eng_0_engtype_3D" -> pid 1234, type "3D", luid.
bool ParseGpuInstance(const std::wstring& inst, DWORD& pid, std::wstring& engType, std::wstring& luid);
// Task Manager's GPU figure: per engine type sum the instances, take the busiest type.
double GpuBusiest(const std::vector<std::pair<std::wstring, double>>& typeValues);

}
