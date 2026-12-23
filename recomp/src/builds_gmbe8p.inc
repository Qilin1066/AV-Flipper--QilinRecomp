constexpr Place kGmbe8pPlaces[] = {
    // GMBE8P, revision 0 (Super Monkey Ball, USA): SDK of 2001, older than the shape source's, so most of
    // this was found by reading the code. Names and addresses agree with camthesaxman/smb-decomp's symbols
    // for the same main.dol (SHA-1 424e8ce1...02f1), used as facts only.
    // __start and what it sets up and calls.
    {"__start", 0x80003100u, true},
    {"__init_registers", 0x800031F0u, true},
    {"__init_data", 0x8000320Cu, true},
    {"_rom_copy_info", 0x8000540Cu, false, "__init_data"},  // {rom, address, size}, size 0 ends
    {"_bss_init_info", 0x80005490u, false, "__init_data"},  // {address, size}, size 0 ends
    {"_stack_addr", 0x80306C80u, false, "__init_registers"},
    {"_stack_end", 0x802F6C80u, false, "__OSThreadInit"},  // the main stack is 64 KB
    {"_SDA_BASE_", 0x802F81E0u, false, "__init_registers"},
    {"_SDA2_BASE_", 0x802FA800u, false, "__init_registers"},
    // Where the arena starts when low memory gives none: OSInit takes the linker's __ArenaLo (80308C80), then,
    // with BI2's debug flag below 2 (a retail console), moves it down to (_stack_addr + 31) & ~31.
    {"__ArenaLo", 0x80306C80u, false, "OSInit"},
    {"DBInit", 0x800CA084u, true},
    {"OSInit", 0x800C17D4u, true},  // it does not call DVDInit: the game does
    {"__init_user", 0x800C9FF0u, true},  // the static constructors (lifted)
    {"main", 0x800065A0u, true},
    {"exit", 0x80103C48u, true},  // destructors, then _ExitProcess and PPCHalt (lifted)
    {"EXIInit", 0x800C4FC8u, true},
    {"SIInit", 0x800C84F8u, true},
    {"DVDInit", 0x800CC168u, true},
    {"__OSInitAudioSystem", 0x800C2CB0u, true},  // lifted, over the DSP's registers (dsp.cpp)
    // OS globals, from the code that reads them.
    {"__OSArenaLo", 0x802F1930u, false, "OSGetArenaLo"},
    {"__OSArenaHi", 0x802F22F8u, false, "OSGetArenaHi"},
    {"BootInfo", 0x802F22D0u, false, "OSInit"},
    {"BI2DebugFlag", 0x802F22D4u, false, "OSInit"},
    {"__PADSpec", 0x802F248Cu, false, "PADSetSpec"},
    {"__OSErrorTable", 0x802C6BE8u, false, "OSSetErrorHandler"},  // [16]: this SDK has no floating-point entry [16]
    {"OSGetArenaLo", 0x800C2C98u, true},
    {"OSGetArenaHi", 0x800C2C90u, true},
    {"__OSThreadInit", 0x800C8B80u, true},
    {"DefaultThread", 0x802C7288u, false, "__OSThreadInit"},  // the program's only thread
    {"__OSInitSram", 0x800C79E8u, true},
    {"Scb", 0x802C6D00u, false, "__OSInitSram"},
    // The EABI runtime's and MSL's routines with native fast paths (the same bytes as the shape source's).
    {"memcpy", 0x80003414u, true},
    {"strncmp", 0x801068B8u, true},
    // dolphin/db, dolphin/os (os.cpp).
    {"DBPrintf", 0x800CA120u, true},
    {"OSGetConsoleType", 0x800C17ACu, true},
    {"__OSGetDIConfig", 0x800C1EB0u, true},
    {"OSGetPhysicalMemSize", 0x800C701Cu, true},
    {"InitializeUART", 0x800C9DA0u, true},
    {"ReadUARTN", 0x800C9DE8u, true},
    {"WriteUARTN", 0x800C9DF0u, true},
    {"__read_console", 0x80106C20u, true},  // MSL's own, over ReadUARTN: this program has no MetroTRK console
    {"OSPanic", 0x800C3CA0u, true},
    {"OSSetErrorHandler", 0x800C3DCCu, true},
    {"PPCMfmsr", 0x800C1700u, true},
    {"PPCMtmsr", 0x800C1708u, true},
    {"PPCSync", 0x800C1730u, true},
    {"PPCHalt", 0x800C1738u, true},
    {"PPCMtmmcr0", 0x800C174Cu, true},
    {"PPCMtmmcr1", 0x800C1754u, true},
    {"PPCMfpmc1", 0x800C175Cu, true},
    {"PPCMtpmc1", 0x800C1764u, true},
    {"PPCMtpmc2", 0x800C176Cu, true},
    {"PPCMfpmc3", 0x800C1774u, true},
    {"PPCMtpmc3", 0x800C177Cu, true},
    {"PPCMfpmc4", 0x800C1784u, true},
    {"PPCMtpmc4", 0x800C178Cu, true},
    {"PPCMfhid2", 0x800C1794u, true},
    {"PPCMthid2", 0x800C179Cu, true},
    {"PPCMtwpar", 0x800C17A4u, true},
    {"OSDisableInterrupts", 0x800C60BCu, true},
    {"OSEnableInterrupts", 0x800C60D0u, true},
    {"OSRestoreInterrupts", 0x800C60E4u, true},
    {"__OSSetInterruptHandler", 0x800C6108u, true},
    {"__OSGetInterruptHandler", 0x800C6124u, true},
    {"__OSMaskInterrupts", 0x800C645Cu, true},
    {"__OSUnmaskInterrupts", 0x800C64E4u, true},
    {"DCEnable", 0x800C2F1Cu, true},
    {"DCInvalidateRange", 0x800C2F30u, true},
    {"DCFlushRange", 0x800C2F60u, true},
    {"DCStoreRange", 0x800C2F94u, true},
    {"DCFlushRangeNoSync", 0x800C2FC8u, true},
    {"DCStoreRangeNoSync", 0x800C2FF8u, true},
    {"ICInvalidateRange", 0x800C3028u, true},
    {"ICFlashInvalidate", 0x800C3060u, true},
    {"ICEnable", 0x800C3070u, true},
    {"LCEnable", 0x800C3150u, true},
    {"OSSetCurrentContext", 0x800C36C0u, true},
    {"OSGetCurrentContext", 0x800C371Cu, true},
    {"OSGetStackPointer", 0x800C3880u, true},
    {"OSClearContext", 0x800C3888u, true},
    {"OSRegisterResetFunction", 0x800C7294u, true},
    {"OSResetSystem", 0x800C73D0u, true},
    {"OSGetResetButtonState", 0x800C767Cu, true},
    {"__OSReadROM", 0x800C7F34u, true},
    {"__OSLockSram", 0x800C7B1Cu, true},
    {"__OSLockSramEx", 0x800C7B78u, true},
    {"__OSUnlockSram", 0x800C7EDCu, true},
    {"__OSUnlockSramEx", 0x800C7F00u, true},
    {"__OSSyncSram", 0x800C7F24u, true},
    {"OSGetSoundMode", 0x800C8058u, true},
    {"OSSetSoundMode", 0x800C80D8u, true},
    {"OSGetTime", 0x800C997Cu, true},
    {"OSGetTick", 0x800C9994u, true},
    {"__OSGetSystemTime", 0x800C999Cu, true},
    {"OSTicksToCalendarTime", 0x800C9B9Cu, true},
    // OSLink.c: the game's RELs (rel_module.cpp).
    {"OSLink", 0x800C6B64u, true},
    {"OSUnlink", 0x800C6F70u, true},
    // threads and alarms (threads.cpp): the program creates no thread.
    {"OSInitThreadQueue", 0x800C8CA8u, true},
    {"OSGetCurrentThread", 0x800C8CB8u, true},
    {"OSDisableScheduler", 0x800C8CC4u, true},
    {"OSEnableScheduler", 0x800C8D04u, true},
    {"__OSReschedule", 0x800C91A8u, true},
    {"OSCancelThread", 0x800C91D8u, true},
    {"OSResumeThread", 0x800C9394u, true},
    {"OSSuspendThread", 0x800C961Cu, true},
    {"OSSleepThread", 0x800C978Cu, true},
    {"OSWakeupThread", 0x800C9878u, true},
    {"OSInitAlarm", 0x800C1EC4u, true},
    {"OSCreateAlarm", 0x800C1F10u, true},
    {"OSSetAlarm", 0x800C216Cu, true},
    {"OSSetAbsAlarm", 0x800C21D4u, true},
    {"OSSetPeriodicAlarm", 0x800C2238u, true},  // (alarm r3, start r5:r6, period r7:r8, handler r9)
    {"OSCancelAlarm", 0x800C22A8u, true},
    // dolphin/dvd (dvd.cpp): paths are relative to a current directory (the game's is "test").
    {"DVDConvertPathToEntrynum", 0x800CB768u, true},
    {"DVDFastOpen", 0x800CBA48u, true},
    {"DVDOpen", 0x800CBABCu, true},
    {"DVDClose", 0x800CBB84u, true},
    {"DVDChangeDir", 0x800CBDCCu, true},
    {"DVDReadAsyncPrio", 0x800CBE2Cu, true},
    {"DVDOpenDir", 0x800CBF1Cu, true},
    {"DVDReadDir", 0x800CBFA0u, true},
    {"DVDCloseDir", 0x800CC044u, true},
    {"DVDPrepareStreamAsync", 0x800CC04Cu, true},
    {"DVDCancelStreamAsync", 0x800CDF4Cu, true},
    {"DVDStopStreamAtEndAsync", 0x800CE008u, true},
    {"DVDGetStreamErrorStatusAsync", 0x800CE0C4u, true},
    {"DVDGetStreamPlayAddrAsync", 0x800CE180u, true},
    {"DVDReadAbsAsyncPrio", 0x800CDC08u, true},
    {"DVDPrepareStreamAbsAsync", 0x800CDE88u, true},
    {"DVDGetDriveStatus", 0x800CE280u, true},
    {"DVDCancelAsync", 0x800CE32Cu, true},
    {"DVDCancel", 0x800CE59Cu, true},
    {"DVDGetCurrentDiskID", 0x800CE66Cu, true},
    {"DVDCheckDisk", 0x800CE674u, true},
    // dolphin/vi (vi.cpp).
    {"VIInit", 0x800CF24Cu, true},
    {"VIWaitForRetrace", 0x800CF680u, true},
    {"VIConfigure", 0x800CFB48u, true},
    {"VIFlush", 0x800D01F8u, true},
    {"VISetNextFrameBuffer", 0x800D02FCu, true},
    {"VISetBlack", 0x800D0368u, true},
    {"VIGetNextField", 0x800D04A0u, true},
    {"VIGetTvFormat", 0x800D0594u, true},
    // dolphin/pad (pad.cpp).
    {"PADReset", 0x800D14C0u, true},
    {"PADRecalibrate", 0x800D162Cu, true},
    {"PADInit", 0x800D1780u, true},
    {"PADRead", 0x800D1AA0u, true},
    {"PADControlAllMotors", 0x800D1E88u, true},
    {"PADControlMotor", 0x800D1F54u, true},
    {"PADSetSpec", 0x800D2010u, true},
    {"PADSetAnalogMode", 0x800D2750u, true},
    // dolphin/ar (ar.cpp).
    {"__AI_SRC_INIT", 0x800D3048u, true},  // (dolphin/ai's last function, just before; ar.cpp)
    {"ARRegisterDMACallback", 0x800D322Cu, true},
    {"ARGetDMAStatus", 0x800D3270u, true},
    {"ARStartDMA", 0x800D32ACu, true},
    {"ARInit", 0x800D339Cu, true},
    {"ARGetBaseAddress", 0x800D3490u, true},
    {"ARGetSize", 0x800D3498u, true},
    // dolphin/card (card.cpp).
    {"CARDInit", 0x800D6124u, true},
    {"CARDGetResultCode", 0x800D62D0u, true},
    {"CARDFreeBlocks", 0x800D6300u, true},
    {"CARDCheckExAsync", 0x800D8988u, true},
    {"CARDCheckAsync", 0x800D8F18u, true},
    {"CARDProbeEx", 0x800D8F40u, true},
    {"CARDMountAsync", 0x800D9564u, true},
    {"CARDMount", 0x800D96ECu, true},
    {"CARDUnmount", 0x800D97D0u, true},
    {"CARDFormatAsync", 0x800D99C0u, true},  // (slot, callback): the later __CARDFormatRegionAsync takes the encoding between them
    {"CARDFastOpen", 0x800DA284u, true},
    {"CARDOpen", 0x800DA3F8u, true},
    {"CARDClose", 0x800DA56Cu, true},
    {"CARDCreateAsync", 0x800DA6F8u, true},
    {"CARDReadAsync", 0x800DABF8u, true},
    {"CARDCancel", 0x800DAD3Cu, true},
    {"CARDWriteAsync", 0x800DAFE8u, true},
    {"CARDFastDeleteAsync", 0x800DB19Cu, true},
    {"CARDDeleteAsync", 0x800DB2C4u, true},
    {"CARDDelete", 0x800DB3D4u, true},
    {"CARDGetStatus", 0x800DB614u, true},
    {"CARDSetStatusAsync", 0x800DB73Cu, true},
    {"CARDRenameAsync", 0x800DB8ACu, true},
    {"CARDRename", 0x800DBA9Cu, true},
    // dolphin/exi (exi.cpp), dolphin/gx (mtxtag.cpp).
    {"EXISetExiCallback", 0x800C4688u, true},
    {"EXIGetID", 0x800C52B4u, true},
    {"GXLoadPosMtxImm", 0x800E4580u, true},
    // The game's own code, for the wider picture, the draw distance and the pictures between
    // frames (flipper/games/supermonkeyball.cpp, mtxtag.cpp).
    {"game_ApplyCamera", 0x80018330u, true},      // (camera r3): its matrices, projection, viewport and culling planes
    {"game_ApplyCameraOnly", 0x80018680u, true},  // the same but the viewport
    {"game_SceneProjection", 0x800188D4u, true},  // the first camera's projection alone
    {"game_FlatCamera", 0x80017FCCu, true},       // the HUD's own camera: 4:3, the whole screen
    {"game_DrawMap", 0x80084A40u, true},
    {"game_DrawViewer", 0x800A5CA0u, true},       // the stage viewer's picture
    {"game_ViewerCamera", 0x800A7084u, true},     // (camera r3): the viewer's place into its matrices
    {"game_DrawModel", 0x8008E7ACu, true},        // (model r3), at the current matrix
    {"game_Perspective", 0x800CA6F0u, true},      // (out r3, field of view f1, aspect f2, near f3, far f4)
    {"game_CullPlanes", 0x80020AB8u, true},       // (eye r3, turn r4, field of view f1, aspect f2, offsets f3 f4)
    {"game_BananaDetail", 0x80069454u, true},     // which of a banana's models, by its size on the screen
    {"game_DrawBumper", 0x8006BC34u, true},
    {"game_DrawStageThing", 0x8006C1ECu, true},   // a stage's own bumpers: the birds, the storm's flames
    {"game_DrawLine", 0x8009B538u, true},         // (from r3, to r4): a line, a spark's
    {"game_FramePoolTake", 0x80085B88u, true},    // (bytes r3): room in the pool below, for a line and the rest
    {"game_FramePool", 0x80292E60u, false, "game_FramePoolTake"},  // what is drawn later: {next, start, size, left}, emptied each frame
    {"game_SoundTimeSpent", 0x80101150u, true},   // MusyX: microseconds since the sound's last interrupt
    {"game_Cameras", 0x801EEF00u, false, "game_ApplyCamera"},         // five, 0x284 bytes each
    {"game_Mode", 0x802F1B92u, false, "game_ApplyCamera"},            // a halfword: 1 in the menus where a game is chosen
    {"game_CurrentCamera", 0x802F1C3Cu, false, "game_BananaDetail"},  // a pointer to one of them
    // Where many things of a kind load their matrices (mtxtag.cpp: + the call's return offset).
    {"game_LoadMatrices", 0x8009AA24u, true},         // (matrix r3, slot r4): a position matrix and its normal matrix
    {"game_DrawShapeLater", 0x8008F528u, true},       // + 0x3C: the sorted draw, r24, with its shape at + 0x40
    {"game_DrawModelNow", 0x80031350u, true},         // + 0xDC: the model in r29
    {"game_DrawModelFadedNow", 0x800315E4u, true},    // + 0xEC: in r28
    {"game_DrawModelOpaque", 0x80033B7Cu, true},      // + 0x74: in r30
    {"game_DrawModelTranslucent", 0x80033D5Cu, true}, // + 0x74: in r30
    {"game_DrawModelFaded", 0x80033F44u, true},       // + 0x80: in r30
};
