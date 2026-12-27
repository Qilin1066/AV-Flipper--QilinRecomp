# Playing: a guide

For players of Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and F-Zero AX. Nothing here needs any programming, except where there is no download yet: the [releases page](https://github.com/Qilin1066/AV-Flipper--QilinRecomp/releases) lists what there is, and [the README](../README.md#building) says how to make the games from your own discs.

**This is an early test version.** The games are in development, so please say what you find.

## Starting a game

You need your own copy of the game in the release this project knows: see [Your disc](../README.md#your-disc) for the four discs and the kinds of file. Another region or revision is not officially supported: it may build and it may run, and the build stops with a list if it doesn't find what it needs. The game says at its start that it is another release, and whether something it can do without wasn't found; if that is a part of the memory card's code, it can't save.

| With | Do this |
|---|---|
| your own build | start the program with your disc: `supermonkeyball <your disc>`, or `supermonkeyball2`, `fzerogx`, `fzeroax` |
| Windows, from the source | the `Play <game>.bat` files |
| Linux or macOS, from the source | `./avf.sh smb --disc <your disc>` (or `smb2`, `gx`, `ax`) |
| a download, once there is one | its window lists the four games. Choose your disc, wait for that game's build (once, a few minutes), click Play. Its own README has the details |
| Android, once there is an app | [the Android guide](../tools/player-kit/android/README.txt) |

You need a graphics driver with Vulkan 1.3. A first start can show "Starting..." for a while. The four games keep their settings and saves apart.

## Kinds of disc file

A file is told by what is in it, not by its name.

| Your file | What happens |
|---|---|
| `.iso`, `.gcm`, whole, trimmed or scrubbed | read as it is |
| `.ciso`, `.gcz`, `.wia`, `.rvz` | read as it is |
| `.nkit.iso`, `.nkit.gcz` (NKit's first format) | read as it is |
| `.tgc` | read as it is |
| a `.zip` or `.gz` with one of these in it | read in place |
| a `.7z`, `.xz`, `.zst` or `.bz2`, or a `.zip` packed in one of the newer ways | unpacked once, which needs room for the whole image |
| in parts: `.iso.001`, `.part1.iso`, `.7z.001`, `.z01` with its `.zip` | joined as it is read; keep all parts in one folder. Not on Android, where the app is given one file |
| a folder with `sys` and `files` | read as it is; not on Android |
| `.rar` | not read: unpack it first (7-Zip can) |
| `.chd` | not read: turn it back into an ISO with `chdman extractraw` or `extractdvd` |
| an arcade GD-ROM image (`.chd`, `.gdi`, `.cue` with `.bin`) | not read: such discs are encrypted, and this project has no key |
| `.wbfs`, `.wdf` | not read: `.wbfs` holds Wii games; turn a `.wdf` back into an ISO |
| `main.dol` or an `.elf` alone | not enough: the whole disc is needed |
| an archive with several discs or a password in it | unpack the one you want first |

What was unpacked is kept in `%LOCALAPPDATA%\qilin\discs` on Windows, `~/.cache/qilin/discs` on Linux and `~/Library/Caches/qilin/discs` on a Mac (or the folder in `AVF_DISC_CACHE`), so that it is done only once. You can delete it at any time, by hand or with `qilin-disc unpacked --delete`; `qilin-disc unpacked` lists it. On Android the unpacked image takes the archive's place in the app.

`qilin-disc verify <your disc>` reads all of it and says whether it is damaged.

## The settings menu

**F1** or **Esc**, or **Back + Start** together on a controller, or the **Settings** button on a phone. The game pauses. The menu has three pages, Controls, Display and Game, and speaks English, German, French, Spanish and Italian (Game page, Language).

| Key | Does |
|---|---|
| F3 | shows how long each picture takes |
| F9 | saves a bug report |
| F11, Alt+Enter | full screen |
| F12 | saves a picture of the game |

"Menu size" on the Game page makes the menu and its notices larger or smaller.

"Disc speed" on the Game page makes loading shorter: the console's own speed (as it comes), 2x, 4x, 8x, or as fast as your device reads the disc file. It takes effect at once. Only loading changes, not the speed of the game. (In `<game>.ini`: `[console] disc_speed = console|2x|4x|8x|instant`.)

The game can also pause by itself: while another window has the focus, once the computer has slept (both on the Display page), and when a controller that was playing is disconnected (Controls page). The pause after sleep is on; the other two are off until you switch them on.

## Keys and controllers

These are the defaults. The Controls page changes them: click Add beside a control and press what you want for it. "Back to the defaults" undoes it all for that player.

| GameCube | Xbox controller | Keyboard (player 1) |
|---|---|---|
| A | A (bottom) | X |
| B | X (left) | Z |
| X | B (right) | C |
| Y | Y (top) | S |
| Z | RB or LB | D |
| L, R | LT, RT | A, Space |
| Start | Start | Enter |
| Stick | left stick | arrows |
| C-stick | right stick | I K J L (up, down, left, right) |
| D-pad | D-pad | T G F H (up, down, left, right) |

A PlayStation controller's buttons are the Xbox ones in the same places. On a Switch controller, A, B, X and Y are the GameCube's buttons of the same letter. The keys are named by their place on a US keyboard; the menu shows what yours calls them.

Up to four controllers play. Each takes the next port when a button on it is first pressed; the Controls page can give a port to one controller instead.

**F-Zero AX** is an arcade game with controls of its own, and these are fixed. Put in a coin first, then press Start:

| F-Zero AX | Xbox controller | Keyboard |
|---|---|---|
| Coin | Back | 5 |
| Start | Start | Enter |
| Steer, tilt | left stick | arrows |
| Accelerate, brake | RT, LT | X, Z |
| Paddles | LB, RB | A, S |
| Boost, confirm | A (bottom) | Space |
| Licence card in or out | Y (top) | C |
| Camera views | D-pad | 1 2 3 4 |

At its first start it asks for the ends of the wheel and pedals: steer all the way left and right, tilt all the way up and down, press the accelerator and the brake fully, then Start. Coins, licence cards and the test menu: [F-Zero AX, Playing](triforce.md#playing).

## Motion control (both Super Monkey Balls)

Off until you switch it on: Controls page, "Tilt the stage by tilting the controller". It is for controllers with motion sensors (DualSense, DualShock 4, Switch controllers) and for a phone itself.

1. Hold the controller as you like to play and press "Set level".
2. If the stage tilts too little or too much, change "Tilt strength". If it tilts the wrong way, use the two Invert boxes.
3. "Set level (while playing)" can be put on a key or button.

The stick still works, and wins while you push it. The menus need the stick or the D-pad.

## Steering wheels (both F-Zeros)

A wheel that your system takes for a controller is listed under Controllers and played as one. Any other shows up under "Steering wheel and pedals" on the Controls page. Click Set beside Steering, Accelerator and Brake, and turn or press what it asks for. "Steering range" is how far you have to turn for full lock.

- **F-Zero GX:** the wheel's buttons are assigned in the controls table below it, and you can choose what each pedal presses.
- **F-Zero AX:** the cabinet's buttons (paddles, boost, views, coin, card) have a table of their own there. After setting up a wheel, do the adjustment of its ends again from the game's test menu.

**Force feedback** is for F-Zero AX only, on a wheel set up this way, and off until you switch it on beside the wheel's settings. Leave "Force strength" low at first, keep your hands clear of the spokes, and use "Reverse the force" if the wheel is pushed the wrong way.

## Saves and memory cards

The games save as they did on the console, to memory cards that are folders on your disk. On the Game page, "Memory cards" lists the saves on both cards. There you can

- **export** a save to a `.gci` file,
- **import** a `.gci`, `.gcs` or `.sav` file,
- **delete** a save,
- put card B in or take it out.

The game reads its save when it starts, so the menu offers a restart after an import. Before a save changes, the old one is kept: "Previous saves" on the same page has the last five of each and brings one back. F-Zero AX keeps its licence cards as files too ([how](triforce.md#playing)).

Everything of one game is in one folder, `<game>` being `supermonkeyball`, `supermonkeyball2`, `fzerogx` or `fzeroax`. The end of the Game page shows the exact place:

| System | Folder |
|---|---|
| Windows | `%LOCALAPPDATA%\qilin\<game>` |
| Linux | `~/.local/share/qilin/<game>` |
| macOS | `~/Library/Application Support/qilin/<game>` |
| iPad | the Files app: On My iPad, the game's name, qilin, `<game>` |
| Android | inside the app. Uninstalling it deletes the saves: Back up saves on its start screen writes them to a ZIP first, and Restore saves reads it back |

To back up, close the game and copy the folder.

## The picture

All on the Display page. Changes show at once, except where the menu says "from the next start"; the render resolution shows when you close the menu. "Original" switches to the console's own picture and back, to compare.

| For | Change |
|---|---|
| a sharper picture | Render resolution. Auto follows your window; each step costs much more GPU work |
| smooth edges | Anti-aliasing (MSAA) or SMAA |
| a wide screen | Aspect ratio, and HUD for where the displays sit |
| smoother motion on a fast display | Frame rate: pictures are drawn between the game's own 60. It adds one frame (17 ms) of delay |
| less delay | Frame rate 60, Vsync off (the picture may tear) |
| an old television's look | CRT television |
| a slow computer or phone | the button "For a slow device": Render resolution 1x, Frame rate 60, no smoothing |
| a fast graphics card | the button "For a fast graphics card" |
| the picture as it was at first | "Picture back to the defaults" |
| a texture pack | put its PNG files in `textures/load` in the game's folder and tick "Load texture packs". Packs with Dolphin's file names (`tex1_...`) work too |

## When something goes wrong

The launcher's own messages are in [troubleshooting](troubleshooting.md).

| What you see | Try this |
|---|---|
| It says the disc is another game, region or revision | A program plays the disc it was built from: build it from this one. Only [these four discs](../README.md#your-disc) have been tried |
| The build says that a release is not officially supported and lists what it didn't find | That release doesn't work yet. Send the line it gives: it has the disc's ID, hashes and counts, no game code |
| It says the disc can't be read | The image may be damaged: `qilin-disc verify <your disc>` reads all of it and says so. If it is, make the image from your disc again. If the file is on a network or sleeping drive, wait and try again |
| It says there is no Vulkan 1.3, or doesn't start | Update the graphics driver |
| "The graphics driver stopped" | The game goes on by itself. If it keeps happening, update the driver or lower the render resolution |
| It is slow, or the sound has gaps | Lower the render resolution, set Frame rate to 60, close other programs, raise "Sound latency" (Game page) |
| A program's overlay (Steam's, OBS's) seems to keep the game from starting | After a start that didn't get as far as a picture, the next one leaves such overlays out and says so. `QILIN_VULKAN_LAYERS=on` in the environment keeps them, `off` always leaves them out |
| No sound | Look at Volume and Sound device (Game page) |
| A button does nothing, or a controller plays the wrong player | Controls page: see what is assigned and which controller has which port |
| Lines of the settings file "didn't read" | Those settings are back at their defaults, the rest is kept. The old file is beside it, ending in `.bad` |
| A save is gone or broken | Game page, "Previous saves" |
| The settings are in a mess | Close the game, move `<game>.ini` out of the folder above and start again |

**Reporting a problem:** press F9, or "Save a bug report" on the Game page, when you see it. "Copy details for a report" there copies your system and changed settings as text. The report has pictures, your settings and the log. If the game closed, send `<game>.log` from its folder (`<game>.old.log` is the run before). Say which game, what you were doing, your system and your graphics card. Never send the disc image or anything from it.

## What nobody has tried

- Playing any of the games by hand, from start to end, or listening to them.
- Real controllers of any make. The tests use made-up ones, for motion control and steering wheels too.
- Force feedback on a real steering wheel.
- Any game on Android, a phone's touch controls or its motion sensors.
- Any game on Linux, a Mac or an iPad.
- A graphics driver that really stops; the recovery was tried with a simulated stop.
- F-Zero AX with linked cabinets. They aren't supported.
- The German, French, Spanish and Italian texts: machine translations that no native speaker has read.

How far each game has got in the tests is in the README's [Status](../README.md#status).
