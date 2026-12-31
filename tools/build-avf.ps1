# Builds one of the games in one go from the source: configures (the first
# time) with your disc, lifts the game's code from it and builds the game. Run
# it again after a `git pull`: only what changed is rebuilt.
#
#   powershell -ExecutionPolicy Bypass -File tools\build-avf.ps1 -Game <supermonkeyball|supermonkeyball2|fzerogx|fzeroax>
#                [-Disc <image or folder>] [-Run] [-Pull] [-ChooseDisc] [-Play] [-Compiler auto|clang|msvc] [-Jobs <n>] [-Clean]
#   powershell -ExecutionPolicy Bypass -File tools\build-avf.ps1 -All [-Pull]
#
# The disc is your own copy: Super Monkey Ball (USA, GMBE8P), Super Monkey Ball 2
# (USA, GM2E8P), F-Zero GX (USA, GFZE01) or F-Zero AX (Japan, GFZJ8P), as an
# image (.iso, .gcm, .ciso, .gcz, .rvz or .wia, also in a .zip or .7z) or the folder it was extracted
# into (the one with sys and files). The build reads main.dol and the REL
# modules from it. All four are in development: a game that builds may stop,
# show errors or not start (README.md).
#
# On Windows, the "Play <game>.bat" files and "Update.bat" in the project's
# folder run it for you: double-click them. It needs Visual Studio 2022 17.10 or
# newer (with "Desktop development with C++"; its CMake, Ninja and Git are found
# from any window). The games are compiled with Clang: the LLVM-MinGW release
# the Windows download bundles (tools/player-kit), fetched once into build-clang
# and checked against its SHA-256. -Compiler msvc, or no Internet for the fetch,
# uses Visual Studio's compiler instead (in build-game). Each game remembers its
# own disc (disc-<game>.txt in the build folder); with no -Disc it uses that,
# else asks with a file picker. -Run starts the game after; -Pull fetches the
# latest code first; -Play starts it straight away if it's already built. -All
# rebuilds every game built here before, each from its own disc, without
# starting any (Update.bat). -Jobs is how many files are compiled at once (by
# default as many as the cores and the free memory allow); -Clean compiles the
# game again from scratch.
#
# Keep this file ASCII-only and Windows PowerShell 5.1-compatible.
param(
    [ValidateSet("supermonkeyball", "supermonkeyball2", "fzerogx", "fzeroax")]
    [string]$Game = "supermonkeyball",
    [string]$Disc = "",
    [switch]$Run,
    [switch]$Pull,
    [switch]$ChooseDisc,
    [switch]$Play,     # start the game if it's built (the Play .bat files); else build it, then start it
    [ValidateSet("auto", "clang", "msvc")][string]$Compiler = "auto",   # Windows: the game's compiler (auto: Clang, else Visual Studio's)
    [int]$Jobs = 0,    # files compiled at once (0: by cores and free memory)
    [switch]$Clean,    # compile the game again from scratch
    [switch]$All       # rebuild every game built here before (Update.bat)
)
$ErrorActionPreference = "Stop"
trap {   # any failure: say what in one red line, and end with an error code
    Write-Host ""
    Write-Host "Stopped: $_" -ForegroundColor Red
    exit 1
}
$root = Split-Path -Parent $PSScriptRoot
# The games: title, disc, recomp/src/dol.cpp's name for the supported build, and the CMake variable naming the disc.
$games = [ordered]@{
    "supermonkeyball"  = @{ Title = "Super Monkey Ball"; Id = "GMBE8P"; Build = "Super Monkey Ball (USA)"; Variable = "QILIN_SMB_DISC" }
    "supermonkeyball2" = @{ Title = "Super Monkey Ball 2"; Id = "GM2E8P"; Build = "Super Monkey Ball 2 (USA)"; Variable = "QILIN_SMB2_DISC" }
    "fzerogx"          = @{ Title = "F-Zero GX"; Id = "GFZE01"; Build = "F-Zero GX (USA)"; Variable = "QILIN_GX_DISC" }
    "fzeroax"          = @{ Title = "F-Zero AX"; Id = "GFZJ8P"; Build = "F-Zero AX (Japan)"; Variable = "QILIN_AX_DISC" }
}
$onWindows = ($PSVersionTable.PSEdition -eq "Desktop") -or $IsWindows   # Windows PowerShell 5.1 has no $IsWindows
$exe = if ($onWindows) { ".exe" } else { "" }
# The build folders: build-clang (Windows, Clang) and build-game (Visual Studio's compiler, and other systems').
$clangBuild = Join-Path $root "build-clang"
$otherBuild = Join-Path $root "build-game"
$useClang = $onWindows -and $Compiler -ne "msvc"
$build = if ($useClang) { $clangBuild } else { $otherBuild }
# One argument for Start-Process's command line, quoted, with the backslashes that end it doubled:
# else the closing quote reads as an escaped one, and a disc at a drive's root, E:\, arrives as E:".
function Format-Argument([string]$value) {
    return '"' + ($value -replace '(\\+)$', '$1$1') + '"'
}
function Find-Game([string]$dir, [string]$name) {
    return @((Join-Path $dir "Release/$name$exe"), (Join-Path $dir "$name$exe")) | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
}

