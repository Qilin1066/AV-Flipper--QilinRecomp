# Changelog

## [Unreleased]

- On an iPad, settings changed just before you leave the app are kept.
- If the settings file is found empty or cut short, your last good settings come back.
- Memory cards on a network folder or a slow drive no longer hold the game up.
- A short lack of graphics memory (a screenshot, a texture, an effect) no longer ends the game.
- Linux and macOS: some rare crashes left the game hanging. It now ends as after any other crash.
- A stick or key that hangs after the settings menu closes no longer blocks the other controls.
- Short knocks of rumble between two pictures are felt.
- Full screen taken to another monitor picks the refresh rate that suits that one.
- PNG textures and captures work in long Windows paths.
- Pictures between frames move more evenly: each is made for the refresh it is shown at. Now and then two showed the same moment.
- When the graphics card can't keep up, fewer pictures are drawn between the game's frames, so the game itself stays on time.
- iPads that are hot or in Low Power Mode draw no more than 60 pictures a second meanwhile.
- Settings menu, Controls page: "Test the controllers" shows each controller's sticks, triggers and buttons as you move them, and its battery. Every button can be tried: the controllers leave the menu alone meanwhile, and B (Circle) held for a second ends the test.
- Sound can be switched off and on with a key or button of your choice (Controls page) or in the menu. The volume stays as it was.
- Sound: the same on both sides (mono), a balance between left and right, and a night mode that makes loud moments quieter and quiet ones louder. All are off until you choose them.
- Picture: brightness, contrast, gamma, saturation, and an aid for weak red, green or blue. All are off until you choose them.
- Display page: a "Balanced" button between "For a slow device" and the fast one, and "Least delay" for the shortest way from your press to the picture.
- F3 also says what holds the frame rate back: the graphics card or the processor.
- A single Joy-Con held sideways and an arcade stick can be played with without setting anything up.
- The settings menu needs less of the processor and graphics card while you don't touch it, and so does the F3 readout.
- Shaders that were compiled while you play are saved in the menu and after you quit, not in the middle of play, and the window closes at once.
- SMAA, FSR and the pictures between frames give their graphics memory back soon after you switch them off.
- Grey textures take a quarter or half of the graphics memory they took, with the same picture.
- A little less work for the graphics card where the game copies its picture; the picture is the same.
- Texture packs take less work to load, and screenshots and dumped textures are smaller files.
- A troubleshooting page (docs/troubleshooting.md): what the launcher's and the game's messages mean and what helps.
- Android: with another app's window or a floating panel in front, a touch or a button press on the game makes it go on. It stood still or took no control for as long as the other window was there. A game paused like that now says so on the picture.
- Android: the phone's status and navigation bars no longer lie over the game.
- Android and iPad: memory only kept for later is given back when the system runs short of memory.
- When the graphics driver stops, the log says the reason the driver gives, where it gives one.
- A model, matrix, texture, palette or picture the game looks for outside the console's memory is left out and noted in the log. It ended the game. The same for writes to the picture's own pixels.

## [0.2.0] - 2026-12-27

