constexpr Place kGfzj8pPlaces[] = {
    // GFZJ8P (F-Zero AX, Japan, "Rev E"; main.dol's SHA-256 76ef377c...bfbd6a), found by reading the code: the OS
    // library says "Mar 17 2003", CARD is a debug build. Functions other than main and the runtime's are named
    // after the SDK's; media_* are this port's names.
    // __start (80003154) and what it sets up and calls.
    {"__start", 0x80003154u, true},
    {"__init_registers", 0x800032B0u, true},
    {"__init_data", 0x80003340u, true},
    {"_rom_copy_info", 0x80005544u, false, "__init_data"},  // {rom, address, size}, size 0 ends
    {"_bss_init_info", 0x800055B0u, false, "__init_data"},  // {address, size}, size 0 ends
    {"_stack_addr", 0x80459348u, false, "__init_registers"},
    {"_stack_end", 0x80449344u, false, "__OSThreadInit"},  // the end of the BSS: the main stack is 64 KB
    {"_SDA_BASE_", 0x80448E60u, false, "__init_registers"},
    {"_SDA2_BASE_", 0x8044C880u, false, "__init_registers"},
    // Where the arena starts when low memory gives none: OSInit takes the linker's __ArenaLo (8045B360), then,
    // with BI2's debug flag below 2 (no debugger attached), moves it down to (_stack_addr + 31) & ~31.
    {"__ArenaLo", 0x80459360u, false, "OSInit"},
    {"DBInit", 0x80192050u, true},
    {"OSInit", 0x80186858u, true},  // calls DVDInit itself; the game calls both again (800DF2C0)
    {"__init_user", 0x8018E338u, true},  // the static constructors (lifted)
    {"main", 0x800DF5A8u, true},
    {"exit", 0x801C6240u, true},  // destructors, then _ExitProcess and PPCHalt (lifted)
    {"EXIInit", 0x8018F614u, true},
    {"SIInit", 0x80190D88u, true},
    {"DVDInit", 0x80192F20u, true},
    {"__OSInitAudioSystem", 0x801877BCu, true},  // lifted, over the DSP's registers (dsp.cpp)
    // OS globals, from the code that reads or sets them.
    {"__OSArenaLo", 0x804433A8u, false, "OSGetArenaLo"},
    {"__OSArenaHi", 0x804442A0u, false, "OSGetArenaHi"},
    {"BootInfo", 0x80444258u, false, "OSInit"},
    {"BI2DebugFlag", 0x8044425Cu, false, "OSInit"},
    {"__OSStartTime", 0x80444290u, false, "OSInit"},  // 64 bits, set by OSInit
    {"__PADSpec", 0x8044444Cu, false, "PADSetSpec"},  // OSInit sets it from BI2
    {"__OSFpscrEnableBits", 0x804433B0u, false, "OSSetErrorHandler"},
    {"__OSErrorTable", 0x803D2290u, false, "OSSetErrorHandler"},  // [17]
    {"OSGetArenaHi", 0x80187750u, true},
    {"OSGetArenaLo", 0x80187758u, true},
    {"OSSetArenaHi", 0x80187760u, true},
    {"OSSetArenaLo", 0x80187768u, true},
    {"OSAllocFromArenaLo", 0x80187770u, true},
    {"OSAllocFromArenaHi", 0x8018779Cu, true},
    {"__OSThreadInit", 0x8018CBFCu, true},
    {"DefaultThread", 0x803D2770u, false, "__OSThreadInit"},
    {"__OSInitSram", 0x8018C020u, true},
    {"Scb", 0x803D2300u, false, "__OSInitSram"},
    // The AX microcode: 0x1F20 bytes, the same as F-Zero GX's (its length is a halfword at 80443458).
    {"__AXOutInitDSP", 0x8019D774u, true},
    {"axDspSlave", 0x802FF740u, false, "__AXOutInitDSP"},
    // The EABI runtime's and MSL's routines with native fast paths.
    {"__fill_mem", 0x8000543Cu, true},
    {"memcpy", 0x800054F4u, true},
    {"strncmp", 0x801CFDF4u, true},
    {"strlen", 0x801D00D0u, true},

    // dolphin/db, dolphin/base, dolphin/os
    {"DBPrintf", 0x801920ECu, true},
    {"OSGetConsoleType", 0x801866CCu, true},
    {"__OSGetDIConfig", 0x80187050u, true},
    {"OSRegisterVersion", 0x80187064u, true},
    {"OSGetPhysicalMemSize", 0x8018B108u, true},  // 80000028
    {"OSGetConsoleSimulatedMemSize", 0x8018B114u, true},  // 800000F0
    {"InitializeUART", 0x80190208u, true},
    {"WriteUARTN", 0x80190278u, true},
    {"__TRK_write_console", 0x801C4D84u, true},
    {"__read_console", 0x801C4E40u, true},
    {"OSReport", 0x80188858u, true},
    {"OSPanic", 0x801888D8u, true},
    {"OSSetErrorHandler", 0x80188A04u, true},
    {"PPCMfmsr", 0x80191F30u, true},
    {"PPCMtmsr", 0x80191F38u, true},
    {"PPCMtdec", 0x80191F60u, true},
    {"PPCSync", 0x80191F68u, true},
    {"PPCHalt", 0x80191F70u, true},
    {"PPCMtmmcr0", 0x80191F84u, true},
    {"PPCMtmmcr1", 0x80191F8Cu, true},
    {"PPCMtpmc1", 0x80191F94u, true},
    {"PPCMtpmc2", 0x80191F9Cu, true},
    {"PPCMtpmc3", 0x80191FA4u, true},
    {"PPCMtpmc4", 0x80191FACu, true},
    {"PPCMffpscr", 0x80191FB4u, true},
    {"PPCMtfpscr", 0x80191FD4u, true},
    {"PPCMfhid2", 0x80191FFCu, true},
    {"PPCMthid2", 0x80192004u, true},
    {"PPCMfwpar", 0x8019200Cu, true},
    {"PPCMtwpar", 0x80192018u, true},
    {"OSDisableInterrupts", 0x80189C64u, true},
    {"OSEnableInterrupts", 0x80189C78u, true},
    {"OSRestoreInterrupts", 0x80189C8Cu, true},
    {"__OSSetInterruptHandler", 0x80189CB0u, true},
    {"__OSGetInterruptHandler", 0x80189CCCu, true},
    {"__OSMaskInterrupts", 0x8018A02Cu, true},
    {"__OSUnmaskInterrupts", 0x8018A0B4u, true},
    {"DCEnable", 0x80187A50u, true},
    {"DCInvalidateRange", 0x80187A64u, true},
    {"DCFlushRange", 0x80187A90u, true},
    {"DCStoreRange", 0x80187AC0u, true},
    {"DCFlushRangeNoSync", 0x80187AF0u, true},
    {"ICInvalidateRange", 0x80187B1Cu, true},
    {"ICFlashInvalidate", 0x80187B50u, true},
    {"ICEnable", 0x80187B60u, true},
    {"LCEnable", 0x80187C40u, true},
    {"LCDisable", 0x80187C78u, true},
    {"LCLoadBlocks", 0x80187CA0u, true},
    {"LCStoreBlocks", 0x80187CC4u, true},
    {"LCQueueWait", 0x80187CE8u, true},
    {"OSSaveFPUContext", 0x80188234u, true},
    {"OSSetCurrentContext", 0x8018823Cu, true},
    {"OSGetCurrentContext", 0x80188298u, true},
    {"OSSaveContext", 0x801882A4u, true},
    {"OSLoadContext", 0x80188324u, true},
    {"OSGetStackPointer", 0x801883FCu, true},
    {"OSClearContext", 0x80188404u, true},
    {"OSInitContext", 0x80188428u, true},
    {"OSDumpContext", 0x801884E4u, true},
    {"OSGetFontEncode", 0x80189214u, true},
    {"OSRegisterResetFunction", 0x8018B9C0u, true},
    {"OSResetSystem", 0x8018BAFCu, true},
    {"OSGetResetCode", 0x8018BD84u, true},
    {"OSSetSaveRegion", 0x8018B9A0u, true},
    {"OSGetSaveRegion", 0x8018B9ACu, true},
    {"__OSLockSram", 0x8018C154u, true},
    {"__OSLockSramEx", 0x8018C1B0u, true},
    {"__OSUnlockSram", 0x8018C514u, true},
    {"__OSUnlockSramEx", 0x8018C538u, true},
    {"__OSSyncSram", 0x8018C55Cu, true},
    {"__OSReadROM", 0x8018C56Cu, true},
    {"OSGetSoundMode", 0x8018C690u, true},
    {"OSSetProgressiveMode", 0x8018C710u, true},  // Scb + 0x13, bit 0x80
    {"OSGetEuRgb60Mode", 0x8018C7B4u, true},  // Scb + 0x11, bit 0x40
    {"OSSetEuRgb60Mode", 0x8018C824u, true},
    {"OSGetWirelessID", 0x8018C8C8u, true},
    {"OSSetWirelessID", 0x8018C94Cu, true},
    {"OSGetTime", 0x8018DF14u, true},
    {"OSGetTick", 0x8018DF2Cu, true},
    {"__OSGetSystemTime", 0x8018DF34u, true},
    {"OSTicksToCalendarTime", 0x8018E134u, true},
    // OSLink.c: relocation.c (800985B8, 800984E4) loads fz.*.rel; 8009839C loads "window.rel".
    {"OSSetStringTable", 0x8018A4D8u, true},  // fz.str
    {"OSLink", 0x8018AA80u, true},
    {"OSLinkFixed", 0x8018AAA4u, true},
    {"OSUnlink", 0x8018AD18u, true},
    // Threads, mutexes, message queues, semaphores (acLib's locks: a count, then a thread queue at + 4), alarms.
    {"OSInitThreadQueue", 0x8018CD54u, true},
    {"OSGetCurrentThread", 0x8018CD64u, true},
    {"OSIsThreadTerminated", 0x8018CD70u, true},
    {"OSDisableScheduler", 0x8018CDA4u, true},
    {"OSEnableScheduler", 0x8018CDE4u, true},
    {"__OSReschedule", 0x8018D300u, true},
    {"OSCreateThread", 0x8018D330u, true},
    {"OSExitThread", 0x8018D518u, true},  // also a new thread's return address
    {"OSCancelThread", 0x8018D5FCu, true},
    {"OSResumeThread", 0x8018D7B8u, true},
    {"OSSuspendThread", 0x8018DA40u, true},
    {"OSSleepThread", 0x8018DBB0u, true},
    {"OSWakeupThread", 0x8018DC9Cu, true},
    {"OSSetThreadPriority", 0x8018DDA0u, true},
    {"OSGetThreadPriority", 0x8018DE60u, true},
    {"OSClearStack", 0x8018DE68u, true},
    {"OSInitMessageQueue", 0x8018AF04u, true},
    {"OSSendMessage", 0x8018AF64u, true},
    {"OSReceiveMessage", 0x8018B02Cu, true},
    {"OSInitMutex", 0x8018B3F8u, true},
    {"OSLockMutex", 0x8018B430u, true},
    {"OSUnlockMutex", 0x8018B50Cu, true},
    {"OSInitSemaphore", 0x8018C9F8u, true},
    {"OSWaitSemaphore", 0x8018CA50u, true},
    {"OSTryWaitSemaphore", 0x8018CAC0u, true},
    {"OSSignalSemaphore", 0x8018CB14u, true},
    {"OSInitAlarm", 0x801870A0u, true},
    {"OSCreateAlarm", 0x801870ECu, true},
    {"OSSetAlarm", 0x8018734Cu, true},
    {"OSCancelAlarm", 0x801873B4u, true},

    // dolphin/dvd: this library's DVDLow speaks to the Triforce's media board.
    {"DVDConvertPathToEntrynum", 0x801925A4u, true},
    {"DVDFastOpen", 0x80192898u, true},
    {"DVDOpen", 0x8019290Cu, true},
    {"DVDClose", 0x801929D4u, true},
    {"DVDGetCurrentDir", 0x80192B58u, true},
    {"DVDChangeDir", 0x80192C1Cu, true},
    {"DVDReadAsyncPrio", 0x80192C7Cu, true},
    {"DVDReadPrio", 0x80192D6Cu, true},
    {"DVDGetTransferredSize", 0x80192EA8u, true},
    {"DVDReadAbsAsyncPrio", 0x80194B50u, true},  // the media board's memory too: offsets from 0x80000000
    {"DVDReadAbsAsyncForBS", 0x80194C2Cu, true},
    {"DVDReadDiskID", 0x80194CFCu, true},
    {"DVDCancelStreamAsync", 0x80194DD0u, true},
    {"DVDInquiryAsync", 0x80194E8Cu, true},
    {"DVDReset", 0x80194F5Cu, true},
    {"DVDGetCommandBlockStatus", 0x80194FA0u, true},
    {"DVDGetDriveStatus", 0x80194FECu, true},
    {"DVDSetAutoInvalidation", 0x80195098u, true},
    {"DVDResume", 0x801950A8u, true},
    {"DVDCancelAsync", 0x801950F8u, true},
    {"DVDCancel", 0x80195368u, true},
    {"DVDGetCurrentDiskID", 0x80195438u, true},
    {"DVDCheckDisk", 0x80195440u, true},
    // The media board's additions to dolphin/dvd (this port's names): the library calls these from outside it.
    {"media_Init", 0x80185238u, true},  // (seed): registers commands 0x65-0x68 with the DVD queue
    {"media_RestoreDiskID", 0x801861CCu, true},  // before a reset: the first 3 words of low memory
    {"media_WriteAsync", 0x8018638Cu, true},  // (block, address, length, offset, callback, priority)
    {"media_Inquiry", 0x801863F8u, true},  // (block): the board's type word; waits
    {"media_Execute", 0x801864CCu, true},  // (block, argument): runs the command in the board's memory; waits

    // dolphin/vi
    {"VISetPreRetraceCallback", 0x80195F38u, true},
    {"VISetPostRetraceCallback", 0x80195F7Cu, true},
    {"VIInit", 0x80196260u, true},
    {"VIWaitForRetrace", 0x801966F8u, true},
    {"VIConfigure", 0x80196BC0u, true},
    {"VIFlush", 0x801973E8u, true},
    {"VISetNextFrameBuffer", 0x80197518u, true},
    {"VISetBlack", 0x80197584u, true},
    {"VIGetRetraceCount", 0x80197600u, true},
    {"VIGetNextField", 0x80197670u, true},  // called by fz.movie.rel only
    {"VIGetCurrentLine", 0x80197718u, true},
    {"VIGetTvFormat", 0x801977B0u, true},
    // dolphin/pad and si. The arcade's controls are JVS, over SI channel 0 (acLib calls SITransfer).
    {"PADClamp", 0x80197948u, true},
    {"PADInit", 0x801980C8u, true},
    {"PADControlAllMotors", 0x801982E0u, true},
    {"PADControlMotor", 0x80198398u, true},
    {"PADSetSpec", 0x8019843Cu, true},
    {"PADSetAnalogMode", 0x80198B7Cu, true},
    {"SIBusy", 0x80190494u, true},
    {"SIIsChanBusy", 0x801904B4u, true},
    {"SIRegisterPollingHandler", 0x80190BC8u, true},
    {"SIUnregisterPollingHandler", 0x80190C94u, true},
    {"SIGetStatus", 0x80191048u, true},
    {"SISetCommand", 0x801910C4u, true},
    {"SITransferCommands", 0x801910D8u, true},
    {"SISetXY", 0x801910E8u, true},
    {"SIEnablePolling", 0x80191154u, true},
    {"SIDisablePolling", 0x801911F0u, true},
    {"SIGetResponse", 0x80191330u, true},
    {"SITransfer", 0x80191480u, true},
    {"SIGetType", 0x80191884u, true},
    {"SIGetTypeAsync", 0x80191A48u, true},
    {"SISetSamplingRate", 0x80191E28u, true},
    {"SIRefreshSamplingRate", 0x80191F0Cu, true},
    // dolphin/exi. The baseboard is an EXI device (acLib calls these).
    {"EXIImm", 0x8018E4C0u, true},
    {"EXIImmEx", 0x8018E71Cu, true},
    {"EXIDma", 0x8018E7BCu, true},
    {"EXISync", 0x8018E8A8u, true},
    {"EXISetExiCallback", 0x8018EB3Cu, true},
    {"EXIProbe", 0x8018ED2Cu, true},
    {"EXIProbeEx", 0x8018EDACu, true},
    {"EXIAttach", 0x8018EE60u, true},
    {"EXIDetach", 0x8018EF6Cu, true},
    {"EXISelect", 0x8018F028u, true},
    {"EXIDeselect", 0x8018F154u, true},
    {"EXILock", 0x8018F7E8u, true},
    {"EXIUnlock", 0x8018F8DCu, true},
    {"EXIGetState", 0x8018F9B8u, true},
    {"EXIGetID", 0x8018F9F8u, true},
    {"EXIGetType", 0x8018FDA8u, true},
    // dolphin/ar
    {"__AI_SRC_INIT", 0x801995B4u, true},  // (dolphin/ai's last function, just before; ar.cpp)
    {"ARRegisterDMACallback", 0x80199798u, true},
    {"ARGetDMAStatus", 0x801997DCu, true},  // (its shape is VIGetDTVStatus's: it reads CC00500A)
    {"ARStartDMA", 0x80199818u, true},
    {"ARAlloc", 0x80199908u, true},
    {"ARFree", 0x80199970u, true},
    {"ARInit", 0x801999E4u, true},
    // dolphin/card: a debug build of the library (assertions), so its shapes differ; read from its strings and calls.
    {"CARDInit", 0x80209128u, true},
    {"__CARDGetFontEncode", 0x802091D0u, true},
    {"__CARDSetFontEncode", 0x802091D8u, true},
    {"CARDGetDiskID", 0x80209258u, true},
    {"CARDSetDiskID", 0x802092C0u, true},  // (channel, id): no DVD disk ID, the game's own "GFZJ8P" block
    {"CARDGetResultCode", 0x802094ACu, true},
    {"CARDFreeBlocks", 0x8020952Cu, true},
    {"CARDGetXferredBytes", 0x8020A454u, true},
    {"CARDCheckExAsync", 0x8020B3C4u, true},
    {"CARDCheckAsync", 0x8020B938u, true},
    {"CARDCheck", 0x8020B9D0u, true},
    {"CARDProbeEx", 0x8020BAD8u, true},
    {"CARDMountAsync", 0x8020C160u, true},
    {"CARDMount", 0x8020C360u, true},
    {"CARDUnmount", 0x8020C47Cu, true},
    {"__CARDFormatRegionAsync", 0x8020C668u, true},
    {"CARDFormatAsync", 0x8020C9C0u, true},
    {"CARDOpen", 0x8020CBFCu, true},
    {"CARDClose", 0x8020CD04u, true},
    {"CARDCreateAsync", 0x8020CF58u, true},
    {"CARDCreate", 0x8020D214u, true},
    {"CARDReadAsync", 0x8020D718u, true},
    {"CARDRead", 0x8020D8F8u, true},
    {"CARDWriteAsync", 0x8020DBF0u, true},
    {"CARDWrite", 0x8020DDCCu, true},
    {"CARDFastDeleteAsync", 0x8020DECCu, true},
    {"CARDDeleteAsync", 0x8020E048u, true},
    {"CARDDelete", 0x8020E164u, true},
    {"CARDGetStatus", 0x8020E2F4u, true},
    {"CARDSetStatusAsync", 0x8020E478u, true},
    {"CARDSetStatus", 0x8020E6B0u, true},
    {"CARDRenameAsync", 0x8020E714u, true},
    {"CARDGetSerialNo", 0x8020EE4Cu, true},
    {"CARDSetAttributesAsync", 0x8020EF30u, true},
    {"CARDSetAttributes", 0x8020EFA4u, true},
    // The page table's set-up at start-up (F-Zero GX has the same): with 24 MB it maps nothing, but it takes
    // 256 KB off the arena's top for the table and sets the variables at 80443A48-80443A5E.
    {"game_PageTableInit", 0x800863D0u, true},
    {"game_PageTableWords", 0x80443A48u, false, "game_PageTableInit"},  // what the table is, word after word
    {"game_MemoryFlags", 0x80444758u, false, "game_PageTableInit"},
    // dolphin/gx and dolphin/mtx
    {"GXLoadPosMtxImm", 0x801ACC44u, true},
    {"C_MTXLightPerspective", 0x8019229Cu, true},

    // The cameras (flipper/games/fzero_cameras.hpp).
    {"game_PictureIsWide", 0x80090858u, true},   // r3: whether the picture's mode is one of the wide ones
    {"game_PictureMode", 0x80090064u, true},     // r3: the picture's mode (1: wide)
    {"game_SetLens", 0x8008F660u, true},         // (field of view f1, aspect f2, near f3, far f4): the projection
    {"game_ViewFrustum", 0x8008AC84u, true},     // (place r3, angles r4, field of view f1, aspect f2, f3, f4): the culling planes
    {"game_LensTangent", 0x8008F5ECu, true},     // f1: the tangent of half the field of view
    {"game_ApplyCamera", 0x80010990u, true},     // (view number r3): a race view's viewport, matrices and projection
    {"game_WholeScreen", 0x80010890u, true},     // the viewport and scissor of the whole screen again
    {"game_View", 0x80443DC0u, false, "game_ApplyCamera"},  // -> the view everything is drawn under
    {"game_Scene", 0x80443A6Cu, false, "game_PictureIsWide"},     // which scene runs (16 bits)
    {"game_LoadMatrices", 0x801FDE38u, true},       // (matrix r3, slot r4): a position matrix and its normal matrix
    {"game_LoadCurrentMatrix", 0x801FDEC4u, true},  // the locked cache's first, into slot 0
    {"game_MusicRingLook", 0x801E9A8Cu, true},     // (stream r3): how far the streamed music has played (music_ring.cpp)
};
