#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Captures the manager's GUI for the documentation: the X11 simulator
(`make simulator`) under Xvfb, driven with XTest key presses, saved as stills
(PNG) and short animations (GIF), at the head unit's 1440x540 panel size.

    make simulator && python3 tools/capture_ui.py [--out docs/assets]
    make simulator && python3 tools/capture_ui.py --languages --out /tmp/languages
    make simulator && python3 tools/capture_ui.py --site [--version 1.2.3] --out /tmp/site

Needs Xvfb, python-xlib, ffmpeg (with libwebp) and ImageMagick (`magick`);
pngquant is used when present. The simulator's worker is simulated: nothing is
installed. --languages captures the main screens in each language instead, to
review translations on the panel (not for the documentation). --site captures
the website's (NBTFoundry.github.io): the menu in each theme
(<theme>-apps.png, for its tools/phone_car.py themes), the hero's clip
(apps-live.webp and its still apps.webp, for site/screens) and the install
clip (install.webp, for tools/phone_car.py install).
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import simulator_fixtures

from Xlib import X, XK, display as xdisplay
from Xlib.ext import xtest

ROOT = Path(__file__).resolve().parents[1]
SIM = ROOT / "build" / "nbt-simulator"
WIDTH, HEIGHT = 1440, 540          # the GUI's frame, the panel's own size as on the car
PANEL_W, PANEL_H = 1440, 540       # the head unit's panel, which the GUI fills
DIGEST = "3f9a6c1e8b2d47f0a5c3e9d1b7f2a4c6e8d0b3f5a7c9e1d3b5f7a9c1e3d5b7f9"
# The catalog's applications, each with its icon; Android Auto runs. The
# install clips add media-player, the application the phone app's clip installs.
CATALOG = "android-auto|Connected,diagnostics,doom,fbneo,gauges,pcsx,picodrive,snes9x"
INSTALL = dict(NBT_SIM_APPS="android-auto|Connected,diagnostics,doom,gauges,media-player,snes9x",
               NBT_SIM_UPLOAD="media-player")


