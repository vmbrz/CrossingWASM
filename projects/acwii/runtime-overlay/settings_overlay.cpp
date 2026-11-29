// CrossingWASM settings: the page's Settings panel instead of the F10 bar.
//
// main.js keeps the player's settings (window.crossingWasm.settings, saved in the browser) and
// bumps settingsVersion whenever one changes; this file applies them at start and whenever the
// version moves. What is left on the canvas is drawn here with ImGui: the startup cover while the
// boot shaders build, the FPS counter and the "shaders compiling" chip. There is no exit prompt
// and no in-canvas menu: the page owns all of that.

#include "settings_overlay.h"
#include "audio_backend.h"
#include "wii_remote_input.h"

#include <imgui.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>
#include <aurora/aurora.h>
#include <aurora/gfx.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>

extern "C" bool AcwiiIsFirefox();  // platform/acwii_browser.cpp
namespace AxDspHle {
void SetMixWorkerEnabled(bool enabled);  // hle/audio/ax_mix.cpp
}  // platform/acwii_browser.cpp

namespace {
// Indices into main.js SETTING_KEYS.
enum Setting : int {
    kResolutionScale,       // 0 = window size, else 1, 1.5, 2, 3, 4, 6, 8
    kFrameInterpolation,    // 0 = off, 120, 180
    kShowFps,               // 0 / 1
    kVolume,                // 0..100
    kMuted,                 // 0 / 1
    kSmoothCopies,          // 0 / 1 (copy filter on)
    kSkipUnreadyPipelines,  // 0 / 1
    kMixWorker,             // 0 / 1 (AX mix off the game thread)
};

#ifdef __EMSCRIPTEN__
EM_JS(int, acwii_js_settings_version, (), {
    const c = globalThis.crossingWasm;
    return c ? (c.settingsVersion | 0) : 0;
});
EM_JS(double, acwii_js_setting, (int index, double fallback), {
    const c = globalThis.crossingWasm;
    const v = c && c.settingValue ? c.settingValue(index) : undefined;
    if (typeof v === 'boolean') return v ? 1 : 0;
    return typeof v === 'number' && isFinite(v) ? v : fallback;
});
#else
int acwii_js_settings_version() { return 0; }
double acwii_js_setting(int, double fallback) { return fallback; }
#endif

using Clock = std::chrono::steady_clock;

int g_appliedVersion = -1;
bool g_showFps = false;

uint64_t g_presentedFrame = 0;
std::atomic_bool g_strapInputAccepted = true;  // City Folk draws its own wrist-strap screen
std::atomic_uint64_t g_startupDismissFrame = 0;
std::atomic_bool g_bootShadersReady = false;
bool g_bootShaderNotice = false;
Clock::time_point g_bootShaderWaitStart{};
constexpr uint64_t kStartupCoverFrames = 60;
constexpr uint32_t kBootShaderNoticeThreshold = 100;
constexpr auto kBootShaderWaitLimit = std::chrono::minutes(3);
constexpr ImGuiWindowFlags kOverlayFlags = ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration |
                                           ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoInputs |
                                           ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav |
                                           ImGuiWindowFlags_NoSavedSettings;

void ApplySettings(bool force) {
    const int version = acwii_js_settings_version();
    if (!force && version == g_appliedVersion) return;
    g_appliedVersion = version;

    const float scale = static_cast<float>(acwii_js_setting(kResolutionScale, 0.0));
    VISetFrameBufferScale(std::clamp(scale, 0.0f, 8.0f));
    const int fps = static_cast<int>(acwii_js_setting(kFrameInterpolation, 0.0));
    aurora_set_frame_interpolation_fps(fps == 120 || fps == 180 ? static_cast<uint32_t>(fps) : 0u);
    g_showFps = acwii_js_setting(kShowFps, 0.0) != 0.0;
    const double volume = std::clamp(acwii_js_setting(kVolume, 100.0), 0.0, 100.0);
    AudioBackend::Instance().SetMasterVolume(static_cast<float>(volume / 100.0));
    AudioBackend::Instance().SetMuted(acwii_js_setting(kMuted, 0.0) != 0.0);
    aurora_set_disable_copy_filter(acwii_js_setting(kSmoothCopies, 0.0) == 0.0);
    // Firefox can leave async pipeline builds unanswered; skipping would then hide those draws forever.
    aurora_set_skip_unready_pipelines(acwii_js_setting(kSkipUnreadyPipelines, 1.0) != 0.0 && !AcwiiIsFirefox());
    AxDspHle::SetMixWorkerEnabled(acwii_js_setting(kMixWorker, 1.0) != 0.0);
}

void UpdateBootShaderState() {
    if (g_bootShadersReady.load(std::memory_order_relaxed)) return;
    const auto now = Clock::now();
    if (g_bootShaderWaitStart == Clock::time_point{}) g_bootShaderWaitStart = now;
    const uint32_t queued = aurora_get_queued_pipeline_count();
    g_bootShaderNotice |= queued > kBootShaderNoticeThreshold;
    if (queued == 0 || now - g_bootShaderWaitStart > kBootShaderWaitLimit) {
        g_bootShadersReady.store(true, std::memory_order_release);
    }
}

void DrawFpsOverlay() {
    AuroraPresentTiming timing{};
    aurora_get_present_timing(&timing);
    if (!g_showFps) return;
    const ImGuiIO& io = ImGui::GetIO();
    constexpr float kMargin = 10.0f;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - kMargin, kMargin), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    if (ImGui::Begin("FPS", nullptr, kOverlayFlags)) {
        if (timing.sampleCount == 0) {
            ImGui::TextUnformatted("FPS: --");
        } else {
            ImGui::Text("FPS: %.1f", timing.framesPerSecond);
        }
    }
    ImGui::End();
}

