#include "DriveToolsEngine.h"
#include "../core/Settings.h"
#include "../core/Sys.h"
#include <winioctl.h>
#include <chrono>
#include <cstring>

namespace DriveTools {

namespace {

constexpr uint64_t MiB = 1ull << 20;
constexpr uint32_t kBlock = 4096;

struct Buffer {   // page-aligned, as unbuffered I/O requires
    uint8_t* p;
    explicit Buffer(size_t n) : p((uint8_t*)VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) { if (!p) throw std::bad_alloc(); }
    ~Buffer() { VirtualFree(p, 0, MEM_RELEASE); }
    Buffer(const Buffer&) = delete;
    Buffer& operator=(const Buffer&) = delete;
};

double Now() {
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / (double)q.QuadPart; }();
    LARGE_INTEGER t; QueryPerformanceCounter(&t); return (double)t.QuadPart * f;
}
bool Stop(const Cancel* c) { return c && *c; }

void AddExtent(std::vector<Extent>& v, uint64_t off, uint64_t len) {
    if (!v.empty() && v.back().off + v.back().len == off) v.back().len += len; else v.push_back({ off, len });
}

// ---- Marks: a block that says where it was written, impossible to confuse with real data ----
uint64_t Mix(uint64_t x) { x += 0x9E3779B97F4A7C15ull; x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull; x = (x ^ (x >> 27)) * 0x94D049BB133111EBull; return x ^ (x >> 31); }
void MakeMark(uint8_t* b, uint64_t seed, uint64_t off) {
    auto* w = (uint64_t*)b;
    w[0] = seed; w[1] = off;
    uint64_t k = Mix(seed ^ off);
    for (size_t i = 2; i < kBlock / 8; ++i) w[i] = k += 0x9E3779B97F4A7C15ull;
}
bool ReadMark(const uint8_t* b, uint64_t seed, uint64_t* off) {
    auto* w = (const uint64_t*)b;
    if (w[0] != seed) return false;
    uint64_t k = Mix(seed ^ w[1]);
    for (size_t i = 2; i < kBlock / 8; ++i) if (w[i] != (k += 0x9E3779B97F4A7C15ull)) return false;
    *off = w[1];
    return true;
}
uint64_t NewSeed() {
    GUID g{}; (void)CoCreateGuid(&g);
    uint64_t a, b; memcpy(&a, &g, 8); memcpy(&b, (uint8_t*)&g + 8, 8);
    return Mix(a ^ Mix(b)) | 1;
}

}   // namespace

bool DeviceGone(DWORD e) {
    switch (e) {
    case ERROR_NOT_READY: case ERROR_DEV_NOT_EXIST: case ERROR_DEVICE_NOT_CONNECTED: case ERROR_NO_SUCH_DEVICE: case ERROR_FILE_NOT_FOUND:
    case ERROR_INVALID_HANDLE: case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: case ERROR_NO_MEDIA_IN_DRIVE: case ERROR_MEDIA_CHANGED:
    case ERROR_DEVICE_REMOVED: case ERROR_INVALID_PARAMETER: return true;
    default: return false;
    }
}

// ---------- surface ----------
namespace {
// Narrows a failed read down to the 4 KB places that really fail.
void FindBad(BlockDev& d, uint64_t off, uint32_t len, uint8_t* buf, Surface& s, const Cancel* cancel) {
    const uint32_t grain = std::max(kBlock, d.Sector());
    if (len <= grain) { AddExtent(s.bad, off, len); return; }
    uint32_t half = std::max(grain, len / 2 / grain * grain);
    const std::pair<uint64_t, uint32_t> part[2] = { { off, half }, { off + half, len - half } };
    for (auto& [o, l] : part) {
        if (Stop(cancel) || s.error) return;
        if (s.bad.size() >= 4096) { s.truncated = true; return; }
        DWORD e = d.Read(o, buf, l);
        if (!e) continue;
        if (DeviceGone(e)) { s.error = e; return; }
        FindBad(d, o, l, buf, s, cancel);
    }
}
}

Surface ScanSurface(BlockDev& d, bool full, const Cancel* cancel, const std::function<void(const Surface&)>& progress) {
    Surface s; s.full = full; s.cells.assign(kCells, Unread);
    const uint64_t size = d.Size() / d.Sector() * d.Sector();
    const uint32_t chunk = full ? (uint32_t)MiB : 65536;
    if (size < chunk) { s.error = ERROR_INVALID_PARAMETER; return s; }
    Buffer buf(chunk);
    const uint64_t n = full ? (size + chunk - 1) / chunk : std::min<uint64_t>(600, size / chunk);
    double last = 0;
    for (uint64_t i = 0; i < n; ++i) {
        if (Stop(cancel)) { s.cancelled = true; break; }
        uint64_t off = full ? i * chunk : n < 2 ? 0 : (size - chunk) / (n - 1) * i / kBlock * kBlock;
        uint32_t len = (uint32_t)std::min<uint64_t>(chunk, size - off);
        double t0 = Now();
        DWORD e = d.Read(off, buf.p, len);
        double ms = (Now() - t0) * 1000;
        Cell c = Good;
        if (e) {
            if (DeviceGone(e)) { s.error = e; break; }
            size_t before = s.bad.size(); uint64_t tail = before ? s.bad.back().len : 0;
            FindBad(d, off, len, buf.p, s, cancel);
            if (s.error) break;
            // Read in full the second time: the drive needed several attempts.
            c = s.bad.size() > before || (before && s.bad.back().len != tail) || s.truncated ? Bad : Slow;
        } else {
            s.slowestMs = std::max(s.slowestMs, ms);
            if (ms > 400) c = Slow;   // a healthy disk answers in well under 100 ms
        }
        s.read += len;
        for (size_t a = (size_t)((double)off / size * kCells), b = (size_t)((double)(off + len - 1) / size * kCells); a <= b && a < kCells; ++a) s.cells[a] = std::max<uint8_t>(s.cells[a], c);
        s.frac = (float)(i + 1) / n;
        double t = Now();
        if (progress && (t - last > 0.15 || i + 1 == n)) { last = t; progress(s); }
    }
    s.done = !s.cancelled && !s.error;
    return s;
}

SectorRepair RepairSectors(BlockDev& d, const std::vector<Extent>& bad, const Cancel* cancel, const std::function<void(float)>& progress) {
    SectorRepair r;
    const uint32_t grain = std::max(kBlock, d.Sector());
    Buffer buf(grain), check(grain);
    uint64_t total = 0, done = 0;
    for (auto& x : bad) total += x.len;
    for (auto& x : bad)
        for (uint64_t o = x.off; o < x.off + x.len; o += grain) {
            if (Stop(cancel)) { r.cancelled = true; return r; }
            uint32_t len = (uint32_t)std::min<uint64_t>(grain, x.off + x.len - o);
            DWORD e = 1;
            for (int i = 0; i < 3 && e; ++i) e = d.Read(o, buf.p, len);
            if (e && DeviceGone(e)) { r.error = e; return r; }
            const bool saved = e == 0;
            if (!saved) memset(buf.p, 0, len);
            e = d.Write(o, buf.p, len);
            if (e && DeviceGone(e)) { r.error = e; return r; }
            d.Flush();
            if (!e) e = d.Read(o, check.p, len);
            if (e || memcmp(buf.p, check.p, len)) { r.failed += len; AddExtent(r.left, o, len); }
            else (saved ? r.recovered : r.rewritten) += len;
            done += len;
            if (progress) progress((float)done / total);
        }
    return r;
}

