// GFZE01: SDK routines with a native replacement (flipper/src) that this game's main.dol does not contain,
// one name to a line, each established by reading the code (the linker left the routine out). A replacement whose
// place is neither in builds_gfze01.inc nor here stops the program with its name.
// Each line: "PlaceName",
// Between DCFlushRangeNoSync (8000B6B4) and ICInvalidateRange (8000B6E0) there is no other cache routine.
"DCStoreRangeNoSync",
"DCZeroRange",
// The locked cache's routines are LCEnable, LCDisable, LCLoadBlocks, LCStoreBlocks and LCQueueWait only.
"LCStoreData",
// OSRtc.c ends with OSSetWirelessID (80010010); of the sound mode only the getter is linked.
"OSSetSoundMode",
"OSGetGbsMode",
"OSSetGbsMode",
// An NTSC SDK: progressive scan's pair (8000FE78, 8000FEE8) in place of these.
"OSGetEuRgb60Mode",
"OSSetEuRgb60Mode",
// Neither OSMessage.c nor OSMutex.c's calls: OSExitThread's __OSUnlockAllMutex (8000EA84) is all there is.
"OSInitMessageQueue",
"OSSendMessage",
"OSReceiveMessage",
"OSJamMessage",
"OSInitMutex",
"OSLockMutex",
"OSUnlockMutex",
// Nor OSSemaphore.c: no caller of OSSleepThread or OSWakeupThread is one of its calls.
"OSInitSemaphore",
"OSWaitSemaphore",
"OSTryWaitSemaphore",
"OSSignalSemaphore",
// OSAlarm.c has OSSetAlarm (8000AE94) and OSSetPeriodicAlarm (8000AEFC), and nothing between them.
"OSSetAbsAlarm",
// OSThread.c without these (80010144 to 8001140C read through).
"OSYieldThread",
"OSDetachThread",
// The memory protection's interrupt set-up is linked (8000E96C), the call is not.
"OSProtectRange",
"VIGetNextFrameBuffer",
"VIGetCurrentFrameBuffer",
"ARGetSize",
"ARGetBaseAddress",
"CARDFormat",
"CARDFastOpen",
"CARDFastDelete",
"CARDCancel",
// CARDSetAttributesAsync (80030754) is the card library's last function.
"CARDSetAttributes",
// DVDFS.c goes from DVDReadPrio (800175C0) to DVDGetTransferredSize (800176FC): no directories, no streams.
"DVDOpenDir",
"DVDReadDir",
"DVDCloseDir",
"DVDPrepareStreamAsync",
// Of dvd.c's commands (80019354 to 80019760) only read, read for the boot, read disc ID, cancel stream (7) and
// inquiry are linked.
"DVDPrepareStreamAbsAsync",
"DVDStopStreamAtEndAsync",
"DVDGetStreamErrorStatusAsync",
"DVDGetStreamPlayAddrAsync",
// The console's language: PAL's SDK alone has it.
"OSGetLanguage",
"OSSetLanguage",
