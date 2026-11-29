// City Folk: keep scheduling while the default thread is not the one the OS is running.
//
// The fiber manager runs the default (main) guest thread on the scheduler fiber. Mario Kart Wii's
// main thread is always runnable, so whenever control comes back to that fiber the upstream
// SelectThread simply returns into it. City Folk's main() (0x800CDF4C) starts the game thread and
// then suspends itself forever, so a return into it (after another fiber blocks, exits, or waits
// in the EGG::Thread::start deferral) runs main() past OSSuspendThread into exit().
//
// This wrapper loops instead: while the scheduler fiber is current and the OS's running thread
// is not the default thread, it presents the default thread as the outgoing context again (as
// its own OSSuspendThread did) and selects once more, which idles until some thread is ready and
// switches to it. A loop, not recursion, so repeated block/wake cycles cannot grow the stack.

#include <cstdint>

#include "fiber_manager.h"
#include "hle_stubs.h"
#include "host_context.h"
#include "memory.h"
#include "os_internal.h"

extern "C" void SelectThreadOnce_acwii(CpuContext* ctx);  // the upstream body (os_scheduler.cpp)

namespace {
bool SchedulerFiberMustKeepScheduling() {
    if (!Fiber::GuestFiberManager::IsInitialized()) return false;
    const Fiber::GuestFiber* mainFiber = Fiber::GuestFiberManager::GetFiber(kDefaultThreadContextAddr);
    if (!mainFiber || !mainFiber->isSchedulerFiber || !HostContext::IsCurrent(mainFiber->fiber)) return false;
    return ::Memory::Read32(kOSRunningContextAddr) != kDefaultThreadContextAddr;
}
}  // namespace

extern "C" void AcwiiWatchScnRoot();  // diagnostic (os_debug_acwii.cpp)

extern "C" void SelectThread_801a9c08(CpuContext* ctx) {
    AcwiiWatchScnRoot();
    for (;;) {
        SelectThreadOnce_acwii(ctx);
        if (!SchedulerFiberMustKeepScheduling()) return;
        ::Memory::Write32(kOSRunningContextAddr, kDefaultThreadContextAddr);
        ::Memory::Write32(kOSCurrentContextAddr, kDefaultThreadContextAddr);
        if (ctx) ctx->gpr[3] = 0;
    }
}

PPC_NATIVE_OVERRIDE_VOID(80384530, SelectThread_801a9c08, (CpuContext* ctx), (ctx));
