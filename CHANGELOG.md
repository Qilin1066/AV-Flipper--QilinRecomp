# Changelog

## [Unreleased]

- Windows: the start is a little shorter. The graphics driver is loaded while the window is made, not after it (0.13 s on the computer this was measured on).
- "Previous saves": after the clock of your computer was ahead and then set right, the copies made since are listed under the date they were made on. They stood under a date still to come.
- The launcher's download line and building time are wholly in German, French, Spanish and Italian: the time left and the seconds were in English.
- "The image is damaged" is said only when the image is. A full drive or a folder that can't be written to is named for what it is.
- Windows: with a very long folder path, the launcher finds the files of a disc's folder, on a network drive too.
- Windows: when the connection breaks off during an update or another download, the launcher goes on from there. It took what had come for the whole file, refused it and began again from the start.
- An update that was cut off is finished at a later start, once the new version's own files are seen to be whole, and its folder (over 1 GB, beside the game's) goes. The old launcher stayed with the new version, and the folder stayed for good.
- An update that is cut off (the power, Task Manager) always leaves a "Play ..." file to start. In one short moment there was none.
- Mac: the game draws again. A name in the shader is a reserved word to Apple's Metal, which refused the whole shader. Tested with the drawing tests on an Apple M1, not yet in the game.
- Mac: textures seen from far away use the level of detail the game asks for, and the texture LOD bias setting works. Metal ignored both. Tested with the drawing tests on an Apple M1.
- The launcher's Update button finishes (launcher 43): the new version was put in place, but the launcher then stayed at "Unpacking and installing..." for good. 0.1.0 and 0.1.1 still do that when they update to this version: end the launcher (on Windows with Task Manager; restarting the computer does it too), then start it again, and the new version is there.
- Files of up to 100 MB that earlier versions could leave in the data folder, when the game ended while it saved its compiled shaders, are removed.
- Memory cards: a save another program (a virus scanner, a cloud folder) holds as the game starts is waited for, and if it stays held the game says which file it is. No second save is made beside it any more, and none is imported beside it.
- Memory cards: where a card's folder has two copies of one save, the game uses the one written last, says so once, and the settings menu shows which copy is used and which isn't. While the newer copy can't be read, the older one isn't played in its place.
- Memory cards: while another region's copy of a save is held by another program, your disc's own save is still seen.
- A save put back from the save history is the one the game plays, also when the card has another copy of it.
- Sound: on a device of a low rate (a Bluetooth headset while its microphone is in use, some old or simple devices), music and voices no longer have a harsh ringing over them. Tones such a device can't play came back as false ones; they are now taken out first. Every other device gets exactly the sound it did.
- The download has the full licence texts of the Vulkan headers beside the page that names them.
- Android: when the phone runs short of memory and ends the recompiler or the linker, the build starts that step again, up to twice, instead of stopping.
- Android: when the app was ended in the middle of a copy or a build, it says so the next time it opens.
- Android: a game that isn't whole on the storage is built again instead of being called ready.
- Android: in split screen or an upright window the touch buttons are as wide as a thumb, where they had shrunk to half of that; the size you chose for them counts there too.
- Memory cards: a file in the card's folder that can't be read at all (no right to it, a damaged disk) no longer keeps the game from making or importing saves. A message names the file and says to move it away.
- Windows: with the data folder deep in other folders (about 200 characters and more), the game's memory cards and their previous saves work. The saves couldn't be written there.
- Memory cards: when this disc's own save is held by another program and the game plays another region's save in its place, a message says so and names both.
- Android: after Stop, the next build begins once the stopped program has really ended.
- Android: a second tap on Play while the game's screen opens no longer ends the game that is starting.
- Android: when the game is opened from the recent apps after it was removed, or after an update that needs a new build, the app's own screen comes up and says what to do. An error in Android's own words came up instead.
- Android: when the device doesn't give the app its shared storage, the app says that your game is on it. It asked for the game again, as if you had never added it.
- Android: when an SD card or a USB drive is taken out during a copy, the app says in plain words what to do.
- Settings menu, Game page: "Disc speed" makes the loading shorter: the console's own speed (as it comes), 2x, 4x, 8x, or as fast as your device reads. At the fastest, Super Monkey Ball loads what it needs at its start in 0.8 s instead of 2.9 s, and the files of its first stages in 0.4 s instead of 1.5 s. In `<game>.ini`: `[console] disc_speed`.
- Android: a saves file that was cut off while it was copied is refused, also when the cut lies exactly between two files, and nothing is changed. It was taken for a whole one, and only the saves before the cut came back. A file with a damaged name in it gets the same message.
- Windows: a file whose name holds half a character (Windows allows it, other programs rarely make one) no longer ends the program when it lies beside a disc.
- A `gamecontrollerdb.txt` saved in Windows' Notepad as "Unicode" is read. No layout was found in it, and one saved as "UTF-8 with BOM" lost its first.
- Android: the phone's screen is asked for the rate of the game's pictures where the frame rate is the game's own, 60 or a number of yours. A 90 Hz screen can then show each for the same time, and one at 120 Hz needn't refresh twice for each.

