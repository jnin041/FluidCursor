$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "Visual Studio C++ build tools required." }
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"
$bat = @"
@echo off
call "$vcvars" >nul 2>&1
if errorlevel 1 exit /b 1
cl.exe /nologo /std:c++23preview /EHsc /utf-8 /O2 /MT /Fobuild\ribbon_halo.obj /Febuild\ribbon_halo_test.exe tests\ribbon_halo.cpp d3dcompiler.lib
if errorlevel 1 exit /b 1
build\ribbon_halo_test.exe
exit /b %errorlevel%
"@
Push-Location $root
try {
    $bat | Set-Content -Encoding ASCII build\run_ribbon_halo.bat
    & cmd.exe /c "build\run_ribbon_halo.bat"
    if ($LASTEXITCODE -ne 0) { throw "Ribbon halo tests failed with exit code $LASTEXITCODE" }
} finally { Pop-Location }
