"""Shared configuration, auto-detection, verification, and extraction for V-Chat 2.0 files.

OpenVChat ships none of Microsoft's files (no executables, DLLs, worlds, avatars,
textures, sounds, or SDK documents). This module gives the standalone SDL3 client,
the setup GUI, vchatfmt, the MCP agent server, the Blender add-on, and the test
suites one shared way to locate, extract, and SHA-256-verify the user's own
V-Chat 2.0 installation or downloaded archives.

Zero third-party dependencies (Python standard library only).
"""

from __future__ import annotations

import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

from . import worldfolder

# Core V-Chat 2.0 + companion tool binaries tracked in docs/sources.md.
CORE_BINARIES: tuple[str, ...] = (
    "vchat20.exe",
    "chatwrap.dll",
    "vcgfx20.dll",
    "vchathlp.dll",
    "vchcomp.dll",
    "vchpng.dll",
    "AvaWiz2.exe",
    "author11.exe",
)

# DLLs installed into %WINDIR%\SysWOW64 (or System32 on 32-bit Windows) by V-Chat installers.
SYSTEM_INSTALL_DLLS: tuple[str, ...] = (
    "chatwrap.dll",
    "vcgfx20.dll",
    "vchathlp.dll",
    "vchcomp.dll",
    "vchpng.dll",
)

# Verified SHA-256 digests from docs/sources.md.
KNOWN_BINARIES: dict[str, tuple[str, str]] = {
    "59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412": ("2.0.0.220", "vchat20.exe"),
    "3606f6445fed33f1d5d3f31c9bd6241fad8f22da318e8d602abe1417bcf23cb0": ("2.0.0.220", "chatwrap.dll"),
    "727da5e0c86e2ea0b53924fcc9f1f42a3a9c649bb34d76166c6de63e981488da": ("2.0.0.220", "vcgfx20.dll"),
    "8c865970c2cf6e3c8a87138d0bbf7490440aad836a2048cd1fed7e343548d9bd": ("2.0.0.220", "vchathlp.dll"),
    "fb5d16fa6407356efad35a28d000c02eebf9c8a3843afbcd1977c675b3ac2b7d": ("2.0.0.220", "vchcomp.dll"),
    "093421f1aa0336b8dab62ee4e567509fa04ba5fcbddab9433925393868705922": ("2.0.0.220", "vchpng.dll"),
    "5d3b7e4cc40e36a7e4aca456681a6f9385a2d25ebd1564f9b90841b26db0bf13": ("2.0.0.217", "vchat20.exe"),
    "3c030a287d583ce7022e16af1c84382f850b9b13119e122d8e64da99cbb86d53": ("2.0.0.217", "chatwrap.dll"),
    "2cf069ad61055d90b9dbbeddbc376d2c93a4705e10b0d3eb6100b573341d410d": ("2.0.0.217", "vcgfx20.dll"),
    "d608cac0a1d26cc47d619d9d5e43715b4dc98d7fea7562e5435ee5e596bbce91": ("2.0.0.217", "vchathlp.dll"),
    "a85b5ce884cbb0700cdf80ef967b1aa20f489b3c6b70e88f5f6d5ec7071f7b08": ("2.0.0.217", "vchcomp.dll"),
    "de5f115ca7af8acb72ecef275b26fcaf890b73f04ee9acb862ff6f7c9e340f4d": ("2.0.0.217", "vchpng.dll"),
    "e6958424e83471522f230835bc89d0330d7f247c15f2f8f80c319da266d78d0a": ("2.0.0.172 beta", "vchat20.exe"),
    "8fc4c66700a57f5c35293a21dff426fcdc02dae22a85c3650c79a25446a63821": ("2.0.0.172 beta", "chatwrap.dll"),
    "88499654d80333744eaf8b613da805b561beddffc6f491fa754370476f8768a1": ("2.0.0.172 beta", "vcgfx20.dll"),
    "6160b7efb6145a317d9b0890a172f37bbfea80d208f96e8b3cb9d6b95f0b975c": ("1.1.0243", "VCHAT11.EXE"),
    "6112038cc0d4752016ed9e13c7e40f0fd4c5fef974d759bab38b9aaa6acdbc0c": ("1.1.0243", "CHATSOCK.DLL"),
    "e7035c2c1096deeecf87ffb83b7dcee89528b28cc31a2439e3d6bae0c403d68e": ("Avatar Wizard 2.0.0.108", "AvaWiz2.exe"),
    "8210600056eb5d20a53fa4ac9bfa5039e118d029625deed61d1fba108f805169": ("Author 1.1.0005", "author11.exe"),
}

