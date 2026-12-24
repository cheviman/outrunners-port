"""
Name:        pi4_check.py
Description: whether OutRunners keeps 60 frames a second on a Raspberry Pi 4 near its limit: its menus, OPTIONS,
             the car select, a race and the menu after it, in each PIXELS, on a screen of 720p and of 1080p
Version:     0.1.0
Created:     23-12-2026
Modified:    23-12-2026
Author:      Sebastian Toyos

Usage: python3 tools/pi4/pi4_check.py ASSETS [--game NAME] [--pixels NAMES] [--sizes SIZES] [--scale N]
                                      [--jobs N] [--trace]
  ASSETS    an assets pack (build/bin/outrunners.assets)
  --game    build.sh's NAME (now)
  --pixels  of sharp, smooth, bilinear, crt and crt_soft, with commas (all)
  --sizes   of 1280x720 and 1920x1080, with commas (both)
  --scale   how slow the made-up GPU is (1.2: README.md)
  --jobs    runs at a time (5: each takes little of a processor, and a minute and a few seconds, the game's own)
  --trace   each run's trace.txt: every frame's jobs of the GPU's, and what the game waited for it

On Linux or in WSL, after tools/pi4/build.sh. Each run plays tests/console/pace_actions.txt and pace_controls.txt, as
a player with a script: the title's menu, OPTIONS, its VIDEO page, FULL SCREEN off and on there, back to the menu,
ARCADE's car select and race, QUIT, and the menu again. What the runs leave is in PI4_FOLDER/runs.

A run is right when in every scene the game's pace is 60, no frame is left out, no more than one is late for its
refresh and the GPU has room (MOST_GPU ms of a frame's 16.67); FULL SCREEN's own two seconds are only shown (the
window's size and CRT's look change there). Exits 1 where one is not.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
TESTS = HERE.parent.parent / "tests" / "console"
FOLDER = Path(os.environ.get("PI4_FOLDER", Path.home() / ".cache" / "outrunners-pi4"))

PIXELS = ("sharp", "smooth", "bilinear", "crt", "crt_soft")
SIZES = ("1280x720", "1920x1080")

# The scenes, each by the frames its lines of the pace are of (pace_actions.txt's times): the last one's, and its name
SCENES = ((719, None), (960, "the menu"), (1200, "OPTIONS"), (1390, "OPTIONS > VIDEO"), (1560, "FULL SCREEN off, on"),
          (1700, "OPTIONS > VIDEO, after it"), (2020, "the menu, after it"), (2180, None), (2660, "the car select"),
          (2860, None), (3240, "a race"), (3480, None), (3900, "the menu, after the race"))
TOGGLE = "FULL SCREEN off, on"
QUIT_FRAME = 3240
RUN_SECONDS = 68    # the scenes', 3900 frames, and the game's start

# The most frames late for their refresh in a scene, the least its frames a second may be with those, and the most of
# the GPU's time a frame (a tenth to spare). One late frame is this computer's now and then, at no place in particular;
# the fault this looks for is 2 and more in each second
MOST_LATE = 1
LEAST_PACE = 58.9
MOST_GPU = 15.0

# The instructions a pixel runs of the shaders with ways it does not take (their size=what a menu's pixel runs), from
# the driver's listing of them: 2.0.6's and since
SHADER_RUNS = "785=85,1076=450,479=400,753=450,421=230"

LINE = re.compile(r"(\d+) game ([\d.]+) shown ([\d.]+) held (\d+) left_out (\d+) gpu ([\d.]+) jobs ([\d.]+) "
                  r"waits ([\d.]+) blocked ([\d.]+) pace (\w+)")


def play(game, assets, pixels, size, scale, trace):
    """A run, and its pace's lines"""
    folder = FOLDER / "runs" / f"{game.parent.name}-{pixels}-{size}"
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "OutRunners").mkdir(parents=True)
    (folder / "OutRunners" / "outrunners.ini").write_text(
        f"window_scale=3\nfull_screen=1\npixels={pixels}\nwide=1\nvsync=1\nfps=1\n")
    built = FOLDER / "mesa-build" / "src"
    libraries = ("egl", "gbm", "mapi/es2api", "gallium/targets/dri", "mesa")
    environment = dict(
        os.environ, LD_LIBRARY_PATH=":".join(str(built / library) for library in libraries),
        GBM_BACKENDS_PATH=str(built / "gbm/backends/dri"), LIBGL_DRIVERS_PATH=str(built / "gallium/targets/dri"),
        MESA_LOADER_DRIVER_OVERRIDE="v3d", LD_PRELOAD=str(built / "broadcom/drm-shim/libv3d_noop_drm_shim.so"),
        SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="opengles2",
        XDG_RUNTIME_DIR="/tmp", XDG_DATA_HOME=str(folder), TEST_SCREEN=size, TEST_QUIT=str(QUIT_FRAME),
        PI4_RUNS=SHADER_RUNS, PI4_SCALE=str(scale), PI4_OUT=str(folder / "pace.txt"))
    if trace:
        environment["PI4_TRACE"] = str(folder / "trace.txt")
    try:
        subprocess.run([str(game), "--script", str(TESTS / "pace_controls.txt"), "--actions",
                        str(TESTS / "pace_actions.txt"), "--assets", str(assets)], env=environment, cwd=folder,
                       timeout=RUN_SECONDS, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    except subprocess.TimeoutExpired:
        pass    # (the script has no end: the scenes are over)
    pace = folder / "pace.txt"
    lines = [LINE.fullmatch(line) for line in pace.read_text().splitlines()] if pace.exists() else []
    return [line.groups() for line in lines if line]


def scene_of(frame):
    for last, name in SCENES:
        if frame <= last:
            return name
    return None


def judge(lines):
    """A run's scenes, a line each, and whether they are all right"""
    scenes = {}
    for line in lines:
        name = scene_of(int(line[0]))
        if name:
            scenes.setdefault(name, []).append(line)
    right, told = True, []
    for _, name in SCENES:
        if not name:
            continue
        here = scenes.get(name)
        if not here:
            told.append(f"  {name:26} not reached")
            right = False
            continue
        game, shown, gpu, blocked = (sum(float(line[column]) for line in here) / len(here) for column in (1, 2, 5, 8))
        late, left_out = (sum(int(line[column]) for line in here) for column in (3, 4))
        good = name == TOGGLE or (min(game, shown) >= LEAST_PACE and late <= MOST_LATE and left_out == 0
                                   and gpu <= MOST_GPU)
        right = right and good
        told.append(f"  {name:26} {game:5.1f} played, {shown:5.1f} shown, {late:2} late, {left_out:3} left out, "
                    f"the GPU {gpu:5.2f} ms, waited for it {blocked:5.2f} ms, the {here[-1][9]}'s pace{'' if good else '   <--'}")
    return right, told


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("assets", type=Path)
    parser.add_argument("--game", default="now")
    parser.add_argument("--pixels", default=",".join(PIXELS))
    parser.add_argument("--sizes", default=",".join(SIZES))
    parser.add_argument("--scale", type=float, default=1.2)
    parser.add_argument("--jobs", type=int, default=5)
    parser.add_argument("--trace", action="store_true")
    asked = parser.parse_args()
    game = FOLDER / "games" / asked.game / "OutRunners"
    if not game.exists():
        sys.exit(f"no {game}: tools/pi4/build.sh first")
    runs = [(pixels, size) for size in asked.sizes.split(",") for pixels in asked.pixels.split(",")]
    right = True
    with ThreadPoolExecutor(asked.jobs) as pool:
        results = pool.map(lambda run: play(game, asked.assets.resolve(), *run, asked.scale, asked.trace), runs)
        for (pixels, size), lines in zip(runs, results):
            good, told = judge(lines)
            right = right and good
            print(f"{pixels}, {size}: {'right' if good else 'WRONG'}", *told, sep="\n", flush=True)
    print("60 in every scene" if right else "NOT 60 in every scene")
    sys.exit(0 if right else 1)


if __name__ == "__main__":
    main()
