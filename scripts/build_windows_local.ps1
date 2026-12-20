param(
    [string]$GameRoot = "D:\Games\super-baseball-2020-recomp",
    [string]$Disc = "D:\Games\super-baseball-2020-recomp\data\build\disc\sb2020.cue",
    [switch]$SkipTests,
    [switch]$RebuildRecomp
)

$ErrorActionPreference = 'Stop'
$Repo = Split-Path -Parent $PSScriptRoot
$Build = Join-Path $Repo 'build'
$Gen = Join-Path $Build 'generated'
$Obj = Join-Path $Build 'obj'
$OutExe = Join-Path $Build 'sb2020.exe'

$Clang = Join-Path $GameRoot 'bundle\toolchain\bin\clang.exe'
$KitInc = Join-Path $GameRoot 'bundle\kit\include'
$KitLib = Join-Path $GameRoot 'bundle\kit\lib'
$Launcher = Join-Path $GameRoot 'super-baseball-2020-recomp.exe'
$SdlInc = Join-Path $Repo 'third_party\sdl3-mingw\SDL3-3.4.20\x86_64-w64-mingw32\include'

foreach ($p in @($Clang, $KitInc, $KitLib, $Launcher, $SdlInc, $Disc)) {
    if (-not (Test-Path $p)) { throw "Missing required path: $p" }
}

New-Item -ItemType Directory -Path $Gen, $Obj -Force | Out-Null

