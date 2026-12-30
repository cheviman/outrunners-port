"""
Name:        check_player.py
Description: OutRunners (the console game) as a player has it around its races: everything changed from the menus, the game ended each way a player can end it, started again and everything compared
Version:     0.1.1
Created:     23-12-2026
Modified:    30-12-2026
Author:      Sebastian Toyos

Usage: python tools/check_player.py [--game ORUNNERS_ZIP] [--device NAME ...] [--only CHECK ...] [--jobs N]
       [--no-build] [--cmake CMAKE] [--cmake-arg ARG ...] [--list]

check_scenarios.py compares the game's frames; what is around them (the files a player's settings, controls, records
and ghosts are in, the menus, the pause, the controllers) it does not see. This plays the game's own window port, in no
window (SDL's dummy video and sound), with SDL's virtual game controllers, its keyboard and its touch screen
(ports/sdl/test_player.c), and reads the texts on the screen and what the game keeps in memory.

It builds OutRunners once for each device of DEVICES, with its defines (CMakeLists.txt, ORUNNERS_PLAYER_TEST and
ORUNNERS_PLAYER_DEVICE), in build/check_player, makes the assets pack from the ROM set and plays each check in a folder
of its own there: no file of the player's is read or written. What a device's system does by itself is not here: the
Switch's HOME menu, a card pulled out, a battery that ends or a crash are all a killed game. Android's and iOS's
background is SDL's word of it (SDL_OnApplicationWillEnterBackground, as SDL's own Android and iOS code calls it): what
main.c does then has to be in the build with ORUNNERS_PLAYER_BACKGROUND too, not under __ANDROID__ and iOS alone.

The result: a line a check, and 0 when all of them are right.
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WORK = ROOT / "build" / "check_player"
ROM_SET = ROOT / "rom" / "orunners.zip"

# The builds: how a player leaves the game there ('menu' its EXIT, 'window' its window closed, 'button' the
# handheld's MENU; 'killed' everywhere: on the Switch and Android the only way)
DEVICES = {
    "pc": ("menu", "window", "killed"),
    "switch": ("killed",),
    "android": ("killed",),
    "anbernic": ("menu", "button", "killed"),
}

CHOSEN = (0xF0, 0xC0, 0xB0)     # the colours of a line chosen: the menus', NETWORK's, the pause's (console/menu.c, draw.c)
NAME_X = 48                     # where a page's lines start (menu.c's line_at)
WRITTEN_FRAMES = 900            # 15 seconds: what was changed before them is to be on the disk (1.2.2: 10 seconds)
RECORDS = slice(0x32 * 2, 0x6E * 2)    # the course records in the bookkeeping (main.c's save_backup_ram), its hexadecimal
LOST_SHOWN = 8                  # of what a check finds lost, how much its line says
MODE_PLAY, MODE_TITLE = 6, 2    # screen game_mode


class Wrong(Exception):
    """What the game did not do"""


class Game:
    """A game running in 'folder', played through its standard input"""

    def __init__(self, setup, folder, controllers=1, options=(), environment=()):
        self.folder = folder
        environment = dict(os.environ, **dict(environment), SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
        environment.pop("RECOMPLAUNCHER_MODE", None)
        # (what it says goes to a file out of its folder, which may not be written)
        self.said = open(folder.parent / (folder.name + ".said.txt"), "ab")
        self.process = subprocess.Popen([str(folder / setup.executable), *options], cwd=folder, env=environment,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.said, text=True, encoding="latin-1")
        setup.started(self.process)
        self.state = None
        for controller in range(controllers):
            self.do(f"plug {controller + 1}")

    def do(self, command):
        try:
            self.process.stdin.write(command + "\n")
        except OSError:
            self.ended()

    def ended(self):
        code = self.process.wait(30)
        raise Wrong(f"the game ended by itself (exit code {code & 0xFFFFFFFF:#x})")

    def run(self, frames):
        self.do(f"run {frames}")
        try:
            self.process.stdin.flush()
        except OSError:
            self.ended()
        answer = self.process.stdout.readline()
        if not answer:
            self.ended()
        self.state = json.loads(answer)
        return self.state

    # -- the controls

    def press(self, button, controller=1, after=4):
        self.do(f"press {controller} {button}")
        self.run(4)
        self.do(f"release {controller} {button}")
        self.run(after)

    def key(self, name, after=4):
        self.do(f"keydown {name}")
        self.run(4)
        self.do(f"keyup {name}")
        self.run(after)

    # -- the screen

    def texts(self):
        return [text for _, _, _, _, text in self.state["texts"]]

    def chosen(self):
        return [text for _, _, _, colour, text in self.state["texts"] if colour in CHOSEN]

    def lines(self):
        """The page's lines: their names and values, from the top"""
        rows = {}
        for x, y, scale, colour, text in self.state["texts"]:
            if scale == 1:
                rows.setdefault(y, []).append((x, text))
        return {texts[0][1]: (texts[1][1] if len(texts) > 1 else None)
            for _, texts in sorted((y, sorted(texts)) for y, texts in rows.items()) if texts[0][0] == NAME_X}

    def until(self, text, frames=1500):
        for _ in range(0, frames, 10):
            self.run(10)
            if text in self.texts():
                return
        raise Wrong(f"no {text} in {frames} frames: {self.texts()}")

    def choose(self, line, press=None):
        """Down to a line of the menu, the page or the pause"""
        press = press or (lambda way: self.press("dpdown" if way == "down" else "dpright"))
        for _ in range(16):
            if line in self.chosen():
                return
            press("down")
        raise Wrong(f"{line} is not reached: {self.texts()}")

    def open(self, line, heading=None):
        self.choose(line)
        self.press("a", after=12)
        if heading:
            self.until(heading, 400)

    def back(self, heading):
        self.press("b", after=12)
        self.until(heading, 400)

    def menu(self):
        self.until("PRESS START")
        self.press("start", after=20)
        self.until("ARCADE", 400)

    # -- its end

    def kill(self):
        self.process.kill()
        self.process.wait()
        self.said.close()

    def leave(self, way):
        """The game ended as the player ends it; False when it did not end well"""
        if way == "killed":
            self.kill()
            return
        if way == "menu":
            for _ in range(4):
                if "EXIT" in self.texts():
                    break
                self.press("b", after=20)
            self.choose("EXIT")
            self.do("press 1 a")
        elif way == "button":
            self.do("press 1 rightstick")    # (the virtual controller's button 8: main.c's HANDHELD_MENU_BUTTON)
        else:
            self.do("quit")
        try:
            self.do("run 100")
            self.process.stdin.flush()
        except (OSError, Wrong):
            pass
        try:
            code = self.process.wait(20)
        except subprocess.TimeoutExpired:
            self.kill()
            raise Wrong(f"the game did not end ({way})") from None
        self.said.close()
        if code:
            raise Wrong(f"the game ended badly ({way}): exit code {code & 0xFFFFFFFF:#x}")