// ---------- real capacity ----------
Capacity ProbeCapacity(BlockDev& d, const Cancel* cancel, const std::function<void(float)>& progress) {
    Capacity r; r.claimed = d.Size();
    const uint64_t size = r.claimed / MiB * MiB;
    auto step = [&](double f) { if (progress) progress((float)f); };
    if (size < 32 * MiB || d.Sector() > kBlock) { r.error = ERROR_NOT_SUPPORTED; return r; }
    // A run of marks near the beginning. A disk that wraps shows it again further on, and its first
    // copy is exactly one real capacity away. Never the first 2 MB: the partition table is there.
    const uint64_t run = std::min<uint64_t>(64 * MiB, size / 8 / MiB * MiB), at = std::max<uint64_t>(2 * MiB, std::min<uint64_t>(16 * MiB, size / 16 / MiB * MiB));
    const uint64_t seed = NewSeed();
    Buffer big(MiB), one(kBlock);

    struct Sample { uint64_t off; std::vector<uint8_t> old; bool ok = false; };
    std::vector<Sample> samples;          // every place written outside the run, in order of writing
    std::vector<uint8_t> runOld;
    bool wroteRun = false;
    auto restore = [&] {
        for (size_t i = samples.size(); i-- > 0;) if (!samples[i].old.empty()) { memcpy(one.p, samples[i].old.data(), kBlock); if (d.Write(samples[i].off, one.p, kBlock)) r.restored = false; }
        if (wroteRun) for (uint64_t o = 0; o < run; o += MiB) { memcpy(big.p, runOld.data() + o, (size_t)MiB); if (d.Write(at + o, big.p, (uint32_t)MiB)) r.restored = false; }
        d.Flush();
        for (uint64_t o = 0; wroteRun && o < run; o += MiB) if (d.Read(at + o, big.p, (uint32_t)MiB) || memcmp(big.p, runOld.data() + o, (size_t)MiB)) { r.restored = false; break; }
    };
    auto end = [&](Verdict v, DWORD e = 0) { restore(); r.verdict = v; r.error = e; step(1); return r; };
    auto save = [&](Sample& s) { if (DWORD e = d.Read(s.off, one.p, kBlock)) return e; s.old.assign(one.p, one.p + kBlock); return (DWORD)0; };

    // 1. Keep what is there now. Nothing is written until everything has been read.
    runOld.resize((size_t)run);
    for (uint64_t o = 0; o < run; o += MiB) {
        if (Stop(cancel)) { r.verdict = Verdict::Cancelled; return r; }
        if (DWORD e = d.Read(at + o, big.p, (uint32_t)MiB)) { r.verdict = DeviceGone(e) ? Verdict::Failed : Verdict::Damaged; r.error = e; return r; }
        memcpy(runOld.data() + o, big.p, (size_t)MiB);
        step(0.12 * o / run);
    }
    const uint64_t first = at + run;
    const int kSamples = 128;
    for (int i = 0; i < kSamples; ++i) {
        uint64_t off = i == kSamples - 1 ? size - kBlock : first + (size - first) / kSamples * i / MiB * MiB;
        if (!samples.empty() && off <= samples.back().off) continue;
        Sample s{ off, {} };
        if (DWORD e = save(s); e && DeviceGone(e)) { r.error = e; samples.clear(); return r; }
        samples.push_back(std::move(s));
    }
    // 2. Write the samples, then the run: it also pushes the samples out of the drive's own cache.
    for (auto& s : samples) {
        if (Stop(cancel)) return end(Verdict::Cancelled);
        if (s.old.empty()) continue;
        MakeMark(one.p, seed, s.off);
        if (DWORD e = d.Write(s.off, one.p, kBlock); e && DeviceGone(e)) return end(Verdict::Failed, e);
    }
    step(0.2);
    auto writeRun = [&](uint64_t len) {
        wroteRun = true;
        for (uint64_t o = 0; o < len; o += MiB) {
            for (uint32_t b = 0; b < MiB; b += kBlock) MakeMark(big.p + b, seed, at + o + b);
            if (DWORD e = d.Write(at + o, big.p, (uint32_t)MiB)) return e;
        }
        d.Flush();
        return (DWORD)0;
    };
    if (DWORD e = writeRun(run)) return end(DeviceGone(e) ? Verdict::Failed : Verdict::Damaged, e);
    step(0.35);
    for (uint64_t o = 0; o < run; o += MiB) {
        uint64_t m;
        if (DWORD e = d.Read(at + o, big.p, (uint32_t)MiB)) return end(DeviceGone(e) ? Verdict::Failed : Verdict::Damaged, e);
        for (uint32_t b = 0; b < MiB; b += kBlock) if (!ReadMark(big.p + b, seed, &m) || m != at + o + b) return end(Verdict::Damaged);
    }
    step(0.45);
    // 3. Look for the run further on (only reads).
    uint64_t wrap = 0;
    auto alias = [&](uint64_t off, uint64_t mark) { if (off > mark && (!wrap || off - mark < wrap)) wrap = off - mark; };
    const uint64_t hops = (size - at) / run;
    for (uint64_t k = 1; k <= hops && !wrap; ++k) {
        if (Stop(cancel)) return end(Verdict::Cancelled);
        uint64_t off = at + k * run, m;
        if (off + kBlock > size) break;
        DWORD e = d.Read(off, one.p, kBlock);
        if (e && DeviceGone(e)) return end(Verdict::Failed, e);
        if (!e && ReadMark(one.p, seed, &m)) alias(off, m);
        if (k % 64 == 0) step(0.45 + 0.35 * k / hops);
    }
    step(0.8);
    // 4. Did the samples stay?
    int firstBad = -1, goodAfter = 0;
    for (size_t i = 0; i < samples.size(); ++i) {
        if (Stop(cancel)) return end(Verdict::Cancelled);
        uint64_t m;
        DWORD e = samples[i].old.empty() ? ERROR_CRC : d.Read(samples[i].off, one.p, kBlock);
        if (e && DeviceGone(e)) return end(Verdict::Failed, e);
        if (!e && ReadMark(one.p, seed, &m)) { samples[i].ok = m == samples[i].off; if (!samples[i].ok) alias(std::max(samples[i].off, m), std::min(samples[i].off, m)); }
        if (!samples[i].ok && firstBad < 0) firstBad = (int)i;
        else if (samples[i].ok && firstBad >= 0) ++goodAfter;
    }
    if (wrap) { r.wraps = true; r.real = wrap / MiB * MiB; return end(Verdict::Fake); }
    if (firstBad < 0) { r.real = r.claimed; return end(Verdict::Genuine); }
    if (goodAfter) return end(Verdict::Damaged);          // bad places among good ones: a failing disk, not a fake one
    // 5. Everything past some point is lost: narrow it down to 1 MB.
    uint64_t lo = firstBad ? samples[firstBad - 1].off : at + run - kBlock, hi = samples[firstBad].off;
    for (int guard = 0; hi - lo > MiB && guard < 40; ++guard) {
        if (Stop(cancel)) return end(Verdict::Cancelled);
        uint64_t mid = (lo + (hi - lo) / 2) / MiB * MiB, m;
        if (mid <= lo) break;
        Sample s{ mid, {} };
        DWORD e = save(s);
        if (e && DeviceGone(e)) return end(Verdict::Failed, e);
        bool ok = false;
        if (!e) {
            samples.push_back(s);
            MakeMark(one.p, seed, mid);
            e = d.Write(mid, one.p, kBlock);
            if (!e) e = writeRun(std::min<uint64_t>(run, 16 * MiB));
            if (!e) e = d.Read(mid, one.p, kBlock);
            if (e && DeviceGone(e)) return end(Verdict::Failed, e);
            ok = !e && ReadMark(one.p, seed, &m) && m == mid;
        }
        (ok ? lo : hi) = mid;
        step(0.82 + 0.15 * std::min(1.0, guard / 16.0));
    }
    r.real = lo / MiB * MiB;
    return end(Verdict::Fake);
}

