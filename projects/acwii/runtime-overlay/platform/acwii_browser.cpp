// City Folk: browser quirks the runtime needs to know about.
//
// Firefox can leave WebGPU createRenderPipelineAsync promises unanswered. With aurora's
// skip_unready_pipelines on (the default), a draw whose pipeline is still "compiling" is
// skipped, so in Firefox the game stayed black behind "N shaders compiling" that never counted
// down. settings_overlay.cpp (patched in sdk_data.tsv) turns that option off in Firefox: each
// draw then builds its pipeline on the spot with the synchronous WebGPU call
// (wait_pipeline -> build_web_pipeline_now), at the cost of a short hitch for each new shader.

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

extern "C" bool AcwiiIsFirefox() {
#ifdef __EMSCRIPTEN__
    static const bool firefox =
        emscripten_run_script_int("(typeof navigator !== 'undefined' && /Firefox\\//.test(navigator.userAgent)) ? 1 : 0") != 0;
    return firefox;
#else
    return false;
#endif
}

// The Wii's clock counts time-base ticks from 2000-01-01 00:00 local time, and games read the
// date as OSTicksToCalendarTime(OSGetTime()). The console sets its time base from the clock at
// boot (Dolphin does the same); the runtime's time base started at 0, so City Folk thought it was
// 1 January 2000, 12:01 a.m. GetTimeBase (ppc_helpers.cpp, patched in sdk_data.tsv) adds this:
// the local time at start, in ticks. Relative timing (alarms, retraces, sleeps) is unchanged.
#include <ctime>

#include "timebase_contract.h"

extern "C" uint64_t AcwiiConsoleClockTicksAtStart() {
    static const uint64_t ticks = [] {
        const std::time_t now = std::time(nullptr);
        std::tm local{};
        localtime_r(&now, &local);
        const int64_t secondsSince2000 = static_cast<int64_t>(now) + static_cast<int64_t>(local.tm_gmtoff) - 946684800;
        return secondsSince2000 > 0 ? static_cast<uint64_t>(secondsSince2000) * TimeBaseContract::kTicksPerSecond : 0u;
    }();
    return ticks;
}
