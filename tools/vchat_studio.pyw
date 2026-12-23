#!/usr/bin/env python3
"""OpenVChat Studio — desktop world builder, inspector and avatar workshop."""
from __future__ import annotations

import json
import math
import os
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import replace
from pathlib import Path

try:
    import tkinter as tk
    from tkinter import colorchooser, filedialog, messagebox, ttk
except ImportError:
    sys.exit("OpenVChat Studio needs Tk, which this Python was installed without. On Debian and Ubuntu:\n"
             "    sudo apt install python3-tk")

FROZEN = getattr(sys, "frozen", False)
BASE = Path(sys.executable).parent if FROZEN else Path(__file__).resolve().parents[1]
if not FROZEN:
    sys.path.insert(0, str(BASE / "python"))

from vchatfmt import avatar, originals, studio, studio_view

INK = "#132439"
TEAL = "#006d64"
PAPER = "#f3f5f8"
PALE = "#a5f1db"
FONT = "Segoe UI" if os.name == "nt" else "Helvetica"


def button(parent, text, command, primary=False):
    style = "Action.TButton" if primary else "TButton"
    return ttk.Button(parent, text=text, command=command, style=style)


def text(parent, caption, heading=False):
    return ttk.Label(parent, text=caption, style="Heading.TLabel" if heading else "TLabel")


def combo(parent, options):
    field = ttk.Combobox(parent, values=list(options), state="readonly", width=15)
    field.current(0)
    return field


def panel(parent):
    frame = ttk.Frame(parent, padding=14)
    frame.columnconfigure(1, weight=1)
    frame.rowconfigure(0, weight=1)
    left = ttk.Frame(frame)
    left.grid(row=0, column=0, sticky="nsew", padx=(0, 16))
    right = ttk.Frame(frame)
    right.grid(row=0, column=1, sticky="nsew")
    return frame, left, right


def save_copy(data, name):
    path = filedialog.asksaveasfilename(title="Save a new PNG", defaultextension=".png",
                                        confirmoverwrite=False, initialfile=name,
                                        filetypes=[("PNG image", "*.png")])
    if path:
        studio.save_png(path, data)
    return path


def choose_client():
    filename = "openvchat-client.exe" if os.name == "nt" else "openvchat-client"
    for base in (BASE, BASE / "build/client/Release", BASE / "build/client"):
        client = base / filename
        if client.is_file():
            return client
    path = filedialog.askopenfilename(title="Choose your OpenVChat client",
                                      filetypes=[("OpenVChat client", filename)])
    return Path(path) if path else None


