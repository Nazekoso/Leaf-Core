#include "FixesEngine.h"
#include "MemoryEngine.h"
#include "NetEngine.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include <comdef.h>
#include <wbemidl.h>
#include <restartmanager.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Management.Deployment.h>
#pragma comment(lib, "windowsapp")
#pragma comment(lib, "wbemuuid.lib")
#pragma comment(lib, "rstrtmgr.lib")

namespace Fixes {
namespace {

constexpr unsigned A = NeedsAdmin, R = NeedsRestart, S = RestartsShell, O = NeedsSignOut, P = OffersRestorePoint;

struct Tech { const char* id; Group group; unsigned flags; wchar_t glyph; const wchar_t* command; };
const Tech kTech[] = {
    { "start",     Group::Shell,   A | S,     0xE74C, L"PackageManager.RegisterPackageByFamilyName\nStartMenuExperienceHost, ShellExperienceHost, Client.CBS" },
    { "icons",     Group::Shell,   S,         0xE8B9, L"del iconcache*.db, thumbcache*.db" },
    { "recycle",   Group::Shell,   A | S,     0xE74D, L"Policies\\NonEnum" },
    { "folders",   Group::Shell,   A | S,     0xE8B7, L"Policies\\Explorer: NoFolderOptions, DisableThumbnails" },
    { "shell",     Group::Shell,   A | O | P, 0xE7F4, L"Winlogon: Shell = explorer.exe" },
    { "jfif",      Group::Shell,   A,         0xEB9F, L"MIME\\Database\\Content Type\\image/jpeg: Extension = .jpg" },
    { "netstuck",  Group::Network, A,         0xE701, L"ipconfig /flushdns, FlushIpNetTable2\nIpRenewAddress (DHCP)\nDICS_PROPCHANGE" },
    { "dns",       Group::Network, 0,         0xE774, L"ipconfig /flushdns" },
    { "proxy",     Group::Network, A,         0xE968, L"netsh winhttp reset proxy" },
    { "winsock",   Group::Network, A | R | P, 0xE839, L"netsh winsock reset" },
    { "tcpip",     Group::Network, A | R | P, 0xEDA3, L"netsh int ip reset" },
    { "firewall",  Group::Network, A | P,     0xEA18, L"netsh advfirewall export\nnetsh advfirewall reset" },
    { "update",    Group::Update,  A | P,     0xE895, L"net stop wuauserv, bits, cryptsvc\nren SoftwareDistribution, catroot2" },
    { "store",     Group::Update,  A,         0xE719, L"wsreset.exe\nRegisterPackageByFamilyName Microsoft.WindowsStore" },
    { "settings",  Group::Update,  A,         0xE713, L"RegisterPackageByFamilyName windows.immersivecontrolpanel" },
    { "memory",    Group::System,  A | R,     0xEEA0, L"bcdedit /deletevalue {current} truncatememory, removememory, numproc" },
    { "tools",     Group::System,  A | P,     0xE785, L"DisableTaskMgr, DisableCMD, DisableRegistryTools, NoControlPanel, NoRun, RestrictToPermittedSnapins, DisableSR" },
    { "defender",  Group::System,  A | R | P, 0xE83D, L"Policies\\Windows Defender: DisableAntiSpyware, DisableRealtimeMonitoring...\nMpCmdRun.exe -SignatureUpdate" },
    { "search",    Group::System,  A,         0xE721, L"Windows Search: SetupCompletedSuccessfully = 0\nnet stop wsearch, net start wsearch" },
    { "wmi",       Group::System,  A,         0xE950, L"winmgmt /salvagerepository" },
    { "fonts",     Group::System,  A | R,     0xE8D2, L"net stop FontCache\ndel FontCache\\*.dat, FNTCACHE.DAT" },
    { "pagefile",  Group::System,  A | R,     0xE964, L"Memory Management: PagingFiles = ?:\\pagefile.sys" },
};
struct Text { const wchar_t* title; const wchar_t* desc; const wchar_t* effect; };
const Text kText[] = {   // i18n-table, same order as kTech
    { L"El menú Inicio o la búsqueda no responden", L"Inicio, la barra de tareas o el panel de notificaciones no se abren o se cierran solos.",
      L"Vuelve a registrar los componentes de Inicio de Windows. No borra aplicaciones ni accesos anclados." },
    { L"Iconos o miniaturas estropeados", L"Iconos en blanco o equivocados y miniaturas que no corresponden al archivo.",
      L"Borra la caché de iconos y miniaturas. Windows la crea de nuevo; tus archivos no se tocan." },
    { L"Falta la Papelera en el escritorio", L"Cuando una directiva oculta el icono de la Papelera de reciclaje.",
      L"Quita la directiva que oculta el icono. No vacía la Papelera." },
    { L"Sin vistas previas u Opciones de carpeta", L"Cuando una directiva bloquea las miniaturas o las Opciones de carpeta.",
      L"Quita esos bloqueos. Tus preferencias del Explorador no cambian." },
    { L"El escritorio no aparece al iniciar sesión", L"La pantalla se queda en negro o se abre otro programa en lugar del escritorio.",
      L"Vuelve a poner el Explorador de Windows como escritorio. No lo uses si cambiaste el escritorio a propósito." },
    { L"Las fotos JPG se guardan como JFIF", L"El navegador guarda las imágenes con la extensión .jfif.",
      L"Vuelve a asociar las imágenes JPEG con la extensión .jpg." },
    { L"Internet se ha quedado pillado", L"La conexión aparece activa, pero no responde o no llega a Internet.",
      L"Vacía las cachés de red y renueva la dirección IP. Solo si sigue igual, reinicia el adaptador: la conexión se corta unos segundos y vuelve sola. No cambia tu configuración." },
    { L"Algunas páginas web no cargan", L"Una web no abre o lleva a una dirección antigua, pero el resto de Internet funciona.",
      L"Vacía la caché de direcciones (DNS). Es inmediato y no cambia tu configuración." },
    { L"Windows usa un proxy que ya no existe", L"Windows Update o la Store no conectan, aunque el navegador sí funciona.",
      L"Quita el proxy de los servicios de Windows. Si tu empresa usa uno, no lo cambies." },
    { L"Conectado, pero sin Internet", L"Último recurso, si «Internet se ha quedado pillado» no lo resuelve.",
      L"Restablece Winsock. Algunas VPN o filtros de red pueden necesitar reinstalarse." },
    { L"La red sigue fallando", L"Errores de dirección IP o cortes que continúan tras probar los demás arreglos.",
      L"Restablece TCP/IP a sus valores iniciales. Si pusiste una dirección IP o DNS a mano, tendrás que volver a escribirlas; Leaf Core guarda antes una copia de la configuración." },
    { L"El Firewall bloquea lo que no debe", L"Programas o juegos sin conexión por reglas antiguas o dañadas.",
      L"Restaura las reglas originales del Firewall de Windows y lo deja activado. Se pierden las reglas añadidas por ti o por tus programas, pero antes se guarda una copia y puedes deshacerlo." },
    { L"Windows Update se atasca o da error", L"Actualizaciones que no se descargan, no se instalan o repiten el mismo error.",
      L"Detiene Windows Update y aparta sus carpetas de descarga para que las cree de nuevo. El historial de actualizaciones quedará vacío. Las carpetas anteriores se conservan con el nombre .leafcore y ocupan espacio." },
    { L"Microsoft Store no abre o no descarga", L"La Store se queda cargando o las aplicaciones no se instalan.",
      L"Vacía la caché de la Store y vuelve a registrarla. Tus aplicaciones se mantienen. La Store puede abrirse al terminar." },
    { L"La Configuración de Windows no se abre", L"La ventana de Configuración se cierra sola o no aparece.",
      L"Vuelve a registrar la aplicación Configuración. Tus ajustes no cambian." },
    { L"Windows no usa toda la RAM", L"El equipo tiene más memoria de la que Windows puede usar.",
      L"Quita del arranque de Windows los límites de memoria y de procesadores. Antes guarda una copia y puedes deshacerlo. Si usas BitLocker, ten a mano la clave de recuperación." },
    { L"Herramientas de Windows bloqueadas", L"«El administrador ha deshabilitado...» al abrir el Administrador de tareas, el Registro u otras herramientas.",
      L"Quita esos bloqueos, que a veces deja el software malicioso. Si el equipo es de tu empresa o centro, no lo cambies. Pasa también un análisis del antivirus." },
    { L"Microsoft Defender está desactivado", L"Una directiva impide que el antivirus de Windows funcione.",
      L"Quita las directivas que desactivan Defender y actualiza sus definiciones. Tus exclusiones no cambian. Si usas otro antivirus, no lo necesitas." },
    { L"La búsqueda no encuentra tus archivos", L"Resultados incompletos o vacíos en Inicio y en el Explorador.",
      L"Vuelve a crear el índice de búsqueda. Hasta que termine, los resultados serán incompletos y habrá más actividad de disco." },
    { L"Errores de WMI", L"Programas de diagnóstico o de monitorización que fallan con errores de WMI.",
      L"Windows comprueba el repositorio WMI y solo lo reconstruye si está dañado, conservando los datos legibles." },
    { L"Textos con letras extrañas", L"Letras cortadas, símbolos en lugar de texto o fuentes que no se ven bien.",
      L"Borra la caché de fuentes para que Windows la cree de nuevo. Tus fuentes no se tocan." },
    { L"No hay memoria virtual", L"Windows no tiene archivo de paginación: puede avisar de memoria insuficiente o cerrar programas.",
      L"Vuelve a crear el archivo de paginación, administrado por Windows. Si lo quitaste a propósito, no lo necesitas." },
};   // end-table
static_assert(std::size(kTech) == std::size(kText));

// ---- Registry: wanted values, journal and undo ----

enum class Op { Remove, Dword, Str, Multi };
struct Want {
    const char* fix; bool machine; const wchar_t* key; const wchar_t* name;
    Op op; DWORD num; const wchar_t* str;     // Remove: `str` is a harmless value that is left alone
    bool soft;                                // a preference rather than a fault
    const wchar_t* what;                      // Spanish, shown when it is found
};
#define CV L"Software\\Microsoft\\Windows\\CurrentVersion\\"
#define BIN L"{645FF040-5081-101B-9F08-00AA002F954E}"
#define DEF L"Software\\Policies\\Microsoft\\Windows Defender"
const wchar_t* const kWhat[] = {   // i18n-table
    L"Administrador de tareas", L"Símbolo del sistema", L"Editor del Registro", L"Panel de control y Configuración",
    L"Cuadro Ejecutar", L"Consolas de administración", L"Restaurar sistema", L"Protección en tiempo real", L"Antivirus" };   // end-table
const Want kWants[] = {
    { "recycle", false, CV L"Policies\\NonEnum", BIN, Op::Remove, 0, nullptr, false, nullptr },
    { "recycle", true,  CV L"Policies\\NonEnum", BIN, Op::Remove, 0, nullptr, false, nullptr },
    { "folders", false, CV L"Policies\\Explorer", L"DisableThumbnails", Op::Remove, 0, nullptr, false, nullptr },
    { "folders", false, CV L"Policies\\Explorer", L"NoFolderOptions", Op::Remove, 0, nullptr, false, nullptr },
    { "folders", true,  CV L"Policies\\Explorer", L"NoFolderOptions", Op::Remove, 0, nullptr, false, nullptr },
    { "shell",   true,  L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"Shell", Op::Str, 0, L"explorer.exe", false, nullptr },
    { "shell",   false, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"Shell", Op::Remove, 0, L"explorer.exe", false, nullptr },
    { "jfif",    true,  L"Software\\Classes\\MIME\\Database\\Content Type\\image/jpeg", L"Extension", Op::Str, 0, L".jpg", true, nullptr },
    { "tools",   false, CV L"Policies\\System", L"DisableTaskMgr", Op::Remove, 0, nullptr, false, kWhat[0] },
    { "tools",   true,  CV L"Policies\\System", L"DisableTaskMgr", Op::Remove, 0, nullptr, false, kWhat[0] },
    { "tools",   false, L"Software\\Policies\\Microsoft\\Windows\\System", L"DisableCMD", Op::Remove, 0, nullptr, false, kWhat[1] },
    { "tools",   true,  L"Software\\Policies\\Microsoft\\Windows\\System", L"DisableCMD", Op::Remove, 0, nullptr, false, kWhat[1] },
    { "tools",   false, CV L"Policies\\System", L"DisableRegistryTools", Op::Remove, 0, nullptr, false, kWhat[2] },
    { "tools",   true,  CV L"Policies\\System", L"DisableRegistryTools", Op::Remove, 0, nullptr, false, kWhat[2] },
    { "tools",   false, CV L"Policies\\Explorer", L"NoControlPanel", Op::Remove, 0, nullptr, false, kWhat[3] },
    { "tools",   true,  CV L"Policies\\Explorer", L"NoControlPanel", Op::Remove, 0, nullptr, false, kWhat[3] },
    { "tools",   false, CV L"Policies\\Explorer", L"NoRun", Op::Remove, 0, nullptr, false, kWhat[4] },
    { "tools",   true,  CV L"Policies\\Explorer", L"NoRun", Op::Remove, 0, nullptr, false, kWhat[4] },
    { "tools",   false, L"Software\\Policies\\Microsoft\\MMC", L"RestrictToPermittedSnapins", Op::Remove, 0, nullptr, false, kWhat[5] },
    { "tools",   true,  L"Software\\Policies\\Microsoft\\Windows NT\\SystemRestore", L"DisableSR", Op::Remove, 0, nullptr, false, kWhat[6] },
    { "tools",   true,  L"Software\\Policies\\Microsoft\\Windows NT\\SystemRestore", L"DisableConfig", Op::Remove, 0, nullptr, false, kWhat[6] },
    { "defender", true, DEF, L"DisableAntiSpyware", Op::Remove, 0, nullptr, false, kWhat[8] },
    { "defender", true, DEF, L"DisableAntiVirus", Op::Remove, 0, nullptr, false, kWhat[8] },
    { "defender", true, DEF L"\\Real-Time Protection", L"DisableRealtimeMonitoring", Op::Remove, 0, nullptr, false, kWhat[7] },
    { "defender", true, DEF L"\\Real-Time Protection", L"DisableBehaviorMonitoring", Op::Remove, 0, nullptr, false, kWhat[7] },
    { "defender", true, DEF L"\\Real-Time Protection", L"DisableOnAccessProtection", Op::Remove, 0, nullptr, false, kWhat[7] },
    { "defender", true, DEF L"\\Real-Time Protection", L"DisableScanOnRealtimeEnable", Op::Remove, 0, nullptr, false, kWhat[7] },
    { "pagefile", true, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"PagingFiles", Op::Multi, 0, L"?:\\pagefile.sys", true, nullptr },
};
constexpr const wchar_t* kWinHttpKey = CV L"Internet Settings\\Connections";
// Boot limits: element type (BcdLibraryElementTypes, BcdOSLoaderElementTypes) and bcdedit name.
struct BootItem { const wchar_t* type; const wchar_t* name; uint64_t Memory::State::* field; };
const BootItem kBoot[] = { { L"15000007", L"truncatememory", &Memory::State::truncate }, { L"25000031", L"removememory", &Memory::State::remove }, { L"25000061", L"numproc", &Memory::State::cpus } };

std::wstring g_regRoot;

struct Val { bool exists = false; DWORD type = 0; std::vector<BYTE> data; };

HKEY Base(bool machine, const std::wstring& key, std::wstring& path) {
    if (g_regRoot.empty()) { path = key; return machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER; }
    path = g_regRoot + (machine ? L"\\HKLM\\" : L"\\HKCU\\") + key;
    return HKEY_CURRENT_USER;
}
Val Read(bool machine, const std::wstring& key, const std::wstring& name) {
    Val v; std::wstring path; HKEY k, b = Base(machine, key, path);
    if (RegOpenKeyExW(b, path.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k)) return v;
    DWORD n = 0;
    if (!RegQueryValueExW(k, name.c_str(), nullptr, &v.type, nullptr, &n)) {
        v.data.resize(n);
        if (!RegQueryValueExW(k, name.c_str(), nullptr, &v.type, v.data.data(), &n)) { v.data.resize(n); v.exists = true; }
    }
    RegCloseKey(k);
    return v;
}
DWORD Write(bool machine, const std::wstring& key, const std::wstring& name, const Val& v) {
    std::wstring path; HKEY k, b = Base(machine, key, path);
    LSTATUS e;
    if (!v.exists) {
        e = RegOpenKeyExW(b, path.c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &k);
        if (e == ERROR_FILE_NOT_FOUND) return 0;
        if (e) return (DWORD)e;
        e = RegDeleteValueW(k, name.c_str());
        if (e == ERROR_FILE_NOT_FOUND) e = 0;
    } else {
        e = RegCreateKeyExW(b, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &k, nullptr);
        if (e) return (DWORD)e;
        e = RegSetValueExW(k, name.c_str(), 0, v.type, v.data.data(), (DWORD)v.data.size());
    }
    RegCloseKey(k);
    return (DWORD)e;
}
DWORD Num(const Val& v, DWORD def) { DWORD d = def; if (v.exists && v.type == REG_DWORD && v.data.size() >= 4) memcpy(&d, v.data.data(), 4); return d; }
std::wstring Str(const Val& v) {   // first string of the value
    std::wstring s((const wchar_t*)v.data.data(), v.data.size() / 2);
    return s.substr(0, s.find(L'\0'));
}
Val MakeNum(DWORD d) { Val v{ true, REG_DWORD, std::vector<BYTE>(4) }; memcpy(v.data.data(), &d, 4); return v; }
Val MakeStr(const wchar_t* s, bool multi) {
    size_t n = (wcslen(s) + (multi ? 2 : 1)) * sizeof(wchar_t);
    Val v{ true, multi ? (DWORD)REG_MULTI_SZ : (DWORD)REG_SZ, std::vector<BYTE>(n, 0) };
    memcpy(v.data.data(), s, wcslen(s) * sizeof(wchar_t));
    return v;
}
bool SameText(const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; }

// The value is present and keeps the problem alive. A missing value is the Windows default.
bool Wrong(const Want& w, const Val& v) {
    if (!v.exists) return false;
    switch (w.op) {
    case Op::Remove:
        if (v.type == REG_DWORD) return Num(v, 0) != 0;
        return !Str(v).empty() && !(w.str && SameText(Str(v), w.str));
    case Op::Dword: return Num(v, w.num) != w.num;
    case Op::Multi: return Str(v).empty();   // no page file at all; a size set by hand is a choice
    default: {
        std::wstring s = Str(v);
        return !SameText(s, w.str) && !(SameText(L"explorer.exe", w.str) && SameText(s, (Sys::WindowsDir() + L"\\explorer.exe").c_str()));
    }
    }
}
Val Wanted(const Want& w) {
    switch (w.op) {
    case Op::Remove: return {};
    case Op::Dword: return MakeNum(w.num);
    default: return MakeStr(w.str, w.op == Op::Multi);
    }
}

// Elements of the boot entry Windows started from. The registry view of the BCD does not depend on
// the language, unlike the output of bcdedit; it is only read, the changes go through bcdedit.
std::wstring BootGuid() {
    static const std::wstring id = [] {
        struct { GUID id; ULONG firmware; ULONGLONG flags; } info{};
        using Fn = LONG(NTAPI*)(int, void*, ULONG, ULONG*);
        auto fn = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation");
        wchar_t b[40]{};
        if (fn && fn(90 /*SystemBootEnvironmentInformation*/, &info, sizeof(info), nullptr) >= 0) StringFromGUID2(info.id, b, 40);
        return std::wstring(b);
    }();
    return id;
}
Memory::State ReadMemory(const Memory::Board& board) {
    Memory::State s; Memory::ReadSizes(s, board);
    std::wstring path; HKEY k = nullptr, b = Base(true, BootKey(), path);
    s.bootReadable = !BootGuid().empty() && !RegOpenKeyExW(b, path.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &k);
    if (!s.bootReadable) return s;
    RegCloseKey(k);
    for (auto& i : kBoot) if (Val v = Read(true, BootKey() + L"\\" + i.type, L"Element"); v.exists && v.data.size() <= 8) memcpy(&(s.*i.field), v.data.data(), v.data.size());
    return s;
}

std::wstring StoreDir() {
    std::wstring d = Settings::Dir();
    if (d.empty()) return L"?";   // not a valid name: every copy fails, so nothing is changed
    d += L"\\arreglos"; CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
std::wstring JournalPath(int fix) {
    std::string id = kTech[fix].id;
    return StoreDir() + L"\\" + std::wstring(id.begin(), id.end()) + L".undo";
}
// 0 or the error: a copy that exists but cannot be read must not pass for an empty one.
DWORD ReadAll(const std::wstring& p, std::string& s) {
    s.clear();
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    LARGE_INTEGER sz{}; DWORD n = 0, e = 0;
    if (!GetFileSizeEx(h, &sz)) e = GetLastError();
    else if (sz.QuadPart >= (1 << 20)) e = ERROR_INVALID_DATA;
    else { s.resize((size_t)sz.QuadPart); if (!ReadFile(h, s.data(), (DWORD)s.size(), &n, nullptr)) e = GetLastError(); else if (n != s.size()) e = ERROR_READ_FAULT; }
    CloseHandle(h);
    return e;
}
bool WriteAll(const std::wstring& p, const std::string& s) {
    std::wstring tmp = p + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    bool ok = WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr) && n == s.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || !MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { DeleteFileW(tmp.c_str()); return false; }
    return true;
}
// Journal: one line per value, "HKLM|key|name|type|hex" with type "-" for a value that did not
// exist. Key and value names are the constants above (ASCII).
std::string Line(bool machine, const std::wstring& key, const std::wstring& name) { return std::string(machine ? "HKLM|" : "HKCU|") + std::string(_bstr_t(key.c_str())) + "|" + std::string(_bstr_t(name.c_str())) + "|"; }
bool Journal(int fix, bool machine, const std::wstring& key, const std::wstring& name, const Val& old) {
    std::string all, head = Line(machine, key, name);
    if (DWORD e = ReadAll(JournalPath(fix), all); e && e != ERROR_FILE_NOT_FOUND) return false;
    if (all.find(head) != std::string::npos) return true;   // the oldest value is the one to go back to
    all += head;
    if (!old.exists) all += "-|";
    else {
        all += std::to_string(old.type) + "|";
        static const char* hex = "0123456789abcdef";
        for (BYTE b : old.data) { all += hex[b >> 4]; all += hex[b & 15]; }
    }
    return WriteAll(JournalPath(fix), all + "\n");
}
// The file is user-writable and is applied elevated: only the values this fix can change are accepted.
bool Owns(int fix, const std::string& head) {
    for (auto& w : kWants) if (!strcmp(w.fix, kTech[fix].id) && head == Line(w.machine, w.key, w.name)) return true;
    if (!strcmp(kTech[fix].id, "memory")) {
        for (auto& b : kBoot) if (head == Line(true, BootKey() + L"\\" + b.type, L"Element")) return true;
        return false;
    }
    return !strcmp(kTech[fix].id, "proxy") && head == Line(true, kWinHttpKey, L"WinHttpSettings");
}
struct Entry { bool machine; std::wstring key, name; Val v; };
DWORD UndoJournal(int fix, const std::function<DWORD(const Entry&)>& restore = [](const Entry& x) { return Write(x.machine, x.key, x.name, x.v); }) {
    std::string all;
    if (DWORD e = ReadAll(JournalPath(fix), all)) return e;
    std::vector<Entry> entries;
    DWORD err = 0; size_t pos = 0;
    while (pos < all.size()) {
        size_t e = all.find('\n', pos); if (e == std::string::npos) e = all.size();
        std::vector<std::string> f; size_t a = pos;
        for (size_t i = pos; i <= e; ++i) if (i == e || all[i] == '|') { f.push_back(all.substr(a, i - a)); a = i + 1; }
        pos = e + 1;
        if (f.size() != 5 || !Owns(fix, f[0] + "|" + f[1] + "|" + f[2] + "|")) return ERROR_INVALID_DATA;
        Val v;
        if (f[3] != "-") {
            v.exists = true; v.type = (DWORD)strtoul(f[3].c_str(), nullptr, 10);
            for (size_t i = 0; i + 1 < f[4].size(); i += 2) v.data.push_back((BYTE)strtoul(f[4].substr(i, 2).c_str(), nullptr, 16));
        }
        entries.push_back({ f[0] == "HKLM", std::wstring(f[1].begin(), f[1].end()), std::wstring(f[2].begin(), f[2].end()), std::move(v) });
    }
    if (entries.empty()) return ERROR_INVALID_DATA;
    for (auto& x : entries) if (DWORD r = restore(x); r && !err) err = r;
    if (!err) DeleteFileW(JournalPath(fix).c_str());
    return err;
}

// ---- Services ----

struct Service {
    SC_HANDLE scm = nullptr, h = nullptr;
    explicit Service(const wchar_t* name) {
        scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (scm) h = OpenServiceW(scm, name, SERVICE_QUERY_STATUS | SERVICE_START | SERVICE_STOP | SERVICE_ENUMERATE_DEPENDENTS);
    }
    ~Service() { if (h) CloseServiceHandle(h); if (scm) CloseServiceHandle(scm); }
    DWORD State() { SERVICE_STATUS s{}; return h && QueryServiceStatus(h, &s) ? s.dwCurrentState : 0; }
    bool Wait(DWORD want, DWORD ms) { for (DWORD t = 0; t < ms; t += 200) { if (State() == want) return true; Sleep(200); } return State() == want; }
};
// Stops the service and what depends on it; what was running is added to `restart`.
bool StopSvc(const wchar_t* name, std::vector<std::wstring>& restart) {
    Service s(name);
    if (!s.h || s.State() == SERVICE_STOPPED) return true;   // not installed or already stopped
    DWORD need = 0, n = 0;
    EnumDependentServicesW(s.h, SERVICE_ACTIVE, nullptr, 0, &need, &n);
    if (need) {
        std::vector<BYTE> buf(need);
        auto* d = (ENUM_SERVICE_STATUSW*)buf.data();
        if (EnumDependentServicesW(s.h, SERVICE_ACTIVE, d, need, &need, &n))
            for (DWORD i = 0; i < n; ++i) if (!StopSvc(d[i].lpServiceName, restart)) return false;
    }
    SERVICE_STATUS st{};
    if (!ControlService(s.h, SERVICE_CONTROL_STOP, &st) && GetLastError() != ERROR_SERVICE_NOT_ACTIVE && s.State() != SERVICE_STOP_PENDING) return false;
    if (std::find(restart.begin(), restart.end(), name) == restart.end()) restart.push_back(name);
    return s.Wait(SERVICE_STOPPED, 30000);
}
DWORD StartSvc(const std::wstring& name) {
    Service s(name.c_str());
    if (!s.h) return GetLastError() ? GetLastError() : ERROR_SERVICE_DOES_NOT_EXIST;
    if (s.State() == SERVICE_RUNNING) return 0;
    if (!StartServiceW(s.h, 0, nullptr)) { DWORD e = GetLastError(); if (e != ERROR_SERVICE_ALREADY_RUNNING) return e; }
    return s.Wait(SERVICE_RUNNING, 20000) ? 0 : ERROR_SERVICE_REQUEST_TIMEOUT;
}
void StartAll(std::vector<std::wstring>& v) { for (auto it = v.rbegin(); it != v.rend(); ++it) StartSvc(*it); v.clear(); }

// ---- Missing pieces: some modified Windows come without them, and that is not a fault ----

std::function<Svc(const wchar_t*)> g_services;
Svc ServiceState(const wchar_t* name) {   // Missing only on a definite "no such service"
    if (g_services) return g_services(name);
    Svc r = Svc::Ready;
    if (SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)) {
        SC_HANDLE s = OpenServiceW(scm, name, SERVICE_QUERY_CONFIG);
        if (!s && GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) r = Svc::Missing;
        if (s) {
            BYTE b[8192]; DWORD n = 0; auto* c = (QUERY_SERVICE_CONFIGW*)b;
            if (QueryServiceConfigW(s, c, sizeof(b), &n) && c->dwStartType == SERVICE_DISABLED) r = Svc::Disabled;
            CloseServiceHandle(s);
        }
        CloseServiceHandle(scm);
    }
    return r;
}
std::wstring MpCmdRun() {   // "" if it is not there
    for (const std::wstring& d : { Str(Read(true, L"Software\\Microsoft\\Windows Defender", L"InstallLocation")), Sys::KnownFolder(FOLDERID_ProgramFiles) + L"\\Windows Defender" }) {
        std::wstring exe = d + (d.empty() || d.back() == L'\\' ? L"" : L"\\") + L"MpCmdRun.exe";
        if (!d.empty() && GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES) return exe;
    }
    return {};
}
struct Need { const char* fix; const wchar_t* service; bool enabled; };   // enabled: useless while the service is disabled
const Need kNeeds[] = { { "dns", L"Dnscache", true }, { "firewall", L"mpssvc", true }, { "update", L"wuauserv", true }, { "search", L"WSearch", true },
                        { "wmi", L"Winmgmt", true }, { "fonts", L"FontCache", false }, { "defender", L"WinDefend", false } };
Svc Component(const std::string& id) {
    for (auto& n : kNeeds) if (id == n.fix) if (Svc s = ServiceState(n.service); s == Svc::Missing || (s == Svc::Disabled && n.enabled)) return s;
    if (id == "defender") return MpCmdRun().empty() ? Svc::Missing : Svc::Ready;
    const std::wstring win = Sys::WindowsDir(), apps = win + L"\\SystemApps\\";
    if (id == "store") return NoneMatch({ Sys::KnownFolder(FOLDERID_ProgramFiles) + L"\\WindowsApps\\Microsoft.WindowsStore_*" }) ? Svc::Missing : Svc::Ready;
    if (id == "settings") return NoneMatch({ win + L"\\ImmersiveControlPanel" }) ? Svc::Missing : Svc::Ready;
    if (id == "start") return NoneMatch({ apps + L"Microsoft.Windows.StartMenuExperienceHost_*", apps + L"ShellExperienceHost_*", apps + L"MicrosoftWindows.Client.CBS_*" }) ? Svc::Missing : Svc::Ready;
    return Svc::Ready;
}

// ---- Files ----

int DeleteMatching(const std::wstring& dir, const wchar_t* pattern, int* failed) {
    WIN32_FIND_DATAW fd; int n = 0;
    HANDLE h = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (DeleteFileW((dir + L"\\" + fd.cFileName).c_str())) ++n; else if (failed) ++*failed;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return n;
}
// Removes a folder this program set aside earlier. Links are unlinked, never followed.
void RemoveTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd;
    if (GetFileAttributesW(dir.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT) { RemoveDirectoryW(dir.c_str()); return; }
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring n = fd.cFileName, p = dir + L"\\" + n;
            if (n == L"." || n == L"..") continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW(p.c_str());
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) RemoveDirectoryW(p.c_str());
            else RemoveTree(p);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

// ---- Explorer ----

// Closes Explorer through the Restart Manager and brings it back with the user's own token.
struct ShellPause {
    DWORD session = 0; bool on = false;
    ShellPause() {
        wchar_t key[CCH_RM_SESSION_KEY + 1]{};
        if (RmStartSession(&session, 0, key)) return;
        on = true;
        std::vector<RM_UNIQUE_PROCESS> ps;
        DWORD mine = 0; ProcessIdToSessionId(GetCurrentProcessId(), &mine);
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W pe{ sizeof(pe) };
        if (snap != INVALID_HANDLE_VALUE) {
            for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
                DWORD s = 0;
                if (_wcsicmp(pe.szExeFile, L"explorer.exe") || !ProcessIdToSessionId(pe.th32ProcessID, &s) || s != mine) continue;
                if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
                    RM_UNIQUE_PROCESS u{ pe.th32ProcessID, {} }; FILETIME a, b, c;
                    if (GetProcessTimes(p, &u.ProcessStartTime, &a, &b, &c)) ps.push_back(u);
                    CloseHandle(p);
                }
            }
            CloseHandle(snap);
        }
        if (!ps.empty() && RmRegisterResources(session, 0, nullptr, (UINT)ps.size(), ps.data(), 0, nullptr) == 0)
            RmShutdown(session, RmForceShutdown, nullptr);
    }
    ~ShellPause() {
        if (on) { RmRestart(session, 0, nullptr); RmEndSession(session); }
        // The taskbar must be back whatever happened above.
        for (int i = 0; i < 50 && !FindWindowW(L"Shell_TrayWnd", nullptr); ++i) Sleep(200);
        if (!FindWindowW(L"Shell_TrayWnd", nullptr)) ShellExecuteW(nullptr, nullptr, (Sys::WindowsDir() + L"\\explorer.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
};

// ---- Windows apps ----

// Registers again the installed package of each family. Returns how many worked; `err` = last failure.
int Register(std::initializer_list<const wchar_t*> families, HRESULT& err) {
    using namespace winrt::Windows::Management::Deployment;
    int ok = 0; err = S_OK;
    try {
        PackageManager pm;
        for (const wchar_t* f : families) {
            try {
                auto op = pm.RegisterPackageByFamilyNameAsync(f, nullptr, DeploymentOptions::ForceTargetApplicationShutdown, nullptr, nullptr);
                if (!WaitOrCancel(op, std::chrono::minutes(2))) { err = HRESULT_FROM_WIN32(ERROR_TIMEOUT); continue; }
                HRESULT hr = op.GetResults().ExtendedErrorCode();
                if (SUCCEEDED(hr) || hr == (HRESULT)0x80073D06) ++ok; else err = hr;   // 0x80073D06: a newer version is already in place
            } catch (const winrt::hresult_error& e) { err = e.code(); }
        }
    } catch (const winrt::hresult_error& e) { err = e.code(); }
    return ok;
}

// ---- Results ----

LazyText Pattern(const wchar_t* es, const std::wstring& a) { return [es, a] { return Lang::Fmt(T(es), { a }); }; }
Outcome Good(const wchar_t* es) { return { true, false, Lazy(es) }; }
Outcome Warn(LazyText t) { return { true, true, std::move(t) }; }
Outcome Bad(LazyText t) { return { false, false, std::move(t) }; }
std::wstring Code(DWORD e) { wchar_t b[32]; swprintf_s(b, e > 0xFFFF ? L"0x%08X" : L"%lu", e); return b; }
Outcome BadCode(DWORD e) {
    if (e == ERROR_ACCESS_DENIED) return Bad(Lazy(L"Windows ha denegado el cambio. Puede que lo proteja el antivirus o tu organización."));
    return Bad(Pattern(L"No se pudo completar (error {0}).", Code(e)));
}

struct Cmd { bool ok; DWORD code; std::wstring last; };
Cmd Tool(const std::wstring& exe, const std::wstring& args, DWORD timeoutMs = 120000) {
    std::wstring last;
    auto r = Sys::Run(exe, args, [&](const std::wstring& l, bool) { if (l.find_first_not_of(L" \t") != std::wstring::npos) last = l; }, nullptr, timeoutMs);
    DWORD code = !r.started ? r.startError : r.timedOut ? (DWORD)ERROR_TIMEOUT : r.exitCode;
    return { r.started && !r.timedOut && r.exitCode == 0, code, last };
}
std::wstring Sys32(const wchar_t* exe) { return Sys::WindowsDir() + L"\\System32\\" + exe; }
std::wstring FirewallCopy() { return StoreDir() + L"\\firewall.wfw"; }

#ifdef WT_TEST_HOOKS
// Dry run for the UI tests: WT_TEST_FIXES_DRYRUN="tools,!defender,-search" reports tools as
// detected, Defender as missing and the service of search as disabled;
// Apply and Undo only pretend, nothing in the system is read for them or changed.
bool Dry(std::string* ids = nullptr) {
    char b[256]; DWORD n = GetEnvironmentVariableA("WT_TEST_FIXES_DRYRUN", b, 256);
    if (ids && n && n < 256) *ids = "," + std::string(b) + ",";
    return n != 0;
}
std::vector<bool> g_dryUndo(std::size(kTech));
#endif

// A fix made only of registry values; `after` applies them to the running session.
Outcome RegistryFix(int fix, const wchar_t* done, const std::function<void()>& after = nullptr) {
    DWORD err = 0;
    int n = ApplyRegistry(fix, &err);
    if (n < 0) return BadCode(err);
    if (n == 0) return Good(L"No había nada que cambiar: ya estaba correcto.");
    if (after) after();
    return Good(done);
}

Outcome ResetUpdate(const std::function<void(LazyText)>& step) {
    HKEY k;
    if (!RegOpenKeyExW(HKEY_LOCAL_MACHINE, CV L"WindowsUpdate\\Auto Update\\RebootRequired", 0, KEY_READ | KEY_WOW64_64KEY, &k)) {
        RegCloseKey(k);
        return Bad(Lazy(L"Hay una actualización esperando un reinicio. Reinicia Windows y vuelve a probar."));
    }
    step(Lazy(L"Deteniendo Windows Update..."));
    std::vector<std::wstring> restart;
    std::wstring win = Sys::WindowsDir();
    const std::wstring dirs[2] = { win + L"\\SoftwareDistribution", win + L"\\System32\\catroot2" };
    DWORD err = 0; bool moved[2] = {};
    // The services wake up on their own: stop and rename again until both folders are aside.
    for (int i = 0; i < 6 && !(moved[0] && moved[1]); ++i) {
        for (const wchar_t* s : { L"UsoSvc", L"DoSvc", L"wuauserv", L"bits", L"cryptsvc" }) StopSvc(s, restart);
        step(Lazy(L"Apartando las carpetas de Windows Update..."));
        for (int d = 0; d < 2; ++d) if (!moved[d]) { DWORD e = SetAside(dirs[d]); if (!e) moved[d] = true; else if (d == 0) err = e; }
        if (!(moved[0] && moved[1])) Sleep(700);
    }
    step(Lazy(L"Iniciando Windows Update..."));
    StartAll(restart);
    if (!moved[0]) return BadCode(err);
    if (!moved[1]) return Warn(Lazy(L"Windows Update se ha restablecido, pero el catálogo de firmas estaba en uso. Si el error continúa, reinicia y repite."));
    return Good(L"Windows Update se ha restablecido. Busca actualizaciones de nuevo.");
}

const wchar_t* const kDisabled =   // i18n-table
    L"El servicio de Windows que necesita este arreglo está desactivado en este equipo. Leaf Core no lo activa.";
const wchar_t* const kAbsent = L"Este equipo no incluye el componente de Windows que repara este arreglo.";   // end-table

// ---- What Diagnose tells about memory and network ----

void Describe(Diagnosis& d, const Memory::State& s, const Memory::Board& b) {
    auto gb = [](uint64_t mb) { return FormatBytes(mb << 20); };
    for (auto& m : b.modules) d.tech += (m.slot.empty() ? L"RAM" : m.slot) + L": " + gb(m.mb) + L"\n";
    if (b.slots) d.tech += L"RAM: " + std::to_wstring(b.modules.size()) + L"/" + std::to_wstring(b.slots) + L"\n";
    std::wstring limits;
    for (auto& i : kBoot) if (uint64_t v = s.*i.field) limits += (limits.empty() ? L"" : L", ") + std::wstring(i.name) + L" = " + (i.field == &Memory::State::truncate ? gb(v >> 20) : i.field == &Memory::State::remove ? gb(v) : std::to_wstring(v));
    switch (Memory::Judge(s)) {
    case Memory::Cause::Fine:
        d.status = Status::Ok;
        d.note = [=] { return Lang::Fmt(T(L"La placa detecta {0} ({1}) y Windows usa {2}. Si instalaste más, la placa no la ve: revisa los módulos y la BIOS."), { gb(s.installedMb), Memory::Summary(b), gb(s.usableMb) }); };
        break;
    case Memory::Cause::Limited:
        d.status = Status::Issue;
        d.note = [=] { return Lang::Fmt(T(L"El arranque limita Windows: {0}. Usa {1} de {2}."), { limits, gb(s.usableMb), gb(s.installedMb) }); };
        break;
    case Memory::Cause::Missing:
        d.status = Status::Issue; d.fixable = false;
        if (s.bootReadable) d.note = [=] { return Lang::Fmt(T(L"Windows usa {0} de {1} sin ningún límite propio. Revisa la BIOS, la colocación de los módulos y el máximo de tu edición de Windows."), { gb(s.usableMb), gb(s.installedMb) }); };
        else d.note = [=] { return Lang::Fmt(T(L"Windows usa {0} de {1}. Abre Leaf Core como administrador para comprobar si lo limita el arranque."), { gb(s.usableMb), gb(s.installedMb) }); };
    }
}
void Describe(Diagnosis& d, const Net::State& s) {
    const Net::Cause c = Net::Judge(s);
    d.status = c == Net::Cause::Fine ? Status::Ok : c == Net::Cause::Off ? Status::Off : Status::Issue;
    d.fixable = c != Net::Cause::Off;
    switch (c) {
    case Net::Cause::Fine: d.note = s.internet == 1 ? Lazy(L"Windows confirma que hay salida a Internet.") : Pattern(L"{0} está bien configurado. Este equipo no comprueba la salida a Internet.", s.name); break;
    case Net::Cause::Off: d.note = Lazy(L"No hay ninguna red conectada. Revisa el cable, el Wi-Fi o el modo avión."); break;
    case Net::Cause::NoAddress: d.note = Pattern(L"{0} no ha recibido una dirección IP del router.", s.name); break;
    case Net::Cause::NoGateway: d.note = Pattern(L"{0} no tiene puerta de enlace, así que no puede salir a Internet.", s.name); break;
    case Net::Cause::NoDns: d.note = Pattern(L"{0} no tiene servidores DNS.", s.name); break;
    case Net::Cause::NoInternet: d.note = Pattern(L"{0} está conectado, pero sin salida a Internet.", s.name); break;
    }
}

Outcome RepairMemory(int fix) {
    const Memory::State s = ReadMemory({});
    if (!s.bootReadable) return BadCode(ERROR_ACCESS_DENIED);
    if (Memory::Judge(s) != Memory::Cause::Limited) return Good(L"No había nada que cambiar: ya estaba correcto.");
    // A whole copy of the boot data as well as the exact values, before anything is touched.
    const std::wstring exe = Sys32(L"bcdedit.exe"), copy = StoreDir() + L"\\arranque.bcd";
    const auto noCopy = [] { return Bad(Lazy(L"No se pudo guardar la copia previa, así que no se ha cambiado nada.")); };
    if (!KeepOlder(copy) || !Tool(exe, L"/export \"" + copy + L"\"").ok) return noCopy();
    for (auto& i : kBoot) if (s.*i.field && !Journal(fix, true, BootKey() + L"\\" + i.type, L"Element", Read(true, BootKey() + L"\\" + i.type, L"Element"))) return noCopy();
    for (auto& i : kBoot) if (s.*i.field) if (Cmd c = Tool(exe, L"/deletevalue " + BootGuid() + L" " + i.name); !c.ok) return BadCode(c.code);
    const Memory::State now = ReadMemory({});
    if (now.truncate || now.remove || now.cpus) return BadCode(ERROR_WRITE_FAULT);
    return Good(L"Arreglo aplicado. Reinicia Windows para terminar.");
}
DWORD UndoBoot(const Entry& x) {
    const std::wstring args = BootSetArgs(x.key.substr(x.key.rfind(L'\\') + 1), x.v.data);
    return args.empty() ? ERROR_INVALID_DATA : Tool(Sys32(L"bcdedit.exe"), args).code;
}

Outcome RepairNetwork(const std::function<void(LazyText)>& step) {
    Net::Result r = Net::Repair(Net::RealOps(), [&](Net::Step s) {
        step(Lazy(s == Net::Step::Flush ? L"Vaciando las cachés de red..." : s == Net::Step::Renew ? L"Renovando la dirección IP..." : L"Reiniciando el adaptador de red..."));
    });
    if (r.before == Net::Cause::Fine) return Good(L"Windows ya tenía conexión. Solo se han vaciado las cachés de red.");
    switch (r.solved) {
    case Net::Step::Flush: return Good(L"Resuelto al vaciar las cachés de red.");
    case Net::Step::Renew: return Good(L"Resuelto al renovar la dirección IP.");
    case Net::Step::Restart: return Good(L"Resuelto al reiniciar el adaptador de red.");
    default: return Bad(Lazy(L"Sigue sin Internet. Reinicia el router; si no basta, prueba «Conectado, pero sin Internet» y después «La red sigue fallando»."));
    }
}

struct Wmi {
    bool init = false; IWbemServices* svc = nullptr;
    Wmi() {
        init = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        IWbemLocator* loc = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)&loc))) return;
        if (SUCCEEDED(loc->ConnectServer(_bstr_t(L"ROOT\\DEFAULT"), nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc)))
            CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        loc->Release();
    }
    ~Wmi() { if (svc) svc->Release(); if (init) CoUninitialize(); }
    static long Long(IWbemClassObject* o, const wchar_t* n) {
        VARIANT v; VariantInit(&v); long r = -1;
        if (SUCCEEDED(o->Get(n, 0, &v, nullptr, nullptr)) && SUCCEEDED(VariantChangeType(&v, &v, 0, VT_I4))) r = v.lVal;
        VariantClear(&v); return r;
    }
    long LastPoint() {   // newest restore point number, -1 if none
        IEnumWbemClassObject* en = nullptr; long best = -1;
        if (FAILED(svc->ExecQuery(_bstr_t(L"WQL"), _bstr_t(L"SELECT SequenceNumber FROM SystemRestore"), WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en))) return best;
        IWbemClassObject* o = nullptr; ULONG got = 0;
        while (en->Next(30000, 1, &o, &got) == S_OK && got) { best = std::max(best, Long(o, L"SequenceNumber")); o->Release(); }
        en->Release();
        return best;
    }
};

}

