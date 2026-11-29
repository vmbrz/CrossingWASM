// City Folk: an emulated Wii Remote with Nunchuk on port 1 when no real remote is there.
//
// Buttons, the Nunchuk stick and shake come from the page (main.js, window.crossingWasm.input):
// the player binds keyboard keys, mouse buttons and gamepad buttons to every Wii Remote and
// Nunchuk button there, and this file asks for the held set once per KPADRead. The pointer is the
// mouse over the game picture (letterboxed 16:9 in the canvas, as the presenter draws it).
// A real remote on the channel always wins. kpad.cpp and wpad.cpp call in here through patches
// in projects/acwii/sdk_data.tsv.

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_timer.h>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#include <SDL3/SDL_video.h>

#include <cmath>
#include <cstdint>

#include "memory.h"
#include "wii_remote_input.h"

namespace {
constexpr uint32_t kWpadLeft = 0x0001, kWpadRight = 0x0002, kWpadDown = 0x0004, kWpadUp = 0x0008,
                   kWpadPlus = 0x0010, kWpadTwo = 0x0100, kWpadOne = 0x0200, kWpadB = 0x0400, kWpadA = 0x0800,
                   kWpadMinus = 0x1000, kWpadZ = 0x2000, kWpadC = 0x4000, kWpadHome = 0x8000;

// KPADStatus pointer fields (RVL SDK): pos, vec, speed, horizon, hori_vec, hori_speed, dist,
// dist_vec, dist_speed, then dpd_valid_fg.
constexpr uint32_t kPos = 0x20, kVec = 0x28, kSpeed = 0x30, kHorizon = 0x34, kHoriVec = 0x3C, kHoriSpeed = 0x44,
                   kDist = 0x48, kDistVec = 0x4C, kDistSpeed = 0x50, kDpdValidFg = 0x5E;
constexpr float kPointerDistance = 2.0f;  // metres from the sensor bar; any sane value works for menus

// Bit order of window.crossingWasm.input.mask() (main.js CONTROL_ACTIONS).
enum Action : uint32_t {
    kActA, kActB, kActOne, kActTwo, kActPlus, kActMinus, kActHome, kActUp, kActDown, kActLeft, kActRight,
    kActC, kActZ, kActStickUp, kActStickDown, kActStickLeft, kActStickRight, kActShake,
};

#ifdef __EMSCRIPTEN__
EM_JS(int, acwii_js_input_mask, (), {
    const i = globalThis.crossingWasm && globalThis.crossingWasm.input;
    return i ? (i.mask() | 0) : 0;
});
// Nunchuk stick, -1000..1000 per axis (keys and the first gamepad's left stick combined).
EM_JS(int, acwii_js_input_stick, (int axis), {
    const i = globalThis.crossingWasm && globalThis.crossingWasm.input;
    return i ? (i.stick(axis) | 0) : 0;
});
// Wii Remote motor on/off -> gamepad vibration (main.js crossingWasm.rumble).
EM_JS(void, acwii_js_rumble, (int chan, int on), {
    const c = globalThis.crossingWasm;
    if (c && c.rumble) c.rumble(chan, !!on);
});
#else
void acwii_js_rumble(int, int) {}
int acwii_js_input_mask() { return 0; }
int acwii_js_input_stick(int) { return 0; }
#endif

float g_prevPos[2] = {0.0f, 0.0f};
bool g_prevValid = false;

bool RealRemote(uint32_t chan) {
    return WiiRemoteInput::IsRemoteChannel(chan);
}

// Mouse position as KPAD pos (-1..1 across the 16:9 game picture, +y down). False off the picture.
bool MousePointer(float pos[2]) {
    SDL_Window* window = SDL_GetMouseFocus();
    if (window == nullptr) return false;
    int w = 0, h = 0;
    if (!SDL_GetWindowSize(window, &w, &h) || w <= 0 || h <= 0) return false;
    float mx = 0.0f, my = 0.0f;
    SDL_GetMouseState(&mx, &my);
    float pw = static_cast<float>(w), ph = static_cast<float>(h);
    if (pw * 9.0f > ph * 16.0f) pw = ph * 16.0f / 9.0f; else ph = pw * 9.0f / 16.0f;
    const float x0 = (static_cast<float>(w) - pw) * 0.5f, y0 = (static_cast<float>(h) - ph) * 0.5f;
    pos[0] = (mx - x0) / pw * 2.0f - 1.0f;
    pos[1] = (my - y0) / ph * 2.0f - 1.0f;
    return pos[0] >= -1.0f && pos[0] <= 1.0f && pos[1] >= -1.0f && pos[1] <= 1.0f;
}
}  // namespace

