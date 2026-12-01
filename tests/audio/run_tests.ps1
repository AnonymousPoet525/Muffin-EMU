# Builds and runs the iOS audio mix-path tests with MSVC.
# Usage: powershell -ExecutionPolicy Bypass -File tests\audio\run_tests.ps1
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'MSVC C++ build tools not found.' }
$out = Join-Path $env:TEMP 'muffin-audio-tests-build'
New-Item -ItemType Directory -Force $out | Out-Null
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /utf-8 /std:c++20 /EHsc /W4 /O2 /I`"$root\src`" /Fo`"$out\\`" /Fe`"$out\AudioMixTests.exe`" `"$root\tests\audio\AudioMixTests.cpp`""
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
& "$out\AudioMixTests.exe"
exit $LASTEXITCODE
