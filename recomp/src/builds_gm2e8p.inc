// Super Monkey Ball 2 (USA), GM2E8P revision 0.
constexpr Place kGm2e8pPlaces[] = {
    // __start and what it sets up and calls. Every address here was found by reading GM2E8P's own main.dol
    // (SHA-256 06f5875c39ebfb5548ce4c069a9abb76ae41aa010650d654d990d16f495fa91f); the names are the SDK's.
    {"__start", 0x80003140u, true},
    {"__init_registers", 0x80003278u, true},
    {"__init_data", 0x80003294u, true},
    {"_rom_copy_info", 0x80005570u, false, "__init_data"},  // {rom, address, size}, size 0 ends
    {"_bss_init_info", 0x800055F4u, false, "__init_data"},  // {address, size}, size 0 ends: .bss, .sbss, .sbss2
    {"_stack_addr", 0x801A9F88u, false, "__init_registers"},
    {"_stack_end", 0x80199F84u, false, "__OSThreadInit"},  // the end of the BSS
    {"_SDA_BASE_", 0x801A0840u, false, "__init_registers"},
    {"_SDA2_BASE_", 0x801A1400u, false, "__init_registers"},
    // OSInit takes the linker's 801ABFA0, then, with BI2's debug flag below 2, (_stack_addr + 31) & ~31.
    {"__ArenaLo", 0x801A9FA0u, false, "OSInit"},
    {"DBInit", 0x80016E00u, true},
    {"OSInit", 0x8000C00Cu, true},
    {"__init_user", 0x80013A48u, true},  // the static constructors (lifted)
    {"main", 0x80006B08u, true},  // sets up, then loads and runs a module for ever (docs of the RELs: modules_gm2e8p.inc)
    {"exit", 0x8006BA64u, true},
    // What OSInit calls in libraries with replacements of their own.
    {"EXIInit", 0x800164F0u, true},
    {"SIInit", 0x800143D0u, true},
    {"DVDInit", 0x80019118u, true},
    {"__OSInitAudioSystem", 0x8000D5F4u, true},
    // OS globals (small data, r13-relative), from the code that reads them.
    {"__OSArenaLo", 0x801988F0u, false, "OSGetArenaLo"},
    {"__OSArenaHi", 0x80198C20u, false, "OSGetArenaHi"},
    {"BootInfo", 0x80198BD8u, false, "OSInit"},
    {"BI2DebugFlag", 0x80198BDCu, false, "OSInit"},
    {"__OSStartTime", 0x80198C00u, false, "OSInit"},  // 64 bits
    {"__PADSpec", 0x80198DFCu, false, "OSInit"},
    {"__OSErrorTable", 0x80145990u, false, "OSSetErrorHandler"},
    {"OSGetArenaLo", 0x8000D590u, true},
    {"OSGetArenaHi", 0x8000D588u, true},
    {"__OSThreadInit", 0x80012504u, true},
    {"DefaultThread", 0x80145E68u, false, "__OSThreadInit"},
    {"__OSInitSram", 0x80011AA8u, true},
    {"Scb", 0x80145A00u, false, "__OSInitSram"},
    // The sound library is MusyX: its microcode (dspSlave there), handed to the DSP by salInitDsp.
    {"salInitDsp", 0x80051DACu, true},
    {"dspSlave", 0x80114940u, false, "salInitDsp"},  // 0x19E0 bytes
    {"dspSlaveLength", 0x80198A68u, false, "salInitDsp"},  // 16 bits
    // The EABI runtime's and MSL's routines with native fast paths.
    {"memcpy", 0x80003494u, true},
    {"strncmp", 0x800720D8u, true},
    {"strlen", 0x800723B4u, true},
    // dolphin/db, dolphin/base, dolphin/os
    {"DBPrintf", 0x80016E9Cu, true},
    {"OSGetConsoleType", 0x8000BE80u, true},
    {"InitializeUART", 0x80016B90u, true},
    {"WriteUARTN", 0x80016C00u, true},
    {"__TRK_write_console", 0x8007D8A0u, true},
    {"__read_console", 0x8007D95Cu, true},
    {"OSPanic", 0x8000E750u, true},
    {"OSSetErrorHandler", 0x8000E87Cu, true},
    {"PPCMfmsr", 0x8000BD90u, true},
    {"PPCMtmsr", 0x8000BD98u, true},
    {"PPCSync", 0x8000BDC8u, true},
    {"PPCHalt", 0x8000BDD0u, true},
    {"PPCMtmmcr0", 0x8000BDE4u, true},
    {"PPCMtmmcr1", 0x8000BDECu, true},
    {"PPCMfpmc1", 0x8000BDF4u, true},
    {"PPCMtpmc1", 0x8000BDFCu, true},
    {"PPCMtpmc2", 0x8000BE04u, true},
    {"PPCMfpmc3", 0x8000BE0Cu, true},
    {"PPCMtpmc3", 0x8000BE14u, true},
    {"PPCMfpmc4", 0x8000BE1Cu, true},
    {"PPCMtpmc4", 0x8000BE24u, true},
    {"PPCMfhid2", 0x8000BE2Cu, true},
    {"PPCMthid2", 0x8000BE34u, true},
    {"PPCMfwpar", 0x8000BE3Cu, true},
    {"PPCMtwpar", 0x8000BE48u, true},
    {"OSDisableInterrupts", 0x8000FC3Cu, true},
    {"OSEnableInterrupts", 0x8000FC50u, true},
    {"OSRestoreInterrupts", 0x8000FC64u, true},
    {"__OSSetInterruptHandler", 0x8000FC88u, true},
    {"__OSGetInterruptHandler", 0x8000FCA4u, true},
    {"__OSMaskInterrupts", 0x80010004u, true},
    {"__OSUnmaskInterrupts", 0x8001008Cu, true},
    {"DCEnable", 0x8000D888u, true},
    {"DCInvalidateRange", 0x8000D89Cu, true},
    {"DCFlushRange", 0x8000D8CCu, true},
    {"DCStoreRange", 0x8000D900u, true},
    {"DCFlushRangeNoSync", 0x8000D934u, true},
    {"DCStoreRangeNoSync", 0x8000D964u, true},
    {"ICInvalidateRange", 0x8000D994u, true},
    {"ICFlashInvalidate", 0x8000D9CCu, true},
    {"ICEnable", 0x8000D9DCu, true},
    {"LCEnable", 0x8000DABCu, true},
    {"LCDisable", 0x8000DAF4u, true},
    {"LCLoadBlocks", 0x8000DB1Cu, true},
    {"LCStoreBlocks", 0x8000DB40u, true},
    {"LCQueueWait", 0x8000DB64u, true},
    {"OSSetCurrentContext", 0x8000E0B4u, true},
    {"OSGetCurrentContext", 0x8000E110u, true},
    {"OSGetStackPointer", 0x8000E274u, true},
    {"OSClearContext", 0x8000E27Cu, true},
    {"OSRegisterResetFunction", 0x800111A0u, true},
    {"OSResetSystem", 0x800112DCu, true},
    {"OSGetResetCode", 0x80011554u, true},
    {"OSGetResetButtonState", 0x80011678u, true},
    {"OSGetResetSwitchState", 0x80011910u, true},
    {"OSGetConsoleSimulatedMemSize", 0x80010C38u, true},
    {"__OSGetDIConfig", 0x8000C7C8u, true},
    {"__OSReadROM", 0x80011FF4u, true},
    {"__OSLockSram", 0x80011BDCu, true},
    {"__OSLockSramEx", 0x80011C38u, true},
    {"__OSUnlockSram", 0x80011F9Cu, true},
    {"__OSUnlockSramEx", 0x80011FC0u, true},
    {"__OSSyncSram", 0x80011FE4u, true},
    {"OSGetSoundMode", 0x80012118u, true},
    {"OSSetSoundMode", 0x80012198u, true},
    {"OSGetProgressiveMode", 0x8001223Cu, true},
    {"OSSetProgressiveMode", 0x800122ACu, true},
    {"OSGetWirelessID", 0x80012350u, true},
    {"OSSetWirelessID", 0x800123D4u, true},
    {"OSGetTime", 0x800135CCu, true},
    {"OSGetTick", 0x800135E4u, true},
    {"__OSGetSystemTime", 0x800135ECu, true},
    {"OSTicksToCalendarTime", 0x80013844u, true},
    // OSLink.c (lifted, wrapped by the plan). OSLink takes (module, bss) and has no fixed-size form
    {"OSSetStringTable", 0x800104B0u, true},
    {"OSLink", 0x80010730u, true},
    {"OSUnlink", 0x80010B8Cu, true},
    // threads and alarms
    {"OSInitThreadQueue", 0x8001262Cu, true},
    {"OSGetCurrentThread", 0x8001263Cu, true},
    {"OSDisableScheduler", 0x80012648u, true},
    {"OSEnableScheduler", 0x80012688u, true},
    {"__OSReschedule", 0x80012B2Cu, true},
    {"OSCreateThread", 0x80012B5Cu, true},
    {"OSExitThread", 0x80012C7Cu, true},
    {"OSCancelThread", 0x80012D60u, true},
    {"OSResumeThread", 0x80012F1Cu, true},
    {"OSSuspendThread", 0x800131A4u, true},
    {"OSSleepThread", 0x80013314u, true},
    {"OSWakeupThread", 0x80013400u, true},
    {"OSSetThreadPriority", 0x80013504u, true},
    {"OSGetThreadPriority", 0x800135C4u, true},
    {"OSInitAlarm", 0x8000C7DCu, true},
    {"OSCreateAlarm", 0x8000C828u, true},
    {"OSSetAlarm", 0x8000CA84u, true},
    {"OSSetPeriodicAlarm", 0x8000CAECu, true},
    {"OSCancelAlarm", 0x8000CB68u, true},
    // dolphin/dvd
    {"DVDConvertPathToEntrynum", 0x80018438u, true},
    {"DVDFastOpen", 0x8001872Cu, true},
    {"DVDOpen", 0x800187A0u, true},
    {"DVDClose", 0x80018868u, true},
    {"DVDChangeDir", 0x80018C04u, true},
    {"DVDReadAsyncPrio", 0x80018C64u, true},
    {"DVDReadPrio", 0x80018D54u, true},
    {"DVDOpenDir", 0x80018E90u, true},
    {"DVDReadDir", 0x80018F50u, true},
    {"DVDCloseDir", 0x80018FF4u, true},
    {"DVDPrepareStreamAsync", 0x80018FFCu, true},
    {"DVDReadAbsAsyncPrio", 0x8001ABB8u, true},  // command 1, for DVDReadAsyncPrio and DVDReadPrio
    {"DVDPrepareStreamAbsAsync", 0x8001AE38u, true},  // command 6, for DVDPrepareStreamAsync
    {"DVDCancelStreamAsync", 0x8001AEFCu, true},
    {"DVDStopStreamAtEndAsync", 0x8001AFB8u, true},
    {"DVDGetStreamErrorStatusAsync", 0x8001B074u, true},
    {"DVDGetStreamPlayAddrAsync", 0x8001B130u, true},
    {"DVDGetCommandBlockStatus", 0x8001B300u, true},
    {"DVDGetDriveStatus", 0x8001B34Cu, true},
    {"DVDCancelAsync", 0x8001B408u, true},
    {"DVDCancel", 0x8001B678u, true},
    {"DVDGetCurrentDiskID", 0x8001B748u, true},
    {"DVDCheckDisk", 0x8001B750u, true},
    // dolphin/vi
    {"VIInit", 0x8001C3D0u, true},
    {"VIWaitForRetrace", 0x8001C848u, true},
    {"VIConfigure", 0x8001CD10u, true},
    {"VIFlush", 0x8001D4ACu, true},
    {"VISetNextFrameBuffer", 0x8001D5C8u, true},
    {"VISetBlack", 0x8001D634u, true},
    {"VIGetRetraceCount", 0x8001D6B0u, true},
    {"VIGetCurrentLine", 0x8001D720u, true},
    {"VIGetTvFormat", 0x8001D7B8u, true},
    {"VIGetDTVStatus", 0x8001D834u, true},
    // dolphin/pad and si
    {"PADReset", 0x8001E0D0u, true},
    {"PADRecalibrate", 0x8001E1D0u, true},
    {"PADInit", 0x8001E2D4u, true},
    {"PADRead", 0x8001E4E4u, true},
    {"PADControlAllMotors", 0x8001E890u, true},
    {"PADControlMotor", 0x8001E948u, true},
    {"PADSetSpec", 0x8001E9ECu, true},
    {"PADSetAnalogMode", 0x8001F12Cu, true},
    {"SIGetType", 0x80014EBCu, true},
    {"SIGetTypeAsync", 0x80015080u, true},
    {"SISetSamplingRate", 0x800151BCu, true},
    {"SIRefreshSamplingRate", 0x800152A0u, true},
    // dolphin/ar
    {"__AI_SRC_INIT", 0x8001FBB8u, true},  // (dolphin/ai's last function, just before; ar.cpp)
    {"ARRegisterDMACallback", 0x8001FD9Cu, true},
    {"ARGetDMAStatus", 0x8001FDE0u, true},
    {"ARStartDMA", 0x8001FE1Cu, true},
    {"ARInit", 0x8001FF0Cu, true},
    {"ARGetBaseAddress", 0x8001FFC8u, true},
    {"ARGetSize", 0x8001FFD0u, true},
    // dolphin/card
    {"CARDInit", 0x800231F4u, true},
    {"CARDGetResultCode", 0x800233E4u, true},
    {"CARDFreeBlocks", 0x80023414u, true},
    {"CARDGetXferredBytes", 0x80024A94u, true},
    {"CARDCheckExAsync", 0x80025A98u, true},
    {"CARDCheckAsync", 0x80026028u, true},
    {"CARDProbeEx", 0x8002611Cu, true},
    {"CARDMountAsync", 0x800267B0u, true},
    {"CARDUnmount", 0x800269ECu, true},
    {"__CARDFormatRegionAsync", 0x80026BDCu, true},
    {"CARDFormatAsync", 0x80027234u, true},
    {"CARDOpen", 0x800274FCu, true},
    {"CARDCreateAsync", 0x800277ACu, true},
    {"CARDReadAsync", 0x80027CB4u, true},
    {"CARDWriteAsync", 0x8002801Cu, true},
    {"CARDFastDeleteAsync", 0x800281D4u, true},
    {"CARDDeleteAsync", 0x80028300u, true},
    {"CARDGetStatus", 0x80028608u, true},
    {"CARDSetStatusAsync", 0x80028734u, true},
    {"CARDRenameAsync", 0x800288A8u, true},
    {"CARDGetSerialNo", 0x80028AA4u, true},
    // dolphin/exi
    {"EXIImm", 0x800153B8u, true},
    {"EXIImmEx", 0x80015614u, true},
    {"EXIDma", 0x800156B4u, true},
    {"EXISync", 0x800157A0u, true},
    {"EXISetExiCallback", 0x80015A20u, true},
    {"EXISelect", 0x80015F0Cu, true},
    {"EXIDeselect", 0x80016038u, true},
    {"EXILock", 0x80016604u, true},
    {"EXIUnlock", 0x800166F8u, true},
    {"EXIGetID", 0x80016814u, true},
    // dolphin/gx
    {"GXLoadPosMtxImm", 0x80031ECCu, true},
    // The game's own code: its cameras and the loads of its matrices, for the wider picture and the pictures
    // between frames (flipper/games/supermonkeyball2.cpp, monkeyball_cameras.hpp, mtxtag.cpp). Read in
    // mkb2.main_loop.rel, whose addresses here are the lifter's (modules_gm2e8p.inc: code 81AA9DD8 + offset
    // in its section 1, BSS 82842500 + offset). The five cameras are Super Monkey Ball's, 8 bytes longer.
    {"game_ApplyCamera", 0x81ABDED0u, true},  // (camera r3): its matrices, projection, viewport and culling planes
    {"game_ApplyCameraOnly", 0x81ABE4D4u, true},  // the same but the viewport
    {"game_ApplyCameraOnly2", 0x81ABE288u, true},  // the same again (baseball)
    {"game_SceneProjection", 0x81ABE72Cu, true},  // the current camera's projection alone
    {"game_FlatCamera", 0x81ABD924u, true},  // the HUD's own camera: 4:3, the whole screen
    {"game_DrawMap", 0x81B75528u, true},
    {"game_BananaDetail", 0x81B50B6Cu, true},  // which of a banana's models, by its size on the screen
    {"game_DrawBumper", 0x81B52DF8u, true},
    {"game_Perspective", 0x80017360u, true},  // (out r3, field of view f1, aspect f2, near f3, far f4)
    {"game_DrawModel", 0x81BB3744u, true},    // (model r3), at the current matrix
    {"game_Cameras", 0x82843C78u, false},        // five, 0x28C bytes each
    {"game_DrawWind", 0x81A06C00u, true},      // Monkey Golf (mkb2.golf2.rel): the wind's arrow
    {"game_FadeTexture", 0x81A0728Cu, true},   // its fades between cameras: the texture coordinates,
    {"game_DrawFade", 0x81A0743Cu, true},      // and the meshes of three kinds
    {"game_DrawFade2", 0x81A08818u, true},
    {"game_DrawFade3", 0x81A08E88u, true},
    {"game_FlatShape", 0x82844938u, false},    // a float: the flat camera's width over its height, 4:3
    {"game_DrawLine", 0x81B8D274u, true},        // (from r3, to r4): a line, a spark's
    {"game_ShotLater", 0x81E73534u, true},       // Monkey Shot (mkb2.shooting.rel): a thing put off to the frame's end
    {"game_ShotLater2", 0x81E739B8u, true},      // and another
    {"game_FramePool", 0x828EACD0u, false},      // what is drawn later: {next, start, size, left}, emptied each frame
    {"game_SoundTimeSpent", 0x80051EE0u, true},  // MusyX: microseconds since the sound's last interrupt
    {"game_CurrentCamera", 0x82843C74u, false},  // a pointer to one of them
    {"game_Mode", 0x82843850u, false},           // what the game shows: 1 the select menus, 2 the main game
    {"game_Submode", 0x82843854u, false},        // and which part of it
    {"game_OwnWide", 0x828438ACu, false},        // a byte: the game's own wide picture is chosen
    {"game_LoadMatrices", 0x80066900u, true},       // (matrix r3, slot r4): a position matrix and its normal matrix
    {"game_LoadCurrentMatrix", 0x8006698Cu, true},  // the locked cache's first, into slot 0
    {"game_ModelNow", 0x81AEAFC4u, true},          // + 0x120: the model in r31
    {"game_ModelFadedNow", 0x81AEB330u, true},     // + 0x138: in r31
    {"game_ModelOpaque", 0x81AEE3E8u, true},       // + 0x8C: in r30
    {"game_ModelTranslucent", 0x81AEE658u, true},  // + 0x8C: in r30
    {"game_ModelFaded", 0x81AEE8CCu, true},        // + 0x98: in r30
};
