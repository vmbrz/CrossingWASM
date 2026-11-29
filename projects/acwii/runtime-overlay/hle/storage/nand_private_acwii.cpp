// City Folk: the synchronous NANDPrivate* calls use the runtime's NAND, like their public twins.
//
// The runtime replaces NANDOpen/NANDCreate/NANDDelete/NANDGetStatus and the async private calls
// (nand_api.cpp, nand_async.cpp), but Mario Kart never called the sync private ones, so in City
// Folk they ran as translated code: nandOpen -> ISFS_Open, which never reaches the runtime's file
// system and fails. WiiConnect24 opens all its files this way (NWC24iFOpenNand ->
// NANDPrivateOpen), so NWC24OpenLib failed with NWC24_ERR_FILE_OPEN (-16) and the first save of
// a new town, which runs a WiiConnect24 step first, stopped with "Could not access the Wii
// system memory". A private call only differs in being allowed outside the title's folder,
// which the runtime's NAND does not restrict.

#include <cstdint>
#include <cstdio>

#include "hle_stubs.h"
#include "memory.h"
#include "nand_internal.h"

extern "C" int32_t NANDOpen_HLE(uint32_t pathPtr, uint32_t fileInfoPtr, uint32_t mode);
extern "C" int32_t NANDCreate_HLE(uint32_t pathPtr, uint32_t perm, uint32_t attr);
extern "C" int32_t NANDDelete_HLE(uint32_t pathPtr);
extern "C" int32_t NANDGetStatus_HLE(uint32_t pathPtr, uint32_t outStatusPtr);

extern "C" int32_t NANDPrivateOpen_acwii(uint32_t pathPtr, uint32_t fileInfoPtr, uint32_t mode) {
    return NANDOpen_HLE(pathPtr, fileInfoPtr, mode);
}
PPC_NATIVE_OVERRIDE(803A8B70, NANDPrivateOpen_acwii, int32_t, (uint32_t pathPtr, uint32_t fileInfoPtr, uint32_t mode),
                    (pathPtr, fileInfoPtr, mode));

extern "C" int32_t NANDPrivateCreate_acwii(uint32_t pathPtr, uint32_t perm, uint32_t attr) {
    return NANDCreate_HLE(pathPtr, perm, attr);
}
PPC_NATIVE_OVERRIDE(803A797C, NANDPrivateCreate_acwii, int32_t, (uint32_t pathPtr, uint32_t perm, uint32_t attr),
                    (pathPtr, perm, attr));

extern "C" int32_t NANDPrivateDelete_acwii(uint32_t pathPtr) { return NANDDelete_HLE(pathPtr); }
PPC_NATIVE_OVERRIDE(803A7B18, NANDPrivateDelete_acwii, int32_t, (uint32_t pathPtr), (pathPtr));

extern "C" int32_t NANDPrivateGetStatus_acwii(uint32_t pathPtr, uint32_t outStatusPtr) {
    return NANDGetStatus_HLE(pathPtr, outStatusPtr);
}
PPC_NATIVE_OVERRIDE(803A872C, NANDPrivateGetStatus_acwii, int32_t, (uint32_t pathPtr, uint32_t outStatusPtr),
                    (pathPtr, outStatusPtr));

// NANDPrivateSetStatus (unnamed in the symbol table; nandSetStatus -> ISFS_SetAttr). Its one
// caller, NWC24CreateVF, sets wc24dl.vff's permissions after creating it. The runtime's NAND keeps
// no Wii permission bits, so this succeeds for any existing file.
extern "C" int32_t NANDPrivateSetStatus_acwii(uint32_t pathPtr, uint32_t statusPtr) {
    (void)statusPtr;
    const char* path = pathPtr ? reinterpret_cast<const char*>(Memory::GetPointer(pathPtr)) : nullptr;
    if (!path) return NAND_RESULT_INVALID;
    return PathExists(TranslateNandPath(path)) ? NAND_RESULT_OK : NAND_RESULT_NOEXISTS;
}
PPC_NATIVE_OVERRIDE(803A895C, NANDPrivateSetStatus_acwii, int32_t, (uint32_t pathPtr, uint32_t statusPtr),
                    (pathPtr, statusPtr));

// 0x803A8294 returns the second word of the file stats, the position (the game uses it as a
// "tell"); the length is 0x803A820C, where sdk_addresses.tsv puts NANDGetLength_HLE. The symbol
// table names them NANDGetLength and NANDMove, which put the length hook here and left WiiConnect24's
// NWC24FGetLength (and so NWC24OpenLib) failing with -21.
extern "C" int32_t NANDTell_acwii(uint32_t fileInfoPtr, uint32_t outPositionPtr) {
    if (!fileInfoPtr || !outPositionPtr) return NAND_RESULT_INVALID;
    FileHandle* handle = GetHandle(static_cast<int32_t>(Memory::Read32(fileInfoPtr)));
    if (!handle || !handle->file) return NAND_RESULT_INVALID;
    const long position = std::ftell(handle->file);
    if (position < 0) return NAND_RESULT_UNKNOWN;
    Memory::Write32(outPositionPtr, static_cast<uint32_t>(position));
    return NAND_RESULT_OK;
}
PPC_NATIVE_OVERRIDE(803A8294, NANDTell_acwii, int32_t, (uint32_t fileInfoPtr, uint32_t outPositionPtr),
                    (fileInfoPtr, outPositionPtr));
