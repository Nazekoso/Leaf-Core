#include <winsock2.h>
#include <ws2tcpip.h>
#include "NetEngine.h"
#include "../core/Sys.h"
#include <iphlpapi.h>
#include <netioapi.h>
#include <netlistmgr.h>
#include <setupapi.h>
#include <cfgmgr32.h>
#include <devguid.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "cfgmgr32.lib")

namespace Net {
namespace {

DWORD RegNum(const wchar_t* key, const wchar_t* name, DWORD def) {
    DWORD v = 0, n = 4;
    return RegGetValueW(HKEY_LOCAL_MACHINE, key, name, RRF_RT_REG_DWORD, nullptr, &v, &n) ? def : v;
}
int Internet() {
    int r = -1;
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ComPtr<INetworkListManager> m; NLM_CONNECTIVITY c{};
        if (SUCCEEDED(CoCreateInstance(__uuidof(NetworkListManager), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&m))) && SUCCEEDED(m->GetConnectivity(&c)))
            r = (c & (NLM_CONNECTIVITY_IPV4_INTERNET | NLM_CONNECTIVITY_IPV6_INTERNET)) ? 1 : 0;
    }
    if (SUCCEEDED(init)) CoUninitialize();
    // With the probe turned off (some modified systems) a "no" means nothing.
    if (r == 0 && (!RegNum(L"SYSTEM\\CurrentControlSet\\Services\\NlaSvc\\Parameters\\Internet", L"EnableActiveProbing", 1) ||
                   RegNum(L"Software\\Policies\\Microsoft\\Windows\\NetworkConnectivityStatusIndicator", L"NoActiveProbe", 0))) r = -1;
    return r;
}

// Stops and starts the device in one Plug and Play operation, so there is no "disabled" state to be
// left in. The guard enables it anyway: that is harmless when it is already running.
struct EnableGuard { DEVINST dev; ~EnableGuard() { CM_Enable_DevNode(dev, 0); } };
void RestartAdapter(const State& s) {
    HDEVINFO set = SetupDiGetClassDevsW(&GUID_DEVCLASS_NET, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return;
    SP_DEVINFO_DATA d{ sizeof(d) };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &d); ++i) {
        HKEY k = SetupDiOpenDevRegKey(set, &d, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_QUERY_VALUE);
        if (k == INVALID_HANDLE_VALUE) continue;
        wchar_t id[64]{}; DWORD n = sizeof(id);
        bool same = !RegGetValueW(k, nullptr, L"NetCfgInstanceId", RRF_RT_REG_SZ, nullptr, id, &n) && !_wcsicmp(id, s.guid.c_str());
        RegCloseKey(k);
        if (!same) continue;
        EnableGuard guard{ d.DevInst };
        SP_PROPCHANGE_PARAMS p{}; p.ClassInstallHeader = { sizeof(SP_CLASSINSTALL_HEADER), DIF_PROPERTYCHANGE };
        p.StateChange = DICS_PROPCHANGE; p.Scope = DICS_FLAG_CONFIGSPECIFIC;
        if (SetupDiSetClassInstallParamsW(set, &d, &p.ClassInstallHeader, sizeof(p))) SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, set, &d);
        break;
    }
    SetupDiDestroyDeviceInfoList(set);
}

}

Cause Judge(const State& s) {
    if (s.internet == 1) return Cause::Fine;   // by whatever way, a VPN included
    if (!s.linked) return Cause::Off;
    if (!s.address) return Cause::NoAddress;
    if (!s.gateway) return Cause::NoGateway;
    if (!s.dns) return Cause::NoDns;
    return s.internet == 0 ? Cause::NoInternet : Cause::Fine;
}

State Read() {
    State best; int score = -1;
    best.internet = Internet();
    ULONG n = 32768; std::vector<BYTE> buf; ULONG e;
    const ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
    do { buf.resize(n); e = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, (IP_ADAPTER_ADDRESSES*)buf.data(), &n); } while (e == ERROR_BUFFER_OVERFLOW);
    if (e) return best;
    for (auto* a = (IP_ADAPTER_ADDRESSES*)buf.data(); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || (a->IfType != IF_TYPE_ETHERNET_CSMACD && a->IfType != IF_TYPE_IEEE80211)) continue;
        State s; s.linked = true; s.internet = best.internet; s.name = a->FriendlyName;
        s.guid.assign(a->AdapterName, a->AdapterName + strlen(a->AdapterName));
        s.index = a->IfIndex; s.dhcp = a->Dhcpv4Enabled;
        MIB_IF_ROW2 row{}; row.InterfaceLuid = a->Luid;
        s.hardware = GetIfEntry2(&row) == NO_ERROR && row.InterfaceAndOperStatusFlags.HardwareInterface;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next)
            if (u->Address.lpSockaddr->sa_family == AF_INET) {
                const BYTE* ip = (const BYTE*)&((sockaddr_in*)u->Address.lpSockaddr)->sin_addr;
                s.address |= ip[0] != 0 && !(ip[0] == 169 && ip[1] == 254);
            }
        s.gateway = a->FirstGatewayAddress != nullptr;
        s.dns = a->FirstDnsServerAddress != nullptr;
        // The one with a way out first, then a real card before a virtual one.
        int v = s.gateway * 4 + s.hardware * 2 + s.address;
        if (v > score) { score = v; best = s; }
    }
    return best;
}

Ops RealOps() {
    Ops o;
    o.read = Read;
    o.settle = [](int seconds) { State s = Read(); for (int i = 0; i < seconds && Judge(s) != Cause::Fine; ++i) { Sleep(1000); s = Read(); } return s; };
    o.flush = [](const State& s) {
        Sys::Run(Sys::WindowsDir() + L"\\System32\\ipconfig.exe", L"/flushdns", [](auto&, bool) {}, nullptr, 30000);
        FlushIpNetTable2(AF_UNSPEC, s.index);
    };
    o.renew = [](const State& s) {
        ULONG n = 0; GetInterfaceInfo(nullptr, &n);
        std::vector<BYTE> b(n); auto* t = (IP_INTERFACE_INFO*)b.data();
        if (!n || GetInterfaceInfo(t, &n)) return;
        for (LONG i = 0; i < t->NumAdapters; ++i) if (t->Adapter[i].Index == s.index) IpRenewAddress(&t->Adapter[i]);
    };
    o.restart = RestartAdapter;
    return o;
}

Result Repair(const Ops& ops, const std::function<void(Step)>& onStep) {
    Result r;
    const State first = r.state = ops.read();
    r.before = r.after = Judge(first);
    if (r.before == Cause::Off) return r;                 // no cable, no Wi-Fi: nothing to restart
    auto attempt = [&](Step step, const std::function<void(const State&)>& run, int seconds) {
        onStep(step); run(first);
        if (r.before == Cause::Fine) return true;
        r.state = ops.settle(seconds); r.after = Judge(r.state);
        if (r.after == Cause::Fine) r.solved = step;
        return r.after == Cause::Fine;
    };
    if (attempt(Step::Flush, ops.flush, 5)) return r;
    if (first.dhcp && attempt(Step::Renew, ops.renew, 15)) return r;
    if (first.hardware) attempt(Step::Restart, ops.restart, 45);
    return r;
}

}
