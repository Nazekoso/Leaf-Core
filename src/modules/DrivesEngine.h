#pragma once
#include "../core/Common.h"
#include <atomic>
#include <vector>

// Unidades: physical disks with their volumes and health (ATA SMART / NVMe health log), plus the
// safe maintenance operations "Sanar unidades" runs. Everything here uses Windows' own interfaces:
// storage IOCTLs, the Storage Management API (MSFT_Volume, the same as Repair-Volume) and
// defrag.exe (Optimize Drives). Nothing formats, deletes, or touches partitions.
namespace Drives {

enum class Kind { Unknown, Hdd, SataSsd, NvmeSsd, OtherSsd };

struct Volume {
    wchar_t letter = 0;
    std::wstring guidPath;        // \\?\Volume{...}\ (trailing backslash)
    std::wstring label, fs;
    uint64_t total = 0, free = 0;
    bool system = false;          // holds Windows: repairs need a restart
    int dirty = -1;               // NTFS dirty bit: 1 set, 0 clear, -1 unknown
};

// Values read from the drive itself; -1 = not reported (shown as "No disponible").
struct Health {
    int tempC = -1;
    int lifePct = -1;             // remaining life estimated by the drive (100 - NVMe Percentage Used, ATA wear attributes)
    int sparePct = -1, spareThreshold = -1;   // NVMe available spare
    int64_t powerOnHours = -1;
    int64_t reallocated = -1, pending = -1, uncorrectable = -1;   // ATA 5, 197, 198
    int64_t mediaErrors = -1;     // NVMe media and data integrity errors
    double writtenTB = -1;
    int critical = -1;            // NVMe critical warning bits
    int smartOk = -1;             // ATA SMART status: 1 OK, 0 threshold exceeded, -1 unknown
    bool source = false;          // SMART or NVMe data could be read at all
};

enum class State { Good, Watch, Bad, Unknown };
struct Assessment {
    State state = State::Unknown;
    std::vector<const wchar_t*> reasons;   // Spanish, for T()
};
// Pure judgement of the readings (selftest).
Assessment Assess(Kind kind, const Health& h);

struct Disk {
    int number = -1;
    std::wstring model, vendor;
    Kind kind = Kind::Unknown;
    bool usb = false;
    uint64_t size = 0;
    Health h;
    std::vector<Volume> vols;
};

// Every physical disk (\\.\PhysicalDriveN) with its lettered volumes and health. Slow-ish: call
// from a worker thread. Reading SMART / NVMe needs administrator rights.
std::vector<Disk> List();

// Exposed for the selftest.
void DecodeAtaSmart(const uint8_t* data512, bool ssd, Health& h);
void DecodeNvmeHealth(const uint8_t* log512, Health& h);
std::wstring VendorOf(const std::wstring& model);
const wchar_t* KindText(Kind k);

// ---- Operations (worker thread; COM is initialised by the call) ----

// MSFT_Volume.Repair result, the same values as Repair-Volume's RepairStatus:
// 0 NoErrorsFound, 1 ErrorsFixed, 2 MinorErrorsFixedOrCleanup, 3 Failed, 4 ScanNoErrorsFound,
// 5 ScanErrorsFoundAndFixedOnline, 6 ScanErrorsFixedOnlineAlsoNeedSpotFix, 7 ScanErrorsFoundNeedSpotFix,
// 8 ScanNeedsRetry, 9 ScanRunning, 10/11 snapshot errors, 12 ScanNeedsMetaDataRetry, 13 NeedOfflineScanAndFix.
struct RepairResult {
    bool ok = false;              // the method ran (method return value 0)
    DWORD error = 0;              // method return value or HRESULT when !ok (43001 = file system not supported...)
    int status = -1;              // RepairStatus
};
// Online scan, nothing taken offline (chkdsk /scan).
RepairResult Scan(const Volume& v);
// Briefly takes the volume offline and fixes what the scan logged (chkdsk /spotfix). Ask first.
RepairResult SpotFix(const Volume& v);
// The scan result calls for a spot fix / offline repair.
bool NeedsRepair(int status);
bool ScanClean(int status);

// Marks the volume so Windows checks and repairs it at the next restart (fsutil dirty set).
// Returns 0 or the error.
DWORD ScheduleBootCheck(const Volume& v);

// Days since Windows last optimised (TRIM or defrag) the volume, -1 if unknown.
int DaysSinceOptimized(const Volume& v);
// Win32_Volume.DefragAnalysis: 1 recommended, 0 not needed, -1 could not analyse.
int DefragRecommended(const Volume& v);
// defrag.exe /L (ReTrim) or /D (defragment). Returns the exit code (0 = done) or the start error.
DWORD ReTrim(const Volume& v, const std::atomic<bool>* cancel);
DWORD Defrag(const Volume& v, const std::atomic<bool>* cancel);

}
