#pragma once
#include "../core/Common.h"
#include <string>

// Real CPU temperature through the PawnIO driver (installed separately; optional). Without PawnIO,
// without administrator rights or on an unsupported CPU, Available() is false and nothing else in
// Leaf Core depends on it. Supported: AMD family 17h/19h/1Ah (Zen 1-5), Tctl/Tdie register.
namespace CpuTemp {

class Reader {
public:
    Reader();
    ~Reader();
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    bool Available() const { return dev_ != INVALID_HANDLE_VALUE; }
    // Current temperature in °C, or -1 when it cannot be read right now (never a stale value).
    double Read();
private:
    HANDLE dev_ = INVALID_HANDLE_VALUE;
    double offset_ = 0;   // Tctl -> Tdie offset for the few models that have one
};

// Decodes THM_TCON_CUR_TMP (SMN 0x59800) like Linux k10temp: bits 31:21 in 1/8 °C, minus 49 °C when
// the range-select or TJ_SEL bits say so, plus the model's Tdie offset. -1 when out of range.
double DecodeTctl(uint32_t raw, double offset);
// k10temp's Tctl offsets by model name (0 for every other model).
double TdieOffset(const std::wstring& brand);

}
