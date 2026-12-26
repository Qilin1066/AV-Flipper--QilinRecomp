// GFZJ8P: SDK routines with a native replacement (flipper/src) that this game's main.dol does not contain,
// one name to a line, each established by reading the code (the linker left the routine out). A replacement whose
// place is neither in builds_gfzj8p.inc nor here stops the program with its name.
// Each line: "PlaceName",
// OSCache.c, OSResetSW.c, OSRtc.c: every function between the first and last is accounted for, and these aren't there.
"DCStoreRangeNoSync",
"DCZeroRange",
"LCStoreData",
"OSGetResetButtonState",
"OSGetResetSwitchState",
"OSSetSoundMode",
"OSGetProgressiveMode",
"OSGetGbsMode",
"OSSetGbsMode",
// OSMemory.c, OSContext.c, PPCArch.c.
"OSProtectRange",
"OSFillFPUContext",
"PPCMfpmc1",
"PPCMfpmc2",
"PPCMfpmc3",
"PPCMfpmc4",
// OSMessage.c, OSThread.c, OSAlarm.c.
"OSJamMessage",
"OSYieldThread",
"OSDetachThread",
"OSSetAbsAlarm",
"OSSetPeriodicAlarm",
// The controls are JVS: PADInit is linked, but nothing reads a pad.
"PADRead",
"PADReset",
"PADRecalibrate",
"SIProbe",
"SIControlSteering",
"SIReadSteering",
"SIResetSteeringAsync",
"SISetSteeringSamplingCallback",
// dolphin/vi: 801997DC has VIGetDTVStatus's shape, but it is ARGetDMAStatus.
"VIGetDTVStatus",
"VIGetNextFrameBuffer",
"VIGetCurrentFrameBuffer",
// dolphin/ar, from 80199798: ARInit (801999E4) is followed by __ARHandler and __ARChecksize, the last.
"ARGetSize",
"ARGetBaseAddress",
// dolphin/card (80207FF4 to 8020F020): every function there is named or called by another of them, and only the
// debug build's reset function (80209690) isn't called at all.
"CARDFastOpen",
"CARDFastDelete",
"CARDRename",
"CARDFormat",
"CARDCancel",
// dolphin/dvd (8019256C to 80195D08), read the same way. DVDFS.c has nothing about directories but
// DVDChangeDir (80192C1C). Of dvd.c's commands only the reads, the disc ID, DVDCancelStreamAsync (80194DD0),
// DVDInquiryAsync and the media board's (80194A88) are queued: no other stream call.
"DVDOpenDir",
"DVDReadDir",
"DVDCloseDir",
"DVDPrepareStreamAsync",
"DVDPrepareStreamAbsAsync",
"DVDStopStreamAtEndAsync",
"DVDGetStreamErrorStatusAsync",
"DVDGetStreamPlayAddrAsync",
// The console's language: PAL's SDK alone has it.
"OSGetLanguage",
"OSSetLanguage",
