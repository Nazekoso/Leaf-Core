#pragma once
#include "DriveToolsEngine.h"

// The next step for every warning of Limpieza, Reparar, Arreglos, Actualizaciones and Unidades: what
// to know about it and what can be done on the spot. (Inicio and Aplicaciones have their own: they
// depend on the entry.) A state without text or without an action does not pass the tests.
namespace Advice {

enum class State {
    CleanInUse, CleanDenied, CleanProtected, CleanFailed, CleanMissing, CleanBin, CleanMgr,
    RepairStart, RepairAdmin, RepairRestart, RepairSource, RepairSpace, RepairSfc, RepairDism,
    FixFailed, FixWarn, FixUnavailable,
    UpNetwork, UpHash, UpGone, UpAdmin, UpRestart, UpInUse, UpBusy, UpSpace, UpPolicy, UpTimeout, UpCancelled, UpNoId, UpFailed,
    ScanMissing, ScanFailed,
    DriveFake,
    Count
};

// What the dialog offers.
enum Do : unsigned {
    Retry = 1,          // the same thing again, only this one
    Elevate = 2,        // restart as administrator: shown only without rights
    Place = 4,          // open the folder it is about
    Link = 8,           // the page of Windows in `link`
    Log = 16,           // the log the tool of Windows leaves
    Rescan = 32,        // read the list again
    Block = 64,         // stop offering its updates
    Heal = 128,         // "Sanar" of that disk
    Sectors = 256,      // the Sectores tab of that disk
    Tools = 512,        // its Herramientas tab
    Analyse = 1024,     // analyse the disk again
    Drive = 2048,       // open the volume (Windows asks for the BitLocker key there)
};
struct Info { const wchar_t* help; unsigned acts; const wchar_t* link; const wchar_t* linkText; };

Info Of(State s);
Info Of(DriveTools::Problem p);

// From what really happened to its state.
State Clean(bool rootFailed, DWORD rootError, bool inUse, bool denied, bool failed, bool admin);
State Repair(bool dism, bool started, DWORD code);          // code: exit code, or the error that kept it from starting
State Update(bool started, bool timedOut, bool cancelled, DWORD code);

}
