#!/bin/sh
# Checks the macOS download (the four games in one app) as a player's Mac would
# see it (CI's smoke test, on Apple silicon and on Intel):
#   tools/player-kit/check-macos.sh <download.dmg>
# Mounts the disk image; checks the app's layout (the iOS kit's too), each
# game's definition, that its programs and libraries are universal, its
# signature and files.txt (which lists the iOS kit's files too); and for each
# game builds a program as the launcher builds the game, with the kit's
# build-flags.txt ($game the game's name) and Apple's /usr/bin/clang++
# (link_check.cpp and dsp_no_ucode.cpp, the lifted code's stand-ins, linked with
# the kit's libraries), then runs it.
set -eu
dmg=$1
here=$(cd "$(dirname "$0")" && pwd)
. "$here/smoke-flags.sh"
root=$(cd "$here/../.." && pwd)
. "$here/games.sh"
fail() { echo "check-macos: $*" >&2; exit 1; }

mnt=$(mktemp -d)
scratch=
attached=false
cleanup() {
    if $attached; then hdiutil detach "$mnt" -force >/dev/null 2>&1 || true; fi
    rmdir "$mnt" 2>/dev/null || true
    if [ -n "$scratch" ]; then rm -rf "$scratch"; fi
}
trap cleanup EXIT
scratch=$(mktemp -d)
hdiutil attach -nobrowse -readonly -noautoopen -mountpoint "$mnt" "$dmg" >/dev/null
attached=true
app="$mnt/$TITLE.app"
contents="$app/Contents"
kit="$contents/Resources/kit"
ios_kit="$contents/Resources/ios-kit"

# The layout.
for f in "$mnt/README.txt" "$contents/Info.plist" "$contents/MacOS/Play $TITLE" "$contents/Frameworks/libMoltenVK.dylib" \
         "$contents/Resources/AppIcon.icns" "$kit/qilin" "$kit/qilin-disc" "$kit/qilin-dsp" "$kit/lib/libavf_kit.a" \
         "$kit/include/qilin/rt/system.hpp" "$kit/include/dsp_core.hpp" \
         "$kit/build-flags.txt" "$kit/game.txt" "$kit/files.txt" "$kit/VERSION" \
         "$contents/Resources/LICENSES/$PACKAGE/LICENSE.txt" "$contents/Resources/LICENSES/SDL3/LICENSE.txt" \
         "$contents/Resources/LICENSES/Western font/font-licenses.txt" \
         "$contents/Resources/LICENSES/MoltenVK/LICENSE.txt" "$contents/Resources/LICENSES/MoltenVK/SPIRV-Cross-LICENSE.txt" \
         "$contents/Resources/LICENSES/MoltenVK/cereal-LICENSE.txt" \
         "$ios_kit/lib/libavf_ios_kit.a" "$ios_kit/include/qilin/rt/system.hpp" "$ios_kit/include/dsp_core.hpp" \
         "$ios_kit/build-flags.txt" "$ios_kit/README-ios.txt" "$ios_kit/VERSION" \
         "$ios_kit/xcode/QilinGame.xcodeproj/project.pbxproj" "$ios_kit/xcode/Info.plist" "$ios_kit/xcode/Game.xcconfig" \
         "$ios_kit/xcode/Assets.xcassets/AppIcon.appiconset/AppIcon.png"; do
    [ -f "$f" ] || fail "missing: ${f#"$mnt/"}"
done
for game in $GAMES; do
    game_details "$game"
    def="$kit/games/$game.txt"
    for f in "$kit/lib/lib$game.a" "$kit/plans/$PRODUCT/plan.tsv" "$def" "$ios_kit/lib/lib${game}_ios.a"; do
        [ -f "$f" ] || fail "missing: ${f#"$mnt/"}"
    done
    grep -qx "title=$SHOWN_TITLE" "$def" || fail "games/$game.txt: title"
    grep -qx "exe=$game" "$def" || fail "games/$game.txt: exe"
    grep -qx "build=$BUILD_TITLE" "$def" || fail "games/$game.txt: build"
    grep -q '^step\.2=.*--plans {kit}/plans .*--rel-disc {input}$' "$def" || fail "games/$game.txt: step.2"
    [ "$(lipo -archs "$ios_kit/lib/lib${game}_ios.a")" = arm64 ] || fail "the iOS kit's lib${game}_ios.a isn't arm64 only"
done
# The iOS kit: arm64 devices (tools/player-kit/check-ios-kit.sh builds an app from it in CI).
[ "$(lipo -archs "$ios_kit/lib/libavf_ios_kit.a")" = arm64 ] || fail "the iOS kit's archive isn't arm64 only"
grep -qx 'sdk = iphoneos' "$ios_kit/build-flags.txt" || fail "the iOS kit isn't the device's"
cmp -s "$ios_kit/VERSION" "$kit/VERSION" || fail "the iOS kit is from another version"
[ -L "$mnt/Applications" ] && [ "$(readlink "$mnt/Applications")" = /Applications ] || fail "no link to /Applications"
for f in "$contents/MacOS/Play $TITLE" "$kit/qilin" "$kit/qilin-disc" "$kit/qilin-dsp"; do [ -x "$f" ] || fail "$f isn't executable"; done
plutil -lint "$contents/Info.plist" >/dev/null
[ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$contents/Info.plist")" = "Play $TITLE" ] || fail "CFBundleExecutable"
grep -qx "game=$DOWNLOAD" "$kit/game.txt" || fail "game.txt: game"
grep -qx "title=$DISPLAY_TITLE" "$kit/game.txt" || fail "game.txt: title"
grep -qx "games=$(echo "$GAMES" | sed 's/ /; /g')" "$kit/game.txt" || fail "game.txt: games"
grep -qx "input=either" "$kit/game.txt" || fail "game.txt: input"
grep -qx "compiler=/usr/bin/clang++" "$kit/game.txt" || fail "game.txt: compiler"
if grep -q '^compiler_args' "$kit/game.txt"; then fail "game.txt has compiler_args"; fi

