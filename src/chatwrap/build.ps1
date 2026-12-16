# Builds the 32-bit chatwrap drop-in DLL, diffs its exports against the
# 61 symbols vchat20.exe imports (exact MSVC mangled names), runs the unit
# checks, then - when miniircd is installed - the live two-socket journey.
# Needs Visual Studio (x86 C++ tools); no MFC is linked - the MFC42-layout
# CString subset lives in cstring42.cpp (see its warning).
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

# Live stage: two CChatSockets through miniircd, when it is installed.
# PS 5.1 turns native stderr into a terminating NativeCommandError under
# $ErrorActionPreference='Stop', so probe with it relaxed.
$ErrorActionPreference = 'Continue'
$mini = python -c "import miniircd, sys; print(miniircd.__file__)" 2>$null
$ErrorActionPreference = 'Stop'
if ($mini) {
    $port = 16669
    New-Item -ItemType Directory -Force -Path build\miniircd-state | Out-Null
    $proc = Start-Process -FilePath 'python' -PassThru -WindowStyle Hidden `
        -ArgumentList "`"$mini`" --listen 127.0.0.1 --ports $port --state-dir `"build\miniircd-state`""
    try {
        $deadline = (Get-Date).AddSeconds(15)
        do {
            Start-Sleep -Milliseconds 250
            $listening = Test-NetConnection -ComputerName 127.0.0.1 -Port $port `
                -InformationLevel Quiet -WarningAction SilentlyContinue
        } while (-not $listening -and (Get-Date) -lt $deadline)
        if (-not $listening) { throw 'miniircd did not start listening' }
        & .\build\check-bin\check.exe live $port
        if ($LASTEXITCODE) { throw "live check failed ($LASTEXITCODE)" }
    } finally {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    }
} else {
    Write-Host 'SKIP live stage: miniircd is not installed (pip install miniircd)'
}

# Modes stage: fakeircd.py scripts the MODE lines miniircd cannot speak.
if (Get-Command python -ErrorAction SilentlyContinue) {
    $mport = 16670
    $log = "build\fakeircd.log"
    if (Test-Path $log) { Remove-Item $log }
    $proc = Start-Process -FilePath 'python' -PassThru -WindowStyle Hidden `
        -ArgumentList "`"fakeircd.py`" $mport `"$log`""
    try {
        $deadline = (Get-Date).AddSeconds(15)
        do {
            Start-Sleep -Milliseconds 250
            $listening = Test-NetConnection -ComputerName 127.0.0.1 -Port $mport `
                -InformationLevel Quiet -WarningAction SilentlyContinue
        } while (-not $listening -and (Get-Date) -lt $deadline)
        if (-not $listening) { throw 'fakeircd did not start listening' }
        & .\build\check-bin\check.exe modes $mport $log
        if ($LASTEXITCODE) { throw "modes check failed ($LASTEXITCODE)" }
        & .\build\check-bin\check.exe numerics $mport
        if ($LASTEXITCODE) { throw "numerics check failed ($LASTEXITCODE)" }
    } finally {
        Stop-Process -Id $proc.Id -Force -ErrorAction SilentlyContinue
    }
} else {
    Write-Host 'SKIP modes stage: python is not installed'
}
