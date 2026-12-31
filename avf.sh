#!/bin/sh
# Builds one of the games from your own disc and starts it: Linux (the
# Raspberry Pi 4 included) and macOS, from the source. The Windows counterparts
# are the "Play <game>.bat" files and "Update.bat"; the downloads (README.md)
# need none of this.
#
#   ./avf.sh <game>                 start it; build it first if it isn't built, or the
#                                     checkout has changed since (a git pull by hand)
#   ./avf.sh <game> update          get the latest code (git pull), rebuild what changed, start
#   ./avf.sh <game> build           build (or rebuild what changed) without starting
#   ./avf.sh <game> --disc <disc>   use this disc (remembered for next time)
#
# <game> is smb (Super Monkey Ball, USA, GMBE8P), smb2 (Super Monkey Ball 2,
# USA, GM2E8P), gx (F-Zero GX, USA, GFZE01) or ax (F-Zero AX, Japan, GFZJ8P).
# All four are in development: a game that builds may stop, show errors or not
# start. The disc is your own copy: an image (.iso, .gcm, .ciso, .gcz, .rvz or
# .wia, also in a .zip or .7z) or the folder it was extracted into (the one with sys/ and files/). The
# build reads main.dol and the REL modules from it.
# It is optimised for this machine's own CPU (QILIN_NATIVE) and runs as many
# compiles at once as the memory allows (about 1.5 GB each: a 4 GB Pi 4 runs
# two), so the first build takes 10 to 20 minutes on a desktop and about an
# hour on a Pi 4.
set -eu
root=$(cd "$(dirname "$0")" && pwd)
build="$root/build-game"
mode=play
disc=""
usage() { awk 'NR > 1 && !/^#/ { exit } NR > 1' "$0" | sed 's/^# \{0,1\}//'; }
# wanted: recomp/src/dol.cpp's name for the supported build.
case "${1:-}" in
    smb|supermonkeyball) game=supermonkeyball; title="Super Monkey Ball"; wanted="Super Monkey Ball (USA)"; disc_variable=QILIN_SMB_DISC ;;
    smb2|supermonkeyball2) game=supermonkeyball2; title="Super Monkey Ball 2"; wanted="Super Monkey Ball 2 (USA)"; disc_variable=QILIN_SMB2_DISC ;;
    gx|fzerogx) game=fzerogx; title="F-Zero GX"; wanted="F-Zero GX (USA)"; disc_variable=QILIN_GX_DISC ;;
    ax|fzeroax) game=fzeroax; title="F-Zero AX"; wanted="F-Zero AX (Japan)"; disc_variable=QILIN_AX_DISC ;;
    -h|--help) usage; exit 0 ;;
    *) echo "which game? ./avf.sh smb|smb2|gx|ax [update|build] [--disc <disc>] (see ./avf.sh --help)" >&2; exit 2 ;;