# Universal: Apple silicon and Intel.
for f in "$contents/MacOS/Play $TITLE" "$kit/qilin" "$kit/qilin-disc" "$kit/qilin-dsp" "$kit/lib/libavf_kit.a" \
         $(for g in $GAMES; do echo "lib/lib$g.a"; done) "$contents/Frameworks/libMoltenVK.dylib"; do
    case $f in lib/*) f="$kit/$f" ;; esac
    archs=$(lipo -archs "$f")
    echo "$(basename "$f"): $archs"
    case " $archs " in *" arm64 "*) ;; *) fail "$f has no arm64";; esac
    case " $archs " in *" x86_64 "*) ;; *) fail "$f has no x86_64";; esac
done

# Signed (ad hoc), every file sealed as it was packaged.
codesign --verify --deep --strict --verbose=2 "$app"
codesign -dv "$app" 2>&1 | grep -q 'Signature=adhoc' || fail "the app isn't signed ad hoc"

# files.txt names every file the release holds, and nothing else, in the kits and the licences.
(cd "$app" && while IFS= read -r f; do [ -f "$f" ] || fail "files.txt names $f, which isn't there"; done < "$kit/files.txt")
(cd "$app" && find Contents/Resources/kit Contents/Resources/ios-kit Contents/Resources/LICENSES -type f | LC_ALL=C sort) > "$scratch/found.txt"
grep -E '^Contents/Resources/(kit|ios-kit|LICENSES)/' "$kit/files.txt" > "$scratch/listed.txt"
diff "$scratch/listed.txt" "$scratch/found.txt" || fail "files.txt and the app disagree"

"$kit/qilin" --version
# identify answers the launcher's contract (JSON on standard output, "ok": false with exit 2 or 3)
# for a file that isn't a disc, as the Linux download's check (smoke-linux.sh).
printf '\011\000' > "$scratch/standin.iso"
for game in $GAMES; do
game_details "$game"
set +e
"$kit/qilin" identify "$scratch/standin.iso" --json --build "$BUILD_TITLE" > "$scratch/identify.json" 2> "$scratch/identify.log"
code=$?
set -e
{ [ "$code" -eq 2 ] || [ "$code" -eq 3 ]; } && grep -q '"ok": false' "$scratch/identify.json" ||
    { cat "$scratch/identify.json" "$scratch/identify.log"; fail "qilin identify said $code for $game"; }
done

# Each game's build, as the launcher does it (build.cpp): from work/, the flags
# with $kit for the kit's folder and $game for the game's name, this Mac's own
# `<name>.<arch>`.
# The compiler follows this process architecture, including under Rosetta.
arch=$(uname -m)
case $arch in arm64|x86_64) ;; *) fail "unsupported macOS architecture: $arch" ;; esac
flags_file="$kit/build-flags.txt"
flags() {
    smoke_flag_value "$1" "$flags_file" || true
    smoke_flag_value "$1.$arch" "$flags_file" || true
}
native_flags=$(smoke_flag_value "native.$arch" "$flags_file") ||
    native_flags=$(smoke_flag_value native "$flags_file") ||
    native_flags=-march=native
compile_flags="$(flags cxxflags) $native_flags"
link_flags=$(flags ldflags)
link_libs=$(flags libs)
cp "$here/link_check.cpp" "$scratch/link_check.cpp"
cp "$root/flipper/src/dsp_no_ucode.cpp" "$scratch/dsp_ucode.cpp"
for game in $GAMES; do
for s in link_check dsp_ucode; do
    # Arguments one by one, $kit made the kit's path after splitting (paths have spaces).
    [ -n "$(flags cxxflags)" ] || fail "build-flags.txt has no cxxflags"
    echo "> /usr/bin/clang++ $compile_flags -c $s.cpp"
    (cd "$scratch" && smoke_build "$kit" "$game" "$compile_flags" '' /usr/bin/clang++ '' -c "$s.cpp" -o "$s.o")
done
(cd "$scratch" && smoke_build "$kit" "$game" "$link_flags" "$link_libs" /usr/bin/clang++ '' -o "$game" link_check.o dsp_ucode.o)
file "$scratch/$game"
lipo -archs "$scratch/$game" | grep -qx "$arch" || fail "$game isn't built for $arch only"
otool -L "$scratch/$game"
# Started with no disc it stops at once with its usage (exit 2,
# flipper/src/main.cpp), having loaded every library it links.
set +e
(cd "$scratch" && "./$game") > "$scratch/run.txt" 2>&1
code=$?
set -e
cat "$scratch/run.txt"
[ "$code" = 2 ] && grep -q '^usage: ' "$scratch/run.txt" || fail "the stand-in $game ended with $code, not its usage"
done
echo "check-macos: $dmg is good for $arch"
