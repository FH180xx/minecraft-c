# build.ps1 - build Minecraft C (phase 1) with MinGW-w64 gcc.
#
#   .\build.ps1                 build\bin\MinecraftC.exe (windows subsystem)
#   .\build.ps1 -Run            build and launch it
#   .\build.ps1 -Console        console subsystem build (stderr stays visible)
#   .\build.ps1 -Screenshot     build, render 100 frames, save build\menu.png
#   .\build.ps1 -Test           build and run the scripted UI self-test
#   .\build.ps1 -Clean          remove build\ first
#
param(
    [string]$Gcc = '',
    [switch]$Run,
    [switch]$Console,
    [switch]$Screenshot,
    [switch]$Test,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$srcDir = Join-Path $root 'src'
$outDir = Join-Path $root 'build'

if (-not $Gcc) {
    $candidates = @(
        'C:\mingw64\mingw64\bin\gcc.exe',
        'C:\mingw64\bin\gcc.exe',
        'C:\msys64\mingw64\bin\gcc.exe'
    )
    $cmd = Get-Command gcc -ErrorAction SilentlyContinue
    if ($cmd) {
        $Gcc = $cmd.Source
    } else {
        foreach ($c in $candidates) {
            if (Test-Path $c) { $Gcc = $c; break }
        }
    }
}
if (-not $Gcc -or -not (Test-Path $Gcc)) {
    throw "gcc not found. Install MinGW-w64 (x86_64) or pass -Gcc <path>."
}

if ($Clean -and (Test-Path $outDir)) {
    Remove-Item -Recurse -Force $outDir
}
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$exe = Join-Path $outDir 'MinecraftC.exe'
$sources = Get-ChildItem -Path $srcDir -Filter '*.c' | ForEach-Object { $_.FullName }

$cflags = @(
    '-std=c11', '-O2', '-Wall', '-Wextra',
    '-Wno-missing-field-initializers',
    '-Wno-cast-function-type',
    '-D_WIN32_WINNT=0x0A00',
    "-I$srcDir",
    '-finput-charset=UTF-8', '-fexec-charset=UTF-8'
)
$ldflags = @('-lopengl32', '-lgdi32', '-luser32', '-lshell32', '-lwinhttp', '-lwindowscodecs', '-lole32', '-lws2_32', '-lbcrypt', '-lcrypt32')
$subsystem = if ($Console) { '-mconsole' } else { '-mwindows' }

Write-Host "gcc     : $Gcc"
Write-Host "sources : $($sources.Count) files"
Push-Location $root
try {
    $sw = [System.Diagnostics.Stopwatch]::StartNew()
    # No Mojang assets are compiled in: the asset gate reads the player's jar.
    & $Gcc @cflags @sources '-o' $exe $subsystem @ldflags
    if ($LASTEXITCODE -ne 0) {
        Write-Host 'build FAILED' -ForegroundColor Red
        exit $LASTEXITCODE
    }
    $sw.Stop()
    Write-Host ("build ok in {0:n1}s -> {1}" -f $sw.Elapsed.TotalSeconds, $exe) -ForegroundColor Green
}
finally {
    Pop-Location
}

$logPath = Join-Path $outDir 'mc.log'

if ($Screenshot) {
    $png = Join-Path $outDir 'menu.png'
    if (Test-Path $png) { Remove-Item $png -Force }
    & $exe '--screenshot' $png '--frames' '100' '--username' 'Steve' `
        '--uuid' '0123456789abcdef0123456789abcdef' '--userType' 'msa' `
        '--accessToken' 'eyJhbGciOiJIUzI1NiJ9.example.token.0123456789ABCDEF'
    Start-Sleep -Milliseconds 3000
    if (Test-Path $png) {
        Write-Host "screenshot -> $png" -ForegroundColor Green
    } else {
        Write-Host "screenshot FAILED, see $logPath" -ForegroundColor Red
    }
}

if ($Test) {
    if (Test-Path $logPath) { Remove-Item $logPath -Force }
    & $exe '--selftest' '--username' 'Steve' '--userType' 'msa' '--accessToken' 'token1234567890'
    Start-Sleep -Milliseconds 3000
    if (Test-Path $logPath) {
        Get-Content $logPath -Encoding utf8 | Where-Object { $_ -match 'selftest' }
    }

    Write-Host "`n[inventory model]" -ForegroundColor Cyan
    Start-Process -FilePath $exe -ArgumentList '--inv-test' -WorkingDirectory $root -Wait
    if (Test-Path $logPath) {
        Get-Content $logPath -Encoding utf8 | Where-Object { $_ -match 'invtest' }
    }

    Write-Host "`n[inventory screen]" -ForegroundColor Cyan
    Start-Process -FilePath $exe -ArgumentList '--inv-ui-test' -WorkingDirectory $root -Wait
    if (Test-Path $logPath) {
        Get-Content $logPath -Encoding utf8 | Where-Object { $_ -match 'invuitest' }
    }

    Write-Host "`n[json_test]" -ForegroundColor Cyan
    & $Gcc '-std=c11' "-I$srcDir" (Join-Path $root 'tools\json_test.c') (Join-Path $srcDir 'json.c') `
        '-o' (Join-Path $outDir 'json_test.exe')
    & (Join-Path $outDir 'json_test.exe')

    Write-Host "`n[msa_test]" -ForegroundColor Cyan
    & $Gcc '-std=c11' "-I$srcDir" (Join-Path $root 'tools\msa_test.c') (Join-Path $srcDir 'msa.c') `
        (Join-Path $srcDir 'json.c') (Join-Path $srcDir 'http.c') (Join-Path $srcDir 'log.c') `
        '-o' (Join-Path $outDir 'msa_test.exe') '-lwinhttp'
    & (Join-Path $outDir 'msa_test.exe')

    Write-Host "`n[entity_test]" -ForegroundColor Cyan
    & $Gcc '-std=c11' "-I$srcDir" (Join-Path $root 'tools\entity_test.c') `
        (Join-Path $root 'tools\ui_stub.c') (Join-Path $srcDir 'entitymodel.c') `
        (Join-Path $srcDir 'entityvisual.c') (Join-Path $srcDir 'texture.c') `
        (Join-Path $srcDir 'gfx3d.c') (Join-Path $srcDir 'gl_loader.c') `
        (Join-Path $srcDir 'log.c') '-o' (Join-Path $outDir 'entity_test.exe') `
        '-lwindowscodecs' '-lole32' '-lopengl32' '-lgdi32'
    & (Join-Path $outDir 'entity_test.exe') (Join-Path $outDir 'MC-26.2-Assets')
}

if ($Run) {
    Start-Process -FilePath $exe -WorkingDirectory $root
}