esac
shift
disc_file="$build/disc-$game.txt"
while [ $# -gt 0 ]; do
    case "$1" in
        update) mode=update ;;
        build) mode=build ;;
        play) mode=play ;;
        --disc) [ $# -ge 2 ] || { echo "--disc needs the disc image or folder" >&2; exit 2; }; disc=$2; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown argument: $1 (see ./avf.sh --help)" >&2; exit 2 ;;
    esac
    shift
done
stop() { printf '\nStopped: %s\n' "$1" >&2; exit 1; }
# The "message" of qilin identify's JSON, unescaped. A function of its own: macOS's bash 3.2
# misreads a double quote inside single quotes within $( ... ).
json_message() { tr -d '\r' | sed -n 's/.*"message": *"\(.*\)".*/\1/p' | sed 's/\\\(.\)/\1/g'; }

# The disc: given, or the one used last.
remembered=""
if [ -z "$disc" ] && [ -f "$disc_file" ]; then disc=$(cat "$disc_file"); remembered=yes; fi
[ -n "$disc" ] || stop "which disc? Run ./avf.sh $game --disc <your disc image (.iso, .gcm, .ciso, .gcz, .rvz or .wia), or its extracted folder>"
if [ ! -e "$disc" ] && [ -n "$remembered" ]; then
    stop "the disc used last isn't there any more ($disc): moved, renamed, or on a drive that isn't plugged in? Plug it in, or choose it again with ./avf.sh $game --disc <path>"
fi
[ -e "$disc" ] || stop "the disc isn't there: $disc"
if [ -d "$disc" ]; then
    disc=$(cd "$disc" && pwd)
    # The disc's sys folder stands for the disc around it.
    if [ "$(basename "$disc")" = sys ] && [ -f "$disc/main.dol" ]; then disc=$(dirname "$disc"); fi
    [ -f "$disc/sys/main.dol" ] || stop "$disc has no sys/main.dol: choose the folder the whole disc was extracted into, or the disc image"
else
    disc=$(cd "$(dirname "$disc")" && pwd)/$(basename "$disc")
fi

exe="$build/$game"
# The checkout's commit (none outside a Git checkout): a game built from an older one, after a
# `git pull` by hand, is built again before it starts, not started as it was.
revision_file="$build/built-revision-$game.txt"
revision() { git -C "$root" rev-parse HEAD 2>/dev/null || true; }
if [ "$mode" = play ] && [ -x "$exe" ] && [ -f "$disc_file" ] && [ "$(cat "$disc_file")" = "$disc" ] &&
   [ "$(cat "$revision_file" 2>/dev/null || true)" = "$(revision)" ]; then
    exec "$exe" "$disc"
fi

if [ "$mode" = update ]; then
    command -v git >/dev/null || stop "git isn't installed"
    git -C "$root" pull --ff-only || stop "git pull failed (local changes?)"
fi

# Tools: CMake 3.25+, and GCC 14+ or Clang 19+.
command -v cmake >/dev/null || stop "CMake isn't installed (Debian, Ubuntu, Raspberry Pi OS: sudo apt install cmake)"
# CMake's default generator here runs make (CMAKE_GENERATOR=Ninja for Ninja): without it, the configure
# fails with CMake's "CMAKE_MAKE_PROGRAM is not set", which doesn't say what to install.
if [ -z "${CMAKE_GENERATOR:-}" ] && ! command -v make >/dev/null; then
    stop "make isn't installed (Debian, Ubuntu, Raspberry Pi OS: sudo apt install make; macOS: xcode-select --install)"
fi
if [ -z "${CXX:-}" ]; then
    for c in g++-14 g++-15 clang++-19 clang++-20 clang++ g++; do
        command -v "$c" >/dev/null && { CXX=$c; break; }
    done
fi
[ -n "${CXX:-}" ] || stop "no C++ compiler: sudo apt install g++-14 (GCC 14 or newer, or Clang 19 or newer)"
# A plain g++ or clang++ may be too old for C++23 (Debian 12 and Raspberry Pi OS 12 have GCC 12):
# said now, not as pages of errors deep in the first build.
cxx_major=$("$CXX" -dumpversion 2>/dev/null | cut -d. -f1) || cxx_major=""
case "$cxx_major" in
    ''|*[!0-9]*) ;;  # (unknown: let CMake judge it)
    *)
        hint="install one (Debian, Ubuntu, Raspberry Pi OS: sudo apt install g++-14, or clang-19), or name it: CXX=g++-14 ./avf.sh"
        if "$CXX" --version 2>/dev/null | grep -q "Apple clang"; then
            need=16; what="Apple Clang"; hint="update Xcode, or its Command Line Tools (Software Update)"
        elif "$CXX" --version 2>/dev/null | grep -q clang; then need=19; what=Clang
        else need=14; what=GCC; fi
        [ "$cxx_major" -ge "$need" ] || stop "$CXX is $what $cxx_major, and the game needs $what $need or newer (C++23): $hint"
        ;;
esac
if [ -z "${CC:-}" ]; then
case "$CXX" in
    *clang++*) CC=$(echo "$CXX" | sed 's/clang++/clang/') ;;
    *g++*) CC=$(echo "$CXX" | sed 's/g++/gcc/') ;;
    *c++*) CC=$(echo "$CXX" | sed 's/c++/cc/') ;;  # (the system's c++: its C compiler is cc, not "c++" again)
    *) CC=cc ;;
