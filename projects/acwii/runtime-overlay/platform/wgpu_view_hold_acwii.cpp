// City Folk: keeps released WebGPU texture views alive for a while before freeing them.
//
// aurora caches bind groups by a hash of their entries, i.e. the texture view pointers. Native
// Dawn's bind groups hold a reference to their views, so a cached view's address can never be
// handed out again. The browser's WebGPU layer (emdawnwebgpu) does not: a released view is
// deleted at once and malloc soon gives its address to a new view, which then hits the old cache
// entry and draws the old texture (wrong letters in the logo, wrong faces, signs and HUD icons;
// resizing the window looked like a fix because it empties the cache). The link wraps
// wgpuTextureViewRelease (PublicProducts.cmake) and delays each release past the cache's
// lifetime for an unused entry (aurora: 32 frames plus a sweep every 16).

#ifdef __EMSCRIPTEN__
#include <cstdint>
#include <deque>

using WGPUTextureView = struct WGPUTextureViewImpl*;  // as in webgpu.h, not on this target's include path

namespace aurora::gfx {
uint32_t current_frame() noexcept;
}

extern "C" void __real_wgpuTextureViewRelease(WGPUTextureView view);

namespace {
constexpr uint32_t kHoldFrames = 64;
struct Held {
    WGPUTextureView view;
    uint32_t frame;
};
std::deque<Held> g_held;
}  // namespace

extern "C" void __wrap_wgpuTextureViewRelease(WGPUTextureView view) {
    const uint32_t now = aurora::gfx::current_frame();
    while (!g_held.empty() && now - g_held.front().frame > kHoldFrames) {
        __real_wgpuTextureViewRelease(g_held.front().view);
        g_held.pop_front();
    }
    if (view != nullptr) g_held.push_back({view, now});
}
#endif