// What WPADProbe should report: the real remote's kind, else a Remote + Nunchuk on port 1.
WiiRemoteInput::Kind AcwiiRemoteKind(uint32_t chan) {
    if (RealRemote(chan)) return WiiRemoteInput::EffectiveKind(chan);
    return chan == 0 ? WiiRemoteInput::Kind::RemoteWithNunchuk : WiiRemoteInput::Kind::NotWii;
}

// Emulated sample for port 1 (only called when no real remote answered).
extern "C" bool AcwiiEmulatedKpadSample(uint32_t chan, WiiRemoteInput::KpadSample* s) {
    if (chan != 0 || s == nullptr) return false;
    const uint32_t held = static_cast<uint32_t>(acwii_js_input_mask());
    const auto on = [&](Action a) { return (held >> a) & 1u; };
    *s = {};
    static constexpr struct { Action action; uint32_t bit; } kButtons[] = {
        {kActA, kWpadA}, {kActB, kWpadB}, {kActOne, kWpadOne}, {kActTwo, kWpadTwo}, {kActPlus, kWpadPlus},
        {kActMinus, kWpadMinus}, {kActHome, kWpadHome}, {kActUp, kWpadUp}, {kActDown, kWpadDown},
        {kActLeft, kWpadLeft}, {kActRight, kWpadRight}, {kActC, kWpadC}, {kActZ, kWpadZ},
    };
    for (const auto& b : kButtons) {
        if (on(b.action)) s->hold |= b.bit;
    }

    s->hasNunchuk = true;
    s->stick[0] = static_cast<float>(acwii_js_input_stick(0)) / 1000.0f;
    s->stick[1] = static_cast<float>(acwii_js_input_stick(1)) / 1000.0f;

    // At rest the remote reads -1 g on y. Shake swings both remote and Nunchuk about 7 times a
    // second at 2.5 g, which is what the game's shake detection looks for.
    s->acc[1] = s->nunchukAcc[1] = -1.0f;
    if (on(kActShake)) {
        const float swing = 2.5f * std::sin(static_cast<float>(SDL_GetTicks()) * 0.044f);
        s->acc[1] += swing;
        s->nunchukAcc[1] += swing;
    }
    return true;
}

// After KPADRead filled entry 0: point it at the mouse (port 1, emulated remote only).
extern "C" void AcwiiWatchScnRoot();  // diagnostic (os_debug_acwii.cpp)

extern "C" void AcwiiWritePointer(uint32_t chan, uint32_t status, int32_t valid) {
    if (chan == 0) AcwiiWatchScnRoot();
    if (chan != 0 || valid <= 0 || RealRemote(chan)) return;
    float pos[2];
    if (!MousePointer(pos)) {
        g_prevValid = false;
        return;  // KPAD already wrote "pointing away from the screen"
    }
    const float vec[2] = {g_prevValid ? pos[0] - g_prevPos[0] : 0.0f, g_prevValid ? pos[1] - g_prevPos[1] : 0.0f};
    Memory::WriteFloat32(status + kPos, pos[0]);
    Memory::WriteFloat32(status + kPos + 4, pos[1]);
    Memory::WriteFloat32(status + kVec, vec[0]);
    Memory::WriteFloat32(status + kVec + 4, vec[1]);
    Memory::WriteFloat32(status + kSpeed, std::sqrt(vec[0] * vec[0] + vec[1] * vec[1]));
    Memory::WriteFloat32(status + kHorizon, 1.0f);  // remote held level
    Memory::WriteFloat32(status + kHorizon + 4, 0.0f);
    Memory::WriteFloat32(status + kHoriVec, 0.0f);
    Memory::WriteFloat32(status + kHoriVec + 4, 0.0f);
    Memory::WriteFloat32(status + kHoriSpeed, 0.0f);
    Memory::WriteFloat32(status + kDist, kPointerDistance);
    Memory::WriteFloat32(status + kDistVec, 0.0f);
    Memory::WriteFloat32(status + kDistSpeed, 0.0f);
    Memory::Write8(status + kDpdValidFg, 2);  // both sensor-bar dots seen
    g_prevPos[0] = pos[0];
    g_prevPos[1] = pos[1];
    g_prevValid = true;
}

// WPADControlMotor (wpad.cpp): command 1 = start, 0 = stop, 2 = stop hard.
extern "C" void AcwiiRumble(uint32_t chan, uint32_t command) {
    acwii_js_rumble(static_cast<int>(chan), command == 1 ? 1 : 0);
}