void DrawShaderCompilationStatus() {
    const uint32_t queued = aurora_get_queued_pipeline_count();
    if (queued == 0) return;
    constexpr float kMargin = 10.0f;
    ImGui::SetNextWindowPos(ImVec2(kMargin, kMargin), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.55f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(7.0f, 4.0f));
    if (ImGui::Begin("Shaders", nullptr, kOverlayFlags)) {
        ImGui::SetWindowFontScale(0.85f);
        ImGui::Text("%u shader%s compiling", queued, queued == 1 ? "" : "s");
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void DrawStartupScreen() {
    if (!settings_overlay::StartupScreenVisible()) return;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("Startup", nullptr, kOverlayFlags | ImGuiWindowFlags_NoBringToFrontOnFocus)) {
        ImGui::SetWindowFontScale(1.25f);
        constexpr const char* kTitle = "CrossingWASM";
        const ImVec2 titleSize = ImGui::CalcTextSize(kTitle);
        const float startY = std::max(0.0f, (viewport->Size.y - titleSize.y) * 0.5f);
        ImGui::SetCursorPos(ImVec2(std::max(0.0f, (viewport->Size.x - titleSize.x) * 0.5f), startY));
        ImGui::TextUnformatted(kTitle);
        if (g_bootShaderNotice && !g_bootShadersReady.load(std::memory_order_relaxed)) {
            ImGui::SetWindowFontScale(0.9f);
            char line[96];
            std::snprintf(line, sizeof(line), "Compiling shaders, please hold on: %u remaining",
                          aurora_get_queued_pipeline_count());
            ImGui::SetCursorPos(ImVec2(std::max(0.0f, (viewport->Size.x - ImGui::CalcTextSize(line).x) * 0.5f),
                                       startY + titleSize.y * 1.8f));
            ImGui::TextUnformatted(line);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}
}  // namespace

namespace settings_overlay {

void InitializeRuntimeSettings() noexcept {
    ApplySettings(true);
    g_startupDismissFrame.store(kStartupCoverFrames, std::memory_order_relaxed);
    g_bootShadersReady.store(false, std::memory_order_relaxed);
    g_bootShaderNotice = false;
    g_bootShaderWaitStart = {};
    PADBlockInput(false);
}

void HandleEvents(const AuroraEvent*) noexcept {}

void ReleaseControllers() noexcept {}

void Draw() noexcept {
    aurora_wait_for_frame_worker();
    WiiRemoteInput::Poll();  // real Bluetooth remotes, also while the game is not polling
    ApplySettings(false);
    UpdateBootShaderState();
    if (!StartupScreenVisible()) DrawShaderCompilationStatus();
    DrawFpsOverlay();
    DrawStartupScreen();
}

bool StartupScreenVisible() noexcept {
    return !g_strapInputAccepted.load(std::memory_order_acquire) ||
           !g_bootShadersReady.load(std::memory_order_acquire) ||
           g_presentedFrame < g_startupDismissFrame.load(std::memory_order_relaxed);
}

void NotifyStrapInputAccepted() noexcept {
    g_strapInputAccepted.store(true, std::memory_order_release);
}

void AdvancePresentedFrame() noexcept { ++g_presentedFrame; }

}  // namespace settings_overlay