def start_avatar_preview(client, plan, png):
    """Stage a self-contained, local-only snapshot and retain it until Classic exits."""
    work = tempfile.TemporaryDirectory(prefix="openvchat-preview-")
    try:
        root = Path(work.name)
        avatars = root / "Shared" / "Avatars"
        avatars.mkdir(parents=True)
        studio.save_png(avatars / "Studio.png", png)
        worlds = root / "Worlds"
        worlds.mkdir()
        studio.export_world(worlds, dict(plan, name="Studio Preview"))
        process = subprocess.Popen(
            [str(client.resolve()), "--renderer", "classic",
             "--config", str(root / "preview.ini"), "--vchat-root", str(root),
             "--world", "Studio Preview", "--avatar", "Studio.png", "--server", ""],
            cwd=root, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        return work, process
    except Exception:
        work.cleanup()
        raise


def finish_avatar_preview(work, process):
    code = process.wait()
    work.cleanup()
    return code


class Designer:
    def __init__(self, app):
        self.app = app
        self.frame, left, body = panel(app.tabs)
        right = ttk.Frame(body)
        right.pack(side="right", fill="y", padx=(14, 0))
        middle = ttk.Frame(body)
        middle.pack(side="left", fill="both", expand=True)
        self.objects = studio.read_objects(studio.make_plan("Moon Hall", "Midnight", True, studio.START))
        self.history, self.redo = [], []
        self.selected = None
        self.drag = None
        self.candidate = None
        self.cursor = (0, 0)
        self.name = tk.StringVar(value="Moon Hall")
        self.sound = tk.BooleanVar(value=True)
        self.snap = tk.BooleanVar(value=False)
        self.brush = tk.StringVar(value="Select / move")
        text(left, "World name", True).pack(anchor="w")
        ttk.Entry(left, textvariable=self.name, width=26).pack(fill="x", pady=(4, 9))
        self.theme = combo(left, studio.THEMES)
        self.theme.pack(fill="x", pady=3)
        self.theme.bind("<<ComboboxSelected>>", self.draw)
        self.materials = text(left, "")
        self.materials.pack(anchor="w")
        ttk.Checkbutton(left, text="Arrival and collision sounds", variable=self.sound).pack(anchor="w", pady=4)
        text(left, "Tools", True).pack(anchor="w", pady=(5, 2))
        self.swatches = {}
        for shape in ["Select / move", *studio.SHAPES, "Eraser"]:
            row = ttk.Frame(left)
            row.pack(fill="x", pady=1)
            self.swatches[shape] = tk.Frame(row, width=12, height=12, bg=PAPER)
            self.swatches[shape].pack(side="left", padx=(1, 6))
            ttk.Radiobutton(row, text=shape, variable=self.brush, value=shape).pack(side="left")
        ttk.Checkbutton(left, text="Snap to grid", variable=self.snap).pack(anchor="w", pady=3)
        actions = ttk.Frame(left)
        actions.pack(fill="x", pady=4)
        self.undo_btn = button(actions, "Undo", self.undo)
        self.redo_btn = button(actions, "Redo", self.redo_edit)
        for widget in (self.undo_btn, self.redo_btn, button(actions, "Clear", self.clear)):
            widget.config(width=6)
            widget.pack(side="left", fill="x", expand=True)
        button(left, "Build world…", self.build, True).pack(side="bottom", fill="x", pady=(6, 0))
        plans = ttk.Frame(left)
        plans.pack(side="bottom", fill="x")
        button(plans, "Open plan…", self.load).pack(side="left", fill="x", expand=True)
        button(plans, "Save plan…", self.save).pack(side="left", fill="x", expand=True, padx=(4, 0))

        view_bar = ttk.Frame(middle)
        view_bar.pack(fill="x", pady=(0, 5))
        self.is_3d = False
        self.plan_btn = button(view_bar, "Plan", lambda: self.set_view(False), True)
        self.spatial_btn = button(view_bar, "3D view", lambda: self.set_view(True))
        self.plan_btn.pack(side="left")
        self.spatial_btn.pack(side="left", padx=(3, 0))
        self.camera_controls = ttk.Frame(view_bar)
        for caption, task in (("−", lambda: self.zoom(.8)), ("+", lambda: self.zoom(1.25)),
                              ("Fit", self.fit)):
            control = button(self.camera_controls, caption, task)
            control.config(width=3)
            control.pack(side="left", padx=(3, 0))
        self.view = self.nav = self.tool = None
        self.handles = {}
        self.bearing, self.elevation, self.zoom_factor, self.pan = 27., 33., 1., (0., 0.)
        self.info = text(view_bar, "")
        self.info.pack(side="left", fill="x", expand=True, padx=8)
        self.canvas = tk.Canvas(middle, bg=INK, width=420, height=383, takefocus=True, highlightthickness=2,
                                highlightcolor=TEAL, highlightbackground=INK)
        self.canvas.pack(fill="both", expand=True)
        self.canvas.bind("<Configure>", self.draw)
        self.canvas.bind("<Button-1>", self.click)
        self.canvas.bind("<Button-3>", self.right_click)
        self.canvas.bind("<B3-Motion>", self.navigate)
        self.canvas.bind("<ButtonRelease-3>", self.end_navigation)
        self.canvas.bind("<Button-2>", lambda e: self.right_click(e, pan=True))
        self.canvas.bind("<B2-Motion>", self.navigate)
        self.canvas.bind("<ButtonRelease-2>", self.end_navigation)
        self.canvas.bind("<MouseWheel>", lambda e: self.zoom(1.15 if e.delta > 0 else 1/1.15, e))
        self.canvas.bind("<Button-4>", lambda e: self.zoom(1.15, e))
        self.canvas.bind("<Button-5>", lambda e: self.zoom(1/1.15, e))
        self.canvas.bind("<Motion>", self.hover)
        self.canvas.bind("<B1-Motion>", self.motion)
        self.canvas.bind("<ButtonRelease-1>", self.release)
        self.canvas.bind("<KeyPress>", self.key)
        self.canvas.bind("<FocusIn>", self.draw)
        self.canvas.bind("<FocusOut>", self.draw)
        self.hint = text(middle, "Drag to move. Choose a shape and click empty space to add.")
        self.hint.pack(anchor="w", pady=(5, 0))
        self.keys = text(middle, "Arrows move   ·   R rotates   ·   Delete removes   ·   Yellow marks arrival")
        self.keys.pack(anchor="w")
        self.axis = tk.StringVar(value="Free")
        self.delta = (0, 0)
        self.move_controls = ttk.Frame(middle)
        text(self.move_controls, "Move").pack(side="left")
        self.axis_buttons = {}
        for value, title in (("Free", "Free"), ("X", "X east"), ("Y", "Y up"), ("Z", "Z north")):
            radio = ttk.Radiobutton(self.move_controls, text=title, value=value, variable=self.axis,
                                    command=self.change_axis)
            radio.pack(side="left", padx=(8, 0))
            self.axis_buttons[value] = radio

        text(right, "Selected object", True).pack(anchor="w")
        self.selector = ttk.Combobox(right, state="readonly", width=19)
        self.selector.bind("<<ComboboxSelected>>", self.switch_object)
        self.selector.pack(fill="x", pady=(4, 10))
        self.fields = {}
        for key, label in (("x", "X   east"), ("z", "Z   north"), ("y", "Y   base"), ("turn", "Turn °"),
                           ("width", "Width"), ("height", "Height"), ("depth", "Depth")):
            row = ttk.Frame(right)
            row.pack(fill="x", pady=2)
            text(row, label).pack(side="left")
            entry = ttk.Entry(row, width=9)
            entry.pack(side="right")
            entry.bind("<Return>", lambda _: self.apply())
            self.fields[key] = entry
        self.solid = tk.BooleanVar()
        self.collider = ttk.Checkbutton(right, text="Block movement", variable=self.solid)
        self.collider.pack(anchor="w", pady=6)
        self.color = ""
        swatch = ttk.Frame(right)
        swatch.pack(fill="x")
        self.chip = tk.Frame(swatch, width=24)
        self.chip.pack(side="left", fill="y", padx=(0, 4))
        self.color_btn = button(swatch, "Color…", self.choose_color)
        self.color_btn.pack(side="left", fill="x", expand=True)
        self.reset_btn = button(swatch, "Reset", lambda: self.set_color(""))
        self.reset_btn.pack(side="left")
        self.apply_btn = button(right, "Apply changes", self.apply, True)
        self.apply_btn.pack(fill="x", pady=(6, 0))
        self.delete_btn = button(right, "Delete", self.delete)
        self.delete_btn.pack(side="bottom", fill="x")
        self.copy_btn = button(right, "Duplicate", self.duplicate)
        self.copy_btn.pack(side="bottom", fill="x", pady=4)
        self.saved = self.plan()
        self.select(None)

    def plan(self):
        return studio.free_plan(self.name.get().strip(), self.theme.get(), self.sound.get(), self.objects)

    def may_discard(self):
        return (self.saved == self.plan() and not self.pending()) or messagebox.askyesno(
            "Unsaved floor plan", "Discard your changes to the floor plan?", default="no")

    def selected_object(self):
        return self.objects[self.selected] if self.selected is not None else None

    def switch_object(self, event):
        requested = self.selector.current()
        if self.selected is not None:
            self.selector.current(self.selected)
            self.apply()
        self.select(requested)

    def set_color(self, color):
        self.color = color
        obj = self.selected_object()
        palette = dict(zip(studio.SHAPES, studio.THEMES[self.theme.get()][2:]))
        self.chip.config(bg=color or (palette[obj.kind] if obj else PAPER))

    def choose_color(self):
        color = colorchooser.askcolor(self.chip.cget("background"), title="Choose surface color")[1]
        if color:
            self.set_color(color)

    def select(self, index):
        if self.drag is not None:
            self.axis.set("Free")
        self.selected = index
        self.drag = self.candidate = self.tool = None
        obj = self.selected_object()
        self.selector.config(values=[f"{i + 1}   {o.kind}" for i, o in enumerate(self.objects)])
        self.selector.set("")
        if obj:
            self.selector.current(index)
        for key, entry in self.fields.items():
            entry.state(["!disabled"])
            entry.delete(0, "end")
            if obj:
                entry.insert(0, f"{getattr(obj, key):g}")
            if not obj or (key == "depth" and obj.kind in ("Column", "Spire")):
                entry.state(["disabled"])
        self.solid.set(obj.solid if obj else False)
        self.set_color(obj.color if obj else "")
        for widget in (self.collider, self.apply_btn, self.color_btn, self.reset_btn, self.copy_btn, self.delete_btn):
            widget.state(["!disabled" if obj else "disabled"])
        self.draw()

    def pending(self):
        obj = self.selected_object()
        return obj and (any(entry.get() != f"{getattr(obj, key):g}" for key, entry in self.fields.items())
                        or self.solid.get() != obj.solid or self.color != obj.color)

    def apply(self):
        if self.pending():
            obj = self.selected_object()
            try:
                values = {key: float(entry.get()) for key, entry in self.fields.items()}
            except ValueError:
                raise ValueError("Use numbers in the position, turn and size fields.") from None
            if obj.kind in ("Column", "Spire"):
                values["depth"] = values["width"]
            changed = replace(obj, color=self.color, solid=self.solid.get(), **values)
            changed.validate()
            self.update_object(changed)
            self.app.status.set("Applied object changes. Use 3D view to edit or Build world to visit the room.")

    def commit(self, objects, selection):
        if self.objects != objects:
            self.history = self.history[-99:] + [(self.objects, self.selected)]
            self.redo.clear()
            self.objects = objects
        self.select(selection)

    def undo(self):
        self.apply()
        if self.history:
            self.redo.append((self.objects, self.selected))
            self.objects, index = self.history.pop()
            self.select(index)

    def redo_edit(self):
        self.apply()
        if self.redo:
            self.history.append((self.objects, self.selected))
            self.objects, index = self.redo.pop()
            self.select(index)

    def update_object(self, changed):
        objects = self.objects.copy()
        objects[self.selected] = changed
        self.commit(objects, self.selected)

    def duplicate(self):
        self.apply()
        obj = self.selected_object()
        for dx, dz in ((1, 1), (-1, -1), (-1, 1), (1, -1), (.25, .25), (-.25, -.25)):
            copy = replace(obj, x=obj.x+dx, z=obj.z+dz)
            try:
                copy.validate()
            except ValueError:
                continue
            self.commit([*self.objects, copy], len(self.objects))
            self.app.status.set("Drag the copy to its new position.")
            return
        self.app.status.set("Move the original away from the wall before duplicating.")

    def clear(self):
        self.apply()
        self.commit([], None)

    def delete(self):
        if self.selected is not None:
            self.apply()
            self.commit(self.objects[:self.selected] + self.objects[self.selected + 1:], None)

    def bounds(self):
        w, h = self.canvas.winfo_width(), self.canvas.winfo_height()
        scale = max(1, (min(w, h) - 24) / (studio.GRID * 2))
        return w / 2, h / 2, scale

    def point(self, event):
        if self.is_3d and self.view:
            return self.view.camera.plane(event.x, event.y)
        cx, cy, scale = self.bounds()
        return (event.x - cx) / scale, (cy - event.y) / scale

    def coordinates(self, x, z):
        if self.snap.get():
            return round(x / 2) * 2, round(z / 2) * 2
        return round(x, 2), round(z, 2)

    def draw(self, event=None):
        floor, walls, *colors = studio.THEMES[self.theme.get()]
        self.materials.config(text=(floor + " floor  ·  " + walls + " walls").replace("_", " ").capitalize())
        self.undo_btn.state(["!disabled" if self.history and not self.app.busy else "disabled"])
        self.redo_btn.state(["!disabled" if self.redo and not self.app.busy else "disabled"])
        self.info.config(text=f"North up   ·   18 × 18 units   ·   {len(self.objects)} objects")
        self.set_color(self.color)
        for kind, color in zip(studio.SHAPES, colors):
            self.swatches[kind].config(bg=color)
        c = self.canvas
        c.delete("all")
        if self.is_3d:
            self.draw_3d()
            return
        cx, cy, scale = self.bounds()
        if scale < 2:
            return
        edge = scale * studio.GRID
        for n in range(-studio.GRID, studio.GRID + 1, 2):
            x, y = cx + n*scale, cy + n*scale
            c.create_line(x, cy-edge, x, cy+edge, fill="#40516a")
            c.create_line(cx-edge, y, cx+edge, y, fill="#40516a")
        c.create_rectangle(cx-edge, cy-edge, cx+edge, cy+edge, outline="#879ab1", width=2)
        palette = dict(zip(studio.SHAPES, colors))
        for i, obj in enumerate(self.objects):
            chosen = i == self.selected
            if chosen and self.candidate:
                obj = self.candidate
                self.info.config(text=f"Move {obj.kind}    /    X {obj.x:g}    /    Z {obj.z:g}")
            color = obj.color or palette[obj.kind]
            pts = [(cx + x*scale, cy - z*scale) for x, z in obj.footprint()]
            outline = "white" if chosen else "#849cba"
            tags = ("object", str(i))
            c.create_polygon(pts, fill=color, outline=outline, width=2 if chosen else 1,
                             dash=() if obj.solid else (3, 2), tags=tags)
            if obj.kind == "Arch":
                ends = [((a[0]+b[0])/2, (a[1]+b[1])/2) for a, b in ((pts[0], pts[-1]), (pts[1], pts[2]))]
                c.create_line(*ends, fill=INK, width=2, dash=(3, 3), tags=tags)
            if chosen:
                x, y = cx + obj.x*scale, cy - obj.z*scale
                angle = math.radians(obj.turn)
                c.create_line(x, y, x+20*math.sin(angle), y-20*math.cos(angle),
                              fill="white", width=2, arrow="last", tags=tags)
        x, z = studio.position(studio.ENTRY)
        c.create_line(cx + x*scale, cy - (z-.68)*scale, cx + x*scale, cy - (z+.68)*scale,
                      fill="#ffda66", width=3, arrow="last")
        if c.focus_get() == c and self.selected is None:
            x, z = self.cursor
            x, y = cx+x*scale, cy-z*scale
            c.create_rectangle(x-6, y-6, x+6, y+6, outline=PALE, width=2)

    def set_view(self, spatial):
        if self.app.busy:
            return
        self.apply()
        self.is_3d = spatial
        self.axis.set("Free")
        self.nav = self.drag = self.candidate = self.tool = None
        self.plan_btn.configure(style="TButton" if spatial else "Action.TButton")
        self.spatial_btn.configure(style="Action.TButton" if spatial else "TButton")
        self.canvas.configure(cursor="")
        if spatial:
            self.camera_controls.pack(side="right")
            self.hint.configure(text="Right-drag around selection   ·   Wheel zooms   ·   Middle-drag pans")
            self.keys.pack_forget()
            self.move_controls.pack(anchor="w")
            self.app.status.set("Select a shape and click the floor to add it. Fit restores the camera.")
        else:
            self.camera_controls.pack_forget()
            self.view = self.photo = None
            self.hint.configure(text="Drag to move. Choose a shape and click empty space to add.")
            self.move_controls.pack_forget()
            self.keys.pack(anchor="w")
            self.app.status.set("Floor plan and 3D view share the same objects and undo history.")
        self.canvas.focus_set()
        self.draw()

    def fit(self):
        self.end_navigation(None)
        self.bearing, self.elevation, self.zoom_factor, self.pan = 27., 33., 1., (0., 0.)
        self.draw()

    def zoom(self, factor, event=None):
        if not self.is_3d or not self.view or self.app.busy or self.drag or self.nav:
            return
        cam = self.view.camera
        new_zoom = min(5., max(.6, self.zoom_factor*factor))
        ratio = new_zoom/self.zoom_factor
        dx, dy = (event.x-cam.width/2, event.y-cam.height/2) if event else (0., 0.)
        self.pan = tuple(offset*ratio + delta*(1-ratio) for offset, delta in zip(self.pan, (dx, dy)))
        self.zoom_factor = new_zoom
        self.draw()

    def right_click(self, event, pan=False):
        if self.app.busy or self.drag:
            return
        if not self.is_3d:
            if not pan:
                self.click(event, erase=True)
            return
        self.canvas.focus_set()
        if not self.view:
            return
        self.nav = event.x, event.y, pan, self.view.camera, self.pan, self.selected_object()
        self.canvas.configure(cursor="fleur" if pan else "exchange")

    def navigate(self, event):
        if not self.nav or self.app.busy:
            return
        x, y, pan, start, offset, selected = self.nav
        if pan:
            self.pan = offset[0]+event.x-x, offset[1]+event.y-y
        else:
            self.bearing = (start.bearing+(event.x-x)*.5) % 360
            self.elevation = min(75., max(12., start.elevation+(event.y-y)*.4))
            if selected is not None:
                self.pan = start.orbit_pan(selected, self.bearing, self.elevation)
        self.draw()

    def end_navigation(self, _):
        self.nav = None
        self.canvas.configure(cursor="")

    def draw_3d(self):
        c = self.canvas
        w, h = c.winfo_width(), c.winfo_height()
        if min(w, h) <= 1:
            w, h = int(c["width"]), int(c["height"])
        cam = studio_view.Camera(w, h, self.bearing, self.elevation, self.zoom_factor, self.pan)
        objects = self.objects.copy()
        if self.candidate and self.selected is not None:
            objects[self.selected] = self.candidate
        self.view = studio_view.View(cam, objects, self.theme.get(), self.selected)
        self.photo = tk.PhotoImage(data=self.view.ppm(), format="PPM")
        c.create_image(0, 0, image=self.photo, anchor="nw")
        self.info.configure(text=f"{self.bearing:.0f}°   ·   {self.elevation:.0f}°   ·   {self.zoom_factor:.0%}")
        # Compass follows the orbit camera, including the inverted screen Y axis.
        left, top = 32, 34
        dx, dy = cam.s*17, -cam.c*17
        c.create_line(left-dx*.4, top-dy*.4, left+dx, top+dy, fill=PALE, width=2, arrow="last")
        c.create_text(left+1.5*dx, top+1.5*dy, text="N", fill=PALE, font=(FONT, 8, "bold"))
        self.handles = {}
        if self.selected is None:
            if c.focus_get() == c and self.brush.get() in studio.SHAPES:
                u, v, _ = cam.project(self.cursor[0], 0, self.cursor[1])
                c.create_rectangle(u-6, v-6, u+6, v+6, outline=PALE, width=2)
            return
        obj = objects[self.selected]
        x, base, _ = cam.project(obj.x, obj.y, obj.z)
        _, cap, _ = cam.project(obj.x, obj.y+obj.height, obj.z)
        y = (base+cap)/2
        axis = self.axis.get()
        if axis != "Free" and not self.tool:
            color = {"X": "#ff9c85", "Y": "#92f3be", "Z": "#8bddff"}[axis]
            a, b = cam.axis_vector(axis)
            length = math.hypot(a, b)
            a, b = a/length, b/length
            # Keep the guide under the four transform controls. The arrow
            # points toward the positive axis even when the view is reversed.
            span = max(w, h)*2
            c.create_line(x-a*span, y-b*span, x+a*span, y+b*span,
                          fill=color, dash=(5, 4), width=2, tags="axis-guide")
            c.create_line(x, y, x+a*31, y+b*31, fill=color, width=3, arrow="last")
        if not (-35 < x < w+35 and -35 < y < h+35):
            return
        u, v = max(105, min(w-105, x)), max(55, min(h-55, y))
        points = (("Height", u, min(v-40, cap-25), cap, "#92f3be"),
                  ("Lift", u-72, v, base, "#8bddff"),
                  ("Scale", u+72, v, y, "#f2b2ff"),
                  ("Turn", u, max(v+40, base+25), base, "#ffcf6b"))
        for name, a, b, origin, color in points:
            b = min(h-18, max(18, b))
            self.handles[name] = (a, b)
            c.create_line(x, origin, a, b, fill=color, dash=(3, 2), width=2)
            active = self.tool == name
            c.create_rectangle(a-28, b-11, a+28, b+11, fill=color if active else INK, outline=color)
            c.create_text(a, b, text=name, fill=INK if active else color, font=(FONT, 9, "bold"))
        if self.tool or self.candidate:
            label = self.tool or ("Move" if axis == "Free" else f"Move {axis}")
            self.app.status.set(f"{label} {obj.kind}    X {obj.x:g}   Y {obj.y:g}   Z {obj.z:g}"
                                f"    ·    {obj.turn:g}°    ·    {obj.width:g} × {obj.height:g} × {obj.depth:g}")

    def handle_at(self, event):
        for name, (x, y) in self.handles.items():
            if abs(event.x-x) <= 29 and abs(event.y-y) <= 12:
                return name
        return None

    def hover(self, event):
        if self.is_3d and self.view and not self.drag and not self.nav:
            name = self.handle_at(event)
            if name:
                vertical = name in ("Lift", "Height")
                self.canvas.configure(cursor="sb_v_double_arrow" if vertical else "sb_h_double_arrow")
            else:
                self.canvas.configure(cursor="fleur" if self.view.pick(event.x, event.y) is not None else "")

    def click(self, event, erase=False):
        if self.app.busy:
            return
        self.apply()
        self.canvas.focus_set()
        hit = None
        if self.is_3d:
            if self.nav or not self.view:
                return
            self.tool = self.handle_at(event)
            if self.tool:
                self.drag = (event.x, event.y)
                self.draw()
                return
            hit = self.view.pick(event.x, event.y)
        else:
            for item in reversed(self.canvas.find_overlapping(event.x-2, event.y-2, event.x+2, event.y+2)):
                tags = self.canvas.gettags(item)
                if "object" in tags:
                    hit = int(tags[1])
                    break
        if hit is not None:
            self.select(hit)
            if erase or self.brush.get() == "Eraser":
                self.delete()
            else:
                if self.is_3d:
                    self.drag = (event.x, event.y)
                    self.delta = (0, 0)
                    self.app.status.set("Drag freely or tap X, Y or Z to lock. Tap again to unlock. Esc cancels.")
                else:
                    self.drag = self.point(event)
            return
        x, z = self.point(event)
        self.select(None)
        if abs(x) <= studio.GRID and abs(z) <= studio.GRID:
            self.cursor = self.coordinates(x, z)
            if not erase:
                self.paint()
            self.draw()

    def change_axis(self):
        self.canvas.focus_set()
        if self.drag is not None and not self.tool:
            self.preview_move()
        else:
            self.draw()
            mode = self.axis.get()
            self.app.status.set("Drag freely along the floor." if mode == "Free" else
                                f"Drag a face along {mode}. The lock ends when you release the mouse.")

    def motion(self, event):
        if self.app.busy or self.drag is None:
            return
        if self.is_3d:
            self.delta = event.x-self.drag[0], event.y-self.drag[1]
            self.preview_move()
        else:
            obj = self.selected_object()
            x, z = self.point(event)
            x, z = self.coordinates(obj.x + x - self.drag[0], obj.z + z - self.drag[1])
            self.preview(replace(obj, x=x, z=z))

    def preview_move(self):
        cam, obj = self.view.camera, self.selected_object()
        if self.tool:
            self.preview(cam.transform(obj, self.tool, *self.delta))
        else:
            self.preview(cam.move(obj, self.axis.get(), *self.delta, snap=self.snap.get()))

    def preview(self, changed):
        try:
            changed.validate()
        except ValueError as exc:
            self.candidate = None
            self.draw()
            self.app.status.set(str(exc))
            return
        self.candidate = changed
        self.draw()

    def release(self, event):
        if self.drag is None:
            return
        if self.is_3d and not self.tool:
            self.axis.set("Free")
        self.drag = self.tool = None
        if self.candidate:
            obj, self.candidate = self.candidate, None
            self.try_change(obj)
        elif self.is_3d:
            self.draw()

    def try_change(self, obj, adding=False):
        try:
            obj.validate()
        except ValueError as exc:
            self.app.status.set(str(exc))
            self.draw()
            return
        if adding:
            self.commit([*self.objects, obj], len(self.objects))
        else:
            self.update_object(obj)
        self.app.status.set(f"{obj.kind} at X {obj.x:g}, Y {obj.y:g}, Z {obj.z:g}. Use the panel to adjust size and height.")

    def key(self, event):
        if self.app.busy:
            return
        if self.is_3d and self.drag is not None and event.keysym == "Escape":
            self.select(self.selected)
            self.app.status.set("Drag cancelled. The original placement is unchanged.")
            return "break"
        axis = event.keysym.upper()
        if (self.is_3d and not self.tool and not self.nav and axis in ("X", "Y", "Z")
                and not getattr(event, "state", 0) & (4 | 8 | 0x20000)):
            self.axis.set("Free" if self.axis.get() == axis else axis)
            self.change_axis()
            return "break"
        move = {"Left": (-1, 0), "Right": (1, 0), "Up": (0, 1), "Down": (0, -1)}
        # Like a canvas click, commit the draft before using the selection.
        # Validation failures leave the fields intact for correction.
        if event.keysym in move or event.keysym in ("r", "R", "space", "Return", "Escape"):
            self.apply()
        obj = self.selected_object()
        if getattr(event, "state", 0) & 4 and event.keysym.lower() in ("z", "y"):
            if event.keysym.lower() == "z":
                self.undo()
            else:
                self.redo_edit()
        elif event.keysym == "Escape":
            self.axis.set("Free")
            self.select(None)
        elif event.keysym in move:
            dx, dz = move[event.keysym]
            step = 2 if self.snap.get() else .1
            if obj:
                self.try_change(replace(obj, x=round(obj.x+dx*step, 3), z=round(obj.z+dz*step, 3)))
            else:
                self.cursor = tuple(round(max(-8, min(8, a+b*step)), 3) for a, b in zip(self.cursor, (dx, dz)))
                self.draw()
        elif event.keysym in ("r", "R") and obj:
            self.try_change(replace(obj, turn=(obj.turn+15) % 360))
        elif event.keysym in ("space", "Return"):
            self.paint()
        elif event.keysym in ("Delete", "BackSpace"):
            self.delete()

    def paint(self):
        kind = self.brush.get()
        if kind in studio.SHAPES:
            self.try_change(studio.Placement.new(kind, *self.cursor), adding=True)
        elif kind == "Eraser":
            self.delete()

    def load(self):
        path = filedialog.askopenfilename(title="Open a Studio floor plan", filetypes=[("Studio plan", "*.json")])
        if not path:
            return
        data = json.loads(Path(path).read_text(encoding="utf-8"))
        objects = studio.read_objects(data)
        if self.may_discard():
            self.objects = objects
            self.history.clear()
            self.redo.clear()
            self.name.set(data["name"])
            self.theme.set(data["theme"])
            self.sound.set(data["sound"])
            self.select(None)
            self.saved = self.plan()
            self.app.status.set("Opened plan. Change the name to save your edits beside the original.")

    def save(self):
        self.apply()
        plan = self.plan()
        studio.check_name(plan["name"])
        path = filedialog.asksaveasfilename(title="Save a new editable plan", defaultextension=".json",
                                            confirmoverwrite=False, initialfile=plan["name"] + ".json",
                                            filetypes=[("Studio plan", "*.json")])
        if path:
            studio.save_plan(path, plan)
            self.saved = plan
            self.app.status.set(f"Saved plan to {path}")

    def build(self):
        self.apply()
        plan = self.plan()
        studio.check_name(plan["name"])
        parent = filedialog.askdirectory(title=f"Choose the parent folder for {plan['name']}", mustexist=True)
        if parent:
            def done(result):
                self.saved = plan
                self.app.inspector.show(result)
                self.app.status.set(f"Built {plan['name']} and checked the exported files. Reopen studio.json to edit.")
            self.app.run("Building textures, geometry and map…", lambda: studio.export_world(parent, plan), done)


class Inspector:
    def __init__(self, app):
        self.app = app
        self.frame, left, right = panel(app.tabs)
        text(left, "World checks", True).pack(anchor="w")
        self.path = tk.StringVar()
        self.path_entry = ttk.Entry(left, textvariable=self.path, state="readonly", width=32)
        self.path_entry.pack(fill="x", pady=(6, 8))
        self.launch_btn = button(left, "Open in 3D", self.launch)
        self.map_btn = button(left, "Save map…", self.save)
        for widget in (self.launch_btn, self.map_btn):
            widget.state(["disabled"])
            widget.pack(side="bottom", fill="x", pady=(5, 0))
        button(left, "Open world.wdb…", self.load, True).pack(side="bottom", fill="x", pady=(8, 0))
        out = ttk.Frame(left)
        out.pack(fill="both", expand=True)
        self.report = tk.Text(out, width=34, height=10, wrap="word", relief="flat", padx=8, pady=8,
                              fg=INK, bg="white", font="TkDefaultFont", spacing3=4)
        scroll = ttk.Scrollbar(out, command=self.report.yview)
        self.report.config(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.report.pack(fill="both", expand=True)
        self.set_report("Choose a world.wdb file in a world's Data folder to check its cameras, geometry, "
                        "links, palette and textures.\n\nYou can also build a world from the floor plan.")
        self.map = tk.Label(right, bg=INK, fg=PALE, text="A map will appear here.", font=(FONT, 12))
        self.map.pack(fill="both", expand=True)
        self.map.bind("<Configure>", self.resize)
        self.picture = None

    def set_report(self, message):
        self.report.config(state="normal")
        self.report.delete("1.0", "end")
        self.report.insert("end", message)
        self.report.config(state="disabled")

    def resize(self, event=None):
        if self.picture:
            w, h = max(1, self.map.winfo_width()-6), max(1, self.map.winfo_height()-6)
            ratio = max(1, -(-self.picture.width()//w), -(-self.picture.height()//h))
            if self.ratio != ratio:
                self.ratio = ratio
                self.photo = self.picture.subsample(ratio)
                self.map.config(image=self.photo, text="", width=1, height=1)

    def show(self, result):
        path, self.png, report, problems = result
        self.path.set(str(path))
        self.path_entry.xview_moveto(1)
        self.set_report(report)
        self.picture = tk.PhotoImage(data=self.png, format="png")
        self.ratio = None
        self.app.tabs.select(self.frame)
        self.resize()
        self.map_btn.state(["!disabled"])
        self.launch_btn.state(["!disabled"])
        self.app.status.set(f"Checked {path.name}. Found {len(problems)} items to review." if problems
                            else f"Checked {path.name}. No issues reported.")

    def load(self):
        path = filedialog.askopenfilename(title="Check a V-Chat world", filetypes=[("V-Chat world", "*.wdb")])
        if path:
            self.app.run("Checking world files and drawing the map…", lambda: studio.inspect(path), self.show)

    def save(self):
        path = save_copy(self.png, "world-map.png")
        if path:
            self.app.status.set(f"Saved map to {path}")

    def launch(self):
        world = Path(self.path.get())
        if not world.is_file():
            raise FileNotFoundError(f"Reopen the world. This file is no longer available.\n{world}")
        client = choose_client()
        if not client:
            return
        config = originals.default_config_path().with_name("studio-preview.ini")
        config.parent.mkdir(parents=True, exist_ok=True)
        # Keep preview preferences isolated and suppress any automatic IRC connection.
        folder = world.parent.parent if world.parent.name.lower() == "data" else world.parent
        subprocess.Popen([str(client), "--config", str(config.absolute()), "--server", "",
                          "--world", str(world), "--vchat-root", str(folder)],
                         cwd=client.parent, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        self.app.status.set("Started the 3D client with a separate preview configuration.")


class PoseWindow:
    """Work on a private copy until Apply pose commits one avatar history entry."""
    zooms = (2, 3, 4, 6, 8, 12, 16)
    swatches = ("#ffffff", "#f9d65c", "#ff8550", "#f45286", "#b480ff", "#4448c2",
                "#66f7ff", "#23add6", "#167976", "#90e672", "#91776b", "#161728")

    def __init__(self, owner):
        self.owner = owner
        self.index = owner.frame_choice.current()
        self.name = avatar.FRAMES[self.index]
        self.paint = studio.PosePaint(owner.png, self.index)
        self.scale = 3
        self.fitted = True
        self.color = self.paint.resolve((255, 255, 255))[1]
        self.refresh_id = None
        self.origin = (0, 0)
        win = self.win = tk.Toplevel(owner.frame)
        win.title("Paint pose  ·  " + self.name)
        win.transient(owner.app.root)
        win.protocol("WM_DELETE_WINDOW", self.cancel)
        win.columnconfigure(1, weight=1)
        win.rowconfigure(1, weight=1)
        bar = tk.Frame(win, bg=INK, padx=12, pady=7)
        bar.grid(row=0, column=0, columnspan=2, sticky="ew")
        tk.Label(bar, text="Paint pose    /    " + self.name, font=(FONT, 13, "bold"),
                 fg="white", bg=INK).pack(side="left")
        tk.Label(bar, text="128 × 128 pixels", bg=INK, fg=PALE, font=(FONT, 10)).pack(side="right")
        side = ttk.Frame(win, padding=(12, 8, 12, 0))
        side.grid(row=1, column=0, sticky="ns")
        self.tool = tk.StringVar(win, "Pencil")
        tools = ttk.Frame(side)
        tools.pack(fill="x")
        for i, label in enumerate(("Pencil", "Erase", "Fill", "Pick")):
            ttk.Radiobutton(tools, text=label, value=label, variable=self.tool,
                            command=self.describe).grid(row=i//2, column=i%2, sticky="w", padx=(0, 8), pady=2)
        row = ttk.Frame(side)
        row.pack(fill="x", pady=(8, 6))
        text(row, "Brush size").pack(side="left")
        self.width = combo(row, [f"{n} px" for n in self.paint.widths])
        self.width.configure(width=6)
        self.width.pack(side="right")
        row = ttk.Frame(side)
        row.pack(fill="x")
        self.chip = tk.Frame(row, width=32)
        self.chip.pack(side="left", fill="y", padx=(0, 5))
        self.color_btn = button(row, "", self.choose)
        self.color_btn.pack(fill="x")
        colors = ttk.Frame(side)
        colors.pack(pady=(7, 4))
        for i, color in enumerate(self.swatches):
            rgb = self.paint.resolve(tuple(bytes.fromhex(color[1:])))[1]
            chip = tk.Frame(colors, width=25, height=21, bg="#%02x%02x%02x" % rgb, cursor="hand2")
            chip.grid(row=i//6, column=i%6, padx=1, pady=1)
            chip.bind("<Button-1>", lambda _, ink=rgb: self.set_color(ink))
        self.note = ttk.Label(side, wraplength=170, justify="left", foreground=TEAL)
        self.note.pack(fill="x", pady=4)
        text(side, "Actual size", True).pack(anchor="w", pady=(6, 4))
        self.preview = tk.Label(side, bg=INK, borderwidth=0)
        self.preview.pack()
        center = ttk.Frame(win, padding=(0, 8, 12, 0))
        center.grid(row=1, column=1, sticky="nsew")
        center.columnconfigure(0, weight=1)
        center.rowconfigure(1, weight=1)
        nav = ttk.Frame(center)
        nav.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 6))
        self.undo_btn = button(nav, "Undo", self.history)
        self.redo_btn = button(nav, "Redo", lambda: self.history(True))
        self.undo_btn.pack(side="left")
        self.redo_btn.pack(side="left", padx=4)
        self.grid = tk.BooleanVar(win, value=False)
        ttk.Checkbutton(nav, variable=self.grid, text="Grid", command=self.draw).pack(side="left", padx=4)
        button(nav, "Fit", self.fit).pack(side="right")
        for sign, step in (("+", 1), ("−", -1)):
            btn = button(nav, sign, lambda n=step: self.zoom(n))
            btn.configure(width=2)
            btn.pack(side="right", padx=3)
            if step == 1:
                self.zoom_label = ttk.Label(nav, width=4, anchor="center")
                self.zoom_label.pack(side="right")
        board = self.board = tk.Canvas(center, width=400, height=320, background=INK,
                                      highlightthickness=0, cursor="crosshair")
        board.grid(row=1, column=0, sticky="nsew")
        vertical = ttk.Scrollbar(center, orient="vertical", command=board.yview)
        vertical.grid(row=1, column=1, sticky="ns")
        horizontal = ttk.Scrollbar(center, orient="horizontal", command=board.xview)
        horizontal.grid(row=2, column=0, sticky="ew")
        board.configure(xscrollcommand=horizontal.set, yscrollcommand=vertical.set)
        board.bind("<Configure>", lambda _: self.fit() if self.fitted else self.draw())
        board.bind("<Button-1>", self.press)
        board.bind("<B1-Motion>", self.drag)
        board.bind("<ButtonRelease-1>", self.release)
        board.bind("<Button-3>", self.pick)
        board.bind("<Motion>", self.hover)
        board.bind("<Leave>", lambda _: board.delete("cursor"))
        board.bind("<MouseWheel>", lambda e: self.zoom(1 if e.delta > 0 else -1, e))
        board.bind("<Button-4>", lambda e: self.zoom(1, e))
        board.bind("<Button-5>", lambda e: self.zoom(-1, e))
        board.bind("<Button-2>", lambda e: board.scan_mark(e.x, e.y))
        board.bind("<B2-Motion>", lambda e: board.scan_dragto(e.x, e.y, gain=1))
        row = ttk.Frame(win, padding=(12, 8))
        row.grid(row=2, column=0, columnspan=2, sticky="ew")
        self.coords = text(row, "Right-click to pick a color. Scroll to zoom. Middle-drag to pan.")
        self.coords.pack(side="left")
        self.apply_btn = button(row, "Apply pose", self.apply, True)
        self.apply_btn.pack(side="right")
        button(row, "Cancel", self.cancel).pack(side="right", padx=5)
        win.bind("<Control-z>", lambda _: self.history())
        win.bind("<Control-y>", lambda _: self.history(True))
        win.bind("<Escape>", lambda _: self.cancel())
        self.describe()
        self.refresh()
        win.update_idletasks()
        win.minsize(max(730, win.winfo_reqwidth()), max(540, win.winfo_reqheight()))
        win.geometry(f"{min(888, win.winfo_screenwidth()-40)}x{min(666, win.winfo_screenheight()-85)}")
        win.update_idletasks()
        win.grab_set()
        board.focus_set()
        self.fit()

    def describe(self):
        rgb = self.paint.resolve(self.color)[1]
        shade = "#%02x%02x%02x" % rgb
        self.chip.config(bg=shade)
        self.color_btn.config(text=shade + "…")
        msg = {"Erase": "Erase to transparency.",
               "Fill": "Fill connected pixels of the same color.",
               "Pick": "Pick a color from this pose.",
               "Pencil": "Drag to draw. Each stroke has its own undo."}[self.tool.get()]
        if self.color != rgb and self.tool.get() in ("Pencil", "Fill"):
            msg = "Palette full. The swatch shows the closest available shade."
        self.note.config(text=msg)

    def set_color(self, color):
        if color is None:
            self.tool.set("Erase")
        else:
            self.paint.resolve(color)
            self.color = color
            if self.tool.get() != "Fill":
                self.tool.set("Pencil")
        self.describe()

    def choose(self):
        selected = colorchooser.askcolor("#%02x%02x%02x" % self.color, parent=self.win,
                                         title="Choose ink for this pose")[1]
        if selected:
            rgb = tuple(bytes.fromhex(selected[1:]))
            if rgb == avatar.TRANSPARENT:
                self.note.config(text="Pure green is transparent. Use Erase or choose another color.")
            else:
                self.set_color(rgb)

    def refresh(self):
        self.refresh_id = None
        frame = self.paint.frame
        # PPM keeps every displayed color exact. The checkerboard is preview-only.
        colors = [bytes(c) if c != avatar.TRANSPARENT else None for c in frame.palette]
        tiles = (b"\x30\x42\x59", b"\x24\x34\x49")
        data = b"".join(colors[i] or tiles[((p//8) ^ (p//1024)) & 1]
                        for p, i in enumerate(frame.pixels))
        self.photo = tk.PhotoImage(master=self.win, data=b"P6\n128 128\n255\n" + data, format="PPM")
        self.preview.config(image=self.photo)
        self.draw()
        self.undo_btn.state(["!disabled" if self.paint.history else "disabled"])
        self.redo_btn.state(["!disabled" if self.paint.future else "disabled"])
        self.apply_btn.state(["disabled" if self.paint.snapshot() == self.paint.initial else "!disabled"])

    def update_frame(self):
        if not self.refresh_id:
            self.refresh_id = self.win.after_idle(self.refresh)

    def draw(self):
        c = self.board
        n = self.paint.size * self.scale
        w, h = max(c.winfo_width(), n), max(c.winfo_height(), n)
        x, y = self.origin = ((w-n)//2, (h-n)//2)
        c.config(scrollregion=(0, 0, w, h))
        self.zoom_label.config(text=f"{self.scale}×")
        self.zoomed = self.photo.zoom(self.scale)
        c.delete("art")
        c.create_image(x, y, image=self.zoomed, anchor="nw", tags="art")
        if self.grid.get():
            for k in range(0, n, self.scale):
                c.create_line(x+k, y, x+k, y+n, fill="#566273", tags="art")
                c.create_line(x, y+k, x+n, y+k, fill="#566273", tags="art")
        c.tag_lower("art")

    def fit(self):
        self.fitted = True
        self.board.delete("cursor")
        limit = min(self.board.winfo_width(), self.board.winfo_height()) // self.paint.size
        self.scale = max((n for n in self.zooms if n <= limit), default=self.zooms[0])
        self.draw()

    def zoom(self, step, event=None):
        c = self.board
        x, y = (event.x, event.y) if event else (c.winfo_width()/2, c.winfo_height()/2)
        u, v = (c.canvasx(x)-self.origin[0])/self.scale, (c.canvasy(y)-self.origin[1])/self.scale
        i = self.zooms.index(self.scale) + step
        if 0 <= i < len(self.zooms):
            self.fitted = False
            self.scale = self.zooms[i]
            c.delete("cursor")
            self.draw()
            n = self.scale * self.paint.size
            c.xview_moveto((u*self.scale+self.origin[0]-x)/max(n, c.winfo_width()))
            c.yview_moveto((v*self.scale+self.origin[1]-y)/max(n, c.winfo_height()))

    def point(self, event):
        return (int((self.board.canvasx(event.x)-self.origin[0])//self.scale),
                int((self.board.canvasy(event.y)-self.origin[1])//self.scale))

    def inside(self, x, y):
        return 0 <= x < self.paint.size and 0 <= y < self.paint.size

    def hover(self, event):
        c = self.board
        c.delete("cursor")
        x, y = self.point(event)
        if self.inside(x, y):
            sample = self.paint.sample(x, y)
            shade = "#%02x%02x%02x" % sample if sample else "transparent"
            self.coords.config(text=f"X {x}   Y {y}    ·    {shade}    ·    Right-click to pick")
            radius = self.paint.widths[self.width.current()]//2 if self.tool.get() in ("Pencil", "Erase") else 0
            left, top = self.origin
            c.create_rectangle(left+max(x-radius, 0)*self.scale, top+max(y-radius, 0)*self.scale,
                               left+min(x+radius+1, 128)*self.scale, top+min(y+radius+1, 128)*self.scale,
                               outline="white", tags="cursor")

    def pick(self, event):
        point = self.point(event)
        if self.inside(*point):
            self.set_color(self.paint.sample(*point))

    def press(self, event):
        point = self.point(event)
        tool = self.tool.get()
        if tool == "Pick":
            self.pick(event)
        elif self.inside(*point):
            self.paint.begin(*point, None if tool == "Erase" else self.color,
                             self.paint.widths[self.width.current()], fill=tool == "Fill")
            self.describe()
            self.update_frame()

    def drag(self, event):
        if self.paint.stroke is not None:
            self.paint.extend(*self.point(event))
            self.update_frame()
            self.hover(event)

    def release(self, event):
        if self.paint.stroke is not None:
            self.paint.extend(*self.point(event))
            self.paint.finish()
            self.update_frame()
            self.describe()

    def history(self, redo=False):
        self.paint.undo(redo)
        self.describe()
        self.update_frame()

    def close(self):
        if self.refresh_id:
            self.win.after_cancel(self.refresh_id)
        self.owner.painting = None
        self.win.destroy()

    def cancel(self):
        if self.paint.snapshot() == self.paint.initial or messagebox.askyesno(
                "Discard pose edits?", "Discard the brush strokes on this pose?",
                parent=self.win, default="no"):
            self.close()

    def apply(self):
        project = self.owner.snapshot()

        def edit():
            preview = self.paint.result()
            return preview, project.edited(preview[0])

        def done(result):
            self.owner.install(*result)
            self.owner.app.status.set(f"Painted {self.name}. Play the gesture or save an avatar project.")

        self.close()
        self.owner.app.run("Applying pose…", edit, done)


class AvatarWorkshop:
    def __init__(self, app):
        self.app = app
        self.frame, left, right = panel(app.tabs)
        self.timer = None
        self.painting = None
        self.frames = []
        self.preview = None
        self.history = []
        self.redo = []
        self.current = None
        self.saved = None
        self.colors = dict(studio.CHARACTER_COLORS)
        self.chips = {}
        text(left, "Character colors", True).pack(anchor="w", pady=(0, 5))
        for key, value in self.colors.items():
            row = ttk.Frame(left)
            row.pack(fill="x", pady=1)
            swatch = tk.Frame(row, width=28, bg=value)
            self.chips[key] = swatch
            swatch.pack(side="left", fill="y", padx=(0, 4))
            button(row, key.title() + "…", lambda k=key, chip=swatch: self.choose(k, chip)).pack(fill="x")
        text(left, "Accessory", True).pack(anchor="w", pady=(9, 3))
        self.accessory = combo(left, ("Lantern", "Orb", "None"))
        self.accessory.pack(fill="x")
        self.accessory.bind("<<ComboboxSelected>>", lambda _: self.pending())
        costume = ttk.Frame(left)
        costume.pack(fill="x", pady=(6, 10))
        self.create_btn = button(costume, "Create character", self.apply_costume, True)
        self.create_btn.pack(side="left", fill="x", expand=True)
        self.reset_btn = button(costume, "Reset…", self.generate)
        ttk.Separator(left).pack(fill="x", pady=(2, 8))
        self.import_btn = button(left, "Use a PNG or GIF…", self.load)
        self.import_btn.pack(fill="x")
        text(left, "A single picture stands still.\nA 128 × 2560 strip gives 20 frames.").pack(anchor="w", pady=(4, 0))
        text(left, "Avatar project", True).pack(anchor="w", pady=(8, 3))
        projects = ttk.Frame(left)
        projects.pack(fill="x")
        self.open_btn = button(projects, "Open…", self.open_project)
        self.open_btn.pack(side="left", fill="x", expand=True, padx=(0, 4))
        self.project_btn = button(projects, "Save as…", self.save_project)
        self.project_btn.pack(side="left", fill="x", expand=True)
        self.source = text(right, "Avatar preview", True)
        self.source.pack(fill="x", pady=(0, 6))
        self.view = tk.Label(right, bg=INK, fg=PALE, text="Create a character or choose a picture.", font=(FONT, 12))
        self.view.pack(fill="both", expand=True)
        self.view.bind("<Configure>", self.resize)
        self.strip = tk.Canvas(right, bg=INK, width=400, height=34, takefocus=True,
                               highlightthickness=2, highlightcolor=TEAL, highlightbackground=INK)
        self.strip.pack(fill="x", pady=(4, 0))
        self.strip.bind("<Configure>", self.draw_strip)
        self.strip.bind("<Button-1>", self.pick_frame)
        for key in ("Left", "Right", "Home", "End"):
            self.strip.bind("<" + key + ">", self.pick_frame)
        row = ttk.Frame(right)
        row.pack(fill="x", pady=8)
        self.frame_choice = combo(row, avatar.FRAMES)
        self.frame_choice.pack(side="left", fill="x", expand=True, padx=(0, 6))
        self.frame_choice.bind("<<ComboboxSelected>>", self.select)
        self.gesture = combo(row, [g.name for g in avatar.GESTURES])
        self.gesture.current(3)
        self.gesture.pack(side="left", fill="x", expand=True, padx=(0, 6))
        self.play_btn = button(row, "Play", self.play)
        self.play_btn.pack(side="right")
        edits = ttk.Frame(right)
        edits.pack(fill="x", pady=(0, 5))
        self.paint_btn = button(edits, "Paint pose…", self.paint_pose, True)
        self.paint_btn.pack(side="left", fill="x", expand=True, padx=(0, 4))
        self.actions = [self.paint_btn]
        for label, callback in (("Replace frame…", self.import_frame), ("Mirror", self.edit),
                                ("Save frame…", self.export_frame)):
            btn = button(edits, label, callback)
            btn.pack(side="left", fill="x", expand=True, padx=(0, 4))
            self.actions.append(btn)
        self.undo_btn = button(edits, "Undo", self.undo)
        self.undo_btn.pack(side="left", fill="x", expand=True, padx=(0, 4))
        self.undo_btn.state(["disabled"])
        self.redo_btn = button(edits, "Redo", self.redo_edit)
        self.redo_btn.pack(side="left", fill="x", expand=True)
        self.redo_btn.state(["disabled"])
        copy_row = ttk.Frame(right)
        copy_row.pack(fill="x", pady=(0, 8))
        text(copy_row, "Copy from").pack(side="left")
        self.copy_choice = combo(copy_row, avatar.FRAMES)
        self.copy_choice.pack(side="left", fill="x", expand=True, padx=5)
        copy_btn = button(copy_row, "Replace selected frame", lambda: self.edit(source=self.copy_choice.current()))
        copy_btn.pack(side="left")
        output = ttk.Frame(right)
        output.pack(fill="x")
        self.try_btn = button(output, "Try in Classic", self.try_classic)
        self.try_btn.pack(side="left", fill="x", expand=True, padx=(0, 5))
        self.save_btn = button(output, "Save preview as avatar PNG…", self.save, True)
        self.save_btn.pack(side="left", fill="x", expand=True)
        self.actions.extend((self.save_btn, self.try_btn, self.play_btn, self.frame_choice, self.gesture,
                             self.copy_choice, copy_btn, self.project_btn, self.import_btn, self.open_btn))
        for control in self.actions:
            control.state(["disabled"])

    def choose(self, name, chip):
        color = colorchooser.askcolor(self.colors[name], title="Choose " + name + " color")[1]
        if color and color.lower() == "#00ff00":
            raise ValueError("V-Chat treats pure green as transparent. Choose a different shade.")
        if color:
            self.colors[name] = color
            chip.config(bg=color)
            self.pending()

    def changed(self):
        return self.current is not None and (self.colors != self.current.colors
                                            or self.accessory.get().lower() != self.current.accessory)

    def try_classic(self):
        if self.app.busy or self.preview or self.changed() or not self.frames:
            return
        self.stop()
        if self.app.designer.pending():
            raise ValueError("Apply pending object changes in Floor plan before trying the avatar.")
        plan = self.app.designer.plan()
        client = choose_client()
        if not client:
            return
        png = self.png

        def started(preview):
            self.preview = preview
            self.try_btn.config(text="Classic open")
            self.try_btn.state(["disabled"])
            self.app.status.set("Temporary room and avatar opened. Close Classic before trying another version.")
            self.frame.after(400, self.watch_preview)

        self.app.run("Preparing a temporary room and avatar…",
                     lambda: start_avatar_preview(client, plan, png), started)

    def watch_preview(self):
        if self.app.busy or self.preview[1].poll() is None:
            self.frame.after(400, self.watch_preview)
            return
        preview, self.preview = self.preview, None
        self.try_btn.config(text="Try in Classic")
        if not self.changed():
            self.try_btn.state(["!disabled"])
        code = finish_avatar_preview(*preview)
        if code:
            raise RuntimeError(f"Classic closed with exit code {code}. Check your client installation.")
        self.app.status.set("Classic closed. Try in Classic opens an updated copy of the room and avatar.")

    def project_saved(self):
        return self.saved is not None and self.current.same_artwork(self.saved)

    def heading(self):
        state = "20 frames" if self.project_saved() else "Unsaved project"
        self.source.config(text=self.title + "    /    " + state)

    def pending(self):
        if self.current is None:
            return
        self.stop()
        dirty = self.changed()
        for control in self.actions:
            control.state(["disabled" if dirty else "!disabled"])
        if self.preview:
            self.try_btn.state(["disabled"])
        self.undo_btn.config(text="Revert" if dirty else "Undo")
        self.undo_btn.state(["!disabled" if dirty or self.history else "disabled"])
        self.redo_btn.state(["!disabled" if not dirty and self.redo else "disabled"])
        if dirty and self.current.kind == "edited":
            self.create_btn.config(text="Keep edits")
            self.reset_btn.pack(side="right", padx=(4, 0))
            self.source.config(text="Previous preview    /    Apply costume with Keep edits")
            self.app.status.set("Keep edits preserves painted pixels. Reset rebuilds all poses. Revert cancels.")
            return
        self.create_btn.config(text="Create character")
        self.reset_btn.pack_forget()
        if dirty:
            self.source.config(text="Previous preview    /    Create character to apply changes")
            self.app.status.set("Create character builds a new set of poses. Revert keeps the current artwork.")
        else:
            self.heading()
            self.app.status.set("Restored the settings used for this preview.")

    def snapshot(self):
        return replace(self.current, frame=self.frame_choice.current(), gesture=self.gesture.current())

    def restore_controls(self):
        self.colors = dict(self.current.colors)
        for key, chip in self.chips.items():
            chip.config(bg=self.colors[key])
        self.accessory.set(self.current.accessory.title())
        self.pending()

    def install(self, result, project, remember=True):
        if remember and self.current:
            previous = self.snapshot()
            if previous != project:
                self.history = self.history[-19:] + [previous]
                self.redo.clear()
        self.png, self.frame_pngs = result
        self.frames = [tk.PhotoImage(data=png, format="png") for png in self.frame_pngs]
        self.thumbs = [frame.subsample(5) for frame in self.frames]
        self.current = project
        label = project.accessory.title() if project.accessory != "none" else "No accessory"
        self.title = {"picture": "From picture", "edited": "Edited avatar",
                      "character": "Character  ·  " + label}[project.kind]
        self.gesture.current(project.gesture)
        self.restore_controls()
        self.show(project.frame)

    def undo(self):
        if self.changed():
            self.restore_controls()
        else:
            self.restore(self.history, self.redo)

    def redo_edit(self):
        self.restore(self.redo, self.history)

    def restore(self, stack, other):
        if not stack or self.app.busy:
            return
        self.stop()
        project = stack[-1]

        def done(result):
            stack.pop()
            other.append(self.snapshot())
            self.install(result, project, remember=False)
            self.app.status.set("Restored the avatar, colors and accessory.")

        self.app.run("Restoring avatar…", lambda: studio.avatar_preview(avatar.read(project.png)), done)

    def edit(self, **kwargs):
        self.stop()
        project = self.snapshot()

        def edit():
            preview = studio.edit_frame(project.png, project.frame, **kwargs)
            return preview, project.edited(preview[0], whole_frame=True)

        def done(result):
            self.install(*result)
            self.app.status.set(f"Updated {avatar.FRAMES[project.frame]}. Play its gesture to check the change.")

        self.app.run("Updating frame…", edit, done)

    def paint_pose(self):
        self.stop()
        if not self.painting:
            self.painting = PoseWindow(self)

    def import_frame(self):
        self.stop()
        name = avatar.FRAMES[self.frame_choice.current()]
        path = filedialog.askopenfilename(title=f"Replace {name} with a single picture",
                                          filetypes=[("PNG or GIF", "*.png *.gif")])
        if path:
            self.edit(path=path)

    def export_frame(self):
        self.stop()
        index = self.frame_choice.current()
        path = save_copy(self.frame_pngs[index], avatar.FRAMES[index] + ".png")
        if path:
            self.app.status.set(f"Saved {avatar.FRAMES[index]} to {path}")

    def apply_costume(self):
        if not self.changed() or self.current.kind != "edited":
            self.generate()
            return
        self.stop()
        project = self.snapshot()
        colors, accessory = dict(self.colors), self.accessory.get().lower()

        def done(result):
            self.install(*result)
            count = sum(self.current.protected)
            self.app.status.set(f"Updated costume. Kept {count:,} protected pixels. Play a gesture to check it.")

        self.app.run("Applying costume and keeping edits…",
                     lambda: studio.update_costume(project, colors, accessory), done)

    def generate(self, path=None):
        if path and not self.may_discard():
            return
        if (not path and self.current and self.current.kind != "character"
                and not messagebox.askyesno("Create a new character?",
                    "This replaces all twenty poses, including imported or edited frames. "
                    "You can undo this change. Continue?", default="no", parent=self.frame)):
            return
        colors, accessory = dict(self.colors), self.accessory.get().lower()
        frame = self.frame_choice.current() if self.frames and not path else avatar.FRONT
        gesture = self.gesture.current()

        def done(result):
            project = studio.AvatarProject(result[0], colors, accessory, "picture" if path else "character",
                                           frame, gesture)
            if not self.frames and not path:
                self.saved = project
            self.install(result, project)
            self.app.status.set("Click a pose or use ← and → on the strip. Play its gesture or try the avatar in Classic.")

        self.stop()
        self.app.run("Preparing all 20 avatar frames…", lambda: studio.make_avatar(colors, accessory, path), done)

    def load(self):
        self.stop()
        path = filedialog.askopenfilename(title="Make an avatar from a picture or strip",
                                          filetypes=[("PNG or GIF", "*.png *.gif")])
        if path:
            self.generate(path)

    def save(self):
        path = save_copy(self.png, "avatar.png")
        if path:
            self.app.status.set(f"Exported PNG to {path}. Save an avatar project to keep the costume settings.")

    def save_project(self):
        self.stop()
        path = filedialog.asksaveasfilename(title="Save a new editable avatar project",
                                            defaultextension=".json", initialfile="character.avatar.json",
                                            confirmoverwrite=False, filetypes=[("Avatar project", "*.json")])
        if path:
            self.snapshot().save(path)
            self.saved = self.current
            self.heading()
            self.app.status.set(f"Saved the costume and all 20 frames to {path}")

    def open_project(self):
        self.stop()
        path = filedialog.askopenfilename(title="Open an editable avatar project",
                                           filetypes=[("Avatar project", "*.json")])
        if not path or not self.may_discard():
            return

        def read():
            project = studio.AvatarProject.load(path)
            return project, studio.avatar_preview(avatar.read(project.png))

        def done(result):
            project, preview = result
            self.saved = project
            self.install(preview, project)
            self.app.status.set(f"Opened {path}")

        self.app.run("Opening avatar project…", read, done)

    def may_discard(self):
        # Frame and gesture navigation alone don't change the artwork.
        if not self.frames or (not self.changed() and self.project_saved()):
            return True
        return messagebox.askyesno("Unsaved avatar project",
            "Discard changes to this avatar project?\n\nA PNG only saves the artwork. "
            "Choose No and use Avatar project → Save as to keep the costume and protected edits.",
            default="no", parent=self.frame)

    def resize(self, event):
        if self.frames and self.timer is None:
            self.display(self.frame_choice.current())

    def draw_strip(self, event=None):
        if not self.frames:
            return
        self.strip.delete("all")
        step = self.strip.winfo_width() / len(self.frames)
        size = avatar.FRAME_SIZE ** 2
        mask = self.current.protected
        for index, thumb in enumerate(self.thumbs):
            x = step * index
            if self.frame_choice.current() == index:
                self.strip.create_rectangle(x + 1, 2, x + step - 1, 35, fill=TEAL, outline=PALE)
            self.strip.create_image(x + step / 2, 19, image=thumb)
            if mask and any(mask[index * size:(index + 1) * size]):
                self.strip.create_oval(x + 3, 4, x + 8, 9, fill="#ffd065", outline=INK)

    def pick_frame(self, event):
        if self.app.busy or not self.frames or self.changed():
            return
        self.strip.focus_set()
        index = self.frame_choice.current()
        last = len(self.frames) - 1
        choice = {"Left": index - 1, "Right": index + 1, "Home": 0, "End": last}
        index = choice.get(event.keysym, event.x * len(self.frames) // self.strip.winfo_width())
        self.frame_choice.current(max(0, min(last, index)))
        self.select(event)

    def show(self, index):
        self.frame_choice.current(index)
        self.draw_strip()
        self.display(index)

    def display(self, index):
        zoom = max(1, min(5, (min(self.view.winfo_width(), self.view.winfo_height()) - 8) // 128))
        self.photo = self.frames[index].zoom(zoom)
        self.view.config(image=self.photo, width=1, height=1, text="")

    def stop(self):
        if self.timer is not None:
            self.view.after_cancel(self.timer)
            self.timer = None
            self.display(self.frame_choice.current())

    def select(self, event):
        self.stop()
        index = self.frame_choice.current()
        if index not in (avatar.FRONT, avatar.BACK):
            for i, gesture in enumerate(avatar.GESTURES):
                if any(frame == index for _, frame in gesture.steps):
                    self.gesture.current(i)
                    break
        self.show(index)

    def play(self):
        self.stop()
        gesture = avatar.GESTURES[self.gesture.current()]
        start = time.monotonic()

        def step():
            ms = int((time.monotonic() - start) * 1000)
            upcoming = next((t for t, _ in gesture.steps if t > ms), None)
            self.display(gesture.frame_at(ms) if upcoming else self.frame_choice.current())
            self.timer = self.view.after(upcoming - ms, step) if upcoming else None

        step()


class Studio:
    def __init__(self, root):
        self.root = root
        self.busy = False
        self.worker = ThreadPoolExecutor(max_workers=1)
        root.title("OpenVChat Studio")
        root.protocol("WM_DELETE_WINDOW", self.close)
        root.report_callback_exception = lambda kind, value, tb: self.error(value)
        style = ttk.Style()
        style.theme_use("clam")
        style.configure(".", background=PAPER, foreground=INK, font=(FONT, 10))
        style.configure("TButton", padding=(8, 4))
        style.configure("Heading.TLabel", font=(FONT, 11, "bold"))
        style.configure("Action.TButton", background=TEAL, foreground="white", font=(FONT, 10, "bold"))
        style.map("Action.TButton", background=[("disabled", "#c9d1d9"), ("active", "#005349")],
                  foreground=[("disabled", "#465569"), ("active", "white")])
        style.configure("TNotebook.Tab", padding=(18, 7), font=(FONT, 10, "bold"))
        style.map("TNotebook.Tab", background=[("selected", "white")], foreground=[("selected", TEAL)])
        style.configure("TProgressbar", background=TEAL)
        header = tk.Frame(root, bg=INK, padx=16, pady=9)
        header.pack(fill="x")
        tk.Label(header, text="OpenVChat Studio", bg=INK, fg="white", font=(FONT, 16, "bold")).pack(side="left")
        tk.Label(header, text="V-CHAT   /   2.0", bg=INK, fg=PALE, font=(FONT, 10, "bold")).pack(side="right")
        self.tabs = ttk.Notebook(root)
        self.tabs.pack(fill="both", expand=True)
        self.tabs.enable_traversal()
        self.status = tk.StringVar(value="Edit the starter room or build it as shown. No original assets needed.")
        self.designer = Designer(self)
        self.inspector = Inspector(self)
        self.avatar = AvatarWorkshop(self)
        self.tabs.add(self.designer.frame, text="Floor plan", underline=0)
        self.tabs.add(self.inspector.frame, text="World inspector", underline=0)
        self.tabs.add(self.avatar.frame, text="Avatar", underline=0)
        self.tabs.bind("<<NotebookTabChanged>>", self.change)
        footer = ttk.Frame(root, padding=(12, 7))
        footer.pack(fill="x")
        self.spinner = ttk.Progressbar(footer, mode="indeterminate", length=100)
        ttk.Entry(footer, state="readonly", textvariable=self.status, width=1).pack(side="left", fill="x", expand=True)
        root.update_idletasks()
        width = max(840, root.winfo_reqwidth())
        height = max(590, root.winfo_reqheight())
        root.minsize(width, height)
        width = max(width, min(1000, root.winfo_screenwidth()-40))
        height = max(height, min(674, root.winfo_screenheight()-90))
        root.geometry(f"{width}x{height}")

    def change(self, event):
        if self.tabs.select() == str(self.avatar.frame) and not self.avatar.frames and not self.busy:
            self.avatar.generate()
        else:
            self.avatar.stop()

    def error(self, exc):
        self.status.set("Could not finish the operation. Check the details and try again.")
        messagebox.showerror("OpenVChat Studio", str(exc) or type(exc).__name__, parent=self.root)

    def run(self, message, operation, done):
        """Workers never access Tk. Poll the result and restore prior control states."""
        if self.busy:
            return
        self.busy = True
        self.status.set(message)
        locked = []

        def lock(parent):
            for widget in parent.winfo_children():
                if isinstance(widget, (ttk.Button, ttk.Entry, ttk.Checkbutton, ttk.Radiobutton)):
                    if not widget.instate(["disabled"]):
                        widget.state(["disabled"])
                        locked.append(widget)
                lock(widget)

        lock(self.tabs)
        self.spinner.pack(side="right", padx=(6, 0))
        self.spinner.start()
        result = self.worker.submit(operation)

        def poll():
            if not result.done():
                self.root.after(60, poll)
                return
            self.spinner.stop()
            self.spinner.pack_forget()
            self.busy = False
            for widget in locked:
                widget.state(["!disabled"])
            done(result.result())
            if self.tabs.select() == str(self.avatar.frame) and not self.avatar.frames and not self.busy:
                self.avatar.generate()

        self.root.after(60, poll)

    def close(self):
        if self.avatar.painting:
            self.avatar.painting.win.lift()
        elif self.busy:
            self.status.set("Please wait for the current operation to finish before closing Studio.")
        elif self.designer.may_discard() and self.avatar.may_discard():
            self.avatar.stop()
            if self.avatar.preview:
                self.worker.submit(finish_avatar_preview, *self.avatar.preview)
            self.worker.shutdown(wait=False)
            self.root.destroy()


def check_avatar(app):
    """Exercise the same asynchronous controls and project round trip in frozen builds."""
    def finish():
        deadline = time.monotonic() + 15
        while app.busy:
            app.root.update()
            if time.monotonic() > deadline:
                raise TimeoutError("Studio avatar preview timed out.")
            time.sleep(.01)

    editor = app.avatar
    editor.generate()
    finish()
    original = editor.png
    editor.accessory.set("Orb")
    editor.pending()
    guarded = editor.save_btn.instate(["disabled"]) and editor.project_btn.instate(["disabled"])
    editor.generate()
    finish()
    custom = editor.png
    editor.undo_btn.invoke()
    finish()
    restored = editor.png == original and editor.accessory.get() == "Lantern"
    editor.redo_btn.invoke()
    finish()
    paint = studio.PosePaint(editor.png, avatar.WAVE_B)
    paint.begin(5, 5, (255, 255, 255))
    paint.extend(11, 10)
    paint.finish()
    paint.undo()
    restored = restored and paint.snapshot() == paint.initial
    paint.undo(redo=True)
    preview = paint.result()
    painted = preview[0]
    project = replace(editor.snapshot(), frame=avatar.WAVE_B).edited(painted)
    editor.install(preview, project)
    editor.accessory.set("Lantern")
    editor.pending()
    editor.create_btn.invoke()
    finish()
    kept = (editor.current.accessory == "lantern" and
            studio.PosePaint(editor.png, avatar.WAVE_B).sample(5, 5) == (255, 255, 255))
    editor.undo_btn.invoke()
    finish()
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder) / "studio.avatar.json"
        project.save(path)
        return (guarded and restored and kept and original != custom != painted == editor.png
                and project.accessory == "orb" and project == studio.AvatarProject.load(path))


def main():
    root = tk.Tk()
    if "--smoke-test" in sys.argv[1:]:
        root.withdraw()
        app = Studio(root)
        errors = []
        root.report_callback_exception = lambda kind, value, tb: errors.append(value)
        root.update()
        designer = app.designer
        designer.spatial_btn.invoke()
        root.update()
        scene = designer.view
        designer.plan_btn.invoke()
        root.update()
        ok = (len(app.tabs.tabs()) == 3 and len(designer.objects) == len(studio.START)
              and scene is not None and set(scene.indices) == {None, *range(len(studio.START))}
              and not designer.is_3d and app.inspector.launch_btn.instate(["disabled"])
              and check_avatar(app) and not errors)
        app.worker.shutdown(wait=False)
        root.destroy()
        return 0 if ok else 1
    Studio(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