## [0.1.1] - 2026-12-25

- Phones, tablets and iPads: leaving the game for another app or the home screen stops it properly again. The picture, the sound and the game's time stand still, after a save under way is finished (three seconds at most), your settings are written at once, and the game goes on where it was when you come back. The system's message that the app is leaving didn't reach the game before.
- Android: closing the app from the list of recent apps gives the game up to five seconds to finish what it is writing, also a save it was in the middle of.
- The launcher (now version 42), on Linux: started from another launcher that is an AppImage, the build and the game no longer get that program's own libraries; the bundled compiler ignores a developer's include and library settings; when the system's security rules (SELinux, AppArmor) refuse to start the compiler, the message says so; on Bazzite and Fedora Atomic it suggests rpm-ostree for Vulkan, and a disc kept in the download folder is found again after the folder is moved.
- Plainer words where another region's or revision's disc is used, for force feedback and for surround sound: they are called experimental or not officially supported, in all five languages.
- RecompLauncher knows all four games' saves, F-Zero AX's rankings, machine settings and licence cards included, for its save backups and cloud saves.

## [0.1.0] - 2026-12-25

The first release, an early test version.

### Changed

- Android: importing saves is all or nothing. If the phone runs full or a file can't be replaced half-way, the saves you had are put back, and a folder where a save belongs is left alone; Undo also takes away the files the import had added.
- A frame no longer hangs now and then when the game changes a texture while it is being read.
- Starting the game again (a reset, a change of settings) also works from a long path on a network folder.
- Texture packs: Reload also finds newly added files with Dolphin's names (`tex1_...`).
- Short timed waits of the game are no longer mistaken for idling. (It takes effect when the game is built again.)
- Less work for the processor: compares and the small data areas' addresses are known when the game is built. Each game is built once more after this update.
- Pictures between frames: a texture that turns about a point (a rotor, a fan) turns between frames too, no longer shrinking towards the middle; and a scene that stands still isn't drawn again for each of them.
- The resolution, the window's size and the graphics card's memory: a scale the card has no memory for is refused and said, and the game goes on at the one before; the picture follows the window while it is being resized.
- A start that ended in the graphics driver is noticed the next time: the game first leaves out other programs' overlays, and says so.
- Sound waits longer only when the computer needs it, and gives the time back afterwards; opening a slow sound device no longer stops the picture; two devices of the same name can be told apart.
- Settings changed by hand while a game runs are kept as `<game>.ini.edited` when the game writes its own, and a file that hasn't changed isn't written again.
- The project now stands on the runtime of the Qilin GameCube recompilations, taken from Billy Hatcher QilinRecomp 0.5.4: one runtime for Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and F-Zero AX, and one program for each.
- The picture is nearer the console's documentation in eight points, carried over from Billy Hatcher QilinRecomp. In two captured race frames of F-Zero GX about 0.1% of the pixels change, by at most 5 of 255; a captured frame of Super Monkey Ball 2 is identical; Super Monkey Ball and F-Zero AX were not compared:
  - at the console's colour depth, the dither comes after the fog, so fogged surfaces are dithered too;
  - a mirrored viewport (a negative width or height) lands exactly where the plain one does, no longer a sixth of a console pixel off;
  - 16-bit depth copied as the console's library asks for it puts its two bytes where a texture reads them;
  - an indirect texture's matrix has its scale's sixth bit, so scales from 2^15 on work;
  - an indirect texture can take the level of detail from the unmoved coordinate, where the game asks for it;
  - a Z texture is the last active stage's, not the last one sampled anywhere;
  - gamma applies to copies to the frame buffer only;
  - a copy of the frame buffer in RGB565 or RGB5A3 has exactly the colours of a texture with the same bits: the top bits repeated below, no longer the nearest fraction of 31 or 63 (one step of 255 in some values).
- Fog that a game thickens towards the sides of the picture (the range adjustment) follows the patent and the console's library: ten factors at every 32 pixels from its centre. It was another curve before, so every picture that uses it changes. Two captured race frames of F-Zero GX and one of Super Monkey Ball 2 have it switched off and are unchanged. With a wide picture the factors still go by the game's own 640 columns.
- The earlier register-level boot probe is kept as a side tool behind `-DAVF_PROBE=ON` (`docs/probe.md`).
- `main.dol` is recognised by its SHA-256, and disc images and extracted folders are read without DolphinTool.

