// City Folk: report Wii Remote radio activity through VIGetDimmingCount.
//
// VIGetDimmingCount (0x8038E424) returns the retraces left before the console dims the picture
// (burn-in protection). The SDK resets that count on every Wii Remote report, so it only runs
// out while no Remote talks to the console, and City Folk reads 0 as "Communications with the
// Wii Remote have been interrupted" (the City Folk PC port, docs/CONTROLS.md / hle_vi.cpp). Here
// the VI retrace and WPAD are native, so the translated function read a VI variable nothing
// advances or resets: 0, and the banner never went away. Port 1 always has a Remote in the
// browser (a real one, else the keyboard + mouse one in kpad_mouse_acwii.cpp), so the count
// always reads as "a Remote just reported".

#include <cstdint>

#include "hle_stubs.h"

namespace {
constexpr uint32_t kRetracesBeforeDimming = 18000;  // the PC port's value: 5 minutes at 60 Hz
}  // namespace

extern "C" uint32_t VIGetDimmingCount_acwii() {
    return kRetracesBeforeDimming;
}
PPC_NATIVE_OVERRIDE(8038E424, VIGetDimmingCount_acwii, uint32_t, (), ());