class Setup:
    """A device's build and the folders its checks play in"""
    playing = []
    lock = threading.Lock()

    def __init__(self, device, binaries, pack):
        self.device, self.binaries, self.pack = device, binaries, pack
        self.executable = "OutRunners.exe" if os.name == "nt" else "OutRunners"

    @classmethod
    def started(cls, process):
        with cls.lock:
            cls.playing.append(process)

    def folder(self, name):
        folder = WORK / "played" / f"{self.device}-{name}"
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        for file in self.binaries.iterdir():
            if file.is_file():
                shutil.copy2(file, folder)
        shutil.copy2(self.pack, folder / "outrunners.assets")
        (folder.parent / (folder.name + ".said.txt")).unlink(missing_ok=True)
        return folder

    def computer(self):
        return self.device == "pc"


def bookkeeping(name, time_taken):
    """The bookkeeping's file with one same record on the ten courses: a name of three letters, hundredths of a second"""
    halfwords = [0] * 0x3E
    halfwords[0x18:0x36] = [ord(name[0]) << 8, ord(name[1]) | ord(name[2]) << 8, time_taken] * 10
    checksum = 1    # (src/system/coins.c's bookkeeping_checksum)
    for halfword in halfwords:
        checksum ^= halfword
        checksum = checksum >> 1 ^ (0x8810 if checksum & 1 else 0)
    return b"".join(halfword.to_bytes(2, "little") for halfword in [checksum, *halfwords, *halfwords])


def played_before(setup, folder):
    """The game run once and left, so that it has an EEPROM: with none it clears the bookkeeping (settings.c)"""
    game = Game(setup, folder)
    game.until("PRESS START")
    game.leave("window")


# ---- everything changed from the menus ----

SKIPPED = {"SOUND TEST"}                                          # (a page that keeps nothing)
CONTROLS_ROWS = 5                                                 # CONTROLS' two columns
BUTTONS = (("leftshoulder", "rightshoulder", "x", "y", "back", "leftstick", "a", "b", "dpleft", "dpright"),
    ("back", "leftstick", "y", "x", "dpup", "dpdown", "b", "a", "leftshoulder", "rightshoulder"))    # (none its own before)


