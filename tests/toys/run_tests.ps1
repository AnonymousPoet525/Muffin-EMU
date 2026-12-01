# Builds and runs the toys-to-life catalog / Disney Infinity format tests with MSVC.
# Usage: powershell -ExecutionPolicy Bypass -File tests\toys\run_tests.ps1
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'MSVC C++ build tools not found.' }
$out = Join-Path $env:TEMP 'muffin-toys-tests-build'
New-Item -ItemType Directory -Force $out | Out-Null
$n = "$root\src\Cafe\OS\libs\nsyshid"
$sources = @("$root\tests\toys\CatalogTests.cpp", "$n\SkylanderCatalog.cpp", "$n\SkylanderFigure.cpp",
             "$n\InfinityCatalog.cpp", "$n\InfinityFigure.cpp", "$root\src\util\crypto\md5.cpp") -join '" "'
cmd /c "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /utf-8 /std:c++20 /EHsc /W4 /O2 /I`"$root\src`" /Fo`"$out\\`" /Fe`"$out\CatalogTests.exe`" `"$sources`""
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
& "$out\CatalogTests.exe" "$out\scratch"
exit $LASTEXITCODE
