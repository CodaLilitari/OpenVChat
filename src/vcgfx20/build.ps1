# Builds the 32-bit vcgfx20.dll skeleton and runs check.exe. The five
# exports must sit at the original ordinals (the client binds
# CreateVCGfx by ordinal 5); vcgfx20.def pins them and this script
# diffs dumpbin's export list against the expected one.
# The sandbox has no cmd.exe, so this runs in PowerShell throughout.
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -property installationPath
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch x86 -HostArch x64 -SkipAutomaticLocation |
    Out-Null

New-Item -ItemType Directory -Force -Path build, build\check-bin | Out-Null

cl /nologo /W4 /WX /EHsc /O2 /LD vcgfx20.cpp /Fo:build\ /Fe:build\vcgfx20.dll /link /DEF:vcgfx20.def
if (-not $?) { throw 'DLL build failed' }

$want = 'DllCanUnloadNow', 'DllGetClassObject', 'DllRegisterServer', 'DllUnregisterServer', 'CreateVCGfx'
$got = dumpbin /nologo /exports build\vcgfx20.dll |
    Select-String -Pattern '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)' |
    ForEach-Object { $_.Matches[0].Groups[1].Value }
if ($got.Count -ne $want.Count -or (Compare-Object $want $got)) {
    throw "export mismatch: got [$($got -join ', ')]"
}
Write-Host 'PASS all 5 exports match by name (ordinals checked in check.exe)'

cl /nologo /W4 /WX /EHsc /O2 check.cpp /Fo:build\ /Fe:build\check-bin\check.exe
if (-not $?) { throw 'check build failed' }
Copy-Item build\vcgfx20.dll build\check-bin\ -Force
& .\build\check-bin\check.exe .\build\check-bin\vcgfx20.dll
if ($LASTEXITCODE) { throw "check failed ($LASTEXITCODE)" }