def pages(game, heading, back_to, change):
    """The page open and those it opens: each line's value, changed first where 'change' says so"""
    values = {}
    for line, value in list(game.lines().items()):
        if line == "BACK" or line in SKIPPED or line in ("CONTROLS", "SET UP WHEEL", "INPUT TEST"):
            continue
        if value is None:
            game.open(line, line)
            values.update(pages(game, line, heading, change))
            continue
        if change:
            game.choose(line)
            seen = [value]
            # once round all its values, each of them on (a window's sizes, FULL SCREEN, PIXELS, WIDE...), and one more
            for _ in range(60):
                game.press("dpright")
                now = game.lines().get(line)
                if now == seen[-1]:
                    raise Wrong(f"{heading}: {line} stays at {now}")
                if now == seen[0]:
                    break
                seen.append(now)
            game.press("dpright")
            value = game.lines()[line]
            if value == seen[0]:
                raise Wrong(f"{heading}: {line} is still {value}")
        values[f"{heading} > {line}"] = value
    if back_to:
        game.back(back_to)
    return values


def change_controls(setup, game):
    """CONTROLS: every control of every player on a button (with the first two a key too, where it has a keyboard)"""
    players = 2
    per_player = len(game.state["controls"]) // players
    game.open("CONTROLS", "DEFAULTS")
    for player in range(players):
        if f"< PLAYER {player + 1} >" not in game.texts():
            raise Wrong(f"CONTROLS shows no player {player + 1}: {game.texts()}")
        first = player * per_player
        while f"< PLAYER {player + 1} >" in game.chosen() or not game.chosen():
            game.press("dpdown")
        for control in range(per_player):
            if control == CONTROLS_ROWS:
                for _ in range(CONTROLS_ROWS - 1):
                    game.press("dpup")
                game.press("dpright")
            elif control:
                game.press("dpdown")
            before = game.state["controls"][first + control]
            game.press("a", after=8)
            if not any("PRESS A" in text for text in game.texts()):
                raise Wrong(f"CONTROLS: player {player + 1}'s control {control} does not wait: {game.texts()}")
            if setup.computer() and control in (2, 3):
                game.key("ZX"[control - 2] if player == 0 else "CV"[control - 2], after=12)
            else:
                game.press(BUTTONS[player][control], controller=player + 1, after=12)
            if game.state["controls"][first + control] == before:
                raise Wrong(f"CONTROLS: player {player + 1}'s control {control} was not taken")
        while not any("PLAYER" in text for text in game.chosen()):
            game.press("dpup")
        game.press("dpright")
    game.back("OPTIONS")


def change_name(game):
    game.open("NETWORK", "NETWORK")
    game.open("ROOM CODE")
    game.open("NAME", None)
    for _ in range(3):
        game.press("dpup")
        game.press("dpright")
    game.press("a", after=12)
    if game.state["settings"]["name"] == "PLAYER":
        raise Wrong("NETWORK > NAME: the name is still PLAYER")
    game.back("ARCADE")


def settings(setup, way):
    """Every value of every page, every control and the name changed; the game ended; all of them there again"""
    folder = setup.folder(f"settings-{way}")
    game = Game(setup, folder, controllers=2)
    game.menu()
    change_name(game)
    game.open("OPTIONS", "OPTIONS")
    change_controls(setup, game)
    if setup.computer():
        game.open("STEERING", "STEERING")
        game.open("SET UP WHEEL", "SET UP WHEEL")
        game.key("Escape", after=12)
        game.open("INPUT TEST", "INPUT TEST")
        game.back("STEERING")
        game.back("OPTIONS")
    changed = pages(game, "OPTIONS", "ARCADE", True)
    game.run(WRITTEN_FRAMES if way == "killed" else 20)
    kept = game.state
    game.leave(way)

    game = Game(setup, folder, controllers=2)
    game.until("PRESS START")
    lost = [f"{name} {value} -> {game.state['settings'][name]}" for name, value in kept["settings"].items()
        if game.state["settings"][name] != value]
    if game.state["controls"] != kept["controls"]:
        lost.append("the controls")
    if game.state["eeprom"] != kept["eeprom"]:
        lost.append("the EEPROM (DIFFICULTY and TIME)")
    game.menu()
    game.open("OPTIONS", "OPTIONS")
    shown = pages(game, "OPTIONS", None, False)
    game.kill()
    lost += [f"{line} {value} -> {shown.get(line)}" for line, value in changed.items() if shown.get(line) != value]
    if lost:
        raise Wrong(f"lost, {len(lost)}: " + ", ".join(lost[:LOST_SHOWN]) + (", ..." if len(lost) > LOST_SHOWN else ""))


# ---- races ----