FullTest TestAll(BlockDev& d, const Cancel* cancel, const std::function<void(int, float, double)>& progress) {
    FullTest r;
    const uint64_t size = d.Size() / MiB * MiB, seed = NewSeed();
    const uint32_t chunk = 4 * (uint32_t)MiB;
    Buffer buf(chunk), one(kBlock);
    double t0 = Now(), last = 0;
    auto tell = [&](int phase, uint64_t done) {
        double t = Now();
        if (progress && (t - last > 0.25 || done == size)) { last = t; progress(phase, (float)((double)done / size), t > t0 ? done / 1e6 / (t - t0) : 0); }
    };
    for (uint64_t o = 0; o < size; o += chunk) {
        if (Stop(cancel)) { r.cancelled = true; return r; }
        uint32_t len = (uint32_t)std::min<uint64_t>(chunk, size - o);
        for (uint32_t b = 0; b < len; b += kBlock) MakeMark(buf.p + b, seed, o + b);
        if (DWORD e = d.Write(o, buf.p, len)) {
            if (DeviceGone(e)) { r.error = e; return r; }
            for (uint32_t b = 0; b < len; b += kBlock) if (DWORD e2 = d.Write(o + b, buf.p + b, kBlock); e2 && DeviceGone(e2)) { r.error = e2; return r; }
        }
        tell(0, o + len);
    }
    d.Flush();
    t0 = Now();
    uint64_t wrap = 0;
    for (uint64_t o = 0; o < size; o += chunk) {
        if (Stop(cancel)) { r.cancelled = true; return r; }
        uint32_t len = (uint32_t)std::min<uint64_t>(chunk, size - o);
        DWORD e = d.Read(o, buf.p, len);
        if (e && DeviceGone(e)) { r.error = e; return r; }
        for (uint32_t b = 0; b < len; b += kBlock) {
            const uint8_t* p = buf.p + b;
            uint64_t m = 0;
            if (e) {   // one by one; a place that failed once gets a second write before it counts as bad
                p = one.p;
                DWORD x = d.Read(o + b, one.p, kBlock);
                if (x && DeviceGone(x)) { r.error = x; return r; }
                if (x) { MakeMark(one.p, seed, o + b); x = d.Write(o + b, one.p, kBlock); d.Flush(); if (!x) x = d.Read(o + b, one.p, kBlock); }
                if (x) { AddExtent(r.bad, o + b, kBlock); continue; }
            }
            if (ReadMark(p, seed, &m)) {
                if (m == o + b) continue;
                uint64_t diff = m > o + b ? m - (o + b) : o + b - m;
                if (!wrap || diff < wrap) wrap = diff;
            }
            AddExtent(r.bad, o + b, kBlock);
        }
        tell(1, o + len);
    }
    r.real = d.Size();
    if (wrap) { r.fake = true; r.real = wrap / MiB * MiB; r.bad.clear(); }
    else if (!r.bad.empty() && r.bad.back().off + r.bad.back().len == size && r.bad.back().len >= std::max<uint64_t>(8 * MiB, size / 50)) {
        r.fake = true; r.real = r.bad.back().off / MiB * MiB; r.bad.pop_back();
    }
    return r;
}

// ---------- boot sectors ----------
namespace {
template <class V> V At(const uint8_t* p, size_t o) { V v; memcpy(&v, p + o, sizeof(v)); return v; }
bool Pow2(uint64_t v) { return v && !(v & (v - 1)); }

struct BootReader {
    BlockDev& d; Extent part; Buffer buf{ 65536 };
    bool Read(uint64_t rel, uint32_t len) { return rel + len <= part.len && d.Read(part.off + rel, buf.p, len) == 0; }
    bool Sig() const { return buf.p[510] == 0x55 && buf.p[511] == 0xAA; }
    // Each one leaves nothing valid unless the file system behind it answers too.
    bool Ntfs(uint64_t rel) {
        uint32_t s = d.Sector();
        if (!Read(rel, s) || !Sig() || memcmp(buf.p + 3, "NTFS    ", 8)) return false;
        uint32_t bps = At<uint16_t>(buf.p, 11); int8_t c = (int8_t)buf.p[13];
        uint64_t spc = c > 0 ? (uint64_t)c : 1ull << std::min(24, -c), total = At<uint64_t>(buf.p, 0x28), mft = At<uint64_t>(buf.p, 0x30);
        if (bps != s || !Pow2(spc) || !total || total * bps > part.len || mft >= total / spc) return false;
        return Read(mft * spc * bps, std::max(s, 1024u) / s * s) && !memcmp(buf.p, "FILE", 4);
    }
    bool ExFat(uint64_t rel) {
        uint32_t s = d.Sector();
        if (s > 4096 || !Read(rel, s * 12) || !Sig() || memcmp(buf.p + 3, "EXFAT   ", 8) || (1u << std::min<int>(31, buf.p[108])) != s) return false;
        if (At<uint64_t>(buf.p, 72) * s > part.len) return false;
        uint32_t sum = 0;
        for (uint32_t i = 0; i < s * 11; ++i) if (i != 106 && i != 107 && i != 112) sum = ((sum << 31) | (sum >> 1)) + buf.p[i];
        return At<uint32_t>(buf.p, s * 11) == sum;
    }
    bool Fat32(uint64_t rel) {
        uint32_t s = d.Sector();
        if (!Read(rel, s) || !Sig() || memcmp(buf.p + 82, "FAT32   ", 8) || At<uint16_t>(buf.p, 11) != s) return false;
        uint32_t reserved = At<uint16_t>(buf.p, 14); uint8_t media = buf.p[21];
        if (!reserved || !Pow2(buf.p[13]) || (uint64_t)At<uint32_t>(buf.p, 32) * s > part.len) return false;
        return Read((uint64_t)reserved * s, s) && buf.p[0] == media && buf.p[1] == 0xFF && buf.p[2] == 0xFF;
    }
};
// Where the copy is and how much of it to put back.
struct Copy { BootFs fs = BootFs::None; uint64_t from = 0; uint32_t len = 0; };
Copy FindCopy(BootReader& r) {
    uint32_t s = r.d.Sector();
    if (r.part.len >= 2ull * s && r.Ntfs(r.part.len - s)) return { BootFs::Ntfs, r.part.len - s, s };
    if (r.ExFat(12ull * s)) return { BootFs::ExFat, 12ull * s, 12 * s };
    if (r.Fat32(6ull * s)) return { BootFs::Fat32, 6ull * s, 3 * s };
    return {};
}
}

Boot CheckBoot(BlockDev& d, const Extent& part, BootFs* fs) {
    if (fs) *fs = BootFs::None;
    if (part.len < 64 * 1024 || d.Sector() < 512 || part.off + part.len > d.Size()) return Boot::Unknown;
    BootReader r{ d, part };
    if (r.Read(0, d.Sector()) && !memcmp(r.buf.p + 3, "-FVE-FS-", 8)) return Boot::BitLocker;
    BootFs f = r.Ntfs(0) ? BootFs::Ntfs : r.ExFat(0) ? BootFs::ExFat : r.Fat32(0) ? BootFs::Fat32 : BootFs::None;
    Boot b = f != BootFs::None ? Boot::Fine : Boot::Unknown;
    if (b == Boot::Unknown) if (Copy c = FindCopy(r); c.fs != BootFs::None) { f = c.fs; b = Boot::Restorable; }
    if (fs) *fs = f;
    return b;
}