- Restoring an earlier save is carried out once. Cut short at the wrong moment (a crash, a power cut), it could be carried out again at a later start, over newer saves.
- Things the console passes over no longer stop a game: a display list outside the memory or inside another, a texture loaded to nowhere, an interrupt nobody handles, and some unused sound registers. The log names them.
- Signing out of Windows or shutting it down ends the game as closing it does, and a crash waits a moment for a save being written.
- Short graphics memory while a frame is sent, and a window the driver refuses for a moment, are tried again before the game gives up.
- A settings file marked read-only is replaced when you change a setting, instead of the change being lost.
- Two controllers of the same make keep their players after the program or the computer is started again.
- Each graphics card keeps its own prepared effects, so going back and forth between two cards no longer means waiting for them again; two cards of the same name can both be chosen, and the menu says why the chosen one isn't used.
- The game's own reset keeps the log of the run before it.
- Pictures between frames: a cut that only changes the zoom is no longer blended into a smear.
- "Back to the defaults" for a player's controls asks first.
- Turning Vsync on or off in full screen also picks the display mode that suits it, and on a Mac the sharp mode is kept.
- The window can't be made smaller than 320x240.
- A press on a controller that ends "Look at the picture" no longer works the menu as well, and an F9 report asked for just before the game is closed is still written.
- A rumble a controller refused is still told to stop, and controllers that vanished without a word give their place back.

### Added

