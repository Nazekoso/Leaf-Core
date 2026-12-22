#pragma once
#include "../core/Common.h"
#include <vector>

// Why there is no Internet, and the gentle way back: nothing here changes a setting.
namespace Net {

struct State {
    bool linked = false;       // an adapter is connected (cable or Wi-Fi)
    bool address = false;      // with a real IPv4 address (169.254.x.x means the router gave none)
    bool gateway = false, dns = false;
    int internet = -1;         // what Windows' own indicator says: 1, 0, or -1 when it cannot tell
    bool dhcp = false, hardware = false;
    DWORD index = 0;
    std::wstring name, guid;
};
enum class Cause { Fine, Off, NoAddress, NoGateway, NoDns, NoInternet };
Cause Judge(const State& s);
State Read();

enum class Step { None, Flush, Renew, Restart };
struct Ops {
    std::function<State()> read;
    std::function<State(int seconds)> settle;         // reads until it works or the time is over
    std::function<void(const State&)> flush, renew, restart;
};
Ops RealOps();
struct Result { Cause before = Cause::Fine, after = Cause::Fine; Step solved = Step::None; State state; };
// From the mildest step to the strongest, checking after each one and stopping when it works.
Result Repair(const Ops& ops, const std::function<void(Step)>& onStep);
}