def to_race(game):
    """The car select's first car, the race's start and the car driven"""
    for step in range(500):
        game.run(20)
        if game.state["can_pause"]:
            game.do("drive 1")
            if game.state["speed"] > 100:
                return
        elif step % 6 == 5:
            game.press("a")
    raise Wrong(f"no race: mode {game.state['mode']}, step {game.state['step']}")


def stopped(game, press):
    """The race paused by 'press', whose frames wait, and its lines"""
    frame = game.state["frame"]
    press()
    game.run(30)
    if "PAUSE" not in game.texts() or game.state["frame"] > frame + 8:
        raise Wrong(f"no pause: {game.texts()}, {game.state['frame'] - frame} frames")


def goes_on(game):
    frame = game.state["frame"]
    game.run(30)
    if game.state["frame"] < frame + 25:
        raise Wrong(f"the race does not go on: {game.texts()}")


def mode(setup, line):
    """A mode in and out: its race, the pause, a controller unplugged and back, RESTART and QUIT GAME"""
    knuckles = line not in ("ARCADE", "2 PLAYERS")
    game = Game(setup, setup.folder("mode-" + line.replace(" ", "-")), controllers=2)
    game.menu()
    if knuckles:
        game.open("& KNUCKLES", "CLASSIC")
    game.open(line)
    to_race(game)
    if (game.state["mode"][1] == MODE_PLAY) != (line == "2 PLAYERS"):
        raise Wrong(f"the seats: {game.state['mode']}")
    stopped(game, lambda: game.press("start"))
    game.press("b", after=8)
    goes_on(game)
    game.do("unplug 1")
    goes_on(game)
    stopped(game, lambda: game.key("Escape"))
    game.key("Return")
    goes_on(game)
    game.do("plug 1")
    game.run(10)
    game.do("drive 1")
    goes_on(game)
    stopped(game, lambda: game.press("start"))
    if "RESTART" in game.texts():
        game.open("RESTART")
        to_race(game)
        stopped(game, lambda: game.press("start"))
    game.do("drive 0")
    game.open("QUIT GAME")
    game.menu()
    game.leave("window")


def car_back(setup, line):
    """BACK on the car select (issue 91): a player's lets go of their own car, player 1's with none chosen goes back to
    the title, and the next game starts and races"""
    both = line == "2 PLAYERS"
    game = Game(setup, setup.folder("car-back-" + line.replace(" ", "-")), controllers=2)

    def cars(wanted, press=None, frames=600):
        """Until the seats that have a car chosen are 'wanted'"""
        for _ in range(0, frames, 20):
            if [car != 0 for car in game.state["cars"]] == wanted:
                return
            if press:
                press()
            game.run(20)
        raise Wrong(f"the cars chosen {game.state['cars']}, not {wanted}")

    def choosing(player):
        """Nothing pressed changes: 'player' has no car to let go of, and it is not player 1 alone"""
        before = game.state["cars"]
        game.press("b", player, after=60)
        if game.state["mode"][0] != MODE_PLAY or game.state["cars"] != before:
            raise Wrong(f"player {player}'s BACK: mode {game.state['mode']}, cars {game.state['cars']}, not {before}")

    game.menu()
    game.open(line)
    other = 2 if both else 1
    for _ in range(3):
        cars([not both, both], lambda: game.press("start", other))    # (A is the gas, longer to press)
        if both:
            choosing(1)
        game.run(30)
        game.press("b", other)
        cars([False, False], frames=60)
    if both:
        choosing(2)
    game.press("b", 1)
    game.until("PRESS START", 400)
    game.run(600)
    if game.state["mode"][0] == MODE_PLAY or "PRESS START" not in game.texts() and game.state["mode"][0] != MODE_TITLE:
        raise Wrong(f"not at the title: mode {game.state['mode']}, {game.texts()}")
    game.menu()
    game.open(line)
    to_race(game)
    game.leave("window")


def keyboard(setup):
    """The keyboard alone: the menus, a page in and out, a race, its pause and the end"""
    game = Game(setup, setup.folder("keyboard"), controllers=0)

    def press(way):
        game.key("Down" if way == "down" else "Right")
    game.until("PRESS START")
    game.key("Return", after=20)
    game.until("ARCADE", 400)
    game.choose("OPTIONS", press)
    game.key("Return", after=12)
    game.until("DIFFICULTY", 400)
    before = game.lines()["DIFFICULTY"]
    game.choose("DIFFICULTY", press)
    press("right")
    if game.lines()["DIFFICULTY"] == before:
        raise Wrong("Right changes nothing")
    game.key("Escape", after=12)
    game.until("ARCADE", 400)
    game.choose("ARCADE", press)
    game.key("Return")
    for step in range(500):
        game.run(20)
        if game.state["can_pause"]:
            game.do("keydown Up")
            if game.state["speed"] > 100:
                break
        elif step % 6 == 5:
            game.key("Return")
    else:
        raise Wrong("no race")
    game.do("keyup Up")
    stopped(game, lambda: game.key("Escape"))
    game.choose("QUIT GAME", press)
    game.key("Return")
    game.until("PRESS START")
    game.leave("window")