# Known download pages from docs/sources.md (opened in the user's web browser only;
# OpenVChat never downloads Microsoft files automatically).
DOWNLOAD_SOURCES: tuple[dict[str, str], ...] = (
    {
        "id": "museum",
        "title": "MS V-Chat Museum — V-Chat 2.0 Suite (Recommended)",
        "description": "Contains V-Chat 2.0.0.220, 50+ Museum worlds, shared avatars, Avatar Wizard 2.0, and Author 1.1.",
        "url": "https://msvchat.github.io/",
        "filename": "Microsoft V-Chat 2.0 Suite Setup.zip",
        "sha256": "4ea694c2253509268b87ae3fb8d0d07f0c954c819201899186d45af0b157768b",
    },
    {
        "id": "vchat2l",
        "title": "Internet Archive — Microsoft V-Chat 2.0.0.220 (vchat2L.exe)",
        "description": "Original Microsoft self-extracting CAB with 2.0.0.220 binaries, Lobby, Homespace, and stock avatars (extracts natively on Windows with no extra tools).",
        "url": "https://archive.org/details/2.0.0.220-vchat-2-l",
        "filename": "2.0.0.220 vchat2L.exe",
        "sha256": "ad04feb9f3c2fde8b3b8721adba04050dd3a39f47d9c19b19aa6057ac3aea149",
    },
    {
        "id": "releases_worlds",
        "title": "Internet Archive — V-Chat Releases, Worlds & Files Archive",
        "description": "ZIP collection containing 2.0.0.217, Avatar Wizard 2.0, Author 1.1, avatars, and classic world archives.",
        "url": "https://archive.org/details/vchatreleasesworlds",
        "filename": "Vchat releases worlds and files.zip",
        "sha256": "e3c3c05fad82530412e64ff1c2eb87237679c461c3d6b03c9cc5f5e4d89762c9",
    },
)

KNOWN_ARCHIVE_HASHES: dict[str, str] = {
    "4ea694c2253509268b87ae3fb8d0d07f0c954c819201899186d45af0b157768b": "Microsoft V-Chat 2.0 Suite Setup.zip (MS V-Chat Museum)",
    "ad04feb9f3c2fde8b3b8721adba04050dd3a39f47d9c19b19aa6057ac3aea149": "2.0.0.220 vchat2L.exe (archive.org)",
    "11d30e8467401dd3c8cf9c85066cf15eb6245742705b1273e51ff0262ce6f008": "vchat2.exe 2.0.0.217 (archive.org)",
    "e3c3c05fad82530412e64ff1c2eb87237679c461c3d6b03c9cc5f5e4d89762c9": "Vchat releases worlds and files.zip (archive.org)",
    "027f56e7074117b4d8af26467aa49cc071fda0df4bbddd37a30015fa88cedaee": "avawiz.exe Avatar Wizard 2.0.0.108",
    "0fd9a824ebcf330ff3226fc93492427e02e1ea47642e05193a3a7c53ddc82008": "MSAUTH11.exe Author 1.1.0005",
}


class OriginalsError(RuntimeError):
    """Raised when extracting or locating V-Chat files fails."""


class InnoExtractUnavailableError(OriginalsError):
    """Raised when an Inno Setup .exe is supplied and innoextract is not installed."""

    def __init__(self, installer_path: str):
        self.installer_path = installer_path
        super().__init__(
            f"'{os.path.basename(installer_path)}' is an Inno Setup installer, and 'innoextract' is not on PATH. "
            "Either run the installer normally and click 'Auto-Detect Installed V-Chat', install 'innoextract', "
            "or import '2.0.0.220 vchat2L.exe' / 'Vchat releases worlds and files.zip' directly."
        )


@dataclass
class BinaryStatus:
    name: str
    path: str | None = None
    sha256: str | None = None
    verified_label: str | None = None  # e.g. "2.0.0.220 vchat20.exe"
    status: str = "missing"            # "verified" | "unknown" | "missing"


@dataclass
class AssetScanReport:
    root: str
    binaries_dir: str | None
    worlds: list[str] = field(default_factory=list)
    avatar_count: int = 0
    texture_count: int = 0
    sound_count: int = 0
    binaries: list[BinaryStatus] = field(default_factory=list)

    @property
    def verified_binary_count(self) -> int:
        return sum(1 for b in self.binaries if b.status == "verified")

    @property
    def found_binary_count(self) -> int:
        return sum(1 for b in self.binaries if b.status != "missing")


@dataclass
class ImportResult:
    vchat_root: str
    binaries_dir: str
    source_kind: str
    source_archive_label: str | None
    report: AssetScanReport
    notes: list[str] = field(default_factory=list)


# ---------------------------------------------------------------------------
# Shared user config & default storage paths (matches client/src/config.cpp)
# ---------------------------------------------------------------------------

def default_config_path() -> Path:
    """Return the shared openvchat.ini path read by client, MCP, Blender, and tools."""
    override = os.environ.get("OPENVCHAT_CONFIG")
    if override:
        return Path(os.path.expanduser(override))
    if os.name == "nt":
        base = Path(os.environ.get("LOCALAPPDATA") or (Path.home() / "AppData" / "Local"))
        return base / "OpenVChat" / "openvchat.ini"
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support" / "OpenVChat" / "openvchat.ini"
    xdg = os.environ.get("XDG_CONFIG_HOME")
    base = Path(os.path.expanduser(xdg)) if xdg else (Path.home() / ".config")
    return base / "openvchat" / "openvchat.ini"


