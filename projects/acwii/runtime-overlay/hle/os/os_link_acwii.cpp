// City Folk (RUUP01 rev 1) REL linking for the statically translated build.
//
// The game reads each REL from disc into a heap buffer and calls OSLink/OSLinkFixed. The
// translation was made with every module section at a fixed home in the overlay above MEM1
// (projects/acwii/link_rels.py), so linking here means: copy each section of the freshly loaded
// buffer to its home (fresh .data on every link), zero BSS, apply the relocations against the
// homes, then leave the module header the way the SDK's OSLink does (absolute section, import
// and entry-point addresses, module list at 0x800030C8/CC), because the game reads it afterwards
// to call the prolog.
//
// Relocations into a module that is not linked yet resolve straight to its home instead of to
// the unresolved handler; its code is translated either way.

#include <cstdint>
#include <cstring>

#include "hle_stubs.h"
#include "memory.h"
#include "runtime_log.h"

namespace {

struct AcRelModule {
    uint32_t id;
    uint32_t firstSection;
    uint32_t sectionCount;
};

#include "acwii_rel_layout.inc"

constexpr uint32_t kModuleListHead = 0x800030C8u;
constexpr uint32_t kModuleListTail = 0x800030CCu;

// REL v3 header fields (offsets into the module buffer).
constexpr uint32_t kId = 0x00, kNext = 0x04, kPrev = 0x08, kNumSections = 0x0C, kSectionInfo = 0x10,
                   kImpOffset = 0x28, kImpSize = 0x2C, kPrologSection = 0x30, kEpilogSection = 0x31,
                   kUnresolvedSection = 0x32, kBssSection = 0x33, kProlog = 0x34, kEpilog = 0x38,
                   kUnresolved = 0x3C;

constexpr uint8_t R_PPC_ADDR32 = 1, R_PPC_ADDR16_LO = 4, R_PPC_ADDR16_HA = 6, R_PPC_REL24 = 10,
                  R_RVL_NONE = 201, R_RVL_SECT = 202, R_RVL_STOP = 203;

const AcRelModule* FindModule(uint32_t id) {
    for (const AcRelModule& m : kAcRelModules) {
        if (m.id == id) return &m;
    }
    return nullptr;
}

uint32_t Home(const AcRelModule& m, uint32_t section) {
    return section < m.sectionCount ? kAcRelSectionHomes[m.firstSection + section] : 0;
}

// Header offsets are file-relative until linked; a re-link of the same buffer sees absolute ones.
uint32_t InBuffer(uint32_t info, uint32_t value) { return value >= 0x80000000u ? value : info + value; }

bool ApplyRelocations(uint32_t info, const AcRelModule& self) {
    const uint32_t imp = InBuffer(info, Memory::Read32(info + kImpOffset));
    const uint32_t impEnd = imp + Memory::Read32(info + kImpSize);
    for (uint32_t entry = imp; entry < impEnd; entry += 8) {
        const uint32_t moduleId = Memory::Read32(entry);
        const AcRelModule* src = moduleId ? FindModule(moduleId) : nullptr;
        if (moduleId && !src) {
            RT_LOGF(RT_TAG_OS, "acwii OSLink: module %u imports unknown module %u\n", self.id, moduleId);
            return false;
        }
        uint32_t cur = InBuffer(info, Memory::Read32(entry + 4));
        uint32_t site = 0;
        for (;; cur += 8) {
            const uint16_t delta = Memory::Read16(cur);
            const uint8_t type = Memory::Read8(cur + 2);
            const uint8_t symSection = Memory::Read8(cur + 3);
            const uint32_t addend = Memory::Read32(cur + 4);
            if (type == R_RVL_STOP) break;
            if (type == R_RVL_SECT) {
                site = Home(self, symSection);
                continue;
            }
            site += delta;
            if (type == R_RVL_NONE) continue;
            const uint32_t target = moduleId ? Home(*src, symSection) + addend : addend;
            switch (type) {
            case R_PPC_ADDR32: Memory::Write32(site, target); break;
            case R_PPC_ADDR16_LO: Memory::Write16(site, static_cast<uint16_t>(target)); break;
            case R_PPC_ADDR16_HA: Memory::Write16(site, static_cast<uint16_t>((target + 0x8000u) >> 16)); break;
            case R_PPC_REL24:
                Memory::Write32(site, (Memory::Read32(site) & 0xFC000003u) | ((target - site) & 0x03FFFFFCu));
                break;
            default:
                RT_LOGF(RT_TAG_OS, "acwii OSLink: module %u relocation type %u unsupported\n", self.id, type);
                return false;
            }
        }
    }
    return true;
}

uint32_t Link(uint32_t info, uint32_t bss, bool fixed) {
    (void)bss;  // BSS lives at the module's fixed home, not in the game's buffer
    const uint32_t id = Memory::Read32(info + kId);
    const AcRelModule* m = FindModule(id);
    const uint32_t numSections = Memory::Read32(info + kNumSections);
    if (!m || numSections != m->sectionCount) {
        RT_LOGF(RT_TAG_OS, "acwii OSLink%s: module %u is not in the linked layout\n", fixed ? "Fixed" : "", id);
        return 0;
    }

    const uint32_t sections = InBuffer(info, Memory::Read32(info + kSectionInfo));
    uint8_t bssSection = 0;
    for (uint32_t i = 0; i < numSections; ++i) {
        const uint32_t offset = Memory::Read32(sections + i * 8);
        const uint32_t size = Memory::Read32(sections + i * 8 + 4);
        const uint32_t home = Home(*m, i);
        if (size == 0 || home == 0) continue;
        if (offset == 0) {
            std::memset(Memory::GetPointer(home, size), 0, size);
            bssSection = static_cast<uint8_t>(i);
        } else {
            std::memcpy(Memory::GetPointer(home, size), Memory::GetPointer(InBuffer(info, offset & ~1u), size), size);
        }
    }
    if (!ApplyRelocations(info, *m)) return 0;

    // Leave the header as the SDK's OSLink does.
    for (uint32_t i = 0; i < numSections; ++i) {
        const uint32_t offset = Memory::Read32(sections + i * 8);
        const uint32_t home = Home(*m, i);
        if (home) Memory::Write32(sections + i * 8, home | (offset & 1u));
    }
    Memory::Write32(info + kSectionInfo, sections);
    const uint32_t imp = InBuffer(info, Memory::Read32(info + kImpOffset));
    Memory::Write32(info + kImpOffset, imp);
    for (uint32_t e = imp; e < imp + Memory::Read32(info + kImpSize); e += 8) {
        Memory::Write32(e + 4, InBuffer(info, Memory::Read32(e + 4)));
    }
    Memory::Write8(info + kBssSection, bssSection);
    const struct { uint32_t sectionField, valueField; } entries[] = {
        {kPrologSection, kProlog}, {kEpilogSection, kEpilog}, {kUnresolvedSection, kUnresolved}};
    for (const auto& e : entries) {
        const uint8_t s = Memory::Read8(info + e.sectionField);
        const uint32_t v = Memory::Read32(info + e.valueField);
        if (s && v < 0x80000000u) Memory::Write32(info + e.valueField, Home(*m, s) + v);
    }

    const uint32_t tail = Memory::Read32(kModuleListTail);
    Memory::Write32(info + kNext, 0);
    Memory::Write32(info + kPrev, tail);
    Memory::Write32(tail ? tail + kNext : kModuleListHead, info);
    Memory::Write32(kModuleListTail, info);
    RT_LOGF(RT_TAG_OS, "acwii OSLink%s: linked module %u\n", fixed ? "Fixed" : "", id);
    return 1;
}

}  // namespace

extern "C" uint32_t OSLink_acwii(uint32_t info, uint32_t bss) { return Link(info, bss, false); }
extern "C" uint32_t OSLinkFixed_acwii(uint32_t info, uint32_t bss) { return Link(info, bss, true); }

// The module's code stays translated and its sections stay at their homes; unlinking only takes
// the module out of the OS list, like the SDK's OSUnlink.
extern "C" uint32_t OSUnlink_acwii(uint32_t info) {
    const uint32_t next = Memory::Read32(info + kNext);
    const uint32_t prev = Memory::Read32(info + kPrev);
    Memory::Write32(next ? next + kPrev : kModuleListTail, prev);
    Memory::Write32(prev ? prev + kNext : kModuleListHead, next);
    return 1;
}

PPC_NATIVE_OVERRIDE(803815E0, OSLink_acwii, uint32_t, (uint32_t info, uint32_t bss), (info, bss));
PPC_NATIVE_OVERRIDE(803815E8, OSLinkFixed_acwii, uint32_t, (uint32_t info, uint32_t bss), (info, bss));
PPC_NATIVE_OVERRIDE(80381848, OSUnlink_acwii, uint32_t, (uint32_t info), (info));