# The touch controls' places on a screen of 16:9, which the devices' builds have here (touch.c's over_picture)
START, GAS, WHEEL = (0.904, 0.09), (0.904, 0.78), (0.14, 0.73)


def touch(setup):
    """The touch screen alone: the menus, a page in and out, a race and its pause"""
    game = Game(setup, setup.folder("touch"), controllers=0)

    def tap(place, after=8):
        game.do(f"finger 1 down {place[0]} {place[1]}")
        game.run(4)
        game.do(f"finger 1 up {place[0]} {place[1]}")
        game.run(after)

    def press(way):
        game.do(f"finger 2 down {WHEEL[0]} {WHEEL[1]}")
        game.run(2)
        game.do(f"finger 2 move {WHEEL[0] + (0.12 if way == 'right' else 0)} {WHEEL[1] + (0.2 if way == 'down' else 0)}")
        game.run(3)
        game.do(f"finger 2 up {WHEEL[0]} {WHEEL[1]}")
        game.run(4)
    game.until("PRESS START")
    tap(START, 20)
    game.until("ARCADE", 400)
    game.choose("OPTIONS", press)
    tap(GAS, 12)
    game.until("DIFFICULTY", 400)
    before = game.lines()["DIFFICULTY"]
    game.choose("DIFFICULTY", press)
    press("right")
    if game.lines()["DIFFICULTY"] == before:
        raise Wrong("the wheel to the right changes nothing")
    game.choose("BACK", press)
    tap(GAS, 12)
    game.until("ARCADE", 400)
    game.choose("ARCADE", press)
    tap(GAS)
    for step in range(500):
        game.run(20)
        if game.state["can_pause"]:
            game.do(f"finger 1 down {GAS[0]} {GAS[1]}")
            if game.state["speed"] > 100:
                break
        elif step % 6 == 5:
            tap(GAS)
    else:
        raise Wrong("no race")
    game.do("finger 1 cancel 0 0")
    stopped(game, lambda: tap(START))
    game.choose("QUIT GAME", press)
    tap(GAS)
    game.until("PRESS START")
    game.leave("window")


