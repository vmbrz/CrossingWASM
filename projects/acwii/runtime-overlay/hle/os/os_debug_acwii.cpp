// City Folk diagnostic: dump the guest scheduler when the game calls exit().
// City Folk's main() starts the game thread and then suspends itself forever; if exit() is
// reached, the scheduler never switched away from main. These are the values SelectThread's
// early-outs look at. Addresses are City Folk's (see sdk_addresses.tsv / sdk_data.tsv).

#include <cstdint>
#include <cstdio>

#include "memory.h"
#include "recomp_mod_loader.h"

namespace {
constexpr uint32_t kDisableCount = 0x80752358u;  // r13-0x20e8
constexpr uint32_t kRunQueueHint = 0x8075235Cu;  // r13-0x20e4
constexpr uint32_t kRunQueueBits = 0x80752360u;  // r13-0x20e0
constexpr uint32_t kRunQueue = 0x806CE010u;      // 32 x {head, tail}
constexpr uint32_t kMainThread = 0x806CDCF8u;    // DefaultThread
constexpr uint32_t kGameThread = 0x805A4FF8u;    // created by main() (0x800CDF4C)

uint32_t R32(uint32_t a) {
    try { return Memory::Read32(a); } catch (...) { return 0xDEADDEADu; }
}

void DumpThread(const char* name, uint32_t t) {
    std::fprintf(stderr,
                 "[acwii] %s @%08X state=%u attr=%u suspend=%d prio=%d base=%d queue=%08X next=%08X\n",
                 name, t, R32(t + 0x2C8) >> 16, R32(t + 0x2C8) & 0xFFFF, static_cast<int32_t>(R32(t + 0x2CC)),
                 static_cast<int32_t>(R32(t + 0x2D0)), static_cast<int32_t>(R32(t + 0x2D4)), R32(t + 0x2DC),
                 R32(t + 0x2E0));
}
}  // namespace

// Watch the word that held the scene root's vtable when the game crashed (ScnRoot at 0x901FC120
// in both crashing runs; the heap layout is deterministic). Called once per KPADRead; logs every
// change with the frame number and the memory around it, to find what overwrites it.
extern "C" void AcwiiWatchScnRoot() {
    constexpr uint32_t kWatch = 0x901FC120u;
    static uint32_t last = 0xFFFFFFFFu;  // log the first reading too, to show the watch runs
    static uint32_t frame = 0;
    ++frame;
    const uint32_t now = R32(kWatch);
    if (now == last) return;
    std::fprintf(stderr, "[acwii] watch %08X: %08X -> %08X at check %u; running thread %08X; translated function %08X\n",
                 kWatch, last, now, frame, R32(0x800000E4u), RecompMod::CurrentTranslatedExecutionAddress());
    for (uint32_t a = kWatch - 0x40; a < kWatch + 0x60; a += 0x10) {
        std::fprintf(stderr, "[acwii]   %08X: %08X %08X %08X %08X\n", a, R32(a), R32(a + 4), R32(a + 8), R32(a + 12));
    }
    std::fflush(stderr);
    last = now;
}

extern "C" void AcwiiDumpScheduler() {
    AcwiiWatchScnRoot();
    std::fprintf(stderr, "[acwii] scheduler: disable=%u hint=%u bits=%08X current=%08X running=%08X list=%08X..%08X\n",
                 R32(kDisableCount), R32(kRunQueueHint), R32(kRunQueueBits), R32(0x800000D4u), R32(0x800000E4u),
                 R32(0x800000DCu), R32(0x800000E0u));
    for (uint32_t p = 0; p < 32; ++p) {
        const uint32_t head = R32(kRunQueue + p * 8);
        if (head) std::fprintf(stderr, "[acwii] run queue %u: head=%08X tail=%08X\n", p, head, R32(kRunQueue + p * 8 + 4));
    }
    DumpThread("main thread", kMainThread);
    DumpThread("game thread", kGameThread);
    std::fflush(stderr);
}