DWORD RestoreBoot(BlockDev& d, const Extent& part, const std::wstring& keep) {
    if (CheckBoot(d, part, nullptr) != Boot::Restorable) return ERROR_INVALID_DATA;
    BootReader r{ d, part };
    Copy c = FindCopy(r);
    if (c.fs == BootFs::None) return ERROR_INVALID_DATA;
    // The damaged sectors go to a file first. A sector that cannot be read has nothing to keep.
    std::vector<uint8_t> old(c.len);
    if (r.Read(0, c.len)) memcpy(old.data(), r.buf.p, c.len);
    HANDLE f = CreateFileW(keep.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_WRITE_THROUGH, nullptr);
    if (f == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD n = 0; BOOL ok = WriteFile(f, old.data(), c.len, &n, nullptr); DWORD e = ok ? 0 : GetLastError();
    CloseHandle(f);
    if (e || n != c.len) return e ? e : ERROR_WRITE_FAULT;
    if (!r.Read(c.from, c.len)) return ERROR_READ_FAULT;
    if ((e = d.Write(part.off, r.buf.p, c.len)) != 0) return e;
    d.Flush();
    return CheckBoot(d, part, nullptr) == Boot::Fine ? 0 : ERROR_INVALID_DATA;
}

// ---------- real disks ----------
namespace {
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE x) : h(x) {}
    ~Handle() { if (ok()) CloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool ok() const { return h != INVALID_HANDLE_VALUE; }
};
std::wstring DiskPath(int n) { return L"\\\\.\\PhysicalDrive" + std::to_wstring(n); }
HANDLE Open(const std::wstring& path, DWORD access, DWORD flags = 0) { return CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, flags, nullptr); }
bool Ioctl(HANDLE h, DWORD code, void* in = nullptr, DWORD inLen = 0, void* out = nullptr, DWORD outLen = 0) { DWORD n = 0; return DeviceIoControl(h, code, in, inLen, out, outLen, &n, nullptr) != FALSE; }

std::vector<int> DisksOf(HANDLE vol) {
    std::vector<int> r; std::vector<uint8_t> b(sizeof(VOLUME_DISK_EXTENTS) + 32 * sizeof(DISK_EXTENT));
    if (Ioctl(vol, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, b.data(), (DWORD)b.size())) {
        auto* e = (VOLUME_DISK_EXTENTS*)b.data();
        for (DWORD i = 0; i < e->NumberOfDiskExtents; ++i) r.push_back((int)e->Extents[i].DiskNumber);
    }
    return r;
}
bool Has(const std::vector<int>& v, int n) { return std::find(v.begin(), v.end(), n) != v.end(); }
std::vector<int> DisksOfLetter(wchar_t c) { Handle h(Open(std::wstring(L"\\\\.\\") + c + L":", 0)); return h.ok() ? DisksOf(h.h) : std::vector<int>{}; }

// "\\?\Volume{guid}" of every volume that uses the disk, with a letter or without.
std::vector<std::wstring> VolumesOn(int disk) {
    std::vector<std::wstring> r; wchar_t name[MAX_PATH];
    HANDLE f = FindFirstVolumeW(name, MAX_PATH);
    if (f == INVALID_HANDLE_VALUE) return r;
    do {
        std::wstring p = name; if (!p.empty() && p.back() == L'\\') p.pop_back();
        Handle h(Open(p, 0));
        if (h.ok() && Has(DisksOf(h.h), disk)) r.push_back(p);
    } while (FindNextVolumeW(f, name, MAX_PATH));
    FindVolumeClose(f);
    return r;
}

bool SameDisk(HANDLE h, const Disk& d) {
    GET_LENGTH_INFORMATION len{};
    if (!Ioctl(h, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &len, sizeof(len)) || (uint64_t)len.Length.QuadPart != d.size) return false;
    STORAGE_PROPERTY_QUERY q{}; q.PropertyId = StorageDeviceProperty; q.QueryType = PropertyStandardQuery;
    std::vector<uint8_t> b(4096);
    if (!Ioctl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), b.data(), (DWORD)b.size())) return false;
    auto* sd = (STORAGE_DEVICE_DESCRIPTOR*)b.data();
    auto text = [&](DWORD off) { std::wstring s; if (off && off < b.size()) for (const char* p = (const char*)b.data() + off; *p; ++p) s += (wchar_t)(unsigned char)*p;
        while (!s.empty() && s.back() == L' ') s.pop_back(); s.erase(0, std::min(s.find_first_not_of(L' '), s.size())); return s; };
    std::wstring product = text(sd->ProductIdOffset);
    return text(sd->SerialNumberOffset) == d.serial && text(sd->ProductRevisionOffset) == d.firmware && (product.empty() || d.model.find(product.rfind(L"NVMe ", 0) == 0 ? product.substr(5) : product) != std::wstring::npos);
}

class RawDisk : public BlockDev {
public:
    RawDisk(HANDLE h, const Disk& d) : h_(h), size_(d.size), sector_(d.logicalSector), buf_(kMax) {}
    ~RawDisk() override { CloseHandle(h_); }
    uint64_t Size() const override { return size_; }
    uint32_t Sector() const override { return sector_; }
    DWORD Read(uint64_t off, void* p, uint32_t len) override {
        for (uint32_t done = 0; done < len;) {
            uint32_t n = std::min(len - done, kMax);
            if (DWORD e = Io(false, off + done, n)) return e;
            memcpy((uint8_t*)p + done, buf_.p, n); done += n;
        }
        return 0;
    }
    DWORD Write(uint64_t off, const void* p, uint32_t len) override {
        for (uint32_t done = 0; done < len;) {
            uint32_t n = std::min(len - done, kMax);
            memcpy(buf_.p, (const uint8_t*)p + done, n);
            if (DWORD e = Io(true, off + done, n)) return e;
            done += n;
        }
        return 0;
    }
    void Flush() override { FlushFileBuffers(h_); }
    HANDLE handle() const { return h_; }
private:
    static constexpr uint32_t kMax = 4u << 20;
    HANDLE h_; uint64_t size_; uint32_t sector_; Buffer buf_;
    DWORD Io(bool write, uint64_t off, uint32_t len) {
        OVERLAPPED o{}; o.Offset = (DWORD)off; o.OffsetHigh = (DWORD)(off >> 32);
        DWORD n = 0;
        BOOL ok = write ? WriteFile(h_, buf_.p, len, &n, &o) : ReadFile(h_, buf_.p, len, &n, &o);
        if (!ok) { DWORD e = GetLastError(); return e ? e : ERROR_GEN_FAILURE; }
        return n == len ? 0 : write ? ERROR_WRITE_FAULT : ERROR_READ_FAULT;
    }
};

#ifdef WT_TEST_HOOKS
// The dry run of the UI tests: no tool opens a disk for writing; the results are made up.
bool DryRun() { wchar_t b[8]; return GetEnvironmentVariableW(L"WT_TEST_DRIVES_DRYRUN", b, 8) != 0; }
#endif
}

Protect WhyProtected(const Disk& d) {
    if (d.dynamic) return Protect::Dynamic;
    for (auto* l : { &d.vols, &d.noLetter }) for (auto& v : *l) { if (v.system) return Protect::Windows; if (v.spanned) return Protect::Dynamic; }
    // Anything that cannot be found out counts as a reason not to touch the disk.
    std::wstring win = Sys::WindowsDir();
    auto w = win.empty() ? std::vector<int>{} : DisksOfLetter(win[0]);
    if (w.empty()) return Protect::Unknown;
    if (Has(w, d.number)) return Protect::Windows;
    wchar_t part[MAX_PATH] = {}; DWORD sz = sizeof(part);        // where the computer starts from: it may be another disk
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\Setup", L"SystemPartition", RRF_RT_REG_SZ, nullptr, part, &sz) != ERROR_SUCCESS) return Protect::Unknown;
    {
        Handle h(Open(std::wstring(L"\\\\?\\GLOBALROOT") + part, 0));
        STORAGE_DEVICE_NUMBER n{};
        auto on = h.ok() ? DisksOf(h.h) : std::vector<int>{};
        if (on.empty() && h.ok() && Ioctl(h.h, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &n, sizeof(n))) on.push_back((int)n.DeviceNumber);
        if (on.empty()) return Protect::Unknown;
        if (Has(on, d.number)) return Protect::Windows;
    }
    std::vector<wchar_t> pf(4096); sz = (DWORD)((pf.size() - 2) * sizeof(wchar_t));
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management", L"ExistingPageFiles", RRF_RT_REG_MULTI_SZ, nullptr, pf.data(), &sz) == ERROR_SUCCESS)
        for (const wchar_t* p = pf.data(); *p; p += wcslen(p) + 1)
            if (const wchar_t* c = wcschr(p, L':'); c && c > p && Has(DisksOfLetter(c[-1]), d.number)) return Protect::PageFile;
    wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (exe[1] == L':' && Has(DisksOfLetter(exe[0]), d.number)) return Protect::LeafCore;
    return Protect::No;
}