# The checkout's commit, or "" (no Git found, or not a Git checkout): a game built from another
# commit (a git pull by hand) is built again before -Play starts it (built-revision-<game>.txt).
function Get-Revision {
    if (-not (Get-Command git -ErrorAction SilentlyContinue)) { return "" }
    $saved = $ErrorActionPreference
    $ErrorActionPreference = "Continue"   # (Windows PowerShell 5.1 turns redirected error output into errors)
    $revision = & git -C $root rev-parse HEAD 2>$null
    $code = $LASTEXITCODE
    $ErrorActionPreference = $saved
    if ($code -ne 0 -or -not $revision) { return "" }
    return "$revision".Trim()
}
$title = $games[$Game].Title
if ($Play -and -not $All -and -not $Disc -and -not $ChooseDisc -and -not $Pull) {
    # This compiler's build, else (auto) the other one if that's the one built.
    $folders = if ($onWindows -and $Compiler -eq "auto") { @($clangBuild, $otherBuild) } else { @($build) }
    $now = Get-Revision
    $changed = $false
    foreach ($dir in $folders) {
        $built = Find-Game $dir $Game
        $remembered = Join-Path $dir "disc-$Game.txt"
        $builtFrom = Join-Path $dir "built-revision-$Game.txt"
        $sameCode = -not $now -or ((Test-Path -LiteralPath $builtFrom -PathType Leaf) -and (Get-Content -LiteralPath $builtFrom -Raw).Trim() -eq $now)
        if ($built -and (Test-Path -LiteralPath $remembered -PathType Leaf) -and -not $sameCode) {
            $changed = $true
            break
        }
        if ($built -and (Test-Path -LiteralPath $remembered -PathType Leaf)) {
            $last = (Get-Content -LiteralPath $remembered -Raw).Trim()
            if (-not (Test-Path -LiteralPath $last)) {
                # Ask for it again (below): a double-clicked .bat has no -ChooseDisc to give.
                Write-Host "The disc $title was built from has moved ($last): choose it again." -ForegroundColor Yellow
                $ChooseDisc = $true
                break
            }
            Start-Process -FilePath $built -ArgumentList (Format-Argument $last) -WorkingDirectory (Split-Path -Parent $built)
            exit 0
        }
    }
    if ($changed) { Write-Host "The code has changed since the game was built: building what changed first." }
    elseif (-not $ChooseDisc) { Write-Host "$title isn't built yet: building it now. The first build takes 10 to 40 minutes." }
}
if ($Play) { $Run = $true }

function Invoke-Step([string]$what, [string]$program, [string[]]$arguments) {
    Write-Host "== $what" -ForegroundColor Cyan
    & $program @arguments
    if ($LASTEXITCODE -ne 0) { throw "$what failed (exit code $LASTEXITCODE)" }
}