esac
fi
export CC CXX

# SDL3 is built in, from source: on Linux it needs the window system's and the
# sound system's headers.
if [ "$(uname -s)" = Linux ] && command -v dpkg >/dev/null; then
    missing=""
    for p in libx11-dev libxext-dev libwayland-dev libxkbcommon-dev libegl-dev libasound2-dev libpulse-dev libudev-dev libdbus-1-dev; do
        dpkg -s "$p" >/dev/null 2>&1 || missing="$missing $p"
    done
    [ -z "$missing" ] || stop "SDL3 needs these to build:$missing. Install them with: sudo apt install$missing"
    # (SDL3 is built without a word when these aren't there.)
    dpkg -s libusb-1.0-0-dev >/dev/null 2>&1 ||
        echo "Without libusb, Switch 2 controllers aren't read by USB. To have them: sudo apt install libusb-1.0-0-dev, then ./avf.sh $game build"
fi

# Parallel compiles: one per core, at most one per 1.5 GB of memory.
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)
if [ -r /proc/meminfo ]; then
    mem_kb=$(awk '/^MemAvailable:/ {available=$2} /^MemTotal:/ {total=$2} END {print available ? available : total}' /proc/meminfo)
    # Containers can see the host's RAM but only use their cgroup allowance.
    if [ -r /sys/fs/cgroup/memory.max ]; then
        limit=$(cat /sys/fs/cgroup/memory.max)
        used=$(cat /sys/fs/cgroup/memory.current 2>/dev/null || echo 0)
        case "$limit" in
            max|*[!0-9]*|"") ;;
            *) left=$(((limit - used) / 1024)); [ "$left" -ge 0 ] || left=0
               [ "$mem_kb" -le "$left" ] || mem_kb=$left ;;
        esac
    fi
elif [ "$(uname -s)" = Darwin ]; then
    # macOS has no /proc: its physical memory, in bytes (an 8 GB Mac with 8 cores would
    # otherwise run 8 compiles of up to 1.5 GB each and swap for the whole build).
    bytes=$(sysctl -n hw.memsize 2>/dev/null || true)
    case "$bytes" in ""|*[!0-9]*) ;; *) mem_kb=$((bytes / 1024)) ;; esac
fi
if [ -n "${mem_kb:-}" ]; then
    by_mem=$((mem_kb / 1500000))
    [ "$by_mem" -ge 1 ] || by_mem=1
    [ "$jobs" -le "$by_mem" ] || jobs=$by_mem
fi

mkdir -p "$build"
echo "Building $title with $CXX, $jobs at a time (the first build lifts the whole game to C++)."
# qilin, built first, says whether the disc is the supported game (as the launcher asks it).
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release -DQILIN_NATIVE=ON >/dev/null ||
    stop "CMake couldn't configure the build (its messages are above)"
cmake --build "$build" --target qilin --parallel "$jobs" >/dev/null || stop "the recompiler didn't build (run cmake --build $build --target qilin to see why)"
if ! answer=$("$build/qilin" identify "$disc" --json --build "$wanted" 2>/dev/null); then
    message=$(printf '%s\n' "$answer" | json_message)
    stop "${message:-qilin identify could not read $disc}"  # (no apostrophe in \${...}: bash 3.2 reads it as a quote)
fi
# The build reads main.dol and the REL modules from the disc (flipper.cmake).
cmake -S "$root" -B "$build" -DCMAKE_BUILD_TYPE=Release -DQILIN_NATIVE=ON "-D$disc_variable=$disc" >/dev/null ||
    stop "CMake couldn't configure the build (its messages are above)"
cmake --build "$build" --target "$game" --parallel "$jobs" || stop "the build failed (its messages are above)"
# Remember only a successfully built disc: a failed change of disc must not make
# the fast path start the old program with the new disc next time.
printf '%s' "$disc" > "$disc_file.tmp"
mv -f "$disc_file.tmp" "$disc_file"
revision > "$revision_file"
[ "$mode" = build ] && { echo "Built: $exe"; exit 0; }
exec "$exe" "$disc"