const wchar_t* ProtectText(Protect p) {   // i18n-table
    switch (p) {
    case Protect::Windows: return L"Windows arranca o funciona desde este disco: Leaf Core no puede borrarlo.";
    case Protect::PageFile: return L"Windows usa este disco para la memoria virtual: Leaf Core no puede borrarlo.";
    case Protect::LeafCore: return L"Leaf Core se está ejecutando desde este disco: cópialo a otro para poder usar estas herramientas.";
    case Protect::Dynamic: return L"Este disco forma parte de un conjunto con otros: gestiónalo desde Windows.";
    case Protect::Unknown: return L"No se pudo comprobar si Windows necesita este disco, así que no se puede borrar.";
    default: return L"";   // end-table
    }
}

std::unique_ptr<BlockDev> OpenDisk(const Disk& d, bool write, DWORD* err) {
    DWORD dummy; if (!err) err = &dummy;
#ifdef WT_TEST_HOOKS
    if (write && DryRun()) { *err = ERROR_ACCESS_DENIED; return nullptr; }
#endif
    HANDLE h = Open(DiskPath(d.number), GENERIC_READ | (write ? GENERIC_WRITE : 0), FILE_FLAG_NO_BUFFERING);
    if (h == INVALID_HANDLE_VALUE) { *err = GetLastError(); return nullptr; }
    if (!SameDisk(h, d)) { CloseHandle(h); *err = ERROR_DEVICE_REINITIALIZATION_NEEDED; return nullptr; }
    if (write) Ioctl(h, FSCTL_ALLOW_EXTENDED_DASD_IO);
    *err = 0;
    return std::make_unique<RawDisk>(h, d);
}

VolumeLocks::VolumeLocks(const Disk& d) {
    for (auto& p : VolumesOn(d.number)) {
        HANDLE h = Open(p, GENERIC_READ | GENERIC_WRITE);
        if (h == INVALID_HANDLE_VALUE) { error_ = GetLastError(); break; }
        h_.push_back(h);
        bool ok = false;
        for (int i = 0; i < 15 && !(ok = Ioctl(h, FSCTL_LOCK_VOLUME)); ++i) Sleep(200);   // the indexer or the antivirus let go in a moment
        if (!ok) { error_ = ERROR_SHARING_VIOLATION; break; }
        Ioctl(h, FSCTL_DISMOUNT_VOLUME);
    }
}
VolumeLocks::~VolumeLocks() { for (HANDLE h : h_) { Ioctl(h, FSCTL_UNLOCK_VOLUME); CloseHandle(h); } }

std::vector<std::wstring> FilesAt(const Disk& d, const std::vector<Extent>& bad, size_t max, bool* unknown) {
    std::vector<std::wstring> out;
    if (unknown) *unknown = false;
    int asked = 0;
    for (auto& v : d.vols) {
        if (v.fs != L"NTFS") { for (auto& x : bad) if (unknown && x.off < v.offset + v.length && x.off + x.len > v.offset) *unknown = true; continue; }
        std::wstring root(1, v.letter); root += L":\\";
        DWORD spc = 0, bps = 0, fr = 0, tot = 0;
        if (!GetDiskFreeSpaceW(root.c_str(), &spc, &bps, &fr, &tot) || !spc) continue;
        const uint64_t cl = (uint64_t)spc * bps;
        Handle h(Open(std::wstring(L"\\\\.\\") + v.letter + L":", GENERIC_READ));
        if (!h.ok()) { if (unknown) *unknown = true; continue; }
        for (auto& x : bad) {
            uint64_t a = std::max(x.off, v.offset), b = std::min(x.off + x.len, v.offset + v.length);
            for (; a < b && out.size() < max; a += cl) {
                if (++asked > 400) { if (unknown) *unknown = true; return out; }
                LOOKUP_STREAM_FROM_CLUSTER_INPUT in{}; in.NumberOfClusters = 1; in.Cluster[0].QuadPart = (LONGLONG)((a - v.offset) / cl);
                alignas(8) uint8_t buf[8192] = {};
                if (!Ioctl(h.h, FSCTL_LOOKUP_STREAM_FROM_CLUSTER, &in, sizeof(in), buf, sizeof(buf))) continue;
                auto* o = (LOOKUP_STREAM_FROM_CLUSTER_OUTPUT*)buf;
                if (!o->NumberOfMatches || !o->Offset || o->Offset >= sizeof(buf)) continue;
                std::wstring name = ((LOOKUP_STREAM_FROM_CLUSTER_ENTRY*)(buf + o->Offset))->FileName;
                if (size_t c = name.find(L':'); c != std::wstring::npos) name.resize(c);
                name = std::wstring(1, v.letter) + L":" + name;
                if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
            }
        }
    }
    return out;
}

// ---------- speed ----------
namespace {
// Keeps `depth` requests in flight for `secs`, or once over `span` when secs is 0. Returns bytes; seconds in *took.
uint64_t Pump(HANDLE h, bool write, bool random, uint32_t block, int depth, uint64_t span, double secs, const Cancel* cancel, double* took, DWORD* err, const std::function<void(float)>& tick) {
    Buffer data((size_t)block * depth);
    uint64_t x = NewSeed();
    for (size_t i = 0; i < (size_t)block * depth / 8; ++i) ((uint64_t*)data.p)[i] = x = Mix(x);   // incompressible
    struct Slot { OVERLAPPED o{}; bool busy = false; };
    std::vector<Slot> s(depth); std::vector<HANDLE> ev;
    for (auto& k : s) ev.push_back(k.o.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr));
    const uint64_t blocks = std::max<uint64_t>(1, span / block);
    uint64_t next = 0, bytes = 0; double t0 = Now(), end = t0; int busy = 0;
    *err = 0;
    auto more = [&] { return !*err && !Stop(cancel) && (secs > 0 ? Now() - t0 < secs : next < blocks); };
    auto issue = [&](int i) {
        uint64_t off = (random ? (x = Mix(x)) % blocks : next % blocks) * block; ++next;
        HANDLE e = s[i].o.hEvent; s[i].o = {}; s[i].o.hEvent = e; ResetEvent(e);
        s[i].o.Offset = (DWORD)off; s[i].o.OffsetHigh = (DWORD)(off >> 32);
        BOOL ok = write ? WriteFile(h, data.p + (size_t)i * block, block, nullptr, &s[i].o) : ReadFile(h, data.p + (size_t)i * block, block, nullptr, &s[i].o);
        if (!ok && GetLastError() != ERROR_IO_PENDING) { *err = GetLastError(); return; }
        s[i].busy = true; ++busy;
    };
    for (int i = 0; i < depth && more(); ++i) issue(i);
    double last = t0;
    while (busy) {
        DWORD w = WaitForMultipleObjects((DWORD)ev.size(), ev.data(), FALSE, INFINITE);
        int i = (int)(w - WAIT_OBJECT_0);
        if (i < 0 || i >= depth) { *err = GetLastError(); break; }
        DWORD n = 0;
        if (GetOverlappedResult(h, &s[i].o, &n, FALSE)) bytes += n; else if (!*err) *err = GetLastError();
        ResetEvent(ev[i]); s[i].busy = false; --busy;
        end = Now();
        if (tick && end - last > 0.1) { last = end; tick(secs > 0 ? (float)std::min(1.0, (end - t0) / secs) : (float)std::min<uint64_t>(next, blocks) / blocks); }
        if (more()) issue(i);
    }
    if (busy) { CancelIoEx(h, nullptr); for (auto& k : s) if (k.busy) { DWORD n; GetOverlappedResult(h, &k.o, &n, TRUE); } }
    for (HANDLE e : ev) CloseHandle(e);
    *took = std::max(1e-6, end - t0);
    return bytes;
}
}

