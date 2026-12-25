#!/bin/sh
# The text of a release's page, the same whichever system's workflow makes the
# release first (one download per system, the four games in each):
#   tools/player-kit/release-notes.sh <version>
# What it says of each game's state comes from games.sh's GAME_STATE.
set -eu
version=$1
here=$(cd "$(dirname "$0")" && pwd)
. "$here/games.sh"
state=$(state_text)
list=$(game_list | sed 's/^  - /- /')
cat <<TEXT
**An early test version.** Super Monkey Ball, Super Monkey Ball 2, F-Zero GX and F-Zero AX in one download for each system. $state

You need your own copy of each game, in this release:

$list

Another region or revision is not tried by the project: it may build and it may run, or the build stops and lists what it didn't find. A disc can be an image (.iso, .gcm, .ciso, .gcz, .rvz or .wia) or the folder you extracted it into (the one holding sys and files). The download reads all of them itself: no other program is needed, and nothing is uploaded. The launcher lists the four games: choose a game's disc, or drag any of them onto the window, and it builds that game from it on your computer. Each game keeps its own build, settings and saves. No game data is in the downloads.

| System | Download |
|---|---|
| Windows | $PACKAGE-$version-windows-x64.zip |
| Linux | $PACKAGE-$version-linux-x86_64.tar.gz, -linux-arm64.tar.gz |
| Mac (and iPad through it) | $PACKAGE-$version-macos.dmg |
| Android (experimental, ARM64) | $PACKAGE-$version-android.apk (added after the others; if it isn't on this page, this version has none) |

On Windows: unzip it, open the folder and double-click Play $TITLE.

On Linux: unpack it and double-click Play $TITLE. The arm64 tarball is for 64-bit ARM computers.

On a Mac (macOS 14.5 or newer, Apple silicon or Intel): open the dmg, drag $TITLE onto Applications, then open it. The app isn't signed by an Apple developer account, so the first time macOS stops it: open System Settings, Privacy & Security, click Open Anyway beside the app's name and confirm. The games are compiled with Apple's own compiler: if the Mac doesn't have Apple's command line tools yet, the app offers Apple's installer.

On Android (experimental: Android 13 or newer, an ARM64 phone or tablet with a Vulkan 1.3 driver; not tested on a real device): one app for the four games. Install the APK, choose your disc image: the app tells which game it is. Tap that game's Build button: the phone builds it from your disc with the compiler the app carries, which takes a while (keep the app open) and needs free space for a copy of the disc image and about 1 GB more. Each game keeps its own copy of the disc, build and saves.

Changes: CHANGELOG.md.
TEXT
