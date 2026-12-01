# Builds and runs the Skylanders figure-format tests with MSVC (Windows).
# Usage: powershell -ExecutionPolicy Bypass -File tests\skylanders\run_tests.ps1
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'MSVC C++ build tools not found.' }
$out = Join-Path $env:TEMP 'muffin-skylander-tests-build'
New-Item -ItemType Directory -Force $out | Out-Null
$sources = @(
    "$root\tests\skylanders\SkylanderFigureTests.cpp",
    "$root\src\Cafe\OS\libs\nsyshid\SkylanderFigure.cpp",
    "$root\src\util\crypto\md5.cpp"
) -join '" "'
$cmd = "`"$vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl /nologo /std:c++20 /EHsc /W4 /O2 /I`"$root\src`" /Fo`"$out\\`" /Fe`"$out\SkylanderFigureTests.exe`" `"$sources`""
cmd /c $cmd
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
& "$out\SkylanderFigureTests.exe" "$root\src\Cafe\OS\libs\nsyshid\Skylander.cpp" "$out\scratch"
exit $LASTEXITCODE
