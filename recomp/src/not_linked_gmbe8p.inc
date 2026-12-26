// GMBE8P: SDK routines with a native replacement (flipper/src) that this game's main.dol does not contain,
// one name to a line, each established by reading the code (the linker left the routine out). A replacement whose
// place is neither in builds_gmbe8p.inc nor here stops the program with its name.
// This OSInit records no start time.
"__OSStartTime",
// OSError.c without the floating-point exception handler.
"__OSFpscrEnableBits",
// The game's sound library is MusyX (its microcode is at 801EAE00); no AX.
"__AXOutInitDSP",
"axDspSlave",
// OS routines this SDK doesn't have or the linker left out: between their neighbours in OSCache, OSReset, OSRtc and
// OS.c every function is accounted for.
"OSRegisterVersion",
"DCZeroRange",
"LCDisable",
"OSGetResetCode",
"OSGetProgressiveMode",
"OSSetProgressiveMode",
"OSGetEuRgb60Mode",
"OSSetEuRgb60Mode",
"OSGetWirelessID",
"OSSetWirelessID",
"OSGetGbsMode",
"OSSetGbsMode",
// MSL's __write_console (80106B88, lifted) calls WriteUARTN itself.
"__TRK_write_console",
// dolphin/base has the accessors the performance library calls, and no others.
"PPCMfwpar",
"PPCMfpmc2",
// OSCache.c without the locked cache's DMA: only the debugger stub touches its registers.
"LCLoadBlocks",
"LCStoreBlocks",
"LCQueueWait",
// OSMemory.c is OSGetPhysicalMemSize alone; OSReboot.c has no save region.
"OSGetConsoleSimulatedMemSize",
"OSGetSaveRegion",
"OSSetSaveRegion",
// OSLink.c has OSLink and OSUnlink only.
"OSLinkFixed",
// OSMutex.c is __OSUnlockAllMutex alone (for OSCancelThread); no OSMessage.c or OSSemaphore.c.
"OSInitMutex",
"OSLockMutex",
"OSUnlockMutex",
"OSInitMessageQueue",
"OSSendMessage",
"OSReceiveMessage",
"OSJamMessage",
"OSInitSemaphore",
"OSWaitSemaphore",
"OSTryWaitSemaphore",
"OSSignalSemaphore",
// OSThread.c: the default thread is the only one.
"OSIsThreadTerminated",
"OSCreateThread",
"OSExitThread",
"OSSetThreadPriority",
"OSGetThreadPriority",
// dolphin/dvd: the game reads asynchronously only.
"DVDReadPrio",
"DVDGetTransferredSize",
"DVDGetCommandBlockStatus",
// dolphin/vi: no retrace callback, no counters.
"VISetPreRetraceCallback",
"VISetPostRetraceCallback",
"VIGetRetraceCount",
"VIGetCurrentLine",
"VIGetDTVStatus",
// dolphin/si: this SDK's PAD library asks for a pad's type with SITransfer.
"SIGetType",
"SIGetTypeAsync",
"SIProbe",
"SISetSamplingRate",
"SIRefreshSamplingRate",
// No steering wheel support: dolphin/si is SIBusy to SITransfer (800C817C-800C8AFC), nothing after it.
"SIResetSteeringAsync",
"SIReadSteering",
"SISetSteeringSamplingCallback",
"SIControlSteering",
// dolphin/ar: the game places its ARAM blocks itself.
"ARAlloc",
"ARFree",
// dolphin/card: CARDFormatAsync (800D99C0) asks the OS for the encoding itself; there is no routine that takes it.
"__CARDFormatRegionAsync",
// The routines that wait are CARDMount, CARDDelete and CARDRename only (__CARDSync, 800D6420, has no other caller).
"CARDCheck",
"CARDFormat",
"CARDCreate",
"CARDRead",
"CARDWrite",
"CARDFastDelete",
"CARDSetStatus",
// Every other function of the library is accounted for. The one that sets the disc ID (800D61B4: one pointer for
// both slots, no slot number) is CARDInit's own, not the later CARDSetDiskID.
"CARDSetAttributes",
"CARDSetAttributesAsync",
"CARDGetXferredBytes",
"CARDGetSerialNo",
"CARDSetDiskID",
"CARDGetDiskID",
"__CARDGetFontEncode",
"__CARDSetFontEncode",
// dolphin/mtx.
"C_MTXLightPerspective",
// Different code from the native fast paths' (80003350, 80106B60): lifted.
"__fill_mem",
"strlen",
// The console's language: PAL's SDK alone has it.
"OSGetLanguage",
"OSSetLanguage",
