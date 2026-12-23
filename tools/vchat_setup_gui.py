#!/usr/bin/env python3
"""OpenVChat V-Chat 2.0 Asset Setup GUI & CLI.

Helps users locate an existing Microsoft V-Chat 2.0 installation or import
downloaded V-Chat installers/archives (.zip, .exe, .cab), verifies the
extracted binaries against SHA-256 hashes from docs/sources.md, and saves
the shared configuration used by openvchat-client, vchatfmt, openvchat_mcp,
the Blender add-on, and the test suites.

OpenVChat ships none of Microsoft's files and never downloads them automatically;
the "Where to Download" links open the user's web browser so they can fetch
their own copy directly from MS V-Chat Museum or archive.org.
"""

from __future__ import annotations

import argparse
import json
import os
import queue
import subprocess
import sys
import threading
import webbrowser
from pathlib import Path

# Allow running directly from tools/ or from a packaged portable/installed folder
_HERE = Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve()
if not getattr(sys, "frozen", False):
    for _cand in (_HERE.parents[1] / "python", _HERE.parent / "python", _HERE.parent):
        if (_cand / "vchatfmt").is_dir() and str(_cand) not in sys.path:
            sys.path.insert(0, str(_cand))

from vchatfmt import letters, originals  # noqa: E402


def _find_nearby_client() -> Path | None:
    names = ("openvchat-client.exe", "openvchat-client")
    for base in (_HERE.parent, _HERE.parents[1], _HERE.parents[1] / "build" / "client" / "Release", _HERE.parents[1] / "build" / "client"):
        for name in names:
            p = base / name
            if p.is_file():
                return p
    return None


def run_cli(args: argparse.Namespace) -> int:
    cfg_path = Path(args.config) if args.config else None

    if args.detect:
        found = originals.detect_existing_installs()
        if args.json:
            print(json.dumps({"detected": found}, indent=2))
        elif found:
            for p in found:
                print(p)
        else:
            print("No existing Microsoft V-Chat 2.0 installation detected.")
        return 0 if found else 1

    if args.import_path:
        def _log(msg: str) -> None:
            if not args.json:
                print(msg)

        try:
            res = originals.import_from_source(
                args.import_path,
                dest_dir=args.dest,
                copy_folder=args.copy,
                save_config=not args.no_save,
                config_path=cfg_path,
                progress_cb=_log,
            )
        except originals.OriginalsError as err:
            if args.json:
                print(json.dumps({"error": str(err)}, indent=2))
            else:
                print(f"error: {err}", file=sys.stderr)
            return 1

        if args.set_env and os.name == "nt":
            originals.set_windows_user_env(res.vchat_root)

        if args.json:
            print(
                json.dumps(
                    {
                        "vchat_root": res.vchat_root,
                        "binaries_dir": res.binaries_dir,
                        "source_kind": res.source_kind,
                        "source_archive_label": res.source_archive_label,
                        "worlds": len(res.report.worlds),
                        "avatars": res.report.avatar_count,
                        "textures": res.report.texture_count,
                        "sounds": res.report.sound_count,
                        "verified_binaries": res.report.verified_binary_count,
                        "binaries": [
                            {"name": b.name, "status": b.status, "label": b.verified_label, "path": b.path}
                            for b in res.report.binaries
                        ],
                        "notes": res.notes,
                    },
                    indent=2,
                )
            )
        else:
            print(f"\nImported V-Chat files to: {res.vchat_root}")
            print(f"Binaries folder:          {res.binaries_dir}")
            print(
                f"Found: {len(res.report.worlds)} worlds, {res.report.avatar_count} avatars, "
                f"{res.report.texture_count} GIF textures, {res.report.sound_count} WAV sounds, "
                f"{res.report.verified_binary_count}/{len(res.report.binaries)} verified binaries"
            )
            for b in res.report.binaries:
                tag = b.verified_label if b.status == "verified" else b.status
                print(f"  {b.name:<15} {tag}")
            if not args.no_save:
                print(f"Saved shared config to:   {cfg_path or originals.default_config_path()}")
        return 0

    # Default CLI action (--scan or --show): inspect current configured root
    root = args.root or originals.get_configured_root(config_path=cfg_path, auto_detect=True)
    # An explicit scan must not pick up binaries from a different saved install.
    bdir = None if args.root else originals.get_configured_binaries_dir(config_path=cfg_path, auto_detect=True)
    if not root or not os.path.isdir(os.path.expanduser(root)):
        if args.json:
            print(json.dumps({"configured": False, "config_path": str(cfg_path or originals.default_config_path())}))
        else:
            print("No V-Chat files configured yet.")
            print(f"Config file: {cfg_path or originals.default_config_path()}")
            print("Run without --scan to open the setup GUI, or pass --import <folder-or-archive>.")
        return 1

    rep = originals.scan_originals(root, binaries_dir=bdir)
    if args.json:
        print(
            json.dumps(
                {
                    "configured": True,
                    "config_path": str(cfg_path or originals.default_config_path()),
                    "vchat_root": rep.root,
                    "binaries_dir": rep.binaries_dir,
                    "worlds": rep.worlds,
                    "avatars": rep.avatar_count,
                    "textures": rep.texture_count,
                    "sounds": rep.sound_count,
                    "verified_binaries": rep.verified_binary_count,
                    "binaries": [
                        {"name": b.name, "status": b.status, "label": b.verified_label, "path": b.path}
                        for b in rep.binaries
                    ],
                },
                indent=2,
            )
        )
    else:
        print(f"Config file: {cfg_path or originals.default_config_path()}")
        print(f"V-Chat root: {rep.root}")
        print(f"Binaries:    {rep.binaries_dir or rep.root}")
        print(
            f"Assets:      {len(rep.worlds)} worlds, {rep.avatar_count} avatars, "
            f"{rep.texture_count} GIF textures, {rep.sound_count} WAV sounds"
        )
        for b in rep.binaries:
            tag = b.verified_label if b.status == "verified" else b.status
            print(f"  {b.name:<15} {tag}")
    return 0