const std::vector<Info>& All() {
    static const std::vector<Info> v = [] {
        std::vector<Info> r;
        for (size_t i = 0; i < std::size(kTech); ++i)
            r.push_back({ kTech[i].id, kTech[i].group, kTech[i].flags, kTech[i].glyph, kTech[i].command, kText[i].title, kText[i].desc, kText[i].effect });
        return r;
    }();
    return v;
}
int Find(const char* id) { for (size_t i = 0; i < std::size(kTech); ++i) if (!strcmp(kTech[i].id, id)) return (int)i; return -1; }

const wchar_t* GroupName(Group g) {   // i18n-table
    static const wchar_t* k[] = { L"Escritorio y Explorador", L"Red e Internet", L"Windows Update y aplicaciones", L"Sistema y seguridad" };
    return k[std::clamp((int)g, 0, (int)Group::Count - 1)];   // end-table
}

void OverrideRegistry(const std::wstring& root) { g_regRoot = root; }
void OverrideServices(std::function<Svc(const wchar_t*)> f) { g_services = std::move(f); }
std::wstring BootKey() { return L"BCD00000000\\Objects\\" + BootGuid() + L"\\Elements"; }
std::wstring BootSetArgs(const std::wstring& type, const std::vector<BYTE>& data) {
    if (data.empty() || data.size() > 8) return {};
    uint64_t v = 0; memcpy(&v, data.data(), data.size());
    for (auto& i : kBoot) if (type == i.type) return L"/set " + BootGuid() + L" " + i.name + L" " + std::to_wstring(v);
    return {};
}
bool NoneMatch(std::initializer_list<std::wstring> patterns) {
    for (auto& p : patterns) {
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW(p.c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) { FindClose(h); return false; }
        if (DWORD e = GetLastError(); e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) return false;
    }
    return true;
}