- The settings menu and the hint at the start call Back and Start by the names on your controller: View and Menu, or Create and Options, instead of an Xbox 360 controller's.
- When the graphics driver is away for a while (an update can take a minute), the window waits for it and can be closed. The game ended if the driver wasn't back within a second.
- Windows: a texture pack's picture in a folder with half a character in its name (rare) is passed over; it ended the game.
- When the graphics driver stops or restarts while you play, each player keeps the same controller. Two players could find theirs swapped afterwards, by who pressed a button first.
- Less work for the processor: models that don't change are prepared once and kept, instead of anew for each picture, and the drawing commands take a shorter way to the graphics processor. The pictures are the same.
- Pictures of many small parts take less work: a test picture of 1,080 parts, each with its own material and place, is prepared in 12 to 21% less time.
- Super Monkey Ball (Europe) can be built, and plays. It is described by its likeness to the USA disc, as other unlisted releases are: no wider picture, pictures between frames or motion control for it yet.
- Discs of other regions: more of what the game needs is found by where it stands in the program, so more of them build, and with working saves.
- Games in PAL picture sizes no longer show a solid colour now and then, as at the start or while a stage loads.
- The first time you start the game, its language is your system's, if your disc has it. It was always English. A language you have chosen stays.
- Android: with nothing set, the picture is drawn at the game's own size and frame rate, which asks far less of the phone. Both can be raised in the settings menu; what you have set stays.
- Android: a new installation pauses the game while another app is in front: in split screen, under the notifications, on a call's screen. It goes on when you are back. "Pause when another app is in front" in the menu turns this on or off.
- Steam Deck: in game mode the game starts full screen. Its small window was enlarged and blurred.
- When the game stops with an error, the launcher offers "Save crash report": one file with the logs and your newest F9 capture, to send with a report. Nothing is sent by itself.
- Android: another game's disc image (.iso, .rvz) is refused after its first bytes, with the code on its disc. It was copied whole first.
- Sound: on a Bluetooth headset whose microphone is in use, and other devices of a low sample rate, music and voices no longer have a harsh hiss or ringing over them. Every other device sounds exactly as before.
- "Previous saves" lists each copy under the date it was made on, also after your computer's clock was ahead and then set right.
- Memory cards: a save that another program (a virus scanner, a cloud folder) holds as the game starts is waited for. If it stays held, the game says which file it is, and no second save is made beside it.
- Memory cards: of two copies of one save the game uses the one written last and says so once; the settings menu shows which it is. The older one isn't played while the newer can't be read.
- Memory cards: while another region's copy of a save is held by another program, your disc's own save is still found.
- A save put back from the save history is the one the game plays, also when the card has another copy of it.
- Memory cards: a file in the card's folder that can't be read (no right to it, a damaged disk) no longer keeps the game from making or importing saves. A message names the file and says to move it away.
- Memory cards: when your disc's own save is held and the game plays another region's in its place, a message names both.
- Settings menu, Game page: "Disc speed" makes the loading shorter: the console's own speed (as it comes), 2x, 4x, 8x, or as fast as your device reads. At the fastest, Super Monkey Ball loads what it needs at its start in 0.8 s instead of 2.9 s, and the files of its first stages in 0.4 s instead of 1.5 s. In `<game>.ini`: `[console] disc_speed`.
- The launcher's download line and building time are wholly in German, French, Spanish and Italian. The time left was in English.
- The launcher calls a disc image damaged only when it is. A full drive or a folder that can't be written to is named for what it is.
- Windows: a download or update in the launcher that breaks off goes on where it stopped. It began again from the start.
- The launcher finishes an update that was cut off (a power cut, say) the next time you start it, and its leftover folder of over 1 GB is removed. A "Play ..." file to start is always there.
- The launcher's Update button finishes. 0.1.0 and 0.1.1 still stay at "Unpacking and installing..." when updating to this version, though it is in place by then: end the launcher (on Windows with Task Manager, or restart the computer) and start it again.
- The launcher waits longer for an antivirus that is still reading the game it has just built, and tries once more when one is in the way, where the build used to fail.
- The launcher says so when its folder is on a drive that was taken out during a build, or when the drive with the temporary files is the full one.
- Linux, Steam Deck, Mac and Android: on a device busy with other programs the game's work goes first, as it already did on Windows. On Android the system is also told how much time the game's pictures need, so that it gives them fast enough processor cores.
- Building leaves less on the disk: the recompiled code goes once the game is built (not on a Mac), and on Linux no second copy of it stays in your home folder.
- "Room on the disk" in the launcher also shows the download itself and what updates that didn't finish left beside it, which can be removed there.
- The launcher's line on which file to choose is in German, French, Spanish and Italian too.
- Windows: the game starts a little sooner.
- Windows: the launcher finds a disc's files in a very deep folder, on a network drive too.
- Windows: memory cards and their previous saves work with the data folder deep in other folders (about 200 characters and more). The saves couldn't be written there.
- Windows: a file with half a character in its name (rare) no longer ends the program when it lies beside a disc.
- Mac: Apple's Metal accepts the game's shader again. It had refused it, and nothing was drawn.
- Mac: textures seen from far away have the detail the game asks for, and the texture LOD bias setting works. Metal ignored both.
- A shadow, or another picture the game draws first and then lays over the scene, no longer goes missing now and then on an NVIDIA graphics card.
- Android: when memory is short and Android ends a part of the build, that part is started again, up to twice, instead of the whole build stopping.
- Android: a copy or a build that was cut off is told of when you next open the app.
- Android: after a phone went off during a build, a game that isn't whole is built again instead of being called ready.
- Android: in split screen or an upright window the touch buttons are as wide as a thumb, at the size you chose. They had shrunk to half of that.
- Android: after Stop, the next build begins once the stopped one has really ended.
- Android: a second tap on Play while the game opens no longer closes it.
- Android: plain messages, with what to do, when the game has to be built first, when an SD card or USB drive is taken out during a copy, and when the phone doesn't give the app its storage. In that case the app asked for the game again; it now says that your game is still there.
- Android: a saves file that was cut off while it was copied is always refused, and your saves stay as they are. One cut exactly between two files was taken for whole, and only the saves before the cut came back.
- Android: the screen is asked for the rate of the game's pictures (with the frame rate at the game's own, 60 or a number of yours). A 90 Hz screen can then show each for the same time.
- Leftover files of up to 100 MB in the data folder, from a game that ended while it saved its compiled shaders, are removed.
- The download has the full licence texts of the Vulkan headers.
- A `gamecontrollerdb.txt` saved in Windows' Notepad is read in full. One saved as "Unicode" gave no layouts, one saved as "UTF-8 with BOM" lost its first.
- The screen may turn off, as in other programs, once the game has been paused and untouched for a minute: its menu is open or it waits behind another window. The game kept it lit, on a phone until the battery was empty. The game and its sound wait where they were.
- Android: while the phone's battery saver is on, or Android's battery mode is chosen for this game, no more than 60 pictures a second are shown, whatever the frame rate setting says. The menu says so.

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
- Texture packs with Dolphin's file names (`tex1_...`) load as they are.
- Android: the touch controls step aside while a controller is used and come back at the next touch, and have a size and a strength of their own. Without a touch screen they are off from the start.
- Android: "Remove a game..." frees the room of a game's disc copy and build and keeps its saves; and the saves and settings that a restore replaced can be put back.
- A version tag builds the downloads and publishes them (`docs/design.md`, "Releases").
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
- Motion control for both Super Monkey Balls: tilting a controller with motion sensors, or the phone, tilts the stage. Off until it is switched on in the settings menu's Controls page, with its strength, either direction turned over, and a level position set by a button. A stick that is pushed wins; one that is worn and rests a little off its middle is ignored.
- Steering wheels and pedals for F-Zero GX and AX, also ones that aren't a controller to the system: the axes and buttons are assigned in the Controls page.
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
