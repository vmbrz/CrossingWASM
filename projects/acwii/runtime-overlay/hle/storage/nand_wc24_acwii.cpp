// City Folk: what its save needs from a Wii besides the save folder.
//
// The save itself is the real Wii save: /title/00010000/52555550/data/rvforest.dat and banner.bin
// in the NAND folder (the same files a console or Dolphin keeps). Two things around it:
//
// 1. WiiConnect24 files. Before the first save of a new town City Folk runs a WiiConnect24 task
//    (NWC24OpenLib, its download task, wc24dl.vff). NWC24OpenLib needs the configuration, friend
//    lists, download list and mailboxes every Wii has in /shared2/wc24 (the System Menu writes
//    them at first setup, used or not); without them it fails and the save stops with "Could not
//    access the Wii system memory". They are written once when missing, as a console that never
//    set WiiConnect24 up. Layouts from the City Folk PC port (src/recomp/sysconf.cpp, NAND.md).
// 2. The save's network step. Every save runs one more WiiConnect24 job that tries to reach
//    Nintendo's (long gone) servers: SOStartupEx would retry the missing network for 60 s and the
//    save would wait for it. It answers at once with SO_ETIMEDOUT, the library's own result when
//    no network answers; NHTTPStartup fails as without a network. The save then completes.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "hle_stubs.h"
#include "nand_internal.h"