Diagnosis Diagnose(int fix) {
    Diagnosis d;
    const std::string id = kTech[fix].id;
#ifdef WT_TEST_HOOKS
    if (std::string ids; Dry(&ids)) {
        const bool hit = ids.find("," + id + ",") != std::string::npos;
        if (ids.find(",!" + id + ",") != std::string::npos) { d.status = Status::Absent; d.note = Lazy(kAbsent); }
        else if (ids.find(",-" + id + ",") != std::string::npos) { d.status = Status::Unavailable; d.note = Lazy(kDisabled); }
        else if (id == "memory") {
            Memory::State s; s.installedMb = 32768; s.usableMb = hit ? 16290 : 32690; s.bootReadable = true; s.truncate = hit ? 16ull << 30 : 0;
            Describe(d, s, { { { L"DIMM_A2", 16384 }, { L"DIMM_B2", 16384 } }, 4 });
        }
        else if (id == "netstuck") { Net::State s; s.linked = s.address = s.gateway = s.dns = true; s.internet = !hit; s.name = L"Ethernet"; Describe(d, s); }
        else if (hit) { d.status = Status::Issue; if (id == "tools") d.found = { kWhat[0], kWhat[2] }; }
        else for (auto& w : kWants) if (id == w.fix) d.status = Status::Ok;
        return d;
    }
#endif
    if (Svc c = Component(id); c != Svc::Ready) {
        d.status = c == Svc::Missing ? Status::Absent : Status::Unavailable;
        d.note = Lazy(c == Svc::Missing ? kAbsent : kDisabled);
        return d;
    }
    if (id == "memory") { Memory::Board b = Memory::ReadBoard(); Describe(d, ReadMemory(b), b); return d; }
    if (id == "netstuck") { Describe(d, Net::Read()); return d; }
    if (id == "proxy") {   // WinHTTP settings: the flags are the third DWORD, 2 = named proxy
        Val v = Read(true, kWinHttpKey, L"WinHttpSettings");
        d.status = v.data.size() > 12 && (v.data[8] & 2) ? Status::Off : Status::Ok;
        return d;
    }
    for (auto& w : kWants) {
        if (id != w.fix) continue;
        if (d.status == Status::NoCheck) d.status = Status::Ok;
        if (!Wrong(w, Read(w.machine, w.key, w.name))) continue;
        d.status = std::max(d.status, w.soft ? Status::Off : Status::Issue);
        if (w.what && std::find(d.found.begin(), d.found.end(), w.what) == d.found.end()) d.found.push_back(w.what);
    }
    return d;
}

