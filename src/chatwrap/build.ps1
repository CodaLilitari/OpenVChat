# Builds the 32-bit chatwrap skeleton DLL, diffs its exports against the
# 61 symbols vchat20.exe imports (exact MSVC mangled names), and runs the
# load check. Needs Visual Studio (x86 C++ tools); no MFC is linked - the
# MFC42-layout CString subset lives in cstring42.cpp (see its warning).
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

New-Item -ItemType Directory -Force -Path build, build\check-bin | Out-Null

if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -property installationPath
    & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch x86 -HostArch x64 -SkipAutomaticLocation | Out-Null
}

cl /nologo /W4 /WX /EHsc /O2 /LD chatwrap.cpp cstring42.cpp /Fo:build\ /Fe:build\chatwrap.dll /link /DEF:chatwrap.def
if (-not $?) { throw 'DLL build failed' }

$dump = dumpbin /nologo /exports build\chatwrap.dll |
    Select-String '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)' |
    ForEach-Object { $_.Matches[0].Groups[2].Value } | Sort-Object
$expected = Get-Content expected-imports.txt | Where-Object { $_ } | Sort-Object
if (Compare-Object $expected $dump) {
    Compare-Object $expected $dump | Format-Table -AutoSize
    throw 'exports differ from the 61 symbols vchat20.exe imports'
}
Write-Host 'PASS all 61 imported mangled names match exactly'

cl /nologo /W4 /WX /EHsc /O2 check.cpp cstring42.cpp /Fo:build\ /Fe:build\check-bin\check.exe /link build\chatwrap.lib
if (-not $?) { throw 'check build failed' }
Copy-Item build\chatwrap.dll build\check-bin\ -Force
& .\build\check-bin\check.exe .\build\check-bin\chatwrap.dll
if ($LASTEXITCODE) { throw "check.exe failed ($LASTEXITCODE)" }
