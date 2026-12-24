// What a build described by its likeness to a known one (region_match.hpp) can do without. A library place that
// isn't found in it stops the build, unless it is written here: then the build goes on, says so, and what
// happens if the routine is called after all is chosen here too. Everything not in the list is needed: the
// start, threads, interrupts, the disc, the picture, the controllers, the sound, and the card's calls that
// every save makes.
//
// The reasons are read from the four games' code. `uncalled`: in the games named, no code that is lifted calls it
// or holds its address, only the libraries the runtime replaces; qilin_region_test checks that with the discs.
// Another region's code may differ there, so such a routine stops the program if it is called.
#pragma once

#include <string_view>

#include "builds.hpp"

namespace qilin::region {

struct MayMiss {
    std::string_view name;
    Unfound::Then then;
    bool uncalled;
    std::string_view games;  // where that is so, by the known build's disc ID; empty: in all that have it
    std::string_view why;
};

inline constexpr auto kStops = Unfound::Then::stops;
inline constexpr auto kSave = Unfound::Then::before_save;
inline constexpr auto kLifted = Unfound::Then::lifted;
inline constexpr std::string_view kMonkeyBalls = "GMBE8P GM2E8P", kFZeros = "GFZE01 GFZJ8P";

inline constexpr MayMiss kMayMiss[] = {
    // ---- the card. A save is several calls: with one of these missing none that writes is begun ----
    {"CARDCancel", kSave, false, "", "breaks off a read or a write under way"},
    {"CARDFastOpen", kSave, false, "", "opens a file by its number; the saves are opened by name"},
    {"CARDDelete", kSave, false, "", "deletes a file"},
    {"CARDDeleteAsync", kSave, false, "", "deletes a file"},
    {"CARDFastDeleteAsync", kSave, false, "", "deletes a file by its number"},
    {"CARDRename", kSave, false, "", "gives a file another name"},
    {"CARDRenameAsync", kSave, false, "", "gives a file another name"},
    {"CARDSetAttributes", kSave, false, "", "a file's permissions"},
    {"CARDSetAttributesAsync", kSave, false, "", "a file's permissions"},
    {"CARDFormatAsync", kStops, false, "", "formats a card, asked of the player only for one that can't be read; a single call"},
    {"__CARDFormatRegionAsync", kStops, true, "", "CARDFormatAsync's own"},
    {"CARDCheckExAsync", kStops, true, "", "CARDCheckAsync's own"},
    {"CARDCreate", kSave, true, "GFZE01", "the waiting form; this game calls CARDCreateAsync"},
    {"CARDRead", kSave, true, "GFZE01", "the waiting form; this game calls CARDReadAsync"},
    {"CARDWrite", kSave, true, "GFZE01", "the waiting form; this game calls CARDWriteAsync"},
    {"CARDSetStatus", kSave, true, "GFZE01", "the waiting form; this game calls CARDSetStatusAsync"},
    // ---- the disc ----
    {"DVDCancel", kStops, true, "GM2E8P", "the waiting form of breaking off a read"},
    {"DVDCancelAsync", kStops, true, "GMBE8P", "DVDCancel's own"},
    {"DVDCancelStreamAsync", kStops, true, kFZeros, "ends a hardware disc stream, which these games haven't"},
    {"DVDCheckDisk", kStops, true, "GMBE8P GFZE01 GFZJ8P", "OSResetSystem's own: is the disc still in"},
    {"DVDGetCurrentDiskID", kStops, true, "GMBE8P", "the card library's own"},
    {"DVDGetCurrentDir", kStops, true, "", "the error message of a file that isn't there"},
    {"DVDInquiryAsync", kStops, true, "", "the drive's model, asked by DVDInit"},
    {"DVDPrepareStreamAbsAsync", kStops, true, "", "DVDPrepareStreamAsync's own"},
    {"DVDReadAbsAsyncPrio", kStops, true, "GMBE8P GM2E8P GFZE01", "DVDReadAsyncPrio's own"},
    {"DVDReadAbsAsyncForBS", kStops, true, "", "the start-up program's read of a disc"},
    {"DVDReadDiskID", kStops, true, "", "the start-up program's read of a disc"},
    {"DVDReset", kStops, true, "", "restarts the drive, after a reset or an error"},
    {"DVDResume", kStops, true, "", "goes on after OSResetSystem's pause"},
    {"DVDSetAutoInvalidation", kStops, true, "", "DVDInit's own"},
    // ---- the OS ----
    {"OSPanic", kStops, false, "", "ends the program with a message, as its absence does"},
    {"PPCHalt", kStops, false, "", "ends the program: after exit() and OSPanic"},
    {"DBPrintf", kStops, true, "", "the debugger's messages"},
    {"ReadUARTN", kStops, true, "", "the debugging serial port's input"},
    {"__read_console", kStops, false, "", "a keyboard's input, from a debugger: the games read none"},
    {"DCEnable", kStops, true, "", "OSInit's own: the cache is on"},
    {"ICEnable", kStops, true, "", "OSInit's own: the cache is on"},
    {"ICFlashInvalidate", kStops, true, "", "OSInit's own, and before a restart"},
    {"LCDisable", kStops, true, "", "turns the locked cache off, before a restart"},
    {"OSClearStack", kStops, true, "", "fills the unused stack, to measure it"},
    {"OSCreateAlarm", kStops, true, "", "the libraries' own: the games' alarms are cleared memory, which is the same"},
    {"OSInitAlarm", kStops, true, kFZeros, "OSInit's own"},
    {"OSSetAlarm", kStops, true, "GMBE8P GM2E8P GFZE01", "the libraries' own alarms: the drive's, the serial ports'"},
    {"OSSetAbsAlarm", kStops, true, "", "the serial interface's own alarm"},
    {"OSCancelAlarm", kStops, true, "GFZJ8P", "the libraries' own alarms"},
    {"OSEnableInterrupts", kStops, true, kFZeros, "the libraries' own: these games restore what was there before"},
    {"OSEnableScheduler", kStops, true, kMonkeyBalls, "the libraries' own"},
    {"OSCancelThread", kStops, true, kMonkeyBalls, "OSResetSystem's own: ends the other threads"},
    {"OSRegisterResetFunction", kStops, true, kMonkeyBalls, "the libraries' own, as each starts"},
    {"OSGetResetButtonState", kStops, true, "GM2E8P", "OSGetResetSwitchState's own"},
    {"OSGetResetCode", kStops, true, "GM2E8P GFZJ8P", "how the console was restarted, asked by the drive's code"},
    {"OSGetConsoleType", kStops, true, kMonkeyBalls, "asked by the libraries as they start"},
    {"__OSGetDIConfig", kStops, true, "GMBE8P GFZE01", "OSGetConsoleType's own"},
    {"OSGetCurrentContext", kStops, true, "", "the libraries' own, in their interrupt handlers"},
    {"OSInitContext", kStops, true, "", "OSCreateThread's own"},
    {"OSLoadContext", kStops, true, "", "the thread switch's own"},
    {"OSSaveContext", kStops, true, "", "the thread switch's own"},
    {"OSSaveFPUContext", kStops, true, "", "the thread switch's own"},
    {"OSDumpContext", kStops, true, "", "prints the registers after a crash"},
    {"OSGetWirelessID", kStops, true, "", "the controllers' own: a WaveBird's number"},
    {"OSSetWirelessID", kStops, true, "", "the controllers' own: a WaveBird's number"},
    {"PPCMfmsr", kStops, true, "", "the libraries' own, for floating-point exceptions"},
    {"PPCMtmsr", kStops, true, "", "the libraries' own, for floating-point exceptions"},
    {"PPCMffpscr", kStops, true, "", "the libraries' own, for floating-point exceptions"},
    {"PPCMtfpscr", kStops, true, "", "the libraries' own, for floating-point exceptions"},
    {"PPCMtdec", kStops, true, "", "the alarms' own: the decrementer"},
    {"PPCMtmmcr0", kStops, true, "GFZJ8P", "OSReset's own: the performance counters"},
    {"PPCMtmmcr1", kStops, true, "GFZJ8P", "OSReset's own: the performance counters"},
    {"PPCMtpmc1", kStops, true, "GFZJ8P", "OSReset's own: the performance counters"},
    {"PPCMtpmc2", kStops, true, "GFZJ8P", "OSReset's own: the performance counters"},
    {"PPCMtpmc3", kStops, true, "GFZJ8P", "OSReset's own: the performance counters"},
    {"PPCMtpmc4", kStops, true, "GFZJ8P", "OSReset's own: the performance counters"},
    {"__OSGetInterruptHandler", kStops, true, "", "the libraries' own"},
    {"__OSMaskInterrupts", kStops, true, "", "the libraries' own"},
    {"__OSGetSystemTime", kStops, true, "", "the libraries' own clock"},
    {"__OSReschedule", kStops, true, "", "the thread switch's own"},
    {"__OSInitSram", kStops, true, "", "OSInit's own"},
    {"__OSLockSram", kStops, true, "", "the settings' own: the calls the games make are replaced whole"},
    {"__OSLockSramEx", kStops, true, "", "the settings' own: the calls the games make are replaced whole"},
    {"__OSUnlockSram", kStops, true, "", "the settings' own: the calls the games make are replaced whole"},
    {"__OSUnlockSramEx", kStops, true, "", "the settings' own: the calls the games make are replaced whole"},
    {"__OSSyncSram", kStops, true, "", "the settings' own: the calls the games make are replaced whole"},
    // ---- the serial ports, the controllers, the picture ----
    {"EXIAttach", kStops, true, "", "the card library's own"},
    {"EXIDetach", kStops, true, "", "the card library's own"},
    {"EXIGetState", kStops, true, "", "the card library's own"},
    {"EXIProbe", kStops, true, "", "the card library's own"},
    {"EXIProbeEx", kStops, true, "", "the card library's own"},
    {"EXIGetID", kStops, true, "GMBE8P GM2E8P GFZE01", "the card library's own"},
    {"EXISetExiCallback", kStops, true, "GMBE8P GM2E8P GFZE01", "the card library's own"},
    {"EXIImmEx", kStops, true, "GM2E8P", "the libraries' own transfers"},
    {"PADSetSpec", kStops, true, "", "PADInit's own"},
    {"SIBusy", kStops, true, "", "SITransfer's own"},
    {"SIDisablePolling", kStops, true, "", "the PAD library's own"},
    {"SIEnablePolling", kStops, true, "", "the PAD library's own"},
    {"SIGetResponse", kStops, true, "", "the PAD library's own"},
    {"SIGetStatus", kStops, true, "", "the PAD library's own"},
    {"SIGetType", kStops, true, "", "the PAD library's own"},
    {"SIGetTypeAsync", kStops, true, "", "the PAD library's own"},
    {"SIRefreshSamplingRate", kStops, true, "", "VIConfigure's own"},
    {"SIRegisterPollingHandler", kStops, true, "", "the PAD library's own"},
    {"SISetCommand", kStops, true, "", "the PAD library's own"},
    {"SISetSamplingRate", kStops, true, "", "the PAD library's own"},
    {"SISetXY", kStops, true, "", "SISetSamplingRate's own"},
    {"SITransferCommands", kStops, true, "", "the PAD library's own"},
    {"SIUnregisterPollingHandler", kStops, true, "", "the PAD library's own"},
    {"VIGetCurrentLine", kStops, true, "", "the serial interface's own"},
    // ---- lifted as the rest of the game is, where the runtime's own version is no more than a quicker one ----
    {"memcpy", kLifted, false, "", "copies; only a quicker version is lost"},
    {"__fill_mem", kLifted, false, "", "fills; only a quicker version is lost"},
    {"strncmp", kLifted, false, "", "compares; only a quicker version is lost"},
    {"strlen", kLifted, false, "", "counts; only a quicker version is lost"},
    {"OSTicksToCalendarTime", kLifted, false, "", "only computes, from what it is given"},
    {"OSInitThreadQueue", kLifted, false, "", "clears the two words it is given"},
    {"OSGetStackPointer", kLifted, false, "", "gives r1, which is the same in lifted code"},
    {"DCFlushRangeNoSync", kLifted, false, "", "a cache hint: memory is whole here at any time"},
    {"DCStoreRangeNoSync", kLifted, false, "", "a cache hint: memory is whole here at any time"},
    {"ICInvalidateRange", kLifted, false, "", "a cache hint: memory is whole here at any time"},
    {"OSGetArenaLo", kLifted, false, "", "lifted in every game: only named"},
    {"OSGetArenaHi", kLifted, false, "", "lifted in every game: only named"},
    {"OSSetArenaLo", kLifted, false, "", "lifted in every game: only named"},
    {"OSSetArenaHi", kLifted, false, "", "lifted in every game: only named"},
    {"OSAllocFromArenaLo", kLifted, false, "", "lifted in every game: only named"},
    {"OSAllocFromArenaHi", kLifted, false, "", "lifted in every game: only named"},
    {"OSReport", kLifted, false, "", "lifted in every game: only named"},
    {"OSGetFontEncode", kLifted, false, "", "lifted in every game: only named"},
    {"OSSetStringTable", kLifted, false, "", "lifted in every game: only named"},
    {"PADClamp", kLifted, false, "", "lifted in every game: only named"},
    {"__AXOutInitDSP", kLifted, false, "", "lifted in every game: only named"},
    {"salInitDsp", kLifted, false, "", "lifted in every game: only named"},
    // ---- data ----
    {"__OSStartTime", kLifted, false, "", "when the game was started: read by replaced code alone"},
    {"dspSlave", kLifted, false, "", "where the DSP's program lies: only named"},
    {"dspSlaveLength", kLifted, false, "", "where the DSP's program lies: only named"},
    {"axDspSlave", kLifted, false, "", "where the DSP's program lies: only named"},
};

// The known build `game`'s place `name`, if a build like it can do without; nullptr: it is needed.
inline const MayMiss* may_miss(std::string_view name, std::string_view game) {
    for (const MayMiss& m : kMayMiss)
        if (m.name == name && (m.games.empty() || m.games.find(game) != std::string_view::npos)) return &m;
    return nullptr;
}

}  // namespace qilin::region