namespace {
void PutBe32(std::vector<uint8_t>& b, size_t o, uint32_t v) {
    b[o] = static_cast<uint8_t>(v >> 24);
    b[o + 1] = static_cast<uint8_t>(v >> 16);
    b[o + 2] = static_cast<uint8_t>(v >> 8);
    b[o + 3] = static_cast<uint8_t>(v);
}
void PutBe16(std::vector<uint8_t>& b, size_t o, uint16_t v) {
    b[o] = static_cast<uint8_t>(v >> 8);
    b[o + 1] = static_cast<uint8_t>(v);
}
void PutStr(std::vector<uint8_t>& b, size_t o, const char* s) { std::memcpy(b.data() + o, s, std::strlen(s)); }

std::vector<uint8_t> Header(const char* magic, uint32_t version, uint32_t word8, size_t size) {
    std::vector<uint8_t> b(size, 0);
    PutStr(b, 0, magic);
    PutBe32(b, 4, version);
    PutBe32(b, 8, word8);
    return b;
}

std::vector<uint8_t> Config() {  // nwc24msg.cfg / .cbk: no user id yet, the standard servers
    std::vector<uint8_t> b(0x400, 0);
    PutStr(b, 0x00, "WcCf");
    PutBe32(b, 0x04, 8);
    PutStr(b, 0x18, "@wii.com");
    static const char* const kUrls[5] = {
        "https://amw.wc24.wii.com/cgi-bin/account.cgi", "http://rcw.wc24.wii.com/cgi-bin/check.cgi",
        "http://mtw.wc24.wii.com/cgi-bin/receive.cgi", "http://mtw.wc24.wii.com/cgi-bin/delete.cgi",
        "http://mtw.wc24.wii.com/cgi-bin/send.cgi"};
    for (int i = 0; i < 5; ++i) PutStr(b, 0x9C + 0x80 * static_cast<size_t>(i), kUrls[i]);
    uint32_t sum = 0;
    for (size_t o = 0; o < 0x3FC; o += 4) {
        sum += static_cast<uint32_t>(b[o]) << 24 | static_cast<uint32_t>(b[o + 1]) << 16 |
               static_cast<uint32_t>(b[o + 2]) << 8 | b[o + 3];
    }
    PutBe32(b, 0x3FC, sum);
    return b;
}

std::vector<uint8_t> DownloadList() {  // 0x800 header + 120 task records of 0x200
    std::vector<uint8_t> b = Header("WcDl", 1, 0, 63488);
    PutBe16(b, 0x10, 0x20);
    PutBe16(b, 0x12, 8);
    PutBe16(b, 0x14, 120);
    return b;
}

std::vector<uint8_t> MailboxControl(uint32_t size, uint32_t mailboxSize) {  // free slots chained via +0x0C
    std::vector<uint8_t> b = Header("WcTf", 4, 0, size);
    const uint32_t slots = size / 0x80 - 1;
    PutBe32(b, 0x0C, slots);
    PutBe32(b, 0x14, size);
    PutBe32(b, 0x18, 1);
    PutBe32(b, 0x1C, 0x80);
    PutBe32(b, 0x24, mailboxSize);
    std::memset(b.data() + 0x58, '0', 31);
    for (uint32_t i = 1; i <= slots; ++i) PutBe32(b, size_t{0x80} * i + 0x0C, i < slots ? 0x80 * (i + 1) : 0);
    return b;
}

std::vector<uint8_t> Mailbox(uint32_t volumeSize, bool fat16) {  // empty VFF volume header
    std::vector<uint8_t> b(0x30, 0);
    PutStr(b, 0, "VFF ");
    PutBe16(b, 4, 0xFEFF);
    PutBe16(b, 6, 0x0100);
    PutBe32(b, 8, volumeSize);
    PutBe16(b, 0x0C, 0x20);
    static const uint8_t kFat[] = {0xF0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    std::memcpy(b.data() + 0x20, kFat, fat16 ? 6 : 4);
    if (!fat16) b[0x24] = 0x0F;
    return b;
}
}  // namespace

extern "C" void AcwiiPrepareWc24() {
    struct File {
        const char* path;
        std::vector<uint8_t> (*make)();
    };
    static const File kFiles[] = {
        {"/shared2/wc24/nwc24msg.cfg", &Config},
        {"/shared2/wc24/nwc24msg.cbk", &Config},
        {"/shared2/wc24/nwc24fl.bin", [] { return Header("WcFl", 2, 100, 32864); }},
        {"/shared2/wc24/nwc24fls.bin", [] { return Header("WcFs", 2, 0x150, 12800); }},
        {"/shared2/wc24/nwc24dl.bin", &DownloadList},
        {"/shared2/wc24/mbox/wc24send.ctl", [] { return MailboxControl(0x4000, 0x200000); }},
        {"/shared2/wc24/mbox/wc24recv.ctl", [] { return MailboxControl(0x8000, 0x700000); }},
        {"/shared2/wc24/mbox/wc24send.mbx", [] { return Mailbox(0x200000, false); }},
        {"/shared2/wc24/mbox/wc24recv.mbx", [] { return Mailbox(0x700000, true); }},
    };
    int made = 0;
    for (const File& f : kFiles) {
        const std::filesystem::path host = TranslateNandPath(f.path);
        if (PathExists(host)) continue;
        CreateParentDirectories(host);
        const std::vector<uint8_t> data = f.make();
        if (FILE* out = NandFopen(host, "wb")) {
            std::fwrite(data.data(), 1, data.size(), out);
            std::fclose(out);
            ++made;
        }
    }
    if (made) {
        std::fprintf(stderr, "[nand] WiiConnect24 files created in /shared2/wc24 (%d)\n", made);
    }
}

namespace {
constexpr int32_t kSoETimedOut = -76;
constexpr int32_t kNhttpFailed = -1;
}  // namespace

extern "C" int32_t SOStartupEx_acwii(int32_t /*timeoutMs*/) { return kSoETimedOut; }
PPC_NATIVE_OVERRIDE(8043C1C4, SOStartupEx_acwii, int32_t, (int32_t timeoutMs), (timeoutMs));

extern "C" int32_t NHTTPStartup_acwii(uint32_t /*alloc*/, uint32_t /*free*/, int32_t /*priority*/) { return kNhttpFailed; }
PPC_NATIVE_OVERRIDE(8041AE00, NHTTPStartup_acwii, int32_t, (uint32_t alloc, uint32_t free, int32_t priority), (alloc, free, priority));