- Settings menu: **Menu size** (50 to 200 percent), **For a slow device** and **For a fast graphics card** (several picture settings at once), **Picture back to the defaults**, and **Try the rumble**.
- Texture packs with Dolphin's file names (`tex1_...`) load as they are. Tried with made-up textures only, not with a ready pack.
- Android: the touch controls step aside while a controller is used and come back at the next touch, and have a size and a strength of their own. Without a touch screen they are off from the start.
- Android: "Remove a game..." frees the room of a game's disc copy and build and keeps its saves; and the saves and settings that a restore replaced can be put back.
- A version tag builds the downloads and publishes them (`docs/design.md`, "Releases"). It has never run.
- The settings menu's window keeps its place and whether it was maximised, as well as its size.
- Pausing by itself, on the Display and Controls pages: once the computer has slept (on), and, off until switched on, while another window has the focus and when a controller that was playing is disconnected.
- "Open the data folder" and "Copy details for a report" at the foot of the settings menu's Game page. The log now says which settings differ from the defaults (never the names of your devices), and names the computer and the graphics driver.
- Android: Back up saves and Restore saves on the app's start screen put the saves and settings of all four games in one ZIP and read them back, also on another phone.
- Back and Start together, which open the settings menu from a controller, no longer reach the game on the way there. On Linux the menu says when a controller is connected but may not be read.
- A game that is stopped by an error says so in a window with the reason and where the log is, on every way it can end.
- The mouse cursor hides after three seconds without the mouse over the game's window, and comes back when it moves, clicks or scrolls, or leaves the window.
- European and Japanese versions and other revisions of the four games are no longer refused: the build describes such a disc by its likeness to the known one, or stops and lists what it didn't find. A library routine the game may never call doesn't stop the build: it is named, and the game stops if it calls it. The app and the game say in five languages that it is another release.
- Many more kinds of disc file: `.7z`, `.gz`, `.xz`, `.zst` and `.bz2` archives, every common way of packing a `.zip`, images and archives in parts, NKit's first format, and `.tgc`. A file is told by its contents, not its name. RAR, CHD and other files that can't be used are named, with what to do.
- `qilin-disc unpack` and `qilin-disc unpacked`: the image in an archive, and the list of what was unpacked (`--delete` removes it).
- The Android app compiles several files at once, as many as the phone's cores and free memory allow, and says once what a disc it can't use is.
- The Android APK is always signed, so that it installs: with the release key, or as a test build with the building computer's own.
- Pictures between frames: a model stretched at an angle to its own axes keeps its size as it turns. Its matrix was blended number by number, which shrinks what turns between two of the game's frames (by 1% at 16 degrees, by half at 120); it is now split into a rotation and a stretch, as in Mario Kart: Double Dash, where players saw it on the karts' wheels. Not seen in the four games here.
- A wide picture and pictures between frames for all four games. The F-Zero games' own 16:9 picture is used from 16:9 on.
- Motion control for both Super Monkey Balls: tilting a controller with motion sensors, or the phone, tilts the stage. Off until it is switched on in the settings menu's Controls page, with its strength, either direction turned over, and a level position set by a button. A stick that is pushed wins; one that is worn and rests a little off its middle is ignored. Tested with made-up controllers only, not yet with a real one or a phone.
- Steering wheels and pedals for F-Zero GX and AX, also ones that aren't a controller to the system: the axes and buttons are assigned in the Controls page. Tested with a made-up wheel only, not yet with a real one.
- Force feedback for F-Zero AX on such a wheel, off until it is switched on in the Controls page, with its strength and a switch for wheels that push the other way. Start weak, and use the switch if the wheel is pushed the wrong way.
- F-Zero GX's staff roll shows the pictures of a cup's races.
- Music that a busy PC interrupted goes on as it should, in all four games: it could stop for good in the Super Monkey Balls and stutter to its end in the F-Zeros.
- The launcher of the family's other projects as it is now (40): five languages, a read-only folder explained, no cut titles; the big files can go to another folder or drive, split disc images are joined, and a stopped download goes on where it was. The first start after this update compiles each game once in full.
- The Android app goes on copying and building while you use another app or the screen is off, and a notification says when it is done. A build can be stopped and goes on from there.
- The Android app says why a game closed by itself, which Vulkan version the device has when it is too old, and when there is no app to choose files with; it counts the room Android can free, and keeps clear of the status bar on Android 15.
- The settings menu, its notices, the message boxes and the Android app speak English, German, French, Spanish and Italian, in the system's language; the Game page has a setting for the game's menu. They are machine translations that no native speaker has read yet.
- A player's guide for the four games (`docs/playing.md`): starting, keys and controllers, motion control, wheels, saves, the picture and what to do when something goes wrong.
- What the Android app says of a disc it can't use, why a line of the settings file didn't read or a save couldn't be kept, and the iPad app's messages are in the five languages too.
- Memory cards in the settings menu: the saves on each card listed, copied out to a `.gci` file, brought in (`.gci`, `.gcs`, `.sav`) or deleted, and card B put in or taken out while the game runs.
- The settings menu's Game page saves a screenshot or a bug report by a button, for touch and controllers; on Android each goes where you choose. Neither holds the menu, and neither makes the game wait for the disk.
- The first build of a game waits less for one large file on a PC with many cores: the C++ is split into files of like size. The Android app keeps what it has compiled, so a build that was stopped goes on from there and an app update compiles only what changed.
- F12 saves a picture of the game (`screenshots`), and the window comes back at the size it was left.
- Controllers: back paddles, Share and the touchpad can be assigned; quick taps between two reads count; two controllers of one kind are told apart.
- The sound follows a change of the Windows volume or of the device's rate, and fades instead of clicking when it is interrupted. A sound device that hangs is no longer gone back to every few seconds, with a silence each time.
- On Android, the settings menu exports a save to a place you choose and imports one the same way, and names no keys a phone doesn't have.
- On Android and iPad, a save under way as the app is left is finished first, for three seconds at most, so that it isn't lost if the system then ends the app.
- F-Zero AX says so when its rankings or machine settings can't be saved.
- A restart that waits for the game's save is no longer forgotten when the graphics driver stops meanwhile.
- The Android app makes its picture's surface again when it comes back from the background, instead of relying on the driver to report the old one lost.
- The Android app is 76 MB instead of 108, and its compiler files and each built game take far less room on the phone: debug information was left in them. Its help says how much room a build needs.
- The Android app looks at the free space before it builds a game: it says how much is needed when there is clearly too little, and asks first when it is close.
- The Android app asks for the permission to vibrate, which Android grants by itself: a controller's rumble may need it. For copies and builds in the background it asks to show notifications; refused, everything still works.
- The Android app can stop the copy of a disc image, and says what to do when the phone is full or the file can't be read.
- A report of a crash names the game's own address it happened at.
- Sound at the console's true rates (48042.7 and 32028.5 Hz).
- A slow host drive makes a load longer instead of stopping the game.
- A graphics driver that stops while you play no longer ends the game: the window closes for a moment, everything is made again and the game goes on. If it happens three times in two minutes, a message says so; saves stay safe.
- On phones and other GPUs that can't set blending per draw, a new effect's pipeline is built beside the drawing instead of in it, and "Starting..." stays until those of the first picture are there.
- Most hitches where a new scene begins are shorter: its textures and buffers are made beside the drawing.
- On those GPUs the effects each game is known to use are built from the start, so few are left to wait for (`tools/blend_states.py`).
- On Android, building pipelines and other background work leave the phone's fastest cores to the game.
- A display list the game makes again while the GPU thread is behind no longer changes a frame already sent.
- F-Zero AX's arcade hardware: coins, licence cards, the test menu and the rankings (`docs/triforce.md`).
- F-Zero GX's main module, which is on the disc in a scrambled file, is made by running the game's own loader out of your disc (`recomp/src/module_loader.cpp`).
- Each game's description: its SDK functions, its REL modules and its plan (`recomp/src/builds*`, `data/`).
- CI on Linux (x86-64 and ARM64), macOS and Windows, with address, undefined-behaviour and thread sanitizers.
- A check that fails CI when a disc image, DOL, REL, lifted code or unlisted binary is in any commit (`.github/scripts/check_no_game_data.py`).