class Session:
    """Xvfb, the simulator and an XTest connection."""

    def __init__(self, **environment):
        r, w = os.pipe()
        self.xvfb = subprocess.Popen(
            ["Xvfb", "-displayfd", str(w), "-screen", "0", f"{WIDTH}x{HEIGHT}x24", "-nolisten", "tcp"],
            pass_fds=(w,), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        os.close(w)
        number = b""
        while not number.endswith(b"\n"):
            chunk = os.read(r, 1)
            if not chunk:
                raise SystemExit("Xvfb did not start")
            number += chunk
        os.close(r)
        self.name = ":" + number.decode().strip()
        env = dict(os.environ, DISPLAY=self.name, NBT_SIM_VERSION="v1", NBT_SIM_DIGEST=DIGEST)
        self.fixtures = simulator_fixtures.create(DIGEST, environment.get("NBT_SIM_UPLOAD", "media-player"))
        env["NBT_SIM_ROOT"] = self.fixtures.name
        env.update(environment)
        self.sim = subprocess.Popen([str(SIM), "1"], env=env, stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL)
        self.d = xdisplay.Display(self.name)
        time.sleep(1.5)

    def key(self, name, hold=0.08, after=0.35):
        code = self.d.keysym_to_keycode(XK.string_to_keysym(name))
        xtest.fake_input(self.d, X.KeyPress, code)
        self.d.sync()
        time.sleep(hold)
        xtest.fake_input(self.d, X.KeyRelease, code)
        self.d.sync()
        time.sleep(after)

    def still(self, path):
        raw = path.with_suffix(".xwd")
        with open(raw, "wb") as out:
            subprocess.run(["xwd", "-root", "-silent", "-display", self.name], stdout=out, check=True)
        subprocess.run(["magick", f"xwd:{raw}", str(path)], check=True)
        raw.unlink()

    def record(self, path, seconds):
        """Starts recording the screen for `seconds`; returns the ffmpeg process."""
        return subprocess.Popen(
            ["ffmpeg", "-loglevel", "error", "-y", "-f", "x11grab", "-draw_mouse", "0", "-framerate", "24",
             "-video_size", f"{WIDTH}x{HEIGHT}", "-i", self.name, "-t", str(seconds),
             "-c:v", "libx264rgb", "-crf", "0", "-preset", "ultrafast", str(path)])

    def close(self):
        self.sim.terminate()
        self.xvfb.terminate()
        self.sim.wait(timeout=5)
        self.xvfb.wait(timeout=5)
        self.fixtures.cleanup()


def frame_still(src, dst):
    """The panel in a rounded dark bezel."""
    bezel = 22
    w, h = PANEL_W + 2 * bezel, PANEL_H + 2 * bezel
    subprocess.run([
        "magick", str(src), "-background", "black", "-gravity", "center",
        "-extent", f"{PANEL_W}x{PANEL_H}",
        "-bordercolor", "#171b22", "-border", str(bezel),
        "(", "-size", f"{w}x{h}", "xc:none", "-fill", "white",
        "-draw", f"roundrectangle 0,0 {w - 1},{h - 1} 28,28", ")",
        "-compose", "DstIn", "-composite", "-strip", "-define", "png:exclude-chunks=date,time",
        str(dst)], check=True)
    if shutil.which("pngquant"):
        subprocess.run(["pngquant", "--force", "--skip-if-larger", "--output", str(dst), "--", str(dst)])


def frame_gif(src, dst, width=960, fps=12, colors=96):
    """The recording, padded to the panel and scaled for a README."""
    pad = f"pad={PANEL_W}:{PANEL_H}:(ow-iw)/2:(oh-ih)/2:black"
    chain = f"fps={fps},{pad},scale={width}:-1:flags=lanczos"
    subprocess.run([
        "ffmpeg", "-loglevel", "error", "-y", "-i", str(src), "-filter_complex",
        f"[0:v]{chain},split[a][b];[a]palettegen=max_colors={colors}:stats_mode=diff[p];"
        f"[b][p]paletteuse=dither=bayer:bayer_scale=4:diff_mode=rectangle",
        "-loop", "0", str(dst)], check=True)


def webp(src, dst, width=960, fps=12, quality=None):
    """The recording as an animated WebP for the website: lossy at `quality`, else lossless.
    Repeated frames are merged into one shown longer, so the still screens cost nothing."""
    from PIL import Image, ImageChops  # Pillow, only for the website's captures

    with tempfile.TemporaryDirectory(prefix="nbt-frames-") as folder:
        subprocess.run([
            "ffmpeg", "-loglevel", "error", "-y", "-i", str(src), "-vf",
            f"fps={fps},scale={width}:-1:flags=lanczos", str(Path(folder) / "%04d.png")], check=True)
        frames, durations = [], []
        for path in sorted(Path(folder).iterdir()):
            frame = Image.open(path).convert("RGB")
            if frames and not ImageChops.difference(frame, frames[-1]).getbbox():
                durations[-1] += 1000 // fps
                continue
            frames.append(frame)
            durations.append(1000 // fps)
    options = dict(lossless=True) if quality is None else dict(quality=quality)
    frames[0].save(dst, save_all=True, append_images=frames[1:], duration=durations, loop=0,
                   method=6, minimize_size=True, allow_mixed=quality is not None, **options)


def release():
    """The newest release, as a car's title shows it."""
    tag = subprocess.run(["git", "-C", str(ROOT), "describe", "--tags", "--abbrev=0", "--match", "v*"],
                         capture_output=True, text=True).stdout.strip()
    return tag[1:] if tag else "v1"


def record_apps(path, list_view=False, **environment):
    """The catalog in Icons view: turn to Gauges, pick it up, move it first and
    place it; with `list_view`, then switch to List."""
    s = Session(NBT_SIM_APPS=CATALOG, **environment)
    try:
        rec = s.record(path, 12 if list_view else 9.5)
        time.sleep(0.9)
        for _ in range(4):
            s.key("Down", after=0.45)                                  # to Gauges
        s.key("Return", hold=1.7, after=0.4)                           # hold: picked up
        for _ in range(4):
            s.key("Up", after=0.45)                                    # turn: moved first
        s.key("Return", after=0.4)                                     # push: placed
        if list_view:
            s.key("Up", after=0.6)                                     # Icons | List
            s.key("Return", after=0.3)                                 # List
        rec.wait()
    finally:
        s.close()


def record_install(path, **environment):
    """A phone sends an update; it arrives, the driver reviews and installs it."""
    s = Session(**INSTALL, NBT_SIM_RECEIVE_MS="2400", **environment)
    try:
        rec = s.record(path, 14)
        time.sleep(1.0)
        s.key("u", after=4.2)                                          # upload arrives: review
        s.key("Up", after=0.9)                                         # Install (left of Cancel)
        s.key("Return", after=2.4)                                     # the one confirmation
        rec.wait()
    finally:
        s.close()


def capture_site(out, version=None):
    """The website's captures, named in the module's description."""
    version = version or release()
    for theme in ("bmw", "mini", "supra"):
        s = Session(NBT_SIM_APPS=CATALOG, NBT_SIM_VERSION=version, NBT_THEME=theme)
        try:
            s.key("Down"); s.key("Down", after=0.6)                    # Doom: the theme's focus
            s.still(out / f"{theme}-apps.png")
        finally:
            s.close()
    with tempfile.TemporaryDirectory(prefix="nbt-capture-") as temporary:
        tmp = Path(temporary)
        record_apps(tmp / "apps.mkv", NBT_SIM_VERSION=version)
        webp(tmp / "apps.mkv", out / "apps-live.webp", quality=80)
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-ss", "0.6", "-i", str(tmp / "apps.mkv"),
                        "-frames:v", "1", "-vf", "scale=960:-1:flags=lanczos", "-c:v", "libwebp",
                        "-q:v", "86", str(out / "apps.webp")], check=True)
        record_install(tmp / "install.mkv", NBT_SIM_VERSION=version)
        webp(tmp / "install.mkv", out / "install.webp")


