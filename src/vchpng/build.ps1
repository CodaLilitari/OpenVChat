# Builds the 32-bit vchpng.dll drop-in from the pinned libpng 0.95 tarball,
# diffs its exports against the original's, and runs check.exe, which loads
# the new vchpng.dll (and, through it, the sibling vchcomp.dll drop-in).
# Needs Visual Studio (x86 C++ tools) and Python (tar extraction + hash check).
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$tarballUrl = 'https://ftp.osuosl.org/pub/libpng/src/archive/gz/libpng00/libpng-0.95.tar.gz'
$tarballSha256 = 'C68BF1C95F1FB4A38CEFD5939EF3A87CDD2D3F20CC160FCCC4DE427F11935558'

# vchpng links zlib through the sibling drop-in, exactly as in 1998.
if (-not (Test-Path '..\vchcomp\build\vchcomp.lib')) {
    & '..\vchcomp\build.ps1'
    if (-not $?) { throw 'sibling vchcomp build failed' }
}
$zlib = '..\vchcomp\build\zlib-1.0.4'

New-Item -ItemType Directory -Force -Path build, build\cache, build\check-bin | Out-Null
$tarball = 'build\cache\libpng-0.95.tar.gz'
if (-not (Test-Path $tarball)) {
    Invoke-WebRequest -Uri $tarballUrl -OutFile $tarball
}
$hash = (Get-FileHash $tarball).Hash
if ($hash -ne $tarballSha256) { throw "tarball SHA-256 mismatch: $hash" }
if (-not (Test-Path 'build\libpng-0.95\png.h')) {
    python -c "import tarfile; tarfile.open(r'build\cache\libpng-0.95.tar.gz').extractall(r'build', filter='data')"
    if (-not $?) { throw 'tar extraction failed' }
}

if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -property installationPath
    & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch x86 -HostArch x64 -SkipAutomaticLocation | Out-Null
}

$sources = 'png.c pngset.c pngget.c pngrutil.c pngtrans.c pngwutil.c pngmem.c pngpread.c pngread.c pngerror.c pngwrite.c pngrtran.c pngwtran.c pngrio.c pngwio.c' -split ' ' |
    ForEach-Object { "build\libpng-0.95\$_" }
# /Gz as in 1998; _USE_32BIT_TIME_T because png_convert_from_time_t's
# stdcall decoration (@8) encodes the era's 4-byte time_t. No /WX: the
# warnings left are upstream's own (C4996/C4018).
cl /nologo /W3 /O2 /Gz /D_USE_32BIT_TIME_T /LD /Ibuild\libpng-0.95 /I$zlib $sources /Fo:build\ /Fe:build\vchpng.dll /link /DEF:vchpng.def ..\vchcomp\build\vchcomp.lib
if (-not $?) { throw 'DLL build failed' }

$dump = dumpbin /nologo /exports build\vchpng.dll |
    Select-String '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)' |
    ForEach-Object { "$($_.Matches[0].Groups[1].Value) $($_.Matches[0].Groups[2].Value)" }
$expected = Get-Content expected-exports.txt | Where-Object { $_ }
if (Compare-Object $expected $dump) {
    Compare-Object $expected $dump | Format-Table -AutoSize
    throw 'exports differ from the original vchpng.dll'
}
Write-Host 'PASS exports match the original (94 stdcall names, same ordinals)'

cl /nologo /W3 /O2 /Gz /D_USE_32BIT_TIME_T /Ibuild\libpng-0.95 /I$zlib check.c /Fo:build\ /Fe:build\check-bin\check.exe /link build\vchpng.lib
if (-not $?) { throw 'check build failed' }
Copy-Item build\vchpng.dll, ..\vchcomp\build\vchcomp.dll build\check-bin\ -Force
& .\build\check-bin\check.exe
if ($LASTEXITCODE) { throw "check.exe failed ($LASTEXITCODE)" }