def filled(path):
    """The part of a picture that is not black: its left, top, right and bottom, in hundredths of the picture"""
    data = path.read_bytes()
    start, = struct.unpack_from("<I", data, 10)
    width, height, _, bits = struct.unpack_from("<iiHH", data, 18)
    pixel, stride = bits // 8, (width * bits // 8 + 3) & ~3
    rows = [data[start + row * stride:start + row * stride + width * pixel] for row in range(abs(height))]
    if height > 0:
        rows.reverse()
    lit = [[any(row[at:at + 3]) for at in range(0, len(row), pixel)] for row in rows]
    down = [index for index, row in enumerate(lit) if sum(row) > width // 20]
    across = [index for index in range(width) if sum(row[index] for row in lit) > len(lit) // 20]
    return tuple(100 * value // size for value, size in ((across[0], width), (down[0], len(lit)), (across[-1] + 1, width),
        (down[-1] + 1, len(lit))))


# The screens of two_screens: the window's size (160 pixels to an inch) and whether the system says it is a TV
SCREENS = {"phone": ((640, 360), False), "tablet": ((1280, 720), False), "tv": ((1280, 720), True),
    "small-tv": ((960, 540), True)}


def two_screens(setup, screen):
    """2 PLAYERS by the screen (issue 101): none on a phone's, facing each other on a tablet's, side by side on a TV's of
    the same size, and as VIDEO's 2 PLAYERS says"""
    size, television = SCREENS[screen]
    folder = setup.folder(f"two-screens-{screen}")

    def video():
        game = Game(setup, folder, controllers=2, environment={"TEST_TELEVISION": "1"} if television else {})
        game.do(f"size {size[0]} {size[1]}")
        game.menu()
        offered = "2 PLAYERS" in game.texts()
        game.open("OPTIONS", "OPTIONS")
        game.open("VIDEO", "VIDEO")
        if offered != (screen != "phone") or ("2 PLAYERS" in game.lines()) != offered:
            raise Wrong(f"2 PLAYERS {'offered' if offered else 'not offered'}, VIDEO's lines: {list(game.lines())}")
        return game

    game = video()
    if screen == "phone":
        game.back("OPTIONS")
        game.kill()
        return
    for presses, way in enumerate(("AUTO", "HORIZONTAL", "VERTICAL")):
        if presses:
            game = video()
        game.choose("2 PLAYERS")
        for _ in range(presses):
            game.press("dpright")
        if way not in game.lines()["2 PLAYERS"]:
            raise Wrong(f"{game.lines()['2 PLAYERS']}, not {way}")
        game.back("OPTIONS")
        game.back("ARCADE")
        game.open("2 PLAYERS")
        to_race(game)
        game.do(f"picture {way}.bmp")
        game.run(4)
        game.kill()
        left, top, right, bottom = filled(folder / f"{way}.bmp")
        if way == "HORIZONTAL" or (way == "AUTO" and television):
            # (in the middle of a TV, at the top of a tablet, the touch controls under it)
            right_way = right - left > 95 and bottom - top < 70 and (abs(top - (100 - bottom)) < 3 if television else top == 0)
        elif way == "AUTO":
            # (each on its half; the second, turned, is black here: SDL's software renderer does not draw it)
            right_way = right - left < 60 and top == 50 and bottom > 95
        else:
            right_way = right - left < 60 and bottom - top > 95
        if not right_way:
            raise Wrong(f"{way}: the picture at {left}-{right} % across, {top}-{bottom} % down")
        (folder / "outrunners.ini").unlink(missing_ok=True)


def records(setup):
    """TIME ATTACK to its goal, driven: its record and its ghost on the disk without the game being left (the records
    before it at 9'59"99: the autopilot takes over the game's own 5'00"00)"""
    folder = setup.folder("records")
    (folder / "outrunners.ini").write_text("window_scale=1\n")
    played_before(setup, folder)
    (folder / "outrunners.bookkeeping").write_bytes(bookkeeping("OLD", 59999))
    game = Game(setup, folder)
    game.menu()
    first = game.state["bookkeeping"][RECORDS]
    game.open("& KNUCKLES", "CLASSIC")
    game.open("TIME ATTACK")
    to_race(game)
    for _ in range(400):
        game.run(100)
        if not game.state["can_pause"]:
            game.do("drive 0")
            game.press("a")
        if game.state["mode"][0] == MODE_TITLE:
            break
    else:
        raise Wrong("no goal")
    kept = game.state["bookkeeping"][RECORDS]
    if kept == first:
        raise Wrong("the race made no record: this check checks nothing")
    game.run(WRITTEN_FRAMES)
    game.kill()
    ghosts = {file.name: file.read_bytes() for file in folder.glob("ghost_*.bin")}
    lost = [] if ghosts else ["the ghost"]
    game = Game(setup, folder)
    game.until("PRESS START")
    if game.state["bookkeeping"][RECORDS] != kept:
        lost.append("the course record")
    game.leave("window")
    if any((folder / name).read_bytes() != kept_bytes for name, kept_bytes in ghosts.items()):
        lost.append("the ghost, at the second start")
    if lost:
        raise Wrong("lost: " + ", ".join(lost))


def background(setup):
    """The game taken to the background in a race and killed there: the race paused, what was changed on the disk"""
    folder = setup.folder("background")
    game = Game(setup, folder)
    game.menu()
    game.open("OPTIONS", "OPTIONS")
    game.choose("FPS")
    game.press("dpright")
    game.back("ARCADE")
    game.choose("ARCADE")
    game.press("a")
    to_race(game)
    game.do("background")
    game.run(10)
    wrong = [] if "PAUSE" in game.texts() else ["the race is not paused"]
    kept = game.state["settings"]
    game.kill()
    game = Game(setup, folder)
    game.until("PRESS START")
    if game.state["settings"] != kept:
        wrong.append("the settings are lost")
    game.leave("window")
    if wrong:
        raise Wrong(", ".join(wrong))


# ---- files ----

# What 1.2.2 wrote, some of it changed from its defaults, and what of it the game has to take
OLD_SETTINGS = """window_scale=3
full_screen=0
pixels=smooth
wide=1
vsync=0
two_players=vertical
volume=8
name=SEBAS
fps=1
dead_zone=15
sensitivity=7
wheel_rotation=900
steering_speed=3
centring=20
vibration=70
phone_vibration=0
"""
OLD_TAKEN = {"volume": 8, "name": "SEBAS", "fps": 1, "dead_zone": 15, "sensitivity": 7, "steering_speed": 3,
    "vibration": 70, "phone_vibration": 0}
OLD_TAKEN_COMPUTER = {"window_scale": 3, "pixels": 1, "wide": 1, "vsync": 0, "two_players": 1, "wheel_rotation": 900,
    "centring": 20}
OLD_CONTROLS = """version = 2

[player 1]
gas = W | y
brake = S | lefttrigger, x
"""


def old_files(setup):
    """The files of 1.2.2, taken; and files cut short or of something else, left behind without harm"""
    folder = setup.folder("old-files")
    played_before(setup, folder)
    (folder / "outrunners.ini").write_text(OLD_SETTINGS)
    (folder / "controls.ini").write_text(OLD_CONTROLS)
    (folder / "outrunners.bookkeeping").write_bytes(bookkeeping("SEB", 24000))
    game = Game(setup, folder)
    game.until("PRESS START")
    wanted = dict(OLD_TAKEN, **(OLD_TAKEN_COMPUTER if setup.computer() else {}))
    lost = [f"{name} {value} -> {game.state['settings'][name]}" for name, value in wanted.items()
        if game.state["settings"][name] != value]
    if game.state["controls"][2][:4:2] != [26, 3] or game.state["controls"][3][0] != 22:
        lost.append(f"the controls {game.state['controls'][2:4]}")
    if game.state["bookkeeping"][RECORDS] != bookkeeping("SEB", 24000).hex()[RECORDS]:
        lost.append("the course records")
    game.leave("window")
    if lost:
        raise Wrong("not taken: " + ", ".join(lost))
    for file in ("outrunners.ini", "controls.ini", "outrunners.eeprom", "outrunners.bookkeeping", "ghost_0.bin",
        "ghost_2.bin"):
        (folder / file).write_bytes(b"ORGH\xff\xff\xff\x7f[=\x00\n")
    game = Game(setup, folder)
    game.menu()
    game.open("& KNUCKLES", "CLASSIC")
    game.open("TIME ATTACK")
    to_race(game)
    game.leave("window")


def closed_folder(setup):
    """The game in a folder where it can write nothing (Program Files, a disc, a card locked): it plays"""
    folder = setup.folder("closed-folder")
    if os.name == "nt":
        user = f"{os.environ['USERDOMAIN']}\\{os.environ['USERNAME']}"
        subprocess.run(["icacls", str(folder), "/deny", f"{user}:(WD,AD)"], check=True, capture_output=True)
    else:
        folder.chmod(0o555)
    try:
        try:
            (folder / "written.txt").write_text("")
        except OSError:
            pass
        else:
            raise Wrong("the folder could be written: this check checks nothing")
        game = Game(setup, folder)
        game.menu()
        game.open("OPTIONS", "OPTIONS")
        game.choose("FPS")
        game.press("dpright")
        game.back("ARCADE")
        game.leave("window")
    finally:
        if os.name == "nt":
            subprocess.run(["icacls", str(folder), "/remove:d", user], check=True, capture_output=True)
        else:
            folder.chmod(0o755)


# ---- all of them ----

def checks(device):
    """A device's checks, the longest first: their names and what runs them"""
    # (a whole race: once is enough, the devices' files are the same)
    listed = [("records", records)] if device == "pc" else []
    listed += [(f"settings-{way}", lambda setup, way=way: settings(setup, way)) for way in DEVICES[device]]
    lines = {"pc": ("ARCADE", "2 PLAYERS", "CLASSIC", "TIME ATTACK", "FULL", "REVERSE"), "switch": ("2 PLAYERS",)}
    listed += [("mode-" + line.replace(" ", "-"), lambda setup, line=line: mode(setup, line))
        for line in lines.get(device, ("ARCADE",))]
    listed += [("car-back-" + line.replace(" ", "-"), lambda setup, line=line: car_back(setup, line))
        for line in {"pc": ("ARCADE", "2 PLAYERS"), "switch": ("2 PLAYERS",)}.get(device, ())]
    if device == "pc":
        listed.append(("keyboard", keyboard))
    if device == "android":
        listed += [("touch", touch), ("background", background)]
        listed += [("two-screens-" + screen, lambda setup, screen=screen: two_screens(setup, screen)) for screen in SCREENS]
    listed.append(("old-files", old_files))
    if device in ("pc", "anbernic"):
        listed.append(("closed-folder", closed_folder))
    return listed


def find_cmake(given):
    """CMake: the one given, on Windows Visual Studio's own (the PATH's may be MSYS's), or the PATH's"""
    found = given
    if not found and os.name == "nt":
        where = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if where.exists():
            listed = subprocess.run([str(where), "-latest", "-products", "*", "-find",
                r"Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"], capture_output=True, text=True).stdout
            found = listed.splitlines()[0] if listed.strip() else None
    found = found or shutil.which("cmake")
    if not found:
        sys.exit("CMake was not found: --cmake names it")
    return found


def build(cmake, device, arguments, jobs):
    """OutRunners as the device's, in a folder of its own; SDL's library beside it on Windows"""
    tree, binaries = WORK / "build" / device, WORK / "bin" / device
    said = WORK / f"build-{device}.txt"
    with open(said, "w", encoding="utf-8") as output:
        for command in ([cmake, "-S", str(ROOT), "-B", str(tree), "-DCMAKE_BUILD_TYPE=Release",
                "-DORUNNERS_REFERENCE_TOOLS=OFF", "-DORUNNERS_PLAYER_TEST=ON",
                f"-DORUNNERS_PLAYER_DEVICE={'' if device == 'pc' else device}", f"-DORUNNERS_BIN_DIR={binaries}", *arguments],
            [cmake, "--build", str(tree), "--config", "Release", "--target", "outrunners", "--parallel", str(jobs)]):
            if subprocess.run(command, stdout=output, stderr=subprocess.STDOUT).returncode:
                sys.exit(f"{device}: the build failed: {said}")
    if os.name == "nt":
        for line in (tree / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("SDL3_DIR:"):
                library = Path(line.split("=", 1)[1]).parent / "lib" / "x64" / "SDL3.dll"
                if library.exists():
                    shutil.copy2(library, binaries)


def main():
    parser = argparse.ArgumentParser(description="OutRunners as a player has it around its races")
    parser.add_argument("--game", type=Path, default=ROM_SET, help="the ROM set (rom/orunners.zip)")
    parser.add_argument("--device", action="append", choices=DEVICES, help="this device's build alone")
    parser.add_argument("--only", action="append", help="the checks whose names start so")
    parser.add_argument("--jobs", type=int, default=5, help="games played (and files compiled) at once")
    parser.add_argument("--no-build", action="store_true", help="the builds of the last run")
    parser.add_argument("--cmake", help="the CMake to build with")
    parser.add_argument("--cmake-arg", action="append", default=[], help="passed on to CMake (-DSDL3_DIR=...)")
    parser.add_argument("--list", action="store_true", help="the checks' names")
    arguments = parser.parse_args()
    devices = arguments.device or list(DEVICES)
    wanted = [(device, name, check) for device in devices for name, check in checks(device)
        if not arguments.only or any(name.startswith(start) for start in arguments.only)]
    if arguments.list:
        for device, name, check in wanted:
            print(device, name)
        return 0
    if not arguments.game.exists():
        sys.exit(f"no ROM set at {arguments.game}: --game names it")
    started = time.monotonic()
    WORK.mkdir(parents=True, exist_ok=True)
    if not arguments.no_build:
        cmake = find_cmake(arguments.cmake)
        for device in dict.fromkeys(["pc", *devices]):    # (the computer's makes the pack)
            build(cmake, device, arguments.cmake_arg, arguments.jobs)
            print(f"{device}: built, {time.monotonic() - started:.0f} s", flush=True)
    executable = "OutRunners.exe" if os.name == "nt" else "OutRunners"
    maker = WORK / "pack"
    shutil.rmtree(maker, ignore_errors=True)
    shutil.copytree(WORK / "bin" / "pc", maker)
    if subprocess.run([str(maker / executable), "--prepare", "--game", str(arguments.game.resolve())], cwd=maker,
        stdout=subprocess.DEVNULL).returncode or not (maker / "outrunners.assets").exists():
        sys.exit("the assets pack could not be made")

    def play(entry):
        device, name, check = entry
        began = time.monotonic()
        try:
            check(Setup(device, WORK / "bin" / device, maker / "outrunners.assets"))
            problem = None
        except Wrong as wrong:
            problem = str(wrong)
        except (OSError, KeyError, IndexError, ValueError) as error:    # (the check's own, or an answer it cannot take)
            problem = f"{type(error).__name__}: {error}"
        return device, name, problem, time.monotonic() - began

    failed = 0
    wanted.sort(key=lambda entry: entry[1] != "records")    # (the longest first)
    try:
        with ThreadPoolExecutor(max_workers=max(1, arguments.jobs)) as players:
            for done in as_completed([players.submit(play, entry) for entry in wanted]):
                device, name, problem, seconds = done.result()
                failed += problem is not None
                print(f"{'WRONG' if problem else 'right'}  {device} {name} ({seconds:.0f} s)"
                    + (f": {problem}" if problem else ""), flush=True)
    finally:
        for process in Setup.playing:    # (those a check left when it found something wrong)
            if process.poll() is None:
                process.kill()
                process.wait()
    print(f"{len(wanted)} checks, {failed} wrong, {time.monotonic() - started:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
