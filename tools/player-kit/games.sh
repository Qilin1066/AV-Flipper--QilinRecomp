# The download's details for the packaging scripts (sourced): one download per
# system carries the four games. Everything game-specific in it comes from here:
# the README templates' @NAME@ places (fill) and kit/game.txt with
# kit/games/<game>.txt (write_game_txt), which is all the launcher knows about
# the games (tools/player-kit/launcher/ADOPTING.md, several games in one
# download). The launcher lists the four games; each is built only once the
# player chooses its disc, with its own `qilin identify --build` title and the
# plan of its build (data/<ID>/plan.tsv, installed as kit/plans/<ID>/plan.tsv).
# Each release, v<X.Y.Z>, has one download per system.
REPO="Qilin1066/AV-Flipper--QilinRecomp"
DOWNLOAD="avflipper"            # game.txt's game: the download's name
TITLE="AV-Flipper"              # Play <TITLE>(.exe), the macOS app's folder: file names, kept
# What the download is called where people read it: the launcher's window and
# messages (game.txt's title), the macOS app's shown name. It names the games.
DISPLAY_TITLE="AV-Flipper (Super Monkey Ball 1 and 2, F-Zero GX and AX)"
PACKAGE="AV-Flipper--QilinRecomp"
GAMES="supermonkeyball supermonkeyball2 fzerogx fzeroax"
BOOT="main.dol"
DISC_EXTENSIONS="iso;gcm;ciso;gcz;rvz;wia;zip;7z;tgc;gz;xz;zst;bz2;001;part1;z01"

# One game's details: game_details <game> sets
#   GAME_TITLE   the game's own title
#   GAME_STATE   blocked (`qilin lift` refuses its disc, so nothing can be built),
#                development (it builds), or playable once the game has been played from its
#                start into play on real builds. The one place that says so: a
#                game in development is named "<title> (in development)" by the
#                launcher, the Android app, the README and the release's page, and a
#                blocked one "<title> (in development, not buildable yet)".
#   SHOWN_TITLE  the title as those show it
#   BUILD_TITLE, PRODUCT  the supported build, which `qilin identify --build` is
#                asked for, and its disc ID (its plan's folder)
#   LIFT_FILES   how many files its lifted code is split into
game_details() {
    case "$1" in
    supermonkeyball) GAME_TITLE="Super Monkey Ball"; BUILD_TITLE="Super Monkey Ball (USA)"; PRODUCT="GMBE8P"
        GAME_STATE=development; LIFT_FILES=48 ;;
    supermonkeyball2) GAME_TITLE="Super Monkey Ball 2"; BUILD_TITLE="Super Monkey Ball 2 (USA)"; PRODUCT="GM2E8P"
        GAME_STATE=development; LIFT_FILES=48 ;;
    fzerogx) GAME_TITLE="F-Zero GX"; BUILD_TITLE="F-Zero GX (USA)"; PRODUCT="GFZE01"
        GAME_STATE=development; LIFT_FILES=48 ;;
    fzeroax) GAME_TITLE="F-Zero AX"; BUILD_TITLE="F-Zero AX (Japan)"; PRODUCT="GFZJ8P"
        GAME_STATE=development; LIFT_FILES=64 ;;
    *) echo "unknown game '$1' ($GAMES)" >&2; return 2 ;;
    esac
    case "$GAME_STATE" in
    playable) SHOWN_TITLE="$GAME_TITLE" ;;
    blocked) SHOWN_TITLE="$GAME_TITLE (in development, not buildable yet)" ;;
    *) SHOWN_TITLE="$GAME_TITLE (in development)" ;;
    esac
}

# The files a desktop kit holds for each game, but its description
# (write_game_txt's): kit_game_files <kit folder>, for the packaging and checking scripts.
kit_game_files() {
    for g in $GAMES; do
        game_details "$g"
        printf '%s\n' "$1/lib/lib$g.a" "$1/plans/$PRODUCT/plan.tsv"
    done
}

# The games as a README lists them, one a line: "  - <title as shown>: disc <ID>, <build>".
game_list() {
    for g in $GAMES; do
        game_details "$g"
        printf '  - %s: disc %s, %s\n' "$SHOWN_TITLE" "$PRODUCT" "$BUILD_TITLE"
    done
}

# What can be played now, said by GAME_STATE and nothing else.
state_text() {
    playable= blocked=
    for g in $GAMES; do
        game_details "$g"
        [ "$GAME_STATE" != playable ] || playable="${playable:+$playable, }$GAME_TITLE"
        [ "$GAME_STATE" != blocked ] || blocked="${blocked:+$blocked, }$GAME_TITLE"
    done
    if [ -n "$playable" ]; then
        printf 'Playable: %s. A game marked "in development" may stop, show errors or not start.' "$playable"
    else
        printf 'All of the games are in development. A game may stop or show errors; reports are welcome.'
    fi
    [ -z "$blocked" ] || printf " %s can't be built yet." "$blocked"
    printf '\n'
}

