# Builds dist\LeafCore.exe (Release x64, static CRT) with MSVC Build Tools. The version is in src\core\Version.h.
#   .\build.ps1            -> app
#   .\build.ps1 -Tests     -> also builds and runs tests\selftest.exe
#   .\build.ps1 -TestHooks -> build\hooks\LeafCore.exe with the UI-test switches (never shipped)
#   .\build.ps1 -TestHooks -TestVersion 0.9.0-beta.2 -> build\hooks-0.9.0-beta.2\LeafCore.exe, for tests\window\selfupdate.ps1
#   .\build.ps1 -OnlyTests -> only the selftest
param([switch]$Tests, [switch]$Debug, [switch]$TestHooks, [switch]$OnlyTests, [string]$TestVersion)
if ($TestVersion -and -not $TestHooks) { throw '-TestVersion is only for -TestHooks builds' }
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

# Import the MSVC x64 environment once per shell.
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'MSVC Build Tools not found' }
    cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul && set" | ForEach-Object {
        if ($_ -match '^([^=]+)=(.*)$') { Set-Item "env:$($matches[1])" $matches[2] }
    }
}

$obj = Join-Path $root 'build'
New-Item -ItemType Directory -Force $obj, (Join-Path $root 'dist') | Out-Null

$opt = if ($Debug) { '/Od', '/Zi', '/MTd' } else { '/O2', '/MT', '/GL' }
$common = '/nologo', '/std:c++20', '/EHsc', '/W4', '/permissive-', '/utf-8', '/DUNICODE', '/D_UNICODE', '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX', '/MP', '/Brepro'
$libs = 'd3d11.lib', 'dxgi.lib', 'd2d1.lib', 'dwrite.lib', 'dcomp.lib', 'dwmapi.lib', 'shell32.lib', 'ole32.lib', 'user32.lib', 'gdi32.lib', 'advapi32.lib', 'uxtheme.lib', 'uiautomationcore.lib', 'oleaut32.lib', 'dxguid.lib'

$core = Get-ChildItem "$root\src\core\*.cpp", "$root\src\ui\*.cpp", "$root\src\modules\*.cpp" | ForEach-Object FullName
$engines = Get-ChildItem "$root\src\core\Sys.cpp", "$root\src\core\Settings.cpp", "$root\src\core\Lang.cpp", "$root\src\core\Gfx.cpp", "$root\src\ui\Ui.cpp", "$root\src\modules\*Engine.cpp" | ForEach-Object FullName

if ($Tests -or $OnlyTests) {
    $tobj = Join-Path $obj 'tests'; New-Item -ItemType Directory -Force $tobj | Out-Null
    & cl.exe @common '/Od' '/MT' "/Fo$tobj\\" "/Fe$obj\selftest.exe" "$root\tests\selftest.cpp" @engines /link @libs /SUBSYSTEM:CONSOLE /Brepro
    if ($LASTEXITCODE) { throw 'selftest build failed' }
    & "$obj\selftest.exe"
    if ($LASTEXITCODE) { throw "selftest FAILED ($LASTEXITCODE)" }
    if ($OnlyTests) { return }
}

$out = "$root\dist\LeafCore.exe"; $o = $obj; $defs = @(); $rcdefs = @()
if ($TestHooks) {
    $o = Join-Path $obj $(if ($TestVersion) { "hooks-$TestVersion" } else { 'hooks' })
    New-Item -ItemType Directory -Force $o | Out-Null
    $out = "$o\LeafCore.exe"; $defs = @('/DWT_TEST_HOOKS')
    if ($TestVersion) { $rcdefs = '/d', "LC_VERSION=\`"$TestVersion\`""; $defs += "/DLC_VERSION=\`"$TestVersion\`"" }
}
& rc.exe /nologo @rcdefs /fo "$o\app.res" "$root\res\app.rc"
if ($LASTEXITCODE) { throw 'rc failed' }
# /Brepro and no debug data: the same source, compiler and folder give the same exe, byte by byte.
& cl.exe @common @defs @opt "/Fo$o\\" "/Fe$out" "$root\src\main.cpp" @core "$o\app.res" /link @libs /SUBSYSTEM:WINDOWS /LTCG /MANIFEST:NO /Brepro
if ($LASTEXITCODE) { throw 'build failed' }

# The exe must be x64 and carry the version of src\core\Version.h: the updater rejects it otherwise.
$want = if ($TestVersion) { $TestVersion } else { [regex]::Match([IO.File]::ReadAllText("$root\src\core\Version.h"), '#define LC_VERSION "([^"]+)"').Groups[1].Value }
$got = (Get-Item $out).VersionInfo.ProductVersion
$b = [IO.File]::ReadAllBytes($out); $machine = [BitConverter]::ToUInt16($b, [BitConverter]::ToInt32($b, 0x3C) + 4)
if ($got -ne $want -or $machine -ne 0x8664) { throw "bad exe: version '$got' (expected '$want'), machine 0x$($machine.ToString('X'))" }
$sha = (Get-FileHash $out -Algorithm SHA256).Hash.ToLower()
if (-not $TestHooks) { [IO.File]::WriteAllText("$root\dist\SHA256SUMS.txt", "$sha  LeafCore.exe`n") }
[pscustomobject]@{ File = $out; Version = $got; Bytes = $b.Length; SHA256 = $sha }
