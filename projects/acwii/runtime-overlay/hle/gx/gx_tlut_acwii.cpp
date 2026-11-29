// City Folk: palette (TLUT) objects that live in guest memory.
//
// Host-side GXTlutObj state is keyed by the guest address the game passes. Two City Folk paths
// broke that:
//   * NW4R g3d builds a material's GXTlutObj with GXInitTlutObj when a model file is bound, then
//     G3DState::LoadResTlutObj (0x80244850) copies the object's words into its own state and
//     passes the copy to GXLoadTlut. The native GXInitTlutObj kept the palette only on the host and
//     left the guest words zero, so every copy was empty: colour-indexed textures drew with
//     whatever palette was loaded before (Rover's face, the title logo, button icons).
//   * Stack temporaries: the same stack address carries different palettes from call to call.
// So the native GXInitTlutObj now writes the guest words exactly as City Folk's own (0x803972DC)
// does, and GXLoadTlut always rebuilds the host object from the guest words when they describe a
// different palette than the one the host object holds:
//   +0 u32  tlut:       format in bits 10-11
//   +4 u32  loadTlut0:  BP 0x64 in bits 24-31, palette physical address >> 5 in bits 0-23
//   +8 u16  numEntries

#include <cstdint>

#include "gx_internal.h"

// Set by MarkTexObjsDirtyForRange / MarkTlutObjsDirtyForRange (gx_objects.cpp, patched in
// sdk_data.tsv) when a guest write touches the image or palette of a texture the runtime knows.
// GxNotifyGuestRamDmaWrite then calls GXInvalidateTexAll: aurora caches converted textures by
// guest address and only re-checks them against the guest bytes after an invalidate, and City
// Folk almost never calls GXInvalidateTexAll itself, so resources loaded into recycled heap
// memory kept showing the previous scene's images (tree icons in the title logo, Rover's face).
bool g_acwiiTexRangeDirty = false;

extern "C" void AcwiiWriteGuestTlutObj(uint32_t oa, uint32_t dataAddr, uint32_t format, uint32_t entries) {
    try {
        Memory::Write32(oa, (format & 3u) << 10);
        Memory::Write32(oa + 4, (0x64u << 24) | ((dataAddr >> 5) & 0x00FFFFFFu));
        Memory::Write16(oa + 8, static_cast<uint16_t>(entries));
    } catch (...) {
    }
}

extern "C" void AcwiiSyncGuestTlutObj(uint32_t oa) {  // the caller (GXLoadTlut) holds g_tlutObjMutex
    uint32_t w0 = 0, w1 = 0;
    uint16_t entries = 0;
    try {
        w0 = Memory::Read32(oa);
        w1 = Memory::Read32(oa + 4);
        entries = Memory::Read16(oa + 8);
    } catch (...) {
        return;
    }
    if ((w1 >> 24) != 0x64u || entries == 0) return;  // not an initialised GXTlutObj

    const uint32_t dataAddr = CanonicalizeGxMainRamAddress(0x80000000u | ((w1 & 0x00FFFFFFu) << 5));
    const uint32_t format = (w0 >> 10) & 3u;
    const auto it = g_TlutObjMeta.find(oa);
    if (it != g_TlutObjMeta.end() && it->second.dataAddr == dataAddr && it->second.format == format &&
        it->second.entries == entries) {
        return;  // the host object already holds this palette; palette edits arrive through meta.dirty
    }

    GXTlutObj* obj = CreateHostTlutObj(oa);
    TlutObjMeta& meta = GetTlutObjMeta(oa);
    meta.dataAddr = dataAddr;
    meta.format = format;
    meta.entries = entries;
    meta.dirty = false;
    if (!ValidateTlutData(oa, meta)) return;
    GXInitTlutObj(obj, GuestToHostPtr(dataAddr), static_cast<GXTlutFmt>(format), entries);
    MarkHostTlutObjConstructed(oa);
}

// GXLoadTexObj (gx_texture.cpp) skips a load when g_boundTexMaps says the same texture is already
// in that map. Display lists break that record: a load recorded into a list updates it without
// binding anything, and replaying a list rebinds its textures without updating it. The next real
// load could then be skipped, and the draw used whatever texture was bound before (the town-tree
// icon, the pointer hand or a font glyph on faces, signs, the HUD and the town map). The record is
// forgotten whenever a list starts or ends recording and whenever one is called, so the next load
// always reaches aurora.
extern "C" void AcwiiForgetBoundTextures() {
    std::lock_guard<std::mutex> guard(g_texObjMutex);
    for (auto& bound : g_boundTexMaps) bound = BoundTexInfo{};
}