# Fills a template's @NAME@ places with the download's details (@EXE_SUFFIX@ is
# $EXE_SUFFIX: "" or ".exe"). A line that is only @GAME_LIST@ or @STATE@ becomes
# game_list's or state_text's lines.
fill() {
    lists=$(mktemp -d)
    game_list > "$lists/games"
    state_text | fold -s -w 78 | sed 's/ *$//' > "$lists/state"
    sed -e "/^@GAME_LIST@\$/{r $lists/games
d
}" -e "/^@STATE@\$/{r $lists/state
d
}" -e "s|@DOWNLOAD@|$DOWNLOAD|g" -e "s|@TITLE@|$TITLE|g" -e "s|@DISPLAY_TITLE@|$DISPLAY_TITLE|g" -e "s|@PACKAGE@|$PACKAGE|g" \
        -e "s|@BOOT@|$BOOT|g" -e "s|@REPO@|$REPO|g" -e "s|@EXE_SUFFIX@|${EXE_SUFFIX:-}|g" "$1"
    rm -rf "$lists"
}

# Writes kit/game.txt (what the games share, and the download's names) and
# kit/games/<game>.txt (each game's own), one name=value a line:
#   write_game_txt <kit folder> <exe suffix: "" or .exe> <compiler> [<compiler_args>]
# with Windows line ends where GAME_TXT_CRLF=1. Every key is written, the
# launcher's defaults too, so the files say the whole story.
#
# A disc is an image (read by the kit's own tools: .rvz, .wia, .gcz and .ciso
# too, and one in an archive or in parts, so no other program is needed) or the folder it was extracted into. Each
# game's steps: qilin-disc copies main.dol out of the disc, qilin lift lifts it
# and every REL module on the disc (--rel-disc) with its build's plan (--plans),
# and qilin-dsp lifts the DSP microcode in main.dol. The game reads everything
# else from the same disc as it runs (run_args). Its data folder is
# qilin/<game>: its settings (<game>.ini), saves and log are its own.
#
# compile_memory_mb: what one compiler needs at its peak for one lifted file. Measured on the
# largest files of the four discs (2026-12-23): under 500 MB with the Windows download's compiler,
# 900 MB with zig's for ARM64 (Super Monkey Ball 2's largest, 6 MB of C++). Since then the files
# are of like size (its largest is 3 MB), so 900 is more than any needs.
# build_space_mb: what a build needs free. Measured: 110 MB for Super Monkey Ball, 170 MB for
# F-Zero GX, and the cache's 30 to 50 MB; Super Monkey Ball 2's C++ alone is 97 MB.
write_game_txt() {
    kit_folder=$1
    suffix=$2
    mkdir -p "$kit_folder/games"
    {
        printf 'game=%s\ntitle=%s\n' "$DOWNLOAD" "$DISPLAY_TITLE"
        printf 'games=%s\n' "$(printf '%s\n' $GAMES | paste -sd ';' - | sed 's/;/; /g')"
        printf 'boot=%s\n' "$BOOT"
        printf 'package=%s\nrepo=%s\nrelease_tag_prefix=v\nrelease_asset_prefix=%s-\n' "$PACKAGE" "$REPO" "$PACKAGE"
        printf 'input=either\ninput_extensions=%s\ninput_inside=sys/main.dol\ninput_noun=disc\n' "$DISC_EXTENSIONS"
        printf 'input_hint=Choose your disc image (.iso, .gcm, .ciso, .gcz, .rvz or .wia, also in a .zip or .7z), or the folder you extracted the disc into (the one holding sys and files). It is read by this download on this computer; nothing is uploaded.\n'
        printf 'identify={qilin} identify {input} --json --build {game:build}\n'
        printf 'compile_memory_mb=900\nbuild_space_mb=1024\ncache_mb=2048\nrun_args={input}\n'
        # "Save crash report" once the game stopped with an error, with its newest F9 capture (its data folder's).
        printf 'crash_report=1\ncrash_captures=captures\n'
        printf 'compiler=%s\n' "$3"
        if [ -n "${4:-}" ]; then printf 'compiler_args=%s\n' "$4"; fi
    } | game_txt_ends > "$kit_folder/game.txt"
    for g in $GAMES; do
        game_details "$g"
        {
            printf 'game=%s\ntitle=%s\nexe=%s%s\n' "$g" "$SHOWN_TITLE" "$g" "$suffix"
            printf 'build=%s\nproduct=%s\ndisc_version=\n' "$BUILD_TITLE" "$PRODUCT"
            printf 'step.1={tool:qilin-disc} dol {input} main.dol\n'
            printf 'step.2={qilin} lift main.dol --out {gen} --plans {kit}/plans --files %s --rel-disc {input}\n' "$LIFT_FILES"
            printf 'step.3={tool:qilin-dsp} lift main.dol --out {gen}/dsp_ucode.cpp\n'
            printf 'ios_settings=QILIN_GAME=%s "QILIN_DISPLAY_NAME=%s" PRODUCT_NAME=%s\n' "$g" "$SHOWN_TITLE" "$g"
        } | game_txt_ends > "$kit_folder/games/$g.txt"
    done
}
# Windows line ends where GAME_TXT_CRLF=1.
game_txt_ends() { if [ "${GAME_TXT_CRLF:-0}" = 1 ]; then sed 's/$/\r/'; else cat; fi; }