def default_extract_dir() -> Path:
    """Return the default user-writable folder for extracted V-Chat worlds, art, and binaries."""
    if os.name == "nt":
        base = Path(os.environ.get("LOCALAPPDATA") or (Path.home() / "AppData" / "Local"))
        return base / "OpenVChat" / "vchat-files"
    if sys.platform == "darwin":
        return Path.home() / "Library" / "Application Support" / "OpenVChat" / "vchat-files"
    xdg = os.environ.get("XDG_DATA_HOME")
    base = Path(os.path.expanduser(xdg)) if xdg else (Path.home() / ".local" / "share")
    return base / "openvchat" / "vchat-files"


def load_ini(config_path: Path | str | None = None) -> dict[str, str]:
    path = Path(config_path) if config_path else default_config_path()
    out: dict[str, str] = {}
    if not path.is_file():
        return out
    try:
        for raw in path.read_text(encoding="utf-8", errors="replace").splitlines():
            line = raw.strip()
            if not line or line.startswith("#") or line.startswith(";"):
                continue
            if "=" not in line:
                continue
            k, v = line.split("=", 1)
            out[k.strip()] = v.strip()
    except OSError:
        return {}
    return out


def save_ini(values: dict[str, str], config_path: Path | str | None = None) -> Path:
    path = Path(config_path) if config_path else default_config_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    lines = [f"{k}={v}" for k, v in values.items()]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def save_configured_paths(
    vchat_root: str | Path,
    binaries_dir: str | Path | None = None,
    config_path: Path | str | None = None,
) -> Path:
    """Persist vchat_root (and optional vchat_binaries_dir) into shared openvchat.ini."""
    data = load_ini(config_path)
    root_str = str(Path(os.path.expanduser(str(vchat_root))).resolve()) if str(vchat_root).strip() else ""
    data["vchat_root"] = root_str
    if binaries_dir is not None:
        bin_str = str(Path(os.path.expanduser(str(binaries_dir))).resolve()) if str(binaries_dir).strip() else ""
        data["vchat_binaries_dir"] = bin_str
    elif "vchat_binaries_dir" not in data and root_str:
        cand = Path(root_str) / "Binaries"
        if cand.is_dir():
            data["vchat_binaries_dir"] = str(cand)
    return save_ini(data, config_path)


def get_configured_root(
    config_path: Path | str | None = None,
    auto_detect: bool = True,
) -> str | None:
    """Resolve the active V-Chat assets root: OPENVCHAT_ORIGINALS > openvchat.ini > auto-detect."""
    env_root = os.environ.get("OPENVCHAT_ORIGINALS")
    if env_root:
        expanded = os.path.expanduser(env_root)
        if os.path.isdir(expanded):
            return expanded
    ini = load_ini(config_path)
    saved = ini.get("vchat_root", "").strip()
    if saved:
        expanded = os.path.expanduser(saved)
        if os.path.isdir(expanded):
            return expanded
    if auto_detect:
        found = detect_existing_installs()
        if found:
            return found[0]
    return None


def get_configured_binaries_dir(
    config_path: Path | str | None = None,
    auto_detect: bool = True,
) -> str | None:
    """Resolve the folder holding verified V-Chat binaries (DLLs & EXEs)."""
    ini = load_ini(config_path)
    saved = ini.get("vchat_binaries_dir", "").strip()
    if saved and os.path.isdir(os.path.expanduser(saved)):
        return os.path.expanduser(saved)
    root = get_configured_root(config_path=config_path, auto_detect=auto_detect)
    if root:
        for sub in ("Binaries", "bin"):
            cand = os.path.join(root, sub)
            if os.path.isdir(cand):
                return cand
        return root
    return None


def find_binary(name: str, config_path: Path | str | None = None) -> str | None:
    """Locate a named original V-Chat binary (case-insensitive) in the configured folders."""
    target = name.lower()
    roots: list[str] = []
    bdir = get_configured_binaries_dir(config_path=config_path, auto_detect=True)
    if bdir:
        roots.append(bdir)
    root = get_configured_root(config_path=config_path, auto_detect=True)
    if root and root not in roots:
        roots.append(root)
    if os.name == "nt" and target in {d.lower() for d in SYSTEM_INSTALL_DLLS}:
        windir = os.environ.get("WINDIR", r"C:\Windows")
        for sub in ("SysWOW64", "System32"):
            sysd = os.path.join(windir, sub)
            if os.path.isdir(sysd):
                roots.append(sysd)
    for base in roots:
        for dirpath, _dirnames, filenames in os.walk(base):
            for fn in filenames:
                if fn.lower() == target:
                    return os.path.join(dirpath, fn)
            # Do not recursively walk C:\Windows\SysWOW64
            if os.name == "nt" and os.path.basename(base).lower() in ("syswow64", "system32"):
                break
    return None


def set_windows_user_env(vchat_root: str) -> bool:
    """Set HKCU\\Environment\\OPENVCHAT_ORIGINALS on Windows and broadcast WM_SETTINGCHANGE."""
    if os.name != "nt":
        return False
    import ctypes
    import winreg

    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment", 0, winreg.KEY_SET_VALUE) as key:
        winreg.SetValueEx(key, "OPENVCHAT_ORIGINALS", 0, winreg.REG_SZ, str(vchat_root))
    os.environ["OPENVCHAT_ORIGINALS"] = str(vchat_root)
    HWND_BROADCAST = 0xFFFF
    WM_SETTINGCHANGE = 0x001A
    SMTO_ABORTIFHUNG = 0x0002
    ctypes.windll.user32.SendMessageTimeoutW(
        HWND_BROADCAST, WM_SETTINGCHANGE, 0, "Environment", SMTO_ABORTIFHUNG, 2000, None
    )
    return True