# CMake and Git: on the PATH, else the ones Visual Studio installs, else the usual places.
function Add-Tool([string]$name, [string[]]$folders) {
    if (Get-Command $name -ErrorAction SilentlyContinue) { return $true }
    foreach ($f in $folders) {
        if ($f -and (Test-Path -LiteralPath (Join-Path $f "$name.exe"))) {
            $env:PATH = "$f;$env:PATH"
            return $true
        }
    }
    return $false
}
if ($onWindows) {
    $vs = ""
    $vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    $vsMajor = ""
    if (Test-Path -LiteralPath $vswhere) {
        # The newest Visual Studio with the C++ compiler (not one without "Desktop development with
        # C++" that happens to be newer), and its major version, for the generator below.
        $found = @(& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format value -property installationPath)
        if ($found.Count) { $vs = $found[0] }
        $versions = @(& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format value -property installationVersion)
        if ($versions.Count) { $vsMajor = ($versions[0] -split "\.")[0] }
    }
    $ide = if ($vs) { Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft" } else { "" }
    $haveCmake = Add-Tool "cmake" @($(if ($ide) { Join-Path $ide "CMake\CMake\bin" }), (Join-Path $env:ProgramFiles "CMake\bin"))
    $haveGit = Add-Tool "git" @((Join-Path $env:ProgramFiles "Git\cmd"), $(if ($ide) { Join-Path $ide "TeamFoundation\Team Explorer\Git\cmd" }))
    if (-not $vs) { throw "Visual Studio 2022 or newer with its C++ compiler wasn't found. Install it (the free Community edition) with 'Desktop development with C++', or add that in the Visual Studio Installer." }
    if (-not $haveCmake) { throw "CMake wasn't found. In the Visual Studio Installer, add 'C++ CMake tools for Windows'." }
    if (-not $haveGit) { throw "Git wasn't found. Install Git for Windows (git-scm.com), or add 'Git for Windows' in the Visual Studio Installer." }
} elseif (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "CMake isn't installed."
}

# Clang on Windows: the LLVM-MinGW release the Windows download bundles
# (.github/workflows/player-kit.yml's LLVM_MINGW and LLVM_MINGW_WINDOWS_SHA256:
# keep them the same), fetched once into build-clang\toolchain, with Ninja from
# Visual Studio's CMake tools. Its bin folder, or "" if it can't be had.
$llvmMingw = "20261104"
$llvmMingwSha256 = "552191b5754c49a5a20723276a6fc56541ea1922c4c50b7b669022333fc1b40f"
$ninja = if ($onWindows -and $ide) { Join-Path $ide "CMake\Ninja\ninja.exe" } else { "" }
function Get-LlvmMingw {
    $name = "llvm-mingw-$llvmMingw-ucrt-x86_64"
    $folder = Join-Path $clangBuild "toolchain"
    $bin = Join-Path $folder "$name\bin"
    if (Test-Path -LiteralPath (Join-Path $bin "x86_64-w64-mingw32-clang++.exe")) { return $bin }
    Write-Host "== Getting Clang (LLVM-MinGW $llvmMingw from GitHub, about 180 MB, once)" -ForegroundColor Cyan
    $zip = Join-Path $folder "$name.zip"
    $unpack = Join-Path $folder "unpacking"
    try {
        New-Item -ItemType Directory -Force $folder | Out-Null
        [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
        $progress = $ProgressPreference
        $ProgressPreference = "SilentlyContinue"   # (Windows PowerShell's progress bar slows a download many times over)
        try {
            foreach ($pause in 5, 15, 45, 0) {   # (a refused or dropped download is tried again)
                try { Invoke-WebRequest -UseBasicParsing -Uri "https://github.com/mstorsjo/llvm-mingw/releases/download/$llvmMingw/$name.zip" -OutFile $zip; break }
                catch { if ($pause -eq 0) { throw } }
                Start-Sleep -Seconds $pause
            }
        } finally { $ProgressPreference = $progress }
        $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLowerInvariant()
        if ($hash -ne $llvmMingwSha256) { throw "the download isn't the release expected (its SHA-256 is $hash)" }
        if (Test-Path -LiteralPath $unpack) { Remove-Item -Recurse -Force -LiteralPath $unpack }
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $unpack)   # (not Expand-Archive: much slower)
        # Only x86_64 Windows programs are built: the other targets' libraries stay out (about 400 MB).
        Get-ChildItem -LiteralPath (Join-Path $unpack $name) -Directory | Where-Object { $_.Name -match "^(i686|armv7|aarch64|arm64ec)-w64-mingw32$" } |
            ForEach-Object { Remove-Item -Recurse -Force -LiteralPath $_.FullName }
        Move-Item -LiteralPath (Join-Path $unpack $name) -Destination (Join-Path $folder $name)
    } catch {
        Write-Host "LLVM-MinGW couldn't be fetched: $_" -ForegroundColor Yellow
        return ""
    } finally {
        Remove-Item -Force -LiteralPath $zip -ErrorAction SilentlyContinue
        Remove-Item -Recurse -Force -LiteralPath $unpack -ErrorAction SilentlyContinue
    }
    if (Test-Path -LiteralPath (Join-Path $bin "x86_64-w64-mingw32-clang++.exe")) { return $bin }
    Write-Host "LLVM-MinGW was unpacked, but it has no x86_64-w64-mingw32-clang++.exe." -ForegroundColor Yellow
    return ""
}
$clang = ""
if ($useClang) {
    if (-not $ninja -or -not (Test-Path -LiteralPath $ninja)) {
        Write-Host "Ninja wasn't found (Visual Studio's 'C++ CMake tools for Windows' bring it)." -ForegroundColor Yellow
    } else {
        $clang = Get-LlvmMingw
    }
    if (-not $clang) {
        if ($Compiler -eq "clang") { throw "Clang (LLVM-MinGW) isn't available: see above." }
        Write-Host "Using Visual Studio's compiler instead (in build-game), which makes a slower game." -ForegroundColor Yellow
        $useClang = $false
        $build = $otherBuild
    }
}
if ($onWindows) { Write-Host $(if ($useClang) { "Compiler: Clang (LLVM-MinGW $llvmMingw), in build-clang" } else { "Compiler: Visual Studio's, in build-game" }) }

if ($Pull) {
    Write-Host "== Getting the latest code" -ForegroundColor Cyan
    & git -C $root pull --ff-only
    if ($LASTEXITCODE -ne 0) { throw "git pull failed (exit code $LASTEXITCODE). If you changed files in the project folder, that's why." }
}

# Ask for a game's disc image. "" if nothing was chosen.
function Select-Disc([string]$name) {
    Add-Type -AssemblyName System.Windows.Forms
    $dialog = New-Object System.Windows.Forms.OpenFileDialog
    $dialog.Title = "Choose your $($games[$name].Title) disc image ($($games[$name].Id): .iso, .gcm, .ciso, .gcz, .rvz, .wia)"
    $dialog.Filter = "Disc images (*.iso;*.gcm;*.ciso;*.gcz;*.rvz;*.wia;*.zip;*.7z)|*.iso;*.gcm;*.ciso;*.gcz;*.rvz;*.wia;*.zip;*.7z;*.tgc;*.gz;*.xz;*.zst;*.bz2;*.001;*.part1;*.z01|All files (*.*)|*.*"
    if ($dialog.ShowDialog() -ne [System.Windows.Forms.DialogResult]::OK) { return "" }
    return $dialog.FileName
}
# What qilin identify says of a disc (the launcher's check): "" if it is the supported one, else why not.
function Test-Disc([string]$tool, [string]$path, [string]$name) {
    $saved = $ErrorActionPreference
    $ErrorActionPreference = "Continue"   # Windows PowerShell 5.1 turns redirected error output into errors
    $text = & $tool identify $path --json --build $games[$name].Build 2>$null | Out-String
    $code = $LASTEXITCODE
    $ErrorActionPreference = $saved
    $answer = $null
    try { $answer = $text | ConvertFrom-Json } catch { }
    if ($code -eq 0 -and $answer -and $answer.ok) { return "" }
    if ($answer -and $answer.message) { return $answer.message }
    return "qilin identify failed (exit code $code)"
}

# Built for this PC's own processor (QILIN_NATIVE where the compiler takes it), except with
# LLVM-MinGW, where it is x86-64's baseline. That dates from 2026-12-02: lifted code compiled with
# AVX lost stores (Clang's preserve_all with a vzeroupper). The runtime avoids it since
# (runtime/include/qilin/rt/cpu.hpp, QILIN_RARE), the Windows download compiles its games with
# -march=native, and CI runs the lifted code's tests with AVX2 on this compiler.
$native = if ($useClang) { "OFF" } else { "ON" }
# A build folder made with another LLVM-MinGW (this file pins a newer one, as for a miscompile) is
# made again: CMake keeps the compiler it was first configured with, so the new one would be fetched
# and named above but never used.
$cache = Join-Path $build "CMakeCache.txt"
if ($useClang -and (Test-Path -LiteralPath $cache)) {
    $wantedCompiler = $clang.Replace("\", "/") + "/x86_64-w64-mingw32-clang++.exe"
    $cached = Select-String -LiteralPath $cache -Pattern "^CMAKE_CXX_COMPILER:[A-Z]+=(.*)$" | Select-Object -First 1
    if ($cached -and $cached.Matches[0].Groups[1].Value -ne $wantedCompiler) {
        Write-Host "The compiler has changed (now LLVM-MinGW $llvmMingw): the game is compiled again from scratch." -ForegroundColor Yellow
        Remove-Item -Force -LiteralPath $cache
        Remove-Item -Recurse -Force -LiteralPath (Join-Path $build "CMakeFiles") -ErrorAction SilentlyContinue
    }
}
$configure = @("-S", $root, "-B", $build, "-DQILIN_NATIVE=$native")
if ($useClang -and -not (Test-Path -LiteralPath (Join-Path $build "CMakeCache.txt"))) {
    # Programs linked statically (no LLVM-MinGW DLLs needed beside them), as the download's.
    $tool = $clang.Replace("\", "/")
    $make = $ninja.Replace("\", "/")
    $configure += @("-G", "Ninja", "-DCMAKE_MAKE_PROGRAM=$make", "-DCMAKE_BUILD_TYPE=Release",
        "-DCMAKE_C_COMPILER=$tool/x86_64-w64-mingw32-clang.exe", "-DCMAKE_CXX_COMPILER=$tool/x86_64-w64-mingw32-clang++.exe",
        "-DCMAKE_RC_COMPILER=$tool/x86_64-w64-mingw32-windres.exe", "-DCMAKE_EXE_LINKER_FLAGS=-static")
} elseif ($onWindows -and -not (Test-Path -LiteralPath (Join-Path $build "CMakeCache.txt"))) {
    # Visual Studio's compiler, through the generator of the version installed: 2026's is 18 (a PC set up
    # now gets 2026, which "Visual Studio 17 2022" can't find), else CMake's own choice.
    $generator = switch ($vsMajor) { "17" { "Visual Studio 17 2022" } "18" { "Visual Studio 18 2026" } default { "" } }
    if ($generator) { $configure += @("-G", $generator) }
    $configure += @("-A", "x64")
}
if (-not $onWindows) { $configure += "-DCMAKE_BUILD_TYPE=Release" }
# How many files are compiled at once: one per core, but no more than the memory free now
# holds (Clang takes under 0.5 GB for the largest lifted file of the four games, measured
# 2026-12-23: 1.2 GB counted for each, as the Windows download does, and 2 GB kept back), so that other
# programs running meanwhile don't run the PC out of memory. Visual Studio's build keeps
# its own count (/MP in flipper.cmake) unless -Jobs is given.
$parallel = @("--parallel")
if ($Jobs -gt 0) {
    $parallel += "$Jobs"
} elseif ($useClang) {
    $os = Get-CimInstance Win32_OperatingSystem
    $freeGB = [math]::Floor($os.FreePhysicalMemory / 1MB)
    $Jobs = [int][math]::Max(1, [math]::Min([Environment]::ProcessorCount, [math]::Floor(($freeGB - 2) / 1.2)))
    Write-Host "Compiling $Jobs files at once ($([Environment]::ProcessorCount) cores, $freeGB GB of memory free)"
    $parallel += "$Jobs"
}
Invoke-Step "Configuring" "cmake" $configure
Invoke-Step "Building the recompiler" "cmake" (@("--build", $build, "--config", "Release", "--target", "qilin") + $parallel)
$qilin = @((Join-Path $build "Release/qilin$exe"), (Join-Path $build "qilin$exe")) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
if (-not $qilin) { throw "built, but qilin$exe isn't where it should be" }

# The disc a game was built from last (by either build), or "".
function Get-LastDisc([string]$name) {
    foreach ($dir in @($build, $clangBuild, $otherBuild)) {
        $file = Join-Path $dir "disc-$name.txt"
        if (Test-Path -LiteralPath $file -PathType Leaf) { return (Get-Content -LiteralPath $file -Raw).Trim() }
    }
    return ""
}
# The games to build, each with its disc: the one used last, else ask (until one is the supported game).
$discs = [ordered]@{}
if ($All) {
    foreach ($name in $games.Keys) {
        $last = Get-LastDisc $name
        if (-not $last) { continue }
        $why = if (Test-Path -LiteralPath $last) { Test-Disc $qilin $last $name } else { "it isn't there: moved, renamed, or on a drive that isn't plugged in?" }
        if ($why) { Write-Host "$($games[$name].Title) is skipped: $last can't be used: $why" -ForegroundColor Yellow }
        else { $discs[$name] = $last }
    }
    if ($discs.Count -eq 0) { throw "no game to update: double-click one of the Play .bat files first" }
} else {
    if (-not $Disc -and -not $ChooseDisc) { $Disc = Get-LastDisc $Game }
    while ($true) {
        if ($Disc -and (Test-Path -LiteralPath $Disc)) {
            # The disc's sys folder stands for the disc around it.
            if ((Split-Path -Leaf $Disc) -eq "sys" -and (Test-Path -LiteralPath (Join-Path $Disc "main.dol") -PathType Leaf)) { $Disc = Split-Path -Parent (Resolve-Path -LiteralPath $Disc).ProviderPath }
            $why = Test-Disc $qilin $Disc $Game
            if (-not $why) { break }
            Write-Host "$Disc can't be used: $why" -ForegroundColor Yellow
        } elseif ($Disc) {
            Write-Host "$Disc isn't there: moved, renamed, or on a drive that isn't plugged in?" -ForegroundColor Yellow
        }
        if (-not $onWindows) { throw "give the disc with -Disc <.iso, .gcm, .ciso, .gcz, .rvz, .wia or extracted folder>" }
        $Disc = Select-Disc $Game
        if (-not $Disc) { throw "no disc chosen" }
    }
    $discs[$Game] = (Resolve-Path -LiteralPath $Disc).ProviderPath   # (.Path of a network share is "Microsoft.PowerShell.Core\FileSystem::\\server\...")
}
# The build reads main.dol and the REL modules from each disc (flipper.cmake).
foreach ($name in $discs.Keys) { $configure += "-D$($games[$name].Variable)=$($discs[$name])" }
Invoke-Step "Configuring for the game" "cmake" $configure
foreach ($name in $discs.Keys) {
    $title = $games[$name].Title
    $finish = @()
    if ($Clean -and $useClang) {
        Invoke-Step "Cleaning the game's build" $ninja @("-C", $build, "-t", "clean", $name)
    } elseif ($Clean -and $onWindows) {
        $finish = @("--", "/t:Rebuild")
    } elseif ($Clean) {
        $finish = @("--clean-first")
    }
    Invoke-Step "Building $title (the first time lifts and compiles the whole game: 10 to 40 minutes)" "cmake" (@("--build", $build, "--config", "Release", "--target", $name) + $parallel + $finish)
    $program = Find-Game $build $name
    if (-not $program) { throw "built, but $name$exe isn't where it should be" }

    # Remember the disc only once the game is built from it.
    $discFile = Join-Path $build "disc-$name.txt"
    Set-Content -LiteralPath "$discFile.tmp" -Value $discs[$name] -Encoding UTF8
    Move-Item -LiteralPath "$discFile.tmp" -Destination $discFile -Force
    Set-Content -LiteralPath (Join-Path $build "built-revision-$name.txt") -Value (Get-Revision) -Encoding ASCII
    Write-Host "Built: $program" -ForegroundColor Green
    if ($Run -and -not $All) {
        Write-Host "Starting $title..."
        Start-Process -FilePath $program -ArgumentList (Format-Argument $discs[$name]) -WorkingDirectory (Split-Path -Parent $program)
    } else {
        Write-Host "Run it with:  & `"$program`" `"$($discs[$name])`""
    }
}