# 1. Generate recompiled C from the player's disc image once
$RecompTable = Join-Path $Gen 'recomp_table.c'
if ($RebuildRecomp -or -not (Test-Path $RecompTable)) {
    Write-Host "[build] Recompiling program into $Gen ..."
    $p = Start-Process -FilePath $Launcher -ArgumentList @('--recompile','--disc',"`"$Disc`"",'--out',"`"$Gen`"",'--files','8') -Wait -PassThru -NoNewWindow
    if ($p.ExitCode -ne 0) { throw "Recompile failed: $($p.ExitCode)" }
}

# 2. Compile generated C files once
$GenSources = @('recomp_table.c') + (0..7 | ForEach-Object { "recomp_{0:D2}.c" -f $_ })
$GenObjs = @()
foreach ($f in $GenSources) {
    $src = Join-Path $Gen $f
    $o = Join-Path $Obj ($f -replace '\.c$', '.o')
    $GenObjs += $o
    if ($RebuildRecomp -or -not (Test-Path $o)) {
        Write-Host "[build] CC $f"
        & $Clang -O2 -w "-I$KitInc" "-I$Gen" -c $src -o $o
        if ($LASTEXITCODE -ne 0) { throw "Compile failed for $f" }
    }
}

# 3. Compile GAME_SOURCES
$GameSources = @(
    'src/main.c', 'src/window.c', 'src/input.c', 'src/menu.c', 'src/settings.c', 'src/log_file.c',
    'src/render.c', 'src/render_check.c', 'src/motion.c', 'src/explore.c',
    'src/radar.c', 'src/radar_logic.c',
    'src/achievements.c', 'src/ach_logic.c', 'src/launcher.c', 'src/season.c',
    'mods/coverage.c', 'mods/coverage_logic.c',
    'mods/throws.c', 'mods/throws_logic.c',
    'mods/switcher.c', 'mods/switcher_logic.c',
    'mods/camera.c', 'mods/camera_logic.c',
    'mods/groundrule.c', 'mods/groundrule_logic.c',
    'mods/scoreboard.c', 'mods/scoreboard_logic.c',
    'mods/matchup.c', 'mods/matchup_logic.c',
    'mods/lineup.c', 'mods/lineup_logic.c',
    'mods/widescreen.c', 'mods/widescreen_logic.c'
)
$GameObjs = @()
foreach ($rel in $GameSources) {
    $src = Join-Path $Repo $rel
    $o = Join-Path $Obj (($rel -replace '[\\/]', '_') -replace '\.c$', '.o')
    $GameObjs += $o
    Write-Host "[build] CC $rel"
    & $Clang -O2 -Wall -Wextra -DSB2020_RECOMPILED "-I$Repo\src" "-I$Repo\mods" "-I$Gen" "-I$KitInc" "-I$SdlInc" -c $src -o $o
    if ($LASTEXITCODE -ne 0) { throw "Compile failed for $rel" }
}

# 4. Link sb2020.exe
Write-Host "[build] LD $OutExe"
$KitLibs = @(
    'libsb2020_disclib.a', 'libneogeorecomp.a', 'libmusashi.a', 'libz80core.a', 'libymfm.a',
    'libchdr-static.a', 'libchdr-lzma.a', 'libminiz.a', 'libzstd.a'
) | ForEach-Object { Join-Path $KitLib $_ }

$LinkArgs = @()
$LinkArgs += $GameObjs
$LinkArgs += $GenObjs
$LinkArgs += '-Wl,--start-group'
$LinkArgs += $KitLibs
$LinkArgs += '-Wl,--end-group'
$LinkArgs += (Join-Path $KitLib 'libSDL3.a')
$LinkArgs += (Join-Path $KitLib 'sb2020-res.o')
$LinkArgs += @(
    '-static', '-mwindows', '-lc++', '-lunwind', '-ldbghelp', '-lm', '-lkernel32', '-luser32', '-lgdi32', '-lwinmm',
    '-limm32', '-lole32', '-loleaut32', '-lversion', '-luuid', '-ladvapi32', '-lsetupapi',
    '-lshell32', '-ldinput8', '-o', $OutExe
)
& $Clang @LinkArgs
if ($LASTEXITCODE -ne 0) { throw "Link failed: $LASTEXITCODE" }
Write-Host "[build] Built $OutExe ($((Get-Item $OutExe).Length) bytes)"

if (-not $SkipTests) {
    $AchExe = Join-Path $Build 'sb2020_ach_test.exe'
    $CovExe = Join-Path $Build 'sb2020_coverage_test.exe'
    Write-Host "[test] Building & running sb2020_ach_test"
    & $Clang -O2 -Wall -Wextra "-I$Repo\src" (Join-Path $Repo 'tests\ach_test.c') (Join-Path $Repo 'src\ach_logic.c') (Join-Path $Repo 'src\launcher.c') -o $AchExe
    if ($LASTEXITCODE -ne 0) { throw "Build failed: sb2020_ach_test" }
    & $AchExe
    if ($LASTEXITCODE -ne 0) { throw "Test failed: sb2020_ach_test" }

    Write-Host "[test] Building & running sb2020_coverage_test"
    & $Clang -O2 -Wall -Wextra "-I$Repo\mods" (Join-Path $Repo 'tests\coverage_test.c') (Join-Path $Repo 'mods\coverage_logic.c') -o $CovExe
    if ($LASTEXITCODE -ne 0) { throw "Build failed: sb2020_coverage_test" }
    & $CovExe
    if ($LASTEXITCODE -ne 0) { throw "Test failed: sb2020_coverage_test" }

    $DefTestSrc = Join-Path $Repo 'tests\deflicker_test.c'
    if (Test-Path $DefTestSrc) {
        $DefExe = Join-Path $Build 'sb2020_deflicker_test.exe'
        Write-Host "[test] Building & running sb2020_deflicker_test"
        & $Clang -O2 -Wall -Wextra "-I$Repo\src" "-I$Repo\mods" "-I$KitInc" "-I$SdlInc" $DefTestSrc (Join-Path $Repo 'src\render.c') (Join-Path $Repo 'mods\widescreen_logic.c') (Join-Path $KitLib 'libSDL3.a') `
            -static -lm -lkernel32 -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 -lversion -luuid -ladvapi32 -lsetupapi -lshell32 -ldinput8 -o $DefExe
        if ($LASTEXITCODE -ne 0) { throw "Build failed: sb2020_deflicker_test" }
        & $DefExe
        if ($LASTEXITCODE -ne 0) { throw "Test failed: sb2020_deflicker_test" }
    }

    $ThrowsExe = Join-Path $Build 'sb2020_throws_test.exe'
    Write-Host "[test] Building & running sb2020_throws_test"
    & $Clang -O2 -Wall -Wextra "-I$Repo\mods" (Join-Path $Repo 'tests\throws_test.c') (Join-Path $Repo 'mods\throws_logic.c') -o $ThrowsExe
    if ($LASTEXITCODE -ne 0) { throw "Build failed: sb2020_throws_test" }
    & $ThrowsExe
    if ($LASTEXITCODE -ne 0) { throw "Test failed: sb2020_throws_test" }

    $SwitchExe = Join-Path $Build 'sb2020_switcher_test.exe'
    Write-Host "[test] Building & running sb2020_switcher_test"
    & $Clang -O2 -Wall -Wextra "-I$Repo\mods" (Join-Path $Repo 'tests\switcher_test.c') (Join-Path $Repo 'mods\switcher_logic.c') -o $SwitchExe
    if ($LASTEXITCODE -ne 0) { throw "Build failed: sb2020_switcher_test" }
    & $SwitchExe
    if ($LASTEXITCODE -ne 0) { throw "Test failed: sb2020_switcher_test" }

    $RadarExe = Join-Path $Build 'sb2020_radar_test.exe'
    Write-Host "[test] Building & running sb2020_radar_test"
    & $Clang -O2 -Wall -Wextra "-I$Repo\src" (Join-Path $Repo 'tests\radar_test.c') (Join-Path $Repo 'src\radar_logic.c') -lm -o $RadarExe
    if ($LASTEXITCODE -ne 0) { throw "Build failed: sb2020_radar_test" }
    & $RadarExe
    if ($LASTEXITCODE -ne 0) { throw "Test failed: sb2020_radar_test" }

    foreach ($t in @(
        @{ Name = 'camera';     Src = 'tests\camera_test.c';     Mod = 'mods\camera_logic.c' },
        @{ Name = 'groundrule'; Src = 'tests\groundrule_test.c'; Mod = 'mods\groundrule_logic.c' },
        @{ Name = 'scoreboard'; Src = 'tests\scoreboard_test.c'; Mod = 'mods\scoreboard_logic.c' },
        @{ Name = 'matchup';    Src = 'tests\matchup_test.c';    Mod = 'mods\matchup_logic.c' },
        @{ Name = 'lineup';     Src = 'tests\lineup_test.c';     Mod = 'mods\lineup_logic.c' },
        @{ Name = 'widescreen'; Src = 'tests\widescreen_test.c'; Mod = 'mods\widescreen_logic.c' }
    )) {
        $TExe = Join-Path $Build ("sb2020_{0}_test.exe" -f $t.Name)
        Write-Host ("[test] Building & running sb2020_{0}_test" -f $t.Name)
        & $Clang -O2 -Wall -Wextra "-I$Repo\mods" (Join-Path $Repo $t.Src) (Join-Path $Repo $t.Mod) -o $TExe
        if ($LASTEXITCODE -ne 0) { throw ("Build failed: sb2020_{0}_test" -f $t.Name) }
        & $TExe
        if ($LASTEXITCODE -ne 0) { throw ("Test failed: sb2020_{0}_test" -f $t.Name) }
    }
}
