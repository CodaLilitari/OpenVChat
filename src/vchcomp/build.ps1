# Builds the 32-bit vchcomp.dll drop-in from the pinned zlib 1.0.4 tarball,
# diffs its exports against the original's, and runs check.exe.
# Needs Visual Studio (x86 C++ tools) and Python (tar extraction + hash check).
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

$tarballUrl = 'https://zlib.net/fossils/zlib-1.0.4.tar.gz'
$tarballSha256 = 'E5C260CD3DB1370FB3E0C193E9CBD9F127A9BD055D622B3FB55B82747F6E5B24'

New-Item -ItemType Directory -Force -Path build, build\cache | Out-Null
$tarball = 'build\cache\zlib-1.0.4.tar.gz'
if (-not (Test-Path $tarball)) {
    Invoke-WebRequest -Uri $tarballUrl -OutFile $tarball
}
$hash = (Get-FileHash $tarball).Hash
if ($hash -ne $tarballSha256) { throw "tarball SHA-256 mismatch: $hash" }
if (-not (Test-Path 'build\zlib-1.0.4\zlib.h')) {
    python -c "import tarfile; tarfile.open(r'build\cache\zlib-1.0.4.tar.gz').extractall(r'build', filter='data')"
    if (-not $?) { throw 'tar extraction failed' }
}

if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vs = & $vswhere -latest -property installationPath
    & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch x86 -HostArch x64 -SkipAutomaticLocation | Out-Null
}

$sources = 'adler32.c compress.c crc32.c deflate.c gzio.c infblock.c infcodes.c inffast.c inflate.c inftrees.c infutil.c trees.c uncompr.c zutil.c' -split ' ' |
    ForEach-Object { "build\zlib-1.0.4\$_" }
# /Gz (stdcall by default), as in 1998: 1.0.4's definitions carry no WINAPI
# of their own, so -DZLIB_DLL would clash with zlib.h (C2373). No /WX: the
# warnings left are upstream's own (C4996 in gzio.c).
cl /nologo /W3 /O2 /Gz /LD /Ibuild\zlib-1.0.4 $sources /Fo:build\ /Fe:build\vchcomp.dll /link /DEF:vchcomp.def
if (-not $?) { throw 'DLL build failed' }

$dump = dumpbin /nologo /exports build\vchcomp.dll |
    Select-String '^\s+(\d+)\s+[0-9A-F]+\s+[0-9A-F]+\s+(\S+)' |
    ForEach-Object { "$($_.Matches[0].Groups[1].Value) $($_.Matches[0].Groups[2].Value)" }
$expected = Get-Content expected-exports.txt | Where-Object { $_ }
if (Compare-Object $expected $dump) {
    Compare-Object $expected $dump | Format-Table -AutoSize
    throw 'exports differ from the original vchcomp.dll'
}
Write-Host 'PASS exports match the original (27 stdcall names, same ordinals)'

cl /nologo /W3 /O2 /Gz /Ibuild\zlib-1.0.4 $sources check.c /Fo:build\ /Fe:build\check.exe
if (-not $?) { throw 'check build failed' }
.\build\check.exe
if ($LASTEXITCODE) { throw "check.exe failed ($LASTEXITCODE)" }
