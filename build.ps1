# Builds dist\LeafCore.exe (Release x64, static CRT) with MSVC Build Tools.
#   .\build.ps1            -> app
#   .\build.ps1 -Tests     -> also builds and runs tests\selftest.exe
#   .\build.ps1 -TestHooks -> build\hooks\LeafCore.exe with the UI-test switches (never shipped)
param([switch]$Tests, [switch]$Debug, [switch]$TestHooks)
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
$common = '/nologo', '/std:c++20', '/EHsc', '/W4', '/permissive-', '/utf-8', '/DUNICODE', '/D_UNICODE', '/DWIN32_LEAN_AND_MEAN', '/DNOMINMAX'
$libs = 'd3d11.lib', 'dxgi.lib', 'd2d1.lib', 'dwrite.lib', 'dcomp.lib', 'dwmapi.lib', 'shell32.lib', 'ole32.lib', 'user32.lib', 'gdi32.lib', 'advapi32.lib', 'uxtheme.lib', 'uiautomationcore.lib', 'oleaut32.lib', 'dxguid.lib'

$core = Get-ChildItem "$root\src\core\*.cpp", "$root\src\ui\*.cpp", "$root\src\modules\*.cpp" | ForEach-Object FullName
$engines = Get-ChildItem "$root\src\core\Sys.cpp", "$root\src\core\Settings.cpp", "$root\src\core\Lang.cpp", "$root\src\modules\*Engine.cpp" | ForEach-Object FullName

if ($Tests) {
    $tobj = Join-Path $obj 'tests'; New-Item -ItemType Directory -Force $tobj | Out-Null
    & cl.exe @common '/Od' '/MT' "/Fo$tobj\\" "/Fe$obj\selftest.exe" "$root\tests\selftest.cpp" @engines /link @libs /SUBSYSTEM:CONSOLE
    if ($LASTEXITCODE) { throw 'selftest build failed' }
    & "$obj\selftest.exe"
    if ($LASTEXITCODE) { throw "selftest FAILED ($LASTEXITCODE)" }
}

& rc.exe /nologo /fo "$obj\app.res" "$root\res\app.rc"
if ($LASTEXITCODE) { throw 'rc failed' }
$out = "$root\dist\LeafCore.exe"; $o = $obj; $defs = @()
if ($TestHooks) { $o = Join-Path $obj 'hooks'; New-Item -ItemType Directory -Force $o | Out-Null; $out = "$o\LeafCore.exe"; $defs = @('/DWT_TEST_HOOKS') }
& cl.exe @common @defs @opt "/Fo$o\\" "/Fe$out" "$root\src\main.cpp" @core "$obj\app.res" /link @libs /SUBSYSTEM:WINDOWS /LTCG /MANIFEST:NO
if ($LASTEXITCODE) { throw 'build failed' }
Get-Item $out | Select-Object FullName, Length
