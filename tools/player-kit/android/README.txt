AV-Flipper for Android — setup guide
=======================================

One app for four games: Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and
F-Zero AX. They are in development: they play in tests on Windows, but a game
may stop, show errors or not start here. The app is experimental and hasn't
been tested on a real device.

You need your own disc of each game: GMBE8P (Super Monkey Ball, USA), GM2E8P
(Super Monkey Ball 2, USA), GFZE01 (F-Zero GX, USA) or GFZJ8P (F-Zero AX,
Japan). Another region or revision is not tried by the project: it may build
and it may run, or the build stops and lists what it didn't find.

START HERE: THE APK (NO PC NEEDED)
Each release has AV-Flipper--QilinRecomp-<version>-android.apk. It builds
each game on the phone itself from your own disc image. Your phone needs
Android 13+, ARM64 and a Vulkan 1.3 GPU driver, and free storage for a copy
of the image and about 1 GB more for the build. The app checks the room before
it copies the image and before each build: it says so when it is short, and
doesn't start with clearly too little.
1. Download the APK on the phone and tap it to install (allow installs from
   your browser or file manager if Android asks). If Android says the app
   conflicts with the one installed, that one has another signature (a test
   build's): uninstall it first. That deletes its discs, games and saves.
2. Open AV-Flipper, tap Choose a disc image and pick your image: .iso, .gcm,
   .ciso, .gcz, .rvz or .wia, also in a .zip or .7z. The app copies the
   image (a .7z is unpacked once, which needs room for both) and tells
   which game it is. An image in several parts has to be joined first: the
   app is given one file only.
3. Tap that game's Build button. The screen stays on while it builds; keep
   the app open. If the build stops (the app was closed, memory or storage
   ran out), tap Build again: what is already compiled is kept.
4. The game's line then says ready: tap its Play button.
The list says for each game: not set up, disc added, building, or ready. Each
game keeps its own copy of the disc, build, settings and saves. After an update
of the app, tap each game's Build button once more: only what the update
changed is compiled again.

OLDER: BUILD THE APP ON A WINDOWS PC
Requires a 64-bit Intel/AMD Windows PC, an internet connection, several GB
of free storage, and your own disc image of the game. The app it makes holds
the one game whose image you chose.
Your phone needs Android 13+, ARM64 and a Vulkan 1.3 GPU driver.
This is an experimental Android build; physical-device testing is needed.

1. Download the release's android-setup-windows-x64.zip and extract the
   WHOLE ZIP. Open Set up AV-Flipper for Android.exe on your Windows PC.
2. Choose your game image (.iso, .gcm, .ciso, .gcz, .rvz or .wia, also in
   a .zip or .7z).
3. Click Create Android app. Missing tools are installed automatically:
   this first setup downloads Python, Java and the Android build tools
   from their official sources; allow time for it to finish.
4. When the app is ready, click Save Android app. Save the
   APK (named after the game, SuperMonkeyBall-Android.apk say) somewhere easy to find, then copy it AND your game image to your phone.
5. On the phone, tap that APK to install it. Allow installation
   from your file manager if Android asks.
6. Open the game's app on the phone, tap Choose a disc image and select the same
   image used on your PC. Wait for the copy to finish, then tap Play.

The PC creates the Android app; the phone installs and plays it.
Your game and the finished app stay local. No game data is uploaded.

OPTIONAL: INSTALL BY USB
After creating the app, connect one phone, enable USB debugging in its
Developer options and accept the phone's authorisation prompt. Click Install
by USB in the Windows window. Then open the app on the phone and choose
its disc image as above. Save Android app is the simpler file-copy option.

IF YOU STOP OR SOMETHING FAILS
Your game selection is remembered. Click Create Android app again to retry;
completed work is reused. New game images and kit versions get their own
build folder automatically. Options & build details contains logs, manual
Install dependencies, a custom build-folder option and the build-job limit.
Use one build job on a low-memory PC (about 1.5 GB RAM per compiler job).
If reporting a problem, include the log and say which step stopped.

PLAYING ON YOUR PHONE
Use touch controls or connect a controller. The touch controls are the
GameCube controller as the PC games map it: the stick at the bottom left; A, with B, X and Y around it, at the bottom right and Z above them; L and R
at the sides; Start at the top. Put a finger down anywhere else on the right
half and drag it to move the C-stick. Several fingers work at
once. Tap Settings in-game (or use Android's Back) for the touch-operated
settings menu, which pauses the game and has Quit the game. Its Game page
saves a screenshot or a bug report and asks where to put it. Controls &
setup help has the details. The touch controls step aside while you use a
controller and come back at the next touch; the app's start screen has their
size and strength, and a switch to leave them out. "Remove a game..." frees
the room of a game's disc copy and build and keeps its saves.
The app and the settings menu speak English, German, French, Spanish or
Italian, as the phone does (machine translations no native speaker has read).
F-Zero AX by touch: Z puts in a coin, Start starts, R accelerates, L brakes,
A boosts, the C-stick is the paddles, and Y puts the licence card in or takes
it out. At its first start it asks for the ends of the wheel and pedals: move
the stick all the way each way, press R and L, then Start.
The game's reset and restoring a save close the game for a moment and open
it again.

MANUAL BUILD: WINDOWS, LINUX OR MACOS
Advanced users can download android-arm64.zip instead of the Windows setup.
1. Unpack the matching desktop release. Its kit/ folder supplies qilin,
   qilin-disc and qilin-dsp. Use the same kit version on both platforms.
2. Install Python 3.10+, JDK 17 and Android SDK tools: Platform 35,
   Build Tools 35.0.0, NDK 29.0.14206865 and CMake 3.31.6, from their
   official sources. Set ANDROID_HOME and JAVA_HOME. Gradle 8.12 downloads
   on the first build. A separate NDK r29 can be supplied with --ndk.
3. From the folder containing build-apk.py:
   python build-apk.py "/path/to/your-disc.iso" --tools "/path/to/desktop/kit" --work "/path/to/android-build"
   Choose a new/empty build folder. To retry, add --resume with the same
   disc, kit and folder. --jobs 1 reduces memory use.
4. Your finished app is in android-build, named after the game. Install it
   on your phone, choose the same game image in the app and tap Play.

BUILDS, UPDATES AND PRIVACY
Build folders and verified tools live under
%LOCALAPPDATA%/qilin/avf-android-builder. The app is a non-debuggable personal
build signed with your PC's local Android key. The same key used by older
versions is reused (normally %USERPROFILE%/.android/debug.keystore). Keep
that key for future app updates. No shared key is supplied in the download.
Generated code and personal APKs contain your game's code: keep them private.
Public downloads contain only the runtime, setup app, tools and notices.

DOWNLOADED TOOLS
The Windows setup downloads Python, Java (Eclipse Temurin OpenJDK 17) and
the Android build tools from their official sources, at the pinned URLs and
SHA-256 digests in dependencies.json. They are downloaded on your PC and
kept in their own installations; they are not included in the ZIP. Android
SDK Manager verifies the SDK packages it installs. Gradle's download also
has its pinned checksum.

REPORTING RESULTS
Use Save troubleshooting log on the start screen. Report the phone/tablet
model, Android version, chipset/GPU, driver version if known, kit version,
and what worked or failed. Test launching, how far the game gets,
sound, the touch stick, C-stick drags, several fingers at once, controller input, touching the
settings menu, background/resume, saving, and reopening the app.
Disc imports are in the app's external files folder; saves, settings and
logs are private app files. Uninstalling clears them. Back them up first:
Back up saves on the start screen writes the saves and settings of all games
to one ZIP where you choose, and Restore saves reads it back, also on another
phone. For a single save: Settings in the game, the Game page, Memory cards.
Export there asks where to put a save, and Import brings one back.

Source: https://github.com/Qilin1066/AV-Flipper--QilinRecomp
The release's matching source archive/tag includes the runtime and build
scripts; dependency versions and licences are in CMakeLists.txt and
LICENSES/. See LICENSE.txt for this project's terms; third-party components retain
their own licence terms.