def run_gui(config_path: Path | None = None, *, smoke_test: bool = False) -> int:
    try:
        import tkinter as tk
        from tkinter import filedialog, messagebox, ttk
    except ImportError:
        print(
            "Tkinter GUI is not available in this Python installation.\n"
            "Use CLI mode instead: python -m vchatfmt setup --import <folder-or-archive>\n"
            "Or run 'openvchat-client' and open World -> Import / Locate V-Chat Files...",
            file=sys.stderr,
        )
        return 1

    root = tk.Tk()
    if smoke_test:
        root.withdraw()
    root.title("OpenVChat — V-Chat 2.0 Assets & Binaries Setup")
    root.geometry("760x660")
    root.minsize(660, 560)

    style = ttk.Style()
    try:
        if "vista" in style.theme_names():
            style.theme_use("vista")
        elif "clam" in style.theme_names():
            style.theme_use("clam")
    except tk.TclError:
        pass

    vchat_root_var = tk.StringVar(value=originals.get_configured_root(config_path=config_path, auto_detect=True) or "")
    dest_dir_var = tk.StringVar(value=str(originals.default_extract_dir()))
    binaries_dir_var = tk.StringVar(value=originals.get_configured_binaries_dir(config_path=config_path, auto_detect=True) or "")
    copy_folder_var = tk.BooleanVar(value=False)
    set_env_var = tk.BooleanVar(value=(os.name == "nt"))
    status_var = tk.StringVar(value="Ready.")
    summary_var = tk.StringVar(value="Not scanned yet.")

    main = ttk.Frame(root, padding=14)
    main.pack(fill=tk.BOTH, expand=True)

    # Header
    ttk.Label(
        main,
        text="OpenVChat — V-Chat 2.0 Files Setup",
        font=("Segoe UI", 14, "bold") if os.name == "nt" else ("TkDefaultFont", 14, "bold"),
    ).pack(anchor=tk.W)
    ttk.Label(
        main,
        text=(
            "OpenVChat ships none of Microsoft's files. Point OpenVChat at your installed "
            "Microsoft V-Chat 2.0 folder or import a downloaded archive (.zip / .exe / .cab). "
            "The saved location is shared automatically by openvchat-client, vchatfmt, the MCP "
            "agent server, and the Blender world add-on."
        ),
        wraplength=710,
        justify=tk.LEFT,
    ).pack(anchor=tk.W, pady=(4, 10))

    # Step 1: Where to get V-Chat files (opens user's browser — never auto-downloads)
    dl_frame = ttk.LabelFrame(main, text="1. Download Original V-Chat 2.0 Files (External — Opens in Browser)", padding=8)
    dl_frame.pack(fill=tk.X, pady=(0, 10))
    btn_row = ttk.Frame(dl_frame)
    btn_row.pack(fill=tk.X)
    for src in originals.DOWNLOAD_SOURCES:
        label = {
            "museum": "MS V-Chat Museum (Suite)",
            "vchat2l": "archive.org (2.0.0.220 vchat2L.exe)",
            "releases_worlds": "archive.org (Worlds & Releases ZIP)",
        }.get(src["id"], src["title"])
        ttk.Button(
            btn_row,
            text=label,
            command=lambda url=src["url"]: webbrowser.open(url),
        ).pack(side=tk.LEFT, padx=(0, 8))

    # Step 2: Locate or import
    imp_frame = ttk.LabelFrame(main, text="2. Auto-Detect, Choose Folder, or Import Downloaded Archive", padding=8)
    imp_frame.pack(fill=tk.X, pady=(0, 10))

    act_row = ttk.Frame(imp_frame)
    act_row.pack(fill=tk.X, pady=(0, 8))

    # Destination folder row (for archive extraction or optional copy)
    dst_row = ttk.Frame(imp_frame)
    dst_row.pack(fill=tk.X, pady=(0, 6))
    ttk.Label(dst_row, text="Extract To:", width=14).pack(side=tk.LEFT)
    ttk.Entry(dst_row, textvariable=dest_dir_var).pack(side=tk.LEFT, fill=tk.X, expand=True, padx=(0, 6))
    ttk.Button(
        dst_row,
        text="Browse...",
        command=lambda: _pick_dest(),
    ).pack(side=tk.LEFT)

    # Active V-Chat root folder row
    cur_row = ttk.Frame(imp_frame)
    cur_row.pack(fill=tk.X, pady=(0, 6))
    ttk.Label(cur_row, text="V-Chat Folder:", width=14).pack(side=tk.LEFT)
    ttk.Entry(cur_row, textvariable=vchat_root_var).pack(side=tk.LEFT, fill=tk.X, expand=True, padx=(0, 6))
    ttk.Button(
        cur_row,
        text="Browse...",
        command=lambda: _pick_existing_folder(),
    ).pack(side=tk.LEFT)

    opt_row = ttk.Frame(imp_frame)
    opt_row.pack(fill=tk.X)
    ttk.Checkbutton(
        opt_row,
        text="Copy selected folder into Extract To directory",
        variable=copy_folder_var,
    ).pack(side=tk.LEFT, padx=(0, 16))
    if os.name == "nt":
        ttk.Checkbutton(
            opt_row,
            text="Also set user OPENVCHAT_ORIGINALS env var",
            variable=set_env_var,
        ).pack(side=tk.LEFT)

    # Step 3: Verification & Asset Inventory
    inv_frame = ttk.LabelFrame(main, text="3. Detected Assets & SHA-256 Verified Binaries", padding=8)
    inv_frame.pack(fill=tk.BOTH, expand=True, pady=(0, 10))

    ttk.Label(inv_frame, textvariable=summary_var, font=("Segoe UI", 9, "bold") if os.name == "nt" else None).pack(
        anchor=tk.W, pady=(0, 6)
    )

    cols = ("module", "status", "detail")
    table = ttk.Frame(inv_frame)
    table.pack(fill=tk.BOTH, expand=True)
    tree = ttk.Treeview(table, columns=cols, show="headings", height=8)
    tree.heading("module", text="Binary")
    tree.heading("status", text="Status")
    tree.heading("detail", text="Verified Build / Path")
    tree.column("module", width=130, stretch=False)
    tree.column("status", width=100, stretch=False)
    tree.column("detail", width=460, stretch=True)
    scrollbar = ttk.Scrollbar(table, orient=tk.VERTICAL, command=tree.yview)
    scrollbar.pack(side=tk.RIGHT, fill=tk.Y)
    tree.configure(yscrollcommand=scrollbar.set)
    tree.pack(side=tk.LEFT, fill=tk.BOTH, expand=True)

    # Progress log
    log_text = tk.Text(inv_frame, height=3, state=tk.DISABLED, wrap=tk.WORD)
    log_text.pack(side=tk.BOTTOM, before=table, fill=tk.X, pady=(6, 0))

    def append_log(msg: str) -> None:
        log_text.configure(state=tk.NORMAL)
        log_text.insert(tk.END, msg + "\n")
        log_text.see(tk.END)
        log_text.configure(state=tk.DISABLED)
        status_var.set(msg)

    def refresh_scan(report=None) -> None:
        folder = vchat_root_var.get().strip()
        bdir = binaries_dir_var.get().strip() or None
        for row in tree.get_children():
            tree.delete(row)
        if not folder or not os.path.isdir(folder):
            summary_var.set("No V-Chat folder selected yet. Auto-detect, choose a folder, or import an archive above.")
            for mod in originals.CORE_BINARIES:
                tree.insert("", tk.END, values=(mod, "missing", ""))
            return
        rep = report or originals.scan_originals(folder, binaries_dir=bdir)
        summary_var.set(
            f"Worlds: {len(rep.worlds)}"
            + f"  |  Avatars: {rep.avatar_count}  |  GIFs: {rep.texture_count}  |  WAVs: {rep.sound_count}"
            + f"  |  Binaries verified: {rep.verified_binary_count}/{len(rep.binaries)}"
        )
        for b in rep.binaries:
            if b.status == "verified":
                detail = f"{b.verified_label}  ({b.path})"
            elif b.status == "unknown":
                detail = f"SHA-256 {b.sha256[:16]}...  ({b.path})"
            else:
                detail = "Not found"
            tree.insert("", tk.END, values=(b.name, b.status.upper(), detail))

    busy = False
    scanned_root = vchat_root_var.get()

    def set_busy(value: bool) -> None:
        nonlocal busy
        busy = value
        for panel in (*imp_frame.winfo_children(), bottom):
            for control in panel.winfo_children():
                if isinstance(control, (ttk.Button, ttk.Checkbutton, ttk.Entry)):
                    control.state(["disabled" if value else "!disabled"])

    def finish_import(result) -> None:
        nonlocal scanned_root
        set_busy(False)
        if isinstance(result, originals.InnoExtractUnavailableError):
            append_log(str(result))
            if os.name != "nt":
                messagebox.showwarning("innoextract Needed", str(result))
                return
            if messagebox.askyesno(
                "Inno Setup Installer Detected",
                f"{os.path.basename(result.installer_path)} needs innoextract for extraction.\n\n"
                "Launch this installer normally? After setup, click Auto-Detect Installed V-Chat.",
                default="no",
            ):
                try:
                    os.startfile(result.installer_path)
                    append_log("Launched installer. Click Auto-Detect Installed V-Chat when finished.")
                except OSError as exc:
                    messagebox.showerror("Launch Failed", str(exc))
        elif isinstance(result, Exception):
            append_log(f"ERROR: {result}")
            messagebox.showerror("Import Failed", str(result))
        else:
            scanned_root = result.vchat_root
            vchat_root_var.set(scanned_root)
            binaries_dir_var.set(result.binaries_dir)
            for note in result.notes:
                append_log(note)
            refresh_scan(result.report)
            append_log(f"Saved shared config to {config_path or originals.default_config_path()}")

    def run_import_async(source: str, copy_folder: bool) -> None:
        if busy:
            return
        set_busy(True)
        append_log(f"Importing from: {source}")
        dest = dest_dir_var.get().strip() or None
        set_env = set_env_var.get() and os.name == "nt"
        messages = queue.SimpleQueue()

        def _worker() -> None:
            try:
                res = originals.import_from_source(
                    source,
                    dest_dir=dest,
                    copy_folder=copy_folder,
                    save_config=True,
                    config_path=config_path,
                    progress_cb=messages.put,
                )
                if set_env:
                    originals.set_windows_user_env(res.vchat_root)
                    messages.put(f"Updated user OPENVCHAT_ORIGINALS={res.vchat_root}")
                messages.put(res)
            except Exception as err:
                # Python clears 'err' after this block. Queue the object, not a closure.
                messages.put(err)

        def _poll() -> None:
            while True:
                try:
                    item = messages.get_nowait()
                except queue.Empty:
                    root.after(50, _poll)
                    return
                if not isinstance(item, str):
                    finish_import(item)
                    return
                append_log(item)

        threading.Thread(target=_worker).start()
        root.after(50, _poll)

    def _pick_dest() -> None:
        chosen = filedialog.askdirectory(title="Choose folder to extract V-Chat files into", initialdir=dest_dir_var.get() or None)
        if chosen:
            dest_dir_var.set(chosen)

    def _pick_existing_folder() -> None:
        chosen = filedialog.askdirectory(title="Select existing Microsoft V-Chat 2.0 folder", initialdir=vchat_root_var.get() or None)
        if chosen:
            run_import_async(chosen, copy_folder=copy_folder_var.get())

    def _pick_archive() -> None:
        chosen = filedialog.askopenfilename(
            title="Select downloaded V-Chat installer or archive",
            filetypes=[
                ("V-Chat installers & archives", "*.zip *.exe *.cab"),
                ("ZIP archives", "*.zip"),
                ("Windows installers", "*.exe"),
                ("Microsoft CAB archives", "*.cab"),
                ("All files", "*.*"),
            ],
        )
        if chosen:
            run_import_async(chosen, copy_folder=False)

    def _auto_detect() -> None:
        found = originals.detect_existing_installs()
        if not found:
            append_log("No existing V-Chat 2.0 installation found automatically.")
            messagebox.showinfo(
                "Not Found",
                "No existing Microsoft V-Chat 2.0 installation was detected.\n\n"
                "Download V-Chat 2.0 from MS V-Chat Museum or archive.org (buttons above), "
                "then click 'Import Installer / Archive...'.",
            )
            return
        append_log(f"Detected V-Chat folder: {found[0]}")
        run_import_async(found[0], copy_folder=copy_folder_var.get())

    def _save_now() -> bool:
        nonlocal scanned_root
        folder = vchat_root_var.get().strip()
        if not folder or not os.path.isdir(folder):
            messagebox.showwarning("Missing Folder", "Please select or import a valid V-Chat folder first.")
            return False
        if scanned_root != folder:
            binaries = Path(folder) / "Binaries"
            binaries_dir_var.set(str(binaries) if binaries.is_dir() else folder)
            scanned_root = folder
        try:
            saved = originals.save_configured_paths(
                folder, binaries_dir=binaries_dir_var.get().strip() or folder, config_path=config_path)
            if set_env_var.get() and os.name == "nt":
                originals.set_windows_user_env(folder)
            append_log(f"Saved configuration to {saved}")
            refresh_scan()
            return True
        except OSError as err:
            messagebox.showerror("Setup Failed", str(err))
            return False

    def _launch_client() -> None:
        exe = _find_nearby_client()
        if not exe:
            messagebox.showinfo("Client Not Found", "Could not find openvchat-client next to this tool.")
            return
        if _save_now():
            try:
                subprocess.Popen([str(exe), "--config", str(config_path or originals.default_config_path()),
                                  "--vchat-root", vchat_root_var.get().strip()])
            except OSError as err:
                messagebox.showerror("Launch Failed", str(err))

    ttk.Button(act_row, text="Auto-Detect Installed V-Chat", command=_auto_detect).pack(side=tk.LEFT, padx=(0, 8))
    ttk.Button(act_row, text="Use Existing Folder...", command=_pick_existing_folder).pack(side=tk.LEFT, padx=(0, 8))
    ttk.Button(act_row, text="Import Installer / Archive (.zip / .exe / .cab)...", command=_pick_archive).pack(side=tk.LEFT)

    # Bottom action bar
    bottom = ttk.Frame(main)
    # Reserve the action bar before the expanding table, including on a 720p display.
    bottom.pack(side=tk.BOTTOM, before=inv_frame, fill=tk.X)
    # A long folder name must never push Save and Close out of the window.
    ttk.Label(bottom, width=1, textvariable=status_var, foreground="#444444").pack(side=tk.LEFT, fill=tk.X, expand=True)
    if _find_nearby_client():
        ttk.Button(bottom, text="Launch OpenVChat Client", command=_launch_client).pack(side=tk.RIGHT, padx=(8, 0))
    ttk.Button(bottom, text="Save & Apply", command=_save_now).pack(side=tk.RIGHT, padx=(8, 0))
    ttk.Button(bottom, text="Close", command=root.destroy).pack(side=tk.RIGHT)
    root.protocol("WM_DELETE_WINDOW", lambda: append_log("Please wait for the import to finish.")
                  if busy else root.destroy())

    refresh_scan()
    append_log(f"Shared config file: {config_path or originals.default_config_path()}")
    if smoke_test:
        root.update_idletasks()
        root.destroy()
    else:
        root.mainloop()
    return 0


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        prog="vchat_setup_gui.py",
        description="Locate, extract, verify, and configure V-Chat 2.0 binaries and art for OpenVChat tools.",
    )
    ap.add_argument("--gui", action="store_true", help="Launch the graphical setup window (default if no CLI flags are given).")
    ap.add_argument("--detect", action="store_true", help="Auto-detect installed V-Chat 2.0 folders and print them.")
    ap.add_argument("--scan", action="store_true", help="Scan the configured (or --root) V-Chat folder and verify binaries.")
    ap.add_argument("--import", dest="import_path", help="Import worlds, avatars, art, and binaries from a folder, .zip, .exe, or .cab.")
    ap.add_argument("--dest", help="Destination folder when extracting archives (or copying a folder with --copy).")
    ap.add_argument("--root", help="Folder to scan with --scan.")
    ap.add_argument("--copy", action="store_true", help="When importing a folder, copy files into --dest instead of referencing in place.")
    ap.add_argument("--no-save", action="store_true", help="Do not write vchat_root to openvchat.ini.")
    ap.add_argument("--set-env", action="store_true", help="On Windows, also set user OPENVCHAT_ORIGINALS environment variable.")
    ap.add_argument("--config", help="Override path to openvchat.ini.")
    ap.add_argument("--json", action="store_true", help="Output CLI results as JSON.")
    ap.add_argument("--smoke-test", action="store_true", help="Build and close the setup window without saving changes.")
    return ap


def main(argv: list[str] | None = None) -> int:
    letters.print_every_letter()
    ap = build_parser()
    args = ap.parse_args(argv)
    cli_mode = any([args.detect, args.scan, args.import_path, args.json])
    if cli_mode and not args.gui:
        return run_cli(args)
    return run_gui(config_path=Path(args.config) if args.config else None, smoke_test=args.smoke_test)


if __name__ == "__main__":
    raise SystemExit(main())
