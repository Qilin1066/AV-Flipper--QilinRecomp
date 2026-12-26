// GM2E8P: SDK routines with a native replacement (flipper/src) that this game's main.dol does not contain,
// one name to a line, each established by reading the code (the linker left the routine out). A replacement whose
// place is neither in builds_gm2e8p.inc nor here stops the program with its name.
// OSVersion.c is newer than this SDK; OSInit prints the banner itself.
"OSRegisterVersion",
// no FPSCR-enable word: OSSetErrorHandler only stores the handler, and OSCreateThread leaves the FPU state to OSInitContext.
"__OSFpscrEnableBits",
// between OSLink.c and OSReboot.c there are only OSMemory.c's functions and __OSUnlockAllMutex: no message queues,
// mutexes or semaphores. Nothing locks a mutex, so OSExitThread's __OSUnlockAllMutex finds none.
"OSInitMessageQueue",
"OSSendMessage",
"OSReceiveMessage",
"OSJamMessage",
"OSInitMutex",
"OSLockMutex",
"OSUnlockMutex",
"OSInitSemaphore",
"OSWaitSemaphore",
"OSTryWaitSemaphore",
"OSSignalSemaphore",
// OSThread.c has only the functions in the table.
"OSIsThreadTerminated",
"OSYieldThread",
"OSDetachThread",
// OSAlarm.c: relative and periodic alarms only.
"OSSetAbsAlarm",
// only the simulated size (800000F0) is read.
"OSGetPhysicalMemSize",
// OSMemory.c: the setup and its handlers only.
"OSProtectRange",
// OSReset.c: no reboot save region.
"OSGetSaveRegion",
"OSSetSaveRegion",
// OSRtc.c: sound, progressive and wireless IDs only (NTSC, no GBS).
"OSGetGbsMode",
"OSSetGbsMode",
"OSGetEuRgb60Mode",
"OSSetEuRgb60Mode",
// OSLink is the old two-argument one.
"OSLinkFixed",
// OSContext.c, OSCache.c, PPCArch.c: left out by the linker.
"OSFillFPUContext",
"DCZeroRange",
"LCStoreData",
"PPCMfpmc2",
// dvdfs.c: DVDCloseDir is followed by DVDPrepareStreamAsync, then DVDInit.
"DVDGetTransferredSize",
// vi.c: __VIRetraceHandler is followed by getTiming (no callback setters), VISetBlack by VIGetRetraceCount and VIGetCurrentLine.
"VISetPreRetraceCallback",
"VISetPostRetraceCallback",
"VIGetNextFrameBuffer",
"VIGetCurrentFrameBuffer",
"VIGetNextField",
// SIBios.c ends with SIGetTypeAsync; no steering wheel library.
"SIProbe",
"SIResetSteeringAsync",
"SIReadSteering",
"SISetSteeringSamplingCallback",
"SIControlSteering",
// ar.c: the game uses the ARAM from ARGetBaseAddress itself.
"ARAlloc",
"ARFree",
// the card library: asynchronous calls only; CARDOpen.c has CARDOpen and __CARDIsOpened, and the game never closes a file.
"CARDClose",
"CARDFastOpen",
"CARDCheck",
"CARDMount",
"CARDFormat",
"CARDCreate",
"CARDRead",
"CARDWrite",
"CARDFastDelete",
"CARDDelete",
"CARDSetStatus",
"CARDRename",
// Every function of the card library (800223B4-80028B68) was looked at: CARDWriteAsync is followed by the delete
// calls (no CARDCancel), CARDSetStatusAsync by CARDRenameAsync and CARDGetSerialNo (no attribute calls);
// 80023290 is CARDInit's own __CARDSetDiskID, for both slots, not the public call; no font code is kept.
"CARDCancel",
"CARDSetAttributes",
"CARDSetAttributesAsync",
"CARDSetDiskID",
"CARDGetDiskID",
"__CARDGetFontEncode",
"__CARDSetFontEncode",
// the sound library is MusyX (its microcode is dspSlave, at 80114940); no AX.
"__AXOutInitDSP",
"axDspSlave",
// mtx.c: only C_MTXFrustum, C_MTXPerspective and C_MTXOrtho.
"C_MTXLightPerspective",
// The console's language: PAL's SDK alone has it.
"OSGetLanguage",
"OSSetLanguage",