Speed MeasureSpeed(const Disk& d, bool write, const Cancel* cancel, const std::function<void(float)>& progress) {
    Speed r;
#ifdef WT_TEST_HOOKS
    if (DryRun()) { for (int i = 1; i <= 20 && !Stop(cancel); ++i) { Sleep(100); if (progress) progress(i / 20.f); } r = { 3480, 3120, 14200, 38600, 70.4, d.vols.empty() ? L'\0' : d.vols[0].letter, 0, Stop(cancel) }; return r; }
#endif
    // The file must be larger than what the drive keeps in its own memory; small on slow disks to stay short.
    const bool quick = d.kind == Drives::Kind::NvmeSsd || d.kind == Drives::Kind::SataSsd;
    const uint64_t want = (quick ? 1024 : 256) * MiB;
    const Volume* best = nullptr;
    if (write && d.readOnly != 1)
        for (auto& v : d.vols) if (!v.raw && !v.locked && !v.fs.empty() && v.dirty != 1 && v.free > want + std::max<uint64_t>(want, v.total / 50) && (!best || v.free > best->free)) best = &v;
    int phases = best ? 5 : 2, phase = 0;
    auto tick = [&](float f) { if (progress) progress((phase + f) / phases); };
    double t = 0; DWORD e = 0;
    auto run = [&](HANDLE h, bool wr, bool rnd, uint64_t span) {
        uint64_t b = Pump(h, wr, rnd, rnd ? kBlock : (uint32_t)MiB, rnd ? 1 : 8, span, rnd ? 3 : 4, cancel, &t, &e, tick);
        ++phase;
        if (Stop(cancel)) { r.cancelled = true; return -1.0; }
        if (e) { r.error = e; return -1.0; }
        return rnd ? b / (double)kBlock / t : b / 1e6 / t;
    };
    if (best) {
        std::wstring path = std::wstring(1, best->letter) + L":\\LeafCore-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()) + L".tmp";
        Handle f(CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                             FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
        LARGE_INTEGER end; end.QuadPart = (LONGLONG)want;
        if (f.ok() && SetFilePointerEx(f.h, end, nullptr, FILE_BEGIN) && SetEndOfFile(f.h)) {
            r.letter = best->letter;
            Pump(f.h, true, false, (uint32_t)MiB, 8, want, 0, cancel, &t, &e, tick);   // fills it: reading what was never written would measure nothing
            ++phase;
            if (e) { r.error = e; return r; }
            if (Stop(cancel)) { r.cancelled = true; return r; }
            FlushFileBuffers(f.h);
            if ((r.writeMBs = run(f.h, true, false, want)) < 0 || (r.readMBs = run(f.h, false, false, want)) < 0) return r;
            if ((r.readIops = run(f.h, false, true, want)) < 0) return r;
            r.latencyUs = r.readIops > 0 ? 1e6 / r.readIops : -1;
            r.writeIops = run(f.h, true, true, want);
            return r;
        }
        phases = 2;
    }
    Handle h(Open(DiskPath(d.number), GENERIC_READ, FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED));
    if (!h.ok()) { r.error = GetLastError(); return r; }
    if ((r.readMBs = run(h.h, false, false, std::min<uint64_t>(d.size, 4096 * MiB))) < 0 || (r.readIops = run(h.h, false, true, d.size)) < 0) return r;
    r.latencyUs = r.readIops > 0 ? 1e6 / r.readIops : -1;
    return r;
}

Activity ReadActivity(int number) {
    Activity a; DISK_PERFORMANCE p{};
    Handle h(Open(DiskPath(number), 0));
    if (!h.ok() || !Ioctl(h.h, IOCTL_DISK_PERFORMANCE, nullptr, 0, &p, sizeof(p))) return a;
    return { true, (uint64_t)p.BytesRead.QuadPart, (uint64_t)p.BytesWritten.QuadPart, p.ReadTime.QuadPart, p.WriteTime.QuadPart, p.IdleTime.QuadPart, p.QueryTime.QuadPart, p.ReadCount, p.WriteCount };
}

Rates RatesBetween(const Activity& a, const Activity& b) {
    Rates r; double dt = (double)(b.now - a.now) / 1e7;       // 100 ns units
    if (!a.ok || !b.ok || dt <= 0 || b.readBytes < a.readBytes || b.writeBytes < a.writeBytes) return r;
    r.readMBs = (b.readBytes - a.readBytes) / 1e6 / dt; r.writeMBs = (b.writeBytes - a.writeBytes) / 1e6 / dt;
    r.busy = std::clamp(1 - (double)(b.idle - a.idle) / 1e7 / dt, 0.0, 1.0);
    uint32_t ops = (b.reads - a.reads) + (b.writes - a.writes);
    if (ops) r.latencyMs = (double)((b.readTime - a.readTime) + (b.writeTime - a.writeTime)) / 1e4 / ops;
    return r;
}

// ---------- attributes, letters, partitions ----------
bool HardwareReadOnly(const Disk& d) {
    Handle h(Open(DiskPath(d.number), GENERIC_READ));
    return h.ok() && !Ioctl(h.h, IOCTL_DISK_IS_WRITABLE) && GetLastError() == ERROR_WRITE_PROTECT;
}

DWORD MakeUsable(const Disk& d) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) return 0;
#endif
    DWORD e = 0;
    auto dev = OpenDisk(d, true, &e);
    if (!dev) return e;
    HANDLE h = static_cast<RawDisk*>(dev.get())->handle();
    SET_DISK_ATTRIBUTES a{}; a.Version = sizeof(a); a.Persist = TRUE; a.AttributesMask = DISK_ATTRIBUTE_OFFLINE | DISK_ATTRIBUTE_READ_ONLY;
    if (!Ioctl(h, IOCTL_DISK_SET_DISK_ATTRIBUTES, &a, sizeof(a))) return GetLastError();
    Ioctl(h, IOCTL_DISK_UPDATE_PROPERTIES);
    return 0;
}

DWORD AssignLetter(const Volume& v, wchar_t* letter) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) { if (letter) *letter = L'Y'; return 0; }
#endif
    DWORD used = GetLogicalDrives();
    for (wchar_t c = L'D'; c <= L'Z'; ++c) {
        if (used & (1u << (c - L'A'))) continue;
        std::wstring p = std::wstring(1, c) + L":\\", g = v.guidPath;
        if (g.empty() || g.back() != L'\\') g += L'\\';
        if (!SetVolumeMountPointW(p.c_str(), g.c_str())) return GetLastError();
        if (letter) *letter = c;
        return 0;
    }
    return ERROR_NO_MORE_ITEMS;
}

Capacity ProbeDisk(const Disk& d, const Cancel* cancel, const std::function<void(float)>& progress) {
    Capacity c; c.claimed = d.size;
#ifdef WT_TEST_HOOKS
    if (DryRun()) { for (int i = 0; i < 15 && !Stop(cancel); ++i) { Sleep(100); progress(i / 15.f); } c.verdict = Stop(cancel) ? Verdict::Cancelled : Verdict::Fake; c.real = d.size / 4 / MiB * MiB; c.wraps = true; return c; }
#endif
    if (WhyProtected(d) != Protect::No) { c.error = ERROR_ACCESS_DENIED; return c; }
    VolumeLocks lock(d);
    if ((c.error = lock.Error()) != 0) return c;
    auto dev = OpenDisk(d, true, &c.error);
    return dev ? ProbeCapacity(*dev, cancel, progress) : c;
}

