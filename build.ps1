# Configure, build and test editorcore with the Visual Studio toolchain (Ninja).
# Usage: pwsh ./build.ps1 [-Config Release|Debug] [-Filter name]
param([string]$Config = "Release", [string]$Filter = "")
$ErrorActionPreference = "Stop"
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -prerelease -property installationPath
$vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"
$cmake = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninja = Join-Path $vs "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
$src = $PSScriptRoot
$bld = Join-Path $src "build\$Config"
# Note: cmd expands %VAR% when it parses the whole line, so never reference
# %PATH% after vcvars on the same line; use full tool paths instead.
$cmd = "set `"VSLANG=1033`" && `"$vcvars`" >nul 2>&1 && " +
       "`"$cmake`" -S `"$src`" -B `"$bld`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninja`" -DCMAKE_BUILD_TYPE=$Config >nul && " +
       "`"$cmake`" --build `"$bld`" && `"$bld\editorcore_tests.exe`" $Filter"
cmd /c $cmd
exit $LASTEXITCODE