# ---------------------------------------------------------------------------
# Auto-detection & scanning
# ---------------------------------------------------------------------------

def sha256_file(path: str | Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def _looks_like_vchat_dir(path: str) -> bool:
    if not os.path.isdir(path):
        return False
    try:
        entries = {e.lower() for e in os.listdir(path)}
    except OSError:
        return False
    if entries & {"worlds", "newworlds", "vchat20.exe", "binaries"}:
        if any(os.path.isdir(os.path.join(path, d)) for d in os.listdir(path) if d.lower() in ("worlds", "newworlds", "shared", "binaries")):
            return True
        if any(f.lower() == "vchat20.exe" for f in os.listdir(path)):
            return True
    return bool(worldfolder.find_worlds(path)[:1])


def detect_existing_installs() -> list[str]:
    """Find installed Microsoft V-Chat 2.0 folders or previously extracted OpenVChat asset folders."""
    candidates: list[str] = []

    # 1. Default OpenVChat extracted assets folder
    default_dir = default_extract_dir()
    if default_dir.is_dir():
        candidates.append(str(default_dir))

    # 2. Windows Registry App Paths & standard Program Files locations
    if os.name == "nt":
        try:
            import winreg

            reg_paths = [
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\vchat20.exe"),
                (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\App Paths\vchat20.exe"),
                (winreg.HKEY_CURRENT_USER, r"SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\vchat20.exe"),
            ]
            for hive, subkey in reg_paths:
                try:
                    with winreg.OpenKey(hive, subkey) as k:
                        for val_name in ("Path", ""):
                            try:
                                val, _ = winreg.QueryValueEx(k, val_name)
                                if isinstance(val, str) and val.strip():
                                    p = val.strip().strip('"')
                                    if os.path.isfile(p):
                                        p = os.path.dirname(p)
                                    candidates.append(p)
                            except OSError:
                                pass
                except OSError:
                    pass
        except ImportError:
            pass

        pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
        pf = os.environ.get("ProgramFiles", r"C:\Program Files")
        for base in (pf86, pf):
            for name in ("Microsoft V-Chat 2.0", "Microsoft V-Chat", r"Microsoft V-Chat\V-Chat"):
                candidates.append(os.path.join(base, name))
    else:
        home = Path.home()
        for wine_sub in (
            ".wine/drive_c/Program Files (x86)/Microsoft V-Chat 2.0",
            ".wine/drive_c/Program Files/Microsoft V-Chat 2.0",
            ".wine/drive_c/Program Files (x86)/Microsoft V-Chat",
        ):
            candidates.append(str(home / wine_sub))

    out: list[str] = []
    seen: set[str] = set()
    for c in candidates:
        if not c or not os.path.isdir(c):
            continue
        norm = os.path.normcase(os.path.abspath(c))
        if norm in seen:
            continue
        if _looks_like_vchat_dir(c):
            seen.add(norm)
            out.append(os.path.abspath(c))
    return out


def scan_originals(
    root: str | Path,
    binaries_dir: str | Path | None = None,
    check_windows_system_dlls: bool = True,
) -> AssetScanReport:
    """Scan a V-Chat assets folder and SHA-256-verify any V-Chat binaries."""
    root_str = os.path.abspath(os.path.expanduser(str(root)))
    bin_str = os.path.abspath(os.path.expanduser(str(binaries_dir))) if binaries_dir else None
    report = AssetScanReport(root=root_str, binaries_dir=bin_str)
    if not os.path.isdir(root_str):
        report.binaries = [BinaryStatus(name=m) for m in CORE_BINARIES]
        return report

    worlds = worldfolder.find_worlds(root_str)
    report.worlds = [os.path.basename(w) for w in worlds]

    found_bins: dict[str, str] = {}
    core_lower = {m.lower() for m in CORE_BINARIES}
    avatar_files: set[str] = set()
    tex_count = 0
    snd_count = 0

    for dirpath, _dirnames, filenames in os.walk(root_str):
        rel_parts = {p.lower() for p in Path(dirpath).parts}
        in_avatar_dir = bool(rel_parts & {"avatars", "cache"})
        for fn in filenames:
            low = fn.lower()
            full = os.path.join(dirpath, fn)
            if low in core_lower and low not in found_bins:
                found_bins[low] = full
            if low.endswith(".gif"):
                tex_count += 1
            elif low.endswith(".wav"):
                snd_count += 1
            elif low.endswith(".vwp") or (low.endswith(".png") and in_avatar_dir):
                avatar_files.add(os.path.normcase(full))

    if bin_str and os.path.isdir(bin_str):
        for dirpath, _dirnames, filenames in os.walk(bin_str):
            for fn in filenames:
                low = fn.lower()
                if low in core_lower:
                    found_bins[low] = os.path.join(dirpath, fn)

    # On Windows, Microsoft's & the Museum's installer places the 5 DLLs in SysWOW64.
    if check_windows_system_dlls and os.name == "nt":
        windir = os.environ.get("WINDIR", r"C:\Windows")
        for sub in ("SysWOW64", "System32"):
            sysd = os.path.join(windir, sub)
            if not os.path.isdir(sysd):
                continue
            for dll in SYSTEM_INSTALL_DLLS:
                low = dll.lower()
                if low not in found_bins:
                    cand = os.path.join(sysd, dll)
                    if os.path.isfile(cand):
                        found_bins[low] = cand

    report.avatar_count = len(avatar_files)
    report.texture_count = tex_count
    report.sound_count = snd_count

    for mod in CORE_BINARIES:
        fpath = found_bins.get(mod.lower())
        if not fpath or not os.path.isfile(fpath):
            report.binaries.append(BinaryStatus(name=mod, status="missing"))
            continue
        digest = sha256_file(fpath)
        known = KNOWN_BINARIES.get(digest)
        if known:
            build_label, canonical_name = known
            report.binaries.append(
                BinaryStatus(
                    name=mod,
                    path=fpath,
                    sha256=digest,
                    verified_label=f"{build_label} {canonical_name}",
                    status="verified",
                )
            )
        else:
            report.binaries.append(
                BinaryStatus(
                    name=mod,
                    path=fpath,
                    sha256=digest,
                    status="unknown",
                )
            )
    return report


# ---------------------------------------------------------------------------
# Archive extraction & asset organization
# ---------------------------------------------------------------------------

def _safe_extract_zip(zip_path: str | Path, dest_dir: str | Path) -> list[Path]:
    dest = Path(dest_dir).resolve()
    dest.mkdir(parents=True, exist_ok=True)
    extracted: list[Path] = []
    with zipfile.ZipFile(zip_path, "r") as zf:
        for info in zf.infolist():
            name = info.filename.replace("\\", "/")
            if not name or name.endswith("/"):
                continue
            # Strip leading drive letters / slashes and guard against path traversal
            parts = [p for p in name.split("/") if p and p != "."]
            if not parts or any(p == ".." for p in parts):
                continue
            target = (dest / Path(*parts)).resolve()
            try:
                target.relative_to(dest)
            except ValueError:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            with zf.open(info, "r") as src, open(target, "wb") as dst:
                shutil.copyfileobj(src, dst)
            extracted.append(target)
    return extracted


def _find_mscf_offset(path: str | Path) -> int:
    with open(path, "rb") as f:
        data = f.read()
    return data.find(b"MSCF\x00\x00\x00\x00")


def _is_inno_setup(path: str | Path) -> bool:
    try:
        with open(path, "rb") as f:
            head = f.read(1024 * 1024)
        return b"Inno Setup Setup Data" in head or b"Inno Setup Messages" in head
    except OSError:
        return False


def _extract_cab(source_path: str | Path, out_dir: str | Path) -> None:
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    src = Path(source_path)

    cabextract = shutil.which("cabextract")
    if cabextract:
        res = subprocess.run([cabextract, "-q", "-d", str(out), str(src)], capture_output=True, text=True)
        if res.returncode == 0:
            return

    if os.name == "nt":
        expand = shutil.which("expand.exe") or os.path.join(os.environ.get("WINDIR", r"C:\Windows"), "System32", "expand.exe")
        if os.path.isfile(expand):
            offset = _find_mscf_offset(src)
            if offset < 0:
                raise OriginalsError(f"{src.name} does not contain a Microsoft CAB (MSCF) stream.")
            with tempfile.TemporaryDirectory(prefix="openvchat_cab_") as tmp:
                cab_path = Path(tmp) / "payload.cab"
                with open(src, "rb") as fin, open(cab_path, "wb") as fout:
                    fin.seek(offset)
                    shutil.copyfileobj(fin, fout)
                res = subprocess.run(
                    [expand, str(cab_path), "-F:*", str(out)],
                    capture_output=True,
                    text=True,
                )
                if res.returncode == 0:
                    return
                raise OriginalsError(f"expand.exe failed on {src.name}: {res.stderr.strip() or res.stdout.strip()}")

    sevenz = shutil.which("7z") or shutil.which("7zz")
    if sevenz:
        res = subprocess.run([sevenz, "x", "-y", f"-o{out}", str(src)], capture_output=True, text=True)
        if res.returncode == 0:
            return

    raise OriginalsError(
        f"Cannot extract CAB archive '{src.name}': install 'cabextract' (or '7z') on Linux/macOS, "
        "or use built-in Windows expand.exe."
    )


def _extract_inno(exe_path: str | Path, out_dir: str | Path) -> None:
    inno = shutil.which("innoextract")
    if not inno:
        raise InnoExtractUnavailableError(str(exe_path))
    out = Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    res = subprocess.run([inno, "-s", "-d", str(out), str(exe_path)], capture_output=True, text=True)
    if res.returncode != 0:
        raise OriginalsError(f"innoextract failed on {os.path.basename(str(exe_path))}: {res.stderr.strip()}")


def _copy_tree_merge(src: Path, dst: Path) -> None:
    dst.mkdir(parents=True, exist_ok=True)
    for item in src.iterdir():
        target = dst / item.name
        if item.is_dir():
            _copy_tree_merge(item, target)
        elif item.is_file():
            shutil.copy2(item, target)


def _priority_rank(sha: str) -> int:
    """Prefer newer V-Chat builds (2.0.0.220 > 2.0.0.217 > beta > 1.1 > unknown) when merging."""
    known = KNOWN_BINARIES.get(sha)
    if not known:
        return 0
    label = known[0]
    if "2.0.0.220" in label:
        return 50
    if "2.0.0.217" in label:
        return 40
    if "Avatar Wizard" in label or "Author" in label:
        return 45
    if "beta" in label:
        return 20
    return 10


def _collect_binaries(search_root: Path, binaries_dir: Path, notes: list[str]) -> int:
    """Copy any recognized V-Chat binaries found under search_root into binaries_dir."""
    binaries_dir.mkdir(parents=True, exist_ok=True)
    core_map = {m.lower(): m for m in CORE_BINARIES}
    copied = 0
    for dirpath, _dirnames, filenames in os.walk(search_root):
        for fn in filenames:
            low = fn.lower()
            if low not in core_map:
                continue
            src = Path(dirpath) / fn
            dst = binaries_dir / core_map[low]
            src_hash = sha256_file(src)
            if dst.is_file():
                dst_hash = sha256_file(dst)
                if dst_hash == src_hash or _priority_rank(dst_hash) > _priority_rank(src_hash):
                    continue
            shutil.copy2(src, dst)
            copied += 1
            known = KNOWN_BINARIES.get(src_hash)
            if known:
                notes.append(f"Verified {dst.name} ({known[0]})")
            else:
                notes.append(f"Copied {dst.name} (unlisted SHA-256 {src_hash[:12]}...)")
    return copied


def _copy_world_folder(world_dir: Path, dest_worlds: Path, fallback_name: str | None = None) -> Path:
    name = world_dir.name
    if name.lower() in ("data", "work", "world", "extracted") and fallback_name:
        name = fallback_name
    target = dest_worlds / name
    _copy_tree_merge(world_dir, target)
    return target


def _organize_extracted_tree(
    work_dir: Path,
    dest_dir: Path,
    binaries_dir: Path,
    notes: list[str],
    progress_cb: Callable[[str], None] | None = None,
) -> None:
    """Normalize an unpacked installer or archive tree into OpenVChat's V-Chat layout."""
    def log(msg: str) -> None:
        if progress_cb:
            progress_cb(msg)

    # 1. If innoextract produced {app}/... or app/... layout, promote Worlds/NewWorlds/Shared/Cache directly.
    for top_name in ("app", "{app}"):
        app_dir = work_dir / top_name
        if app_dir.is_dir():
            log("Organizing extracted V-Chat application tree...")
            for sub in ("Worlds", "NewWorlds", "Shared", "Cache", "Avatar Wizard 2.0"):
                for entry in app_dir.iterdir():
                    if entry.is_dir() and entry.name.lower() == sub.lower():
                        _copy_tree_merge(entry, dest_dir / sub)
            for fname in ("License.txt", "Readme.txt", "Intro.rtf", "sdk.pdf"):
                for entry in app_dir.iterdir():
                    if entry.is_file() and entry.name.lower() == fname.lower():
                        shutil.copy2(entry, dest_dir / entry.name)

    # 2. Recursively unpack nested world/installer .zip files (e.g. Vchat releases worlds and files.zip)
    dest_worlds = dest_dir / "Worlds"
    nested_zips = sorted(work_dir.rglob("*.zip"))
    for zpath in nested_zips:
        log(f"Extracting nested archive {zpath.name}...")
        sub_out = work_dir / f"_nested_zip_{zpath.stem}"
        try:
            _safe_extract_zip(zpath, sub_out)
        except (zipfile.BadZipFile, OSError):
            continue
        found = worldfolder.find_worlds(str(sub_out))
        if found:
            for wf in found:
                _copy_world_folder(Path(wf), dest_worlds, fallback_name=zpath.stem)
            notes.append(f"Extracted {len(found)} world(s) from {zpath.name}")
        else:
            # Some nested zips contain an Inno Setup exe (e.g. Museum zip)
            _organize_extracted_tree(sub_out, dest_dir, binaries_dir, notes, progress_cb=progress_cb)

    # 3. Recursively unpack nested Microsoft CAB self-extractors (Lobby.exe, Home.exe, vchat2.exe, avawiz.exe, MSAUTH11.exe)
    nested_exes = sorted(
        p for p in work_dir.rglob("*.exe")
        if p.name.lower() not in {m.lower() for m in CORE_BINARIES}
        and p.name.lower() not in ("vchatdel.exe", "wintdist.exe", "unins000.exe", "dgvoodoocpl.exe")
    )
    for exe in nested_exes:
        if _find_mscf_offset(exe) >= 0:
            log(f"Extracting nested CAB installer {exe.name}...")
            sub_out = work_dir / f"_nested_cab_{exe.stem}"
            try:
                _extract_cab(exe, sub_out)
            except OriginalsError as err:
                notes.append(f"Skipped {exe.name}: {err}")
                continue
            # Check if it unpacked world files directly (Lobby.exe / Home.exe)
            wdb_hits = [p for p in sub_out.rglob("*") if p.is_file() and p.name.lower() == "world.wdb"]
            if wdb_hits:
                world_name = "Homespace" if exe.stem.lower() == "home" else exe.stem
                target_world = dest_worlds / world_name
                data_dir = target_world / "Data"
                img_dir = target_world / "Images"
                snd_dir = target_world / "Sounds"
                av_dir = target_world / "Avatars"
                for item in sub_out.rglob("*"):
                    if not item.is_file():
                        continue
                    low = item.name.lower()
                    if low in ("world.wdb", "world.pal", "hotlinks.txt", "about.txt", "world.adf"):
                        data_dir.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(item, data_dir / item.name)
                    elif low.endswith(".gif"):
                        img_dir.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(item, img_dir / item.name)
                    elif low.endswith((".wav", ".mid")) or low == "sound.htm":
                        snd_dir.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(item, snd_dir / item.name)
                    elif low.endswith((".png", ".vwp")):
                        av_dir.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(item, av_dir / item.name)
                notes.append(f"Extracted world '{world_name}' from {exe.name}")
            else:
                _organize_extracted_tree(sub_out, dest_dir, binaries_dir, notes, progress_cb=progress_cb)
        elif _is_inno_setup(exe):
            log(f"Extracting Inno Setup installer {exe.name}...")
            if not shutil.which("innoextract"):
                # Preserve the extracted .exe outside the temp dir so a GUI can offer to run it.
                preserved = dest_dir / exe.name
                dest_dir.mkdir(parents=True, exist_ok=True)
                shutil.copy2(exe, preserved)
                raise InnoExtractUnavailableError(str(preserved))
            sub_out = work_dir / f"_nested_inno_{exe.stem}"
            _extract_inno(exe, sub_out)
            _organize_extracted_tree(sub_out, dest_dir, binaries_dir, notes, progress_cb=progress_cb)

    # 4. Copy any loose worlds discovered under work_dir (excluding already-handled app/ worlds)
    for wf_str in worldfolder.find_worlds(str(work_dir)):
        wf = Path(wf_str)
        # Skip if already copied via app/Worlds or app/NewWorlds
        parts_low = [p.lower() for p in wf.relative_to(work_dir).parts]
        if parts_low and parts_low[0] in ("app", "{app}"):
            continue
        if any(p.startswith(("_nested_cab_", "_nested_zip_", "_nested_inno_")) for p in parts_low):
            continue
        _copy_world_folder(wf, dest_worlds)

    # 5. Copy shared avatars (.png/.vwp outside world Avatars dirs) into Shared/Avatars
    shared_avatars = dest_dir / "Shared" / "Avatars"
    for item in work_dir.rglob("*"):
        if not item.is_file():
            continue
        low = item.name.lower()
        if not low.endswith((".png", ".vwp")):
            continue
        parts_low = [p.lower() for p in item.relative_to(work_dir).parts]
        if parts_low and parts_low[0] in ("app", "{app}"):
            continue
        if any(p.startswith(("_nested_zip_", "_nested_inno_")) for p in parts_low):
            continue
        if any(p.startswith("_nested_cab_") for p in parts_low):
            # Only pull top-level avatars from vchat2.exe / vchat2L.exe, not world-specific ones
            if "avatars" not in parts_low and item.parent.name.startswith("_nested_cab_"):
                shared_avatars.mkdir(parents=True, exist_ok=True)
                shutil.copy2(item, shared_avatars / item.name)
            continue
        if "avatars" in parts_low or len(parts_low) == 1:
            shared_avatars.mkdir(parents=True, exist_ok=True)
            shutil.copy2(item, shared_avatars / item.name)

    # 6. Collect & verify binaries
    _collect_binaries(work_dir, binaries_dir, notes)


def import_from_source(
    source_path: str | Path,
    dest_dir: str | Path | None = None,
    *,
    copy_folder: bool = False,
    save_config: bool = True,
    config_path: Path | str | None = None,
    progress_cb: Callable[[str], None] | None = None,
) -> ImportResult:
    """Import V-Chat binaries and art from a folder, .zip, .cab, or installer .exe.

    Never modifies or deletes source_path.
    """
    src = Path(os.path.expanduser(str(source_path))).resolve()
    if not src.exists():
        raise OriginalsError(f"Source path does not exist: {src}")

    dest = Path(os.path.expanduser(str(dest_dir))).resolve() if dest_dir else default_extract_dir().resolve()
    notes: list[str] = []

    def log(msg: str) -> None:
        if progress_cb:
            progress_cb(msg)

    # Case 1: Existing directory (installed V-Chat or already extracted folder)
    if src.is_dir():
        log(f"Scanning folder {src}...")
        if copy_folder and src != dest:
            dest.mkdir(parents=True, exist_ok=True)
            for sub in ("Worlds", "NewWorlds", "Shared", "Cache", "Avatar Wizard 2.0"):
                for entry in src.iterdir():
                    if entry.is_dir() and entry.name.lower() == sub.lower():
                        log(f"Copying {entry.name}/...")
                        _copy_tree_merge(entry, dest / sub)
            binaries_dir = dest / "Binaries"
            _collect_binaries(src, binaries_dir, notes)
            # Also capture installed SysWOW64 DLLs on Windows so tools have all 8 binaries together
            if os.name == "nt":
                windir = os.environ.get("WINDIR", r"C:\Windows")
                for sub in ("SysWOW64", "System32"):
                    sysd = Path(windir) / sub
                    if not sysd.is_dir():
                        continue
                    for dll in SYSTEM_INSTALL_DLLS:
                        cand = sysd / dll
                        if cand.is_file() and not (binaries_dir / dll).is_file():
                            binaries_dir.mkdir(parents=True, exist_ok=True)
                            shutil.copy2(cand, binaries_dir / dll)
                            h = sha256_file(cand)
                            known = KNOWN_BINARIES.get(h)
                            if known:
                                notes.append(f"Copied {dll} from {sub} ({known[0]})")
            root_out = dest
        else:
            root_out = src
            # Keep binaries_dir in a user-writable folder if src has binaries inside Binaries/, else scan src (+ SysWOW64 on Windows)
            cand_bin = src / "Binaries"
            binaries_dir = cand_bin if cand_bin.is_dir() else src
            # If on Windows and src is read-only Program Files, mirror binaries into default_extract_dir()/Binaries for tools
            if os.name == "nt" and not (src / "Binaries").is_dir():
                writable_bins = dest / "Binaries"
                try:
                    _collect_binaries(src, writable_bins, notes)
                    windir = os.environ.get("WINDIR", r"C:\Windows")
                    for sub in ("SysWOW64", "System32"):
                        sysd = Path(windir) / sub
                        if not sysd.is_dir():
                            continue
                        for dll in SYSTEM_INSTALL_DLLS:
                            cand = sysd / dll
                            if cand.is_file() and not (writable_bins / dll).is_file():
                                writable_bins.mkdir(parents=True, exist_ok=True)
                                shutil.copy2(cand, writable_bins / dll)
                                h = sha256_file(cand)
                                known = KNOWN_BINARIES.get(h)
                                if known:
                                    notes.append(f"Mirrored {dll} from {sub} ({known[0]})")
                    if any(writable_bins.iterdir()):
                        binaries_dir = writable_bins
                except OSError:
                    pass

        report = scan_originals(root_out, binaries_dir=binaries_dir)
        if save_config:
            save_configured_paths(root_out, binaries_dir=binaries_dir, config_path=config_path)
        return ImportResult(
            vchat_root=str(root_out),
            binaries_dir=str(binaries_dir),
            source_kind="folder",
            source_archive_label=None,
            report=report,
            notes=notes,
        )

    # Case 2: Archive or installer file (.zip, .cab, .exe)
    log(f"Checking SHA-256 of {src.name}...")
    src_hash = sha256_file(src)
    archive_label = KNOWN_ARCHIVE_HASHES.get(src_hash)
    if archive_label:
        notes.append(f"Matched known archive: {archive_label}")
    else:
        notes.append(f"Archive SHA-256: {src_hash[:16]}...")

    dest.mkdir(parents=True, exist_ok=True)
    binaries_dir = dest / "Binaries"

    with tempfile.TemporaryDirectory(prefix="openvchat_import_") as tmp:
        work = Path(tmp)
        low = src.name.lower()
        if low.endswith(".zip") or zipfile.is_zipfile(src):
            source_kind = "zip"
            log(f"Extracting ZIP archive {src.name}...")
            _safe_extract_zip(src, work)
            _organize_extracted_tree(work, dest, binaries_dir, notes, progress_cb=progress_cb)
        elif _find_mscf_offset(src) >= 0:
            source_kind = "cab"
            log(f"Extracting Microsoft CAB installer {src.name}...")
            _extract_cab(src, work)
            _organize_extracted_tree(work, dest, binaries_dir, notes, progress_cb=progress_cb)
        elif _is_inno_setup(src):
            source_kind = "inno"
            log(f"Extracting Inno Setup installer {src.name}...")
            _extract_inno(src, work)
            _organize_extracted_tree(work, dest, binaries_dir, notes, progress_cb=progress_cb)
        else:
            raise OriginalsError(
                f"Unrecognized file '{src.name}'. Expected a V-Chat folder, .zip archive, "
                "Microsoft CAB self-extractor (.exe/.cab), or Inno Setup installer (.exe)."
            )

    log("Scanning imported worlds, avatars, and binaries...")
    report = scan_originals(dest, binaries_dir=binaries_dir)
    if not report.worlds and report.found_binary_count == 0 and report.avatar_count == 0:
        raise OriginalsError(f"No V-Chat worlds, avatars, or binaries were found inside '{src.name}'.")

    if save_config:
        save_configured_paths(dest, binaries_dir=binaries_dir, config_path=config_path)

    return ImportResult(
        vchat_root=str(dest),
        binaries_dir=str(binaries_dir),
        source_kind=source_kind,
        source_archive_label=archive_label,
        report=report,
        notes=notes,
    )