SectorRepair RepairDiskSectors(const Disk& d, const std::vector<Extent>& bad, const Cancel* cancel, const std::function<void(float)>& progress) {
    SectorRepair r;
#ifdef WT_TEST_HOOKS
    if (DryRun()) { Sleep(800); for (auto& x : bad) r.rewritten += x.len; return r; }
#endif
    if (WhyProtected(d) != Protect::No) { r.error = ERROR_ACCESS_DENIED; return r; }
    VolumeLocks lock(d);
    if ((r.error = lock.Error()) != 0) return r;
    auto dev = OpenDisk(d, true, &r.error);
    return dev ? RepairSectors(*dev, bad, cancel, progress) : r;
}

DWORD RecoverPartition(const Disk& d, const Volume& v) {
#ifdef WT_TEST_HOOKS
    if (DryRun()) { Sleep(800); return 0; }
#endif
    std::wstring dir = Settings::Dir() + L"\\discos";
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t name[96]; swprintf_s(name, L"\\arranque-%04d%02d%02d-%02d%02d%02d-disco%d.bin", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, d.number);
    VolumeLocks lock(d);
    if (lock.Error()) return lock.Error();
    DWORD e = 0;
    auto dev = OpenDisk(d, true, &e);
    return dev ? RestoreBoot(*dev, { v.offset, v.length }, dir + name) : e;
}

namespace {
DWORD CreateLayout(HANDLE h, bool gpt, uint64_t start, uint64_t len) {
    CREATE_DISK c{};
    c.PartitionStyle = gpt ? PARTITION_STYLE_GPT : PARTITION_STYLE_MBR;
    if (gpt) { (void)CoCreateGuid(&c.Gpt.DiskId); c.Gpt.MaxPartitionCount = 128; } else c.Mbr.Signature = (DWORD)NewSeed();
    if (!Ioctl(h, IOCTL_DISK_CREATE_DISK, &c, sizeof(c))) return GetLastError();
    Ioctl(h, IOCTL_DISK_UPDATE_PROPERTIES);
    std::vector<uint8_t> b(sizeof(DRIVE_LAYOUT_INFORMATION_EX) + 3 * sizeof(PARTITION_INFORMATION_EX));
    auto* l = (DRIVE_LAYOUT_INFORMATION_EX*)b.data();
    l->PartitionStyle = c.PartitionStyle; l->PartitionCount = gpt ? 1 : 4;   // an MBR table always has four entries
    if (gpt) { l->Gpt.DiskId = c.Gpt.DiskId; l->Gpt.MaxPartitionCount = 128; } else l->Mbr.Signature = c.Mbr.Signature;
    for (DWORD i = 0; i < l->PartitionCount; ++i) { l->PartitionEntry[i].PartitionStyle = (PARTITION_STYLE)c.PartitionStyle; l->PartitionEntry[i].RewritePartition = TRUE; }
    auto& p = l->PartitionEntry[0];
    p.StartingOffset.QuadPart = (LONGLONG)start; p.PartitionLength.QuadPart = (LONGLONG)len; p.PartitionNumber = 1;
    if (gpt) {
        p.Gpt.PartitionType = { 0xEBD0A0A2, 0xB9E5, 0x4433, { 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 } };
        (void)CoCreateGuid(&p.Gpt.PartitionId);
        wcscpy_s(p.Gpt.Name, L"Basic data partition");
    } else { p.Mbr.PartitionType = 0x07; p.Mbr.RecognizedPartition = TRUE; p.Mbr.HiddenSectors = (DWORD)(start / 512); }
    if (!Ioctl(h, IOCTL_DISK_SET_DRIVE_LAYOUT_EX, b.data(), (DWORD)b.size())) return GetLastError();
    Ioctl(h, IOCTL_DISK_UPDATE_PROPERTIES);
    return 0;
}
}

Renewed Renew(const Disk& d, RenewMode mode, uint64_t real, const Cancel* cancel, const std::function<void(LazyText, float)>& progress) {
    Renewed r;
    auto say = [&](const wchar_t* t, float f = -1) { if (progress) progress(Lazy(t), f); };
    auto fail = [&](DWORD e) { r.error = e ? e : ERROR_GEN_FAILURE; return r; };
#ifdef WT_TEST_HOOKS
    if (DryRun()) { for (int i = 0; i <= 20; ++i) { if (Stop(cancel)) { r.cancelled = true; return r; } say(L"Escribiendo y comprobando todo el disco...", i / 20.f); Sleep(100); }
        r.ok = true; r.usable = mode == RenewMode::RealSize ? real : d.size; r.letter = L'X'; r.fake = mode == RenewMode::RealSize; return r; }
#endif
    if (WhyProtected(d) != Protect::No) return fail(ERROR_ACCESS_DENIED);
    if (mode == RenewMode::RealSize && (real < 32 * MiB || real >= d.size)) return fail(ERROR_INVALID_PARAMETER);
    if (d.offline == 1 || d.readOnly == 1) if (DWORD e = MakeUsable(d)) return fail(e);
    say(L"Preparando el disco...");
    DWORD e = 0;
    auto dev = OpenDisk(d, true, &e);
    if (!dev) return fail(e);
    HANDLE h = static_cast<RawDisk*>(dev.get())->handle();
    if (Stop(cancel)) { r.cancelled = true; return r; }
    {
        VolumeLocks lock(d);
        if (lock.Error()) return fail(lock.Error());
        // From here on the old contents are gone.
        if (!Ioctl(h, IOCTL_DISK_DELETE_DRIVE_LAYOUT) && GetLastError() != ERROR_INVALID_FUNCTION) return fail(GetLastError());
        Buffer zero((size_t)MiB);                                    // old signatures at both ends
        e = dev->Write(0, zero.p, (uint32_t)MiB);
        if (e && DeviceGone(e)) return fail(e);
        dev->Write(d.size / MiB * MiB - MiB, zero.p, (uint32_t)MiB);
        dev->Flush();
        Ioctl(h, IOCTL_DISK_UPDATE_PROPERTIES);
    }
    r.usable = d.size;
    if (mode == RenewMode::Full) {
        FullTest t = TestAll(*dev, cancel, [&](int phase, float f, double mbs) {
            if (!progress) return;
            progress([phase, mbs] { return Lang::Fmt(T(phase ? L"Comprobando lo escrito ({0} MB/s)..." : L"Escribiendo todo el disco ({0} MB/s)..."), { std::to_wstring((int)mbs) }); }, f / 2 + phase * 0.5f); });
        if (t.error) return fail(t.error);
        // Cancelled: the disk is already empty, so it is still left ready to use.
        r.cancelled = t.cancelled; r.fake = t.fake;
        if (!t.cancelled) r.usable = t.real;
        for (auto& x : t.bad) r.badBytes += x.len;
    } else if (mode == RenewMode::RealSize) { r.usable = real; r.fake = true; }
    if (r.usable < 32 * MiB) return fail(ERROR_DISK_CORRUPT);
    say(L"Creando la partición...");
    // A fake disk always gets an MBR table: GPT keeps a copy at the end, where there is nothing.
    const bool gpt = r.fake ? false : d.usb || d.removable ? d.size > (2ull << 40) : true;
    uint64_t len = r.usable / MiB * MiB - MiB - (gpt ? MiB : 0);
    if (!gpt) len = std::min<uint64_t>(len, 0xFFFFFFFFull * d.logicalSector / MiB * MiB - MiB);
    if ((e = CreateLayout(h, gpt, MiB, len)) != 0) return fail(e);
    dev.reset();
    std::wstring vol; wchar_t letter = 0;
    for (int i = 0; i < 100 && !letter; ++i) {                       // Windows needs a moment to see the new volume
        Sleep(200);
        for (auto& p : VolumesOn(d.number)) {
            wchar_t paths[256] = {}; DWORD n = 0;
            vol = p + L"\\";
            if (GetVolumePathNamesForVolumeNameW(vol.c_str(), paths, 256, &n) && paths[0] && paths[1] == L':') letter = paths[0];
        }
        if (!letter && !vol.empty() && i > 15) { Volume v; v.guidPath = vol; if ((e = AssignLetter(v, &letter)) == ERROR_NO_MORE_ITEMS) return fail(e); }
    }
    if (!letter) return fail(ERROR_NOT_FOUND);
    if (DisksOfLetter(letter) != std::vector<int>{ d.number }) return fail(ERROR_DEVICE_REINITIALIZATION_NEEDED);
    say(L"Dando formato...");
    const bool ntfs = r.badBytes || !(d.usb || d.removable);         // only NTFS sets the bad places aside
    std::wstring args = std::wstring(1, letter) + L": /FS:" + (ntfs ? L"NTFS" : L"exFAT") + (r.badBytes ? L"" : L" /Q") + L" /V:" + (r.fake ? L"REAL" : L"DISCO") + L" /Y";
    Sys::ProcResult p = Sys::Run(Sys::WindowsDir() + L"\\System32\\format.com", args,
        [&](const std::wstring& l, bool) { float f = Sys::ParsePercent(l); if (f >= 0) say(L"Dando formato...", f / 100); }, nullptr, 0);
    if (!p.started) return fail(p.startError);
    wchar_t fs[32] = {};
    std::wstring root = std::wstring(1, letter) + L":\\";
    if (p.exitCode || !GetVolumeInformationW(root.c_str(), nullptr, 0, nullptr, nullptr, nullptr, fs, 32)) return fail(p.exitCode ? ERROR_UNRECOGNIZED_VOLUME : GetLastError());
    r.letter = letter; r.ok = true;
    return r;
}

