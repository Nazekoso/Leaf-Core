#pragma once
#include "../core/Common.h"
#include <vector>

// How much RAM the board reports, how much Windows uses, and why they differ. Only reads.
namespace Memory {

struct Module { std::wstring slot; uint64_t mb = 0; };
struct Board { std::vector<Module> modules; int slots = 0; };
Board ParseSmbios(const BYTE* raw, size_t size);      // RawSMBIOSData, as GetSystemFirmwareTable('RSMB') gives it
Board ReadBoard();

struct State {
    uint64_t installedMb = 0, usableMb = 0;
    bool bootReadable = false;                        // reading the boot entry needs administrator
    uint64_t truncate = 0, remove = 0, cpus = 0;      // truncatememory (bytes), removememory (MB), numproc; 0 = no limit
};
void ReadSizes(State& s, const Board& b);

enum class Cause { Fine, Limited, Missing };
// Limited: the boot entry holds memory or processors back. Missing: too much is gone for a normal
// hardware or integrated graphics reservation, and the boot entry is not the reason.
Cause Judge(const State& s);

std::wstring Summary(const Board& b);                 // "2 x 16 GB"
}