int ApplyRegistry(int fix, DWORD* err) {
    int n = 0; DWORD first = 0;
    for (auto& w : kWants) {
        if (strcmp(w.fix, kTech[fix].id)) continue;
        Val old = Read(w.machine, w.key, w.name);
        if (!Wrong(w, old)) continue;
        // Never change a value that could not be written down first.
        DWORD e = Journal(fix, w.machine, w.key, w.name, old) ? Write(w.machine, w.key, w.name, Wanted(w)) : ERROR_WRITE_FAULT;
        if (e) { if (!first) first = e; } else ++n;
    }
    if (err) *err = first;
    return first ? -1 : n;
}

DWORD SetAside(const std::wstring& dir) {
    if (GetFileAttributesW(dir.c_str()) == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : GetLastError();
    std::wstring copy = dir + L".leafcore", older = dir + L".leafcore-old";
    // The older copy only goes once the new one is in place.
    bool had = GetFileAttributesW(copy.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (GetFileAttributesW(older.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (had) RemoveTree(older);
        else had = MoveFileExW(older.c_str(), copy.c_str(), 0);   // cut off half way last time: it is the only copy
    }
    if (had && !MoveFileExW(copy.c_str(), older.c_str(), 0)) return GetLastError();
    if (!MoveFileExW(dir.c_str(), copy.c_str(), 0)) {
        DWORD e = GetLastError();
        if (had) MoveFileExW(older.c_str(), copy.c_str(), 0);
        return e;
    }
    if (had) RemoveTree(older);
    return 0;
}

bool KeepOlder(const std::wstring& file) {
    if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND;
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t stamp[32]; swprintf_s(stamp, L"-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::wstring to = file; to.insert(to.rfind(L'.'), stamp);
    return MoveFileExW(file.c_str(), to.c_str(), 0) != 0;
}

bool CanUndo(int fix) {
#ifdef WT_TEST_HOOKS
    if (Dry()) return g_dryUndo[fix];
#endif
    if (!strcmp(kTech[fix].id, "firewall")) return GetFileAttributesW(FirewallCopy().c_str()) != INVALID_FILE_ATTRIBUTES;
    return GetFileAttributesW(JournalPath(fix).c_str()) != INVALID_FILE_ATTRIBUTES;
}

Outcome Undo(int fix) {
    auto good = [] { return Good(L"Se ha restaurado la configuración anterior."); };
#ifdef WT_TEST_HOOKS
    if (Dry()) { Sleep(500); g_dryUndo[fix] = false; return good(); }
#endif
    if (!strcmp(kTech[fix].id, "firewall")) {
        Cmd c = Tool(Sys32(L"netsh.exe"), L"advfirewall import \"" + FirewallCopy() + L"\"");
        if (!c.ok) return BadCode(c.code);
        DeleteFileW(FirewallCopy().c_str());
        return good();
    }
    DWORD e = !strcmp(kTech[fix].id, "memory") ? UndoJournal(fix, UndoBoot) : UndoJournal(fix);
    if (e) return BadCode(e);
    if (kTech[fix].flags & S) ShellPause pause;
    return good();
}

Outcome Apply(int fix, const std::function<void(LazyText)>& step) {
    const std::string id = kTech[fix].id;
    if (auto d = Diagnose(fix); d.status == Status::Absent || d.status == Status::Unavailable || !d.fixable) return Bad(d.note);
#ifdef WT_TEST_HOOKS
    if (Dry()) {
        step(Lazy(L"Aplicando el arreglo...")); Sleep(1500);
        for (auto& w : kWants) if (id == w.fix) g_dryUndo[fix] = true;
        if (id == "memory") g_dryUndo[fix] = true;
        return id == "tcpip" ? BadCode(5) : Good(L"Arreglo aplicado.");
    }
#endif
    step(Lazy(L"Aplicando el arreglo..."));
    const std::wstring netsh = Sys32(L"netsh.exe"), win = Sys::WindowsDir();

    if (id == "recycle" || id == "folders") return RegistryFix(fix, L"Arreglo aplicado.", [] { ShellPause pause; });
    if (id == "memory") return RepairMemory(fix);
    if (id == "netstuck") return RepairNetwork(step);
    if (id == "shell") return RegistryFix(fix, L"Arreglo aplicado. Cierra sesión y vuelve a entrar.");
    if (id == "jfif" || id == "tools") return RegistryFix(fix, L"Arreglo aplicado.");
    if (id == "pagefile") return RegistryFix(fix, L"Arreglo aplicado. Reinicia Windows para terminar.");

    if (id == "start" || id == "settings" || id == "store") {
        Cmd c{ true, 0, L"" };
        if (id == "store") { step(Lazy(L"Vaciando la caché de la Store...")); c = Tool(Sys32(L"wsreset.exe"), L"", 180000); }
        step(Lazy(L"Registrando los componentes..."));
        HRESULT hr = S_OK; int n = 0;
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        if (id == "store") n = Register({ L"Microsoft.WindowsStore_8wekyb3d8bbwe" }, hr);
        else if (id == "settings") n = Register({ L"windows.immersivecontrolpanel_cw5n1h2txyewy" }, hr);
        else {
            n = Register({ L"Microsoft.Windows.StartMenuExperienceHost_cw5n1h2txyewy", L"Microsoft.Windows.ShellExperienceHost_cw5n1h2txyewy", L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy" }, hr);
            step(Lazy(L"Reiniciando el Explorador..."));
            ShellPause pause;
        }
        winrt::uninit_apartment();
        if (!n && hr == HRESULT_FROM_WIN32(ERROR_TIMEOUT)) return Bad(Lazy(L"Windows no respondió a tiempo y se ha cancelado la operación. Reinicia y vuelve a probar."));
        if (!n) return BadCode((DWORD)hr);
        if (!c.ok || FAILED(hr)) return Warn(Pattern(L"Hecho, pero una parte no se pudo completar (código {0}).", Code(c.ok ? (DWORD)hr : c.code)));
        return Good(L"Arreglo aplicado.");
    }
    if (id == "icons") {
        std::wstring local = Sys::KnownFolder(FOLDERID_LocalAppData);
        if (local.empty()) return BadCode(ERROR_PATH_NOT_FOUND);
        step(Lazy(L"Reiniciando el Explorador..."));
        int n = 0, failed = 0;
        {
            ShellPause pause;
            for (int i = 0; i < 5; ++i) {   // the files are released a moment after Explorer closes
                failed = 0;
                n += DeleteMatching(local, L"IconCache.db", &failed);
                for (const wchar_t* p : { L"iconcache*.db", L"thumbcache*.db" }) n += DeleteMatching(local + L"\\Microsoft\\Windows\\Explorer", p, &failed);
                if (!failed) break;
                Sleep(400);
            }
        }
        if (!n && failed) return BadCode(ERROR_SHARING_VIOLATION);
        if (failed) return Warn(Lazy(L"Caché vaciada en parte: otro programa usaba algunos archivos. Reinicia y repite si sigue igual."));
        return Good(L"Arreglo aplicado.");
    }
    if (id == "dns") { Cmd c = Tool(Sys32(L"ipconfig.exe"), L"/flushdns"); return c.ok ? Good(L"Arreglo aplicado.") : BadCode(c.code); }
    if (id == "proxy") {
        if (!Journal(fix, true, kWinHttpKey, L"WinHttpSettings", Read(true, kWinHttpKey, L"WinHttpSettings"))) return BadCode(ERROR_WRITE_FAULT);
        Cmd c = Tool(netsh, L"winhttp reset proxy");
        return c.ok ? Good(L"Arreglo aplicado.") : BadCode(c.code);
    }
    if (id == "winsock") { Cmd c = Tool(netsh, L"winsock reset"); return c.ok ? Good(L"Arreglo aplicado. Reinicia Windows para terminar.") : BadCode(c.code); }
    if (id == "tcpip") {
        std::wstring all;
        auto r = Sys::Run(netsh, L"interface dump", [&](const std::wstring& l, bool) { all += l + L"\r\n"; }, nullptr, 60000);
        int n = WideCharToMultiByte(CP_UTF8, 0, all.c_str(), (int)all.size(), nullptr, 0, nullptr, nullptr);
        std::string u8(n, '\0'); WideCharToMultiByte(CP_UTF8, 0, all.c_str(), (int)all.size(), u8.data(), n, nullptr, nullptr);
        if (!r.started || r.timedOut || all.empty() || !KeepOlder(StoreDir() + L"\\red.txt") || !WriteAll(StoreDir() + L"\\red.txt", u8)) return Bad(Lazy(L"No se pudo guardar la copia previa, así que no se ha cambiado nada."));
        Cmd c = Tool(netsh, L"int ip reset");
        if (c.ok) return Good(L"Arreglo aplicado. Reinicia Windows para terminar.");
        if (c.code == 1) return Warn(Lazy(L"Windows no pudo restablecer alguna parte. Reinicia y comprueba la conexión."));   // netsh says 1 when a single protected key resists
        return BadCode(c.code);
    }
    if (id == "firewall") {
        // Exported to a new file first: the copy that Undo uses is only replaced by a good one, and
        // the one before keeps its date in the name (a second reset must not lose the original rules).
        std::wstring tmp = StoreDir() + L"\\firewall-nuevo.wfw";
        DeleteFileW(tmp.c_str());   // netsh refuses to overwrite
        Cmd c = Tool(netsh, L"advfirewall export \"" + tmp + L"\"");
        if (!c.ok || !KeepOlder(FirewallCopy()) || !MoveFileExW(tmp.c_str(), FirewallCopy().c_str(), 0)) return Bad(Lazy(L"No se pudo guardar la copia previa, así que no se ha cambiado nada."));
        c = Tool(netsh, L"advfirewall reset");
        return c.ok ? Good(L"Arreglo aplicado.") : BadCode(c.code);
    }
    if (id == "update") return ResetUpdate(step);
    if (id == "defender") {
        DWORD err = 0;
        int n = ApplyRegistry(fix, &err);
        if (n < 0) return BadCode(err);
        step(Lazy(L"Actualizando las definiciones de Defender..."));
        Cmd c = Tool(MpCmdRun(), L"-SignatureUpdate", 300000);
        if (!c.ok) return Warn(Lazy(L"Bloqueos quitados, pero no se pudieron actualizar las definiciones. Reinicia y ábrelo desde Seguridad de Windows."));
        return n ? Good(L"Arreglo aplicado. Reinicia Windows para terminar.") : Good(L"Defender no estaba bloqueado. Sus definiciones están al día.");
    }
    if (id == "search") {
        std::vector<std::wstring> restart;
        if (!StopSvc(L"WSearch", restart)) { StartAll(restart); return BadCode(ERROR_SERVICE_REQUEST_TIMEOUT); }
        DWORD e = Write(true, L"Software\\Microsoft\\Windows Search", L"SetupCompletedSuccessfully", MakeNum(0));
        DWORD s = StartSvc(L"WSearch");
        if (e) return BadCode(e);
        if (s == ERROR_SERVICE_DISABLED) return Bad(Lazy(L"El servicio de búsqueda está desactivado en este equipo."));
        return s ? BadCode(s) : Good(L"Windows está creando el índice de nuevo. Puede tardar un rato.");
    }
    if (id == "wmi") {
        Cmd c = Tool(win + L"\\System32\\wbem\\WinMgmt.exe", L"/salvagerepository", 300000);
        if (!c.ok) return BadCode(c.code);
        return Outcome{ true, false, [l = c.last] { return l.empty() ? std::wstring(T(L"Arreglo aplicado.")) : l; } };   // Windows' own words, in its language
    }
    if (id == "fonts") {
        std::vector<std::wstring> restart;
        StopSvc(L"FontCache3.0.0.0", restart);
        bool stopped = StopSvc(L"FontCache", restart);
        int n = 0, failed = 0;
        if (stopped) {
            n += DeleteMatching(win + L"\\ServiceProfiles\\LocalService\\AppData\\Local\\FontCache", L"*.dat", &failed);
            n += DeleteMatching(win + L"\\System32", L"FNTCACHE.DAT", &failed);
        }
        StartAll(restart);
        if (!stopped) return BadCode(ERROR_SERVICE_REQUEST_TIMEOUT);
        if (!n && failed) return BadCode(ERROR_SHARING_VIOLATION);
        return Good(L"Arreglo aplicado. Reinicia Windows para terminar.");
    }
    return BadCode(ERROR_NOT_SUPPORTED);
}

bool SystemProtectionOn() {
#ifdef WT_TEST_HOOKS
    if (Dry()) return true;
#endif
    return Num(Read(true, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore", L"RPSessionInterval"), 0) != 0;
}

RestorePoint CreateRestorePoint() {
#ifdef WT_TEST_HOOKS
    if (Dry()) { Sleep(800); return RestorePoint::Created; }
#endif
    if (!SystemProtectionOn()) return RestorePoint::Off;
    Wmi w;
    if (!w.svc) return RestorePoint::Failed;
    long before = w.LastPoint();
    IWbemClassObject* cls = nullptr, *def = nullptr, *in = nullptr, *out = nullptr;
    HRESULT hr = w.svc->GetObject(_bstr_t(L"SystemRestore"), 0, nullptr, &cls, nullptr);
    if (SUCCEEDED(hr)) hr = cls->GetMethod(L"CreateRestorePoint", 0, &def, nullptr);
    if (SUCCEEDED(hr) && def) hr = def->SpawnInstance(0, &in);
    auto put = [&](const wchar_t* n, _variant_t v) { if (SUCCEEDED(hr)) hr = in->Put(n, 0, &v, 0); };
    if (in) { put(L"Description", _variant_t(L"Leaf Core")); put(L"RestorePointType", _variant_t(12L)); put(L"EventType", _variant_t(100L)); }   // MODIFY_SETTINGS, BEGIN_SYSTEM_CHANGE
    if (SUCCEEDED(hr) && in) hr = w.svc->ExecMethod(_bstr_t(L"SystemRestore"), _bstr_t(L"CreateRestorePoint"), 0, nullptr, in, &out, nullptr);
    long ret = SUCCEEDED(hr) && out ? Wmi::Long(out, L"ReturnValue") : -1;
    for (auto* o : { cls, def, in, out }) if (o) o->Release();
    if (ret == ERROR_SERVICE_DISABLED) return RestorePoint::Off;
    if (ret != 0) return RestorePoint::Failed;
    long after = w.LastPoint();
    return after > before ? RestorePoint::Created : after >= 0 ? RestorePoint::Recent : RestorePoint::Failed;
}

}