// ---------- analysis ----------
bool Healable(Problem p) {
    switch (p) {
    case Problem::Offline: case Problem::ReadOnly: case Problem::BootSector: case Problem::FsSpot: case Problem::FsOffline: case Problem::FsCheck: return true;
    default: return false;
    }
}

LazyText Describe(const Finding& f) {
    const wchar_t* t = L"";   // i18n-table
    switch (f.p) {
    case Problem::Offline: t = L"Windows tiene este disco desconectado."; break;
    case Problem::ReadOnly: t = L"Windows tiene este disco en modo de solo lectura."; break;
    case Problem::HardReadOnly: t = L"El disco no admite escritura: revisa su pestaña de bloqueo. Si no tiene, se ha protegido solo porque está fallando."; break;
    case Problem::BootSector: t = L"{0} Windows pide formatearla, pero se puede recuperar con sus archivos."; break;
    case Problem::RawUnknown: t = L"{0} Windows no reconoce su contenido. No la formatees si necesitas sus archivos."; break;
    case Problem::BitLocker: t = L"{0} está cifrada con BitLocker: desbloquéala para poder comprobarla."; break;
    case Problem::FsSpot: t = L"{0} hay errores que necesitan una reparación breve."; break;
    case Problem::FsOffline: t = L"{0} hay errores que necesitan una reparación sin conexión."; break;
    case Problem::FsCheck: t = L"{0} hay errores en el sistema de archivos."; break;
    case Problem::FsFailed: t = L"{0} la comprobación no pudo completarse; vuelve a intentarlo más tarde."; break;
    case Problem::BadSectors: t = L"Hay partes del disco que no se pueden leer."; break;
    case Problem::HealthBad: t = L"El disco muestra señales de fallo. Haz una copia de seguridad cuanto antes."; break;
    case Problem::HealthWatch: t = L"Hay indicadores de salud que conviene vigilar."; break;
    case Problem::PendingBoot: t = L"{0} Windows ya tiene programada su comprobación al reiniciar."; break;
    }   // end-table
    wchar_t c = f.v.letter;
    return [t, c] { return Lang::Fmt(T(t), { c ? std::wstring(1, c) + L":" : std::wstring(T(L"Partición sin letra:")) }); };
}

Report Analyze(const Disk& d, const Cancel* cancel, const std::function<void(LazyText)>& step) {
    Report r;
    auto say = [&](const wchar_t* t, wchar_t c = 0) { if (step) step([t, c] { return Lang::Fmt(T(t), { std::wstring(1, c) + L":" }); }); };
    auto add = [&](Problem p, const Volume& v = {}) { r.found.push_back({ p, v }); };
    auto note = [&](const wchar_t* t, const Volume& v) { r.notes.push_back([t, c = v.letter] { return Lang::Fmt(T(t), { std::wstring(1, c) + L":" }); }); };
    auto as = Drives::Assess(d.kind, d.h);
    if (as.state == Drives::State::Bad) add(Problem::HealthBad);
    else if (as.state == Drives::State::Watch) add(Problem::HealthWatch);
    if (d.offline == 1) add(Problem::Offline);
    if (d.readOnly == 1) add(Problem::ReadOnly);
    else if (d.offline != 1 && HardwareReadOnly(d)) add(Problem::HardReadOnly);
    say(L"Leyendo muestras de todo el disco...");
    auto dev = OpenDisk(d, false, nullptr);
    if (dev) {
        r.quick = ScanSurface(*dev, false, cancel, nullptr);
        if (!r.quick.bad.empty()) add(Problem::BadSectors);
    }
    if (d.offline == 1) { r.cancelled = Stop(cancel); return r; }
    std::vector<Volume> vols = d.vols;
    for (auto& v : d.noLetter) if (v.raw || v.locked) vols.push_back(v);
    for (auto& v : vols) {
        if (Stop(cancel)) break;
        if (v.locked) { add(Problem::BitLocker, v); continue; }
        if (v.raw) {
            Boot b = dev ? CheckBoot(*dev, { v.offset, v.length }, nullptr) : Boot::Unknown;
            add(b == Boot::Restorable ? Problem::BootSector : b == Boot::BitLocker ? Problem::BitLocker : Problem::RawUnknown, v);
            continue;
        }
        if (!v.letter) continue;
        if (v.fs.empty()) { add(Problem::FsFailed, v); continue; }   // Windows could not even tell what it is: never "no problems"
        if (v.dirty == 1) add(Problem::PendingBoot, v);
        say(L"Comprobando el sistema de archivos de {0}", v.letter);
        if (v.fs == L"NTFS" || v.fs == L"ReFS") {
            auto s = Drives::Scan(v);
            if (s.ok) {
                if (Drives::ScanClean(s.status)) note(L"{0} sistema de archivos sin errores.", v);
                else if (s.status == 5) note(L"{0} se encontraron errores y Windows los corrigió sin desmontar la unidad.", v);
                else if (Drives::NeedsRepair(s.status)) add(s.status == 13 ? Problem::FsOffline : Problem::FsSpot, v);
                else add(Problem::FsFailed, v);
                continue;
            }
            if (s.error != 43001) { add(Problem::FsFailed, v); continue; }
        }
        if (v.fs == L"ReFS" || v.fs == L"CDFS" || v.fs == L"UDF") continue;   // chkdsk does not check them
        auto c = Drives::CheckOnly(v, cancel, nullptr);
        if (Stop(cancel)) break;
        if (!c.ran) add(Problem::FsFailed, v);
        else if (c.code >= 3) add(Problem::FsCheck, v);
        else note(L"{0} sistema de archivos sin errores.", v);
    }
    r.cancelled = Stop(cancel);
    return r;
}

}
