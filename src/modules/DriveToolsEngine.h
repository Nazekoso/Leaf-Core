#pragma once
#include "DrivesEngine.h"
#include "../core/Lang.h"

// Unidades, the tools of each disk: surface scan, sector repair, speed, real capacity, boot sector
// recovery and "leave it as new". The logic works on a BlockDev, so the selftest runs it on
// simulated disks (bad sectors, fake capacity) without touching a real one.
//
// Safety, in one place:
//  - WhyProtected() refuses the disks Windows needs; every destructive call goes through it again.
//  - OpenDisk() compares model, serial number and size: a disk number may belong to another disk
//    after unplugging one, and nothing is written unless it is still the same one.
//  - The volumes are locked first. If a file is open the operation stops before writing.
namespace DriveTools {

using Drives::Disk;
using Drives::Volume;
using Cancel = std::atomic<bool>;

struct Extent { uint64_t off = 0, len = 0; };

struct BlockDev {
    virtual ~BlockDev() = default;
    virtual uint64_t Size() const = 0;
    virtual uint32_t Sector() const = 0;                              // logical
    virtual DWORD Read(uint64_t off, void* p, uint32_t len) = 0;      // 0 or the error; sector-aligned
    virtual DWORD Write(uint64_t off, const void* p, uint32_t len) = 0;
    virtual void Flush() {}
};
// The device went away or cannot be used at all, as opposed to one place of it failing.
bool DeviceGone(DWORD error);

// ---- Surface ----
enum Cell : uint8_t { Unread = 0, Good, Slow, Bad };
struct Surface {
    std::vector<uint8_t> cells;       // Cell, the whole disk split evenly
    std::vector<Extent> bad;          // unreadable, in order
    uint64_t read = 0;                // bytes
    float frac = 0;
    double slowestMs = 0;
    bool full = false, done = false, cancelled = false, truncated = false;   // truncated: too many to list
    DWORD error = 0;                  // the scan could not go on
};
constexpr size_t kCells = 480;
// Reads only. full: every byte; otherwise some 600 places spread over the disk.
Surface ScanSurface(BlockDev& d, bool full, const Cancel* cancel, const std::function<void(const Surface&)>& progress);

struct SectorRepair { uint64_t recovered = 0, rewritten = 0, failed = 0; bool cancelled = false; DWORD error = 0; std::vector<Extent> left; };
// Bytes. Reads each place again; what answers is written back, what does not is overwritten with
// zeros so the drive replaces the sector with a spare one. What was there is lost.
SectorRepair RepairSectors(BlockDev& d, const std::vector<Extent>& bad, const Cancel* cancel, const std::function<void(float)>& progress);
// NTFS files that use those places (up to `max`), for the warning.
std::vector<std::wstring> FilesAt(const Disk& d, const std::vector<Extent>& bad, size_t max, bool* unknown);

// ---- Real capacity ----
enum class Verdict { Genuine, Fake, Damaged, Failed, Cancelled };
struct Capacity {
    Verdict verdict = Verdict::Failed;
    uint64_t claimed = 0, real = 0;
    bool wraps = false;               // what is written past the end lands on the beginning
    bool restored = true;             // everything the test replaced was put back
    DWORD error = 0;
};
// Writes marks in a small part of the disk, looks where they appear, and puts the original back.
Capacity ProbeCapacity(BlockDev& d, const Cancel* cancel, const std::function<void(float)>& progress);

// Writes and reads back all of it.
struct FullTest { uint64_t real = 0; bool fake = false, cancelled = false; std::vector<Extent> bad; DWORD error = 0; };
FullTest TestAll(BlockDev& d, const Cancel* cancel, const std::function<void(int phase, float, double mbs)>& progress);

// ---- Partitions Windows asks to format ----
enum class BootFs { None, Ntfs, ExFat, Fat32 };
// Good first sector, or a damaged one with its copy intact (Restorable).
enum class Boot { Fine, Restorable, BitLocker, Unknown };
Boot CheckBoot(BlockDev& d, const Extent& part, BootFs* fs);
// Copies the backup over the damaged one; the damaged one is saved in `keep` first.
DWORD RestoreBoot(BlockDev& d, const Extent& part, const std::wstring& keep);

// ---- Real disks ----
enum class Protect { No, Windows, PageFile, LeafCore, Dynamic, Unknown };
Protect WhyProtected(const Disk& d);
const wchar_t* ProtectText(Protect p);     // Spanish, for T()

// Opens \\.\PhysicalDriveN after checking it is still `d`. ERROR_DEVICE_REINITIALIZATION_NEEDED if it is another one.
std::unique_ptr<BlockDev> OpenDisk(const Disk& d, bool write, DWORD* err);

// Every volume of the disk, locked and dismounted while this lives.
class VolumeLocks {
public:
    explicit VolumeLocks(const Disk& d);
    ~VolumeLocks();
    VolumeLocks(const VolumeLocks&) = delete;
    VolumeLocks& operator=(const VolumeLocks&) = delete;
    DWORD Error() const { return error_; }
private:
    std::vector<HANDLE> h_;
    DWORD error_ = 0;
};

struct Speed { double readMBs = -1, writeMBs = -1, readIops = -1, writeIops = -1; double latencyUs = -1; wchar_t letter = 0; DWORD error = 0; bool cancelled = false; };
// With a volume to use, writes a temporary file and deletes it; otherwise only reads the disk.
Speed MeasureSpeed(const Disk& d, bool write, const Cancel* cancel, const std::function<void(float)>& progress);

struct Activity { bool ok = false; uint64_t readBytes = 0, writeBytes = 0; int64_t readTime = 0, writeTime = 0, idle = 0, now = 0; uint32_t reads = 0, writes = 0; };
Activity ReadActivity(int number);         // counters since the disk was connected
struct Rates { double readMBs = 0, writeMBs = 0, busy = 0, latencyMs = 0; };
Rates RatesBetween(const Activity& a, const Activity& b);

DWORD MakeUsable(const Disk& d);           // back online and without Windows' read-only mark
bool HardwareReadOnly(const Disk& d);      // the switch of a card, or a drive that locked itself
DWORD AssignLetter(const Volume& v, wchar_t* letter);

// The tools above on a real disk: they lock its volumes, open it for writing and do the work.
Capacity ProbeDisk(const Disk& d, const Cancel* cancel, const std::function<void(float)>& progress);
SectorRepair RepairDiskSectors(const Disk& d, const std::vector<Extent>& bad, const Cancel* cancel, const std::function<void(float)>& progress);
DWORD RecoverPartition(const Disk& d, const Volume& v);   // keeps the damaged sectors in %LOCALAPPDATA%\LeafCore\discos

struct Renewed { bool ok = false, cancelled = false, fake = false; DWORD error = 0; uint64_t usable = 0; uint64_t badBytes = 0; wchar_t letter = 0; };
enum class RenewMode { Quick, Full, RealSize };
// DESTRUCTIVE. New partition table, one partition, formatted. Full: writes and checks everything
// before. RealSize: the partition ends at `real`.
Renewed Renew(const Disk& d, RenewMode mode, uint64_t real, const Cancel* cancel, const std::function<void(LazyText, float)>& progress);

// ---- Analysis of one disk ----
enum class Problem { Offline, ReadOnly, HardReadOnly, BootSector, RawUnknown, BitLocker, FsSpot, FsOffline, FsCheck, FsFailed, BadSectors, HealthBad, HealthWatch, PendingBoot, Count };
struct Finding { Problem p; Volume v; };
bool Healable(Problem p);                  // "Sanar" can deal with it without losing data
LazyText Describe(const Finding& f);
struct Report { std::vector<Finding> found; Surface quick; std::vector<LazyText> notes; bool cancelled = false; };
Report Analyze(const Disk& d, const Cancel* cancel, const std::function<void(LazyText)>& step);

}