def capture_languages(out):
    """Each language's menu, settings, Language list, review, pairing code and
    status, as `<code>-<screen>.png`; iDrive in German, so Automatic shows it."""
    for code in ("en", "fr", "de", "it", "es", "zh", "ja"):
        s = Session(NBT_LANGUAGE=code, NBT_SIM_CAR_LANGUAGE="1")
        try:
            s.still(out / f"{code}-menu.png")
            s.key("u", after=1.6)                                      # an update arrives
            s.still(out / f"{code}-review.png")
            s.key("Return", after=0.8)                                 # Reject
            s.key("Down"); s.key("Down"); s.key("Return", after=0.8)   # Settings
            s.still(out / f"{code}-settings.png")
            for _ in range(5):
                s.key("Down")
            s.key("Return", after=0.8)                                 # Language
            s.still(out / f"{code}-language.png")
            s.key("BackSpace", after=0.8)
            s.key("Down"); s.key("Return", after=1.5)                  # Pair a phone
            s.key("u", after=1.5)                                      # a phone asks to pair
            s.still(out / f"{code}-pair-code.png")
            s.key("Return", after=0.8)                                 # No
            s.key("Return", after=0.8)                                 # OK: the main menu
            s.key("Down"); s.key("Down"); s.key("Return", after=0.8)   # Settings
            for _ in range(8):
                s.key("Down")
            s.key("Return", after=0.8)                                 # Status
            s.still(out / f"{code}-status.png")
        finally:
            s.close()
        # media-player's files: its list, a USB stick's files, an import.
        s = Session(NBT_LANGUAGE=code, NBT_SIM_CAR_LANGUAGE="1")
        try:
            s.key("o", after=1.2)                                      # media-player's settings
            s.key("Down"); s.key("Return", after=0.8)                  # Files
            s.still(out / f"{code}-files.png")
            s.key("Return", after=3.0)                                 # Import from a USB stick
            s.still(out / f"{code}-usb.png")
            s.key("Return", after=1.0)                                 # Import all
            s.still(out / f"{code}-importing.png")
        finally:
            s.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=Path, default=ROOT / "docs" / "assets")
    parser.add_argument("--languages", action="store_true", help="each language's screens, for review")
    parser.add_argument("--site", action="store_true", help="the website's captures")
    parser.add_argument("--version", help="--site: the version in the title (default: the newest tag)")
    args = parser.parse_args()
    if not SIM.is_file():
        sys.exit(f"{SIM} is missing: run make simulator")
    for tool in ("Xvfb", "xwd", "ffmpeg", "magick"):
        if not shutil.which(tool):
            sys.exit(f"{tool} is required")
    args.out.mkdir(parents=True, exist_ok=True)
    if args.languages or args.site:
        if args.languages:
            capture_languages(args.out)
        else:
            capture_site(args.out, args.version)
        print(f"captures in {args.out}")
        return
    with tempfile.TemporaryDirectory(prefix="nbt-capture-") as temporary:
        tmp = Path(temporary)

        # Stills: the menu (the catalog's applications), the manager's settings,
        # pairing (Wi-Fi code, then the six digits). MENU would close the
        # manager and end the simulator.
        s = Session(NBT_SIM_APPS=CATALOG)
        try:
            s.still(tmp / "menu.png")
        finally:
            s.close()
        s = Session()
        try:
            for _ in range(3):
                s.key("Down")                                          # past the view switch: the cog
            s.key("Return", after=0.8)                                 # Settings
            s.still(tmp / "settings.png")
            for _ in range(3):
                s.key("Down")
            s.key("Return", after=0.8)                                 # Pairing
            s.key("Return", after=0.8)                                 # Add Phone
            s.key("Down"); s.key("Return", after=1.5)                  # Wi-Fi
            s.still(tmp / "pair-qr.png")
            s.key("u", after=1.5)                                      # a phone asks to pair
            s.still(tmp / "pair-code.png")
        finally:
            s.close()

        # Still: the test application on the panel.
        s = Session()
        try:
            s.key("Down"); s.key("Return", after=1.5)                  # start "test"
            s.still(tmp / "app.png")
        finally:
            s.close()

        # Animations: moving an application, then List; a phone sends an
        # update and the driver reviews and installs it.
        record_apps(tmp / "apps.mkv", list_view=True)
        frame_gif(tmp / "apps.mkv", args.out / "manager-apps.gif", colors=160)
        record_install(tmp / "install.mkv")
        frame_gif(tmp / "install.mkv", args.out / "manager-install.gif", colors=128)

        # Animation: OPTION on an application opens its settings.
        s = Session()
        try:
            video = tmp / "option.mkv"
            rec = s.record(video, 5)
            time.sleep(0.8)
            s.key("Down", after=0.6)
            s.key("o", after=2.0)
            rec.wait()
        finally:
            s.close()
        frame_gif(video, args.out / "manager-settings.gif")

        for name in ("menu", "settings", "pair-qr", "pair-code", "app"):
            frame_still(tmp / f"{name}.png", args.out / f"manager-{name}.png")
    print(f"captures in {args.out}")


if __name__ == "__main__":
    main()
