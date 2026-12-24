# A Raspberry Pi 4 made up, for the pace

Whether OutRunners keeps 60 frames a second on a Raspberry Pi 4 near its limit, with no Raspberry Pi 4 (issue 86). Run
it before each release and after any change to what the GPU draws (`ports/sdl/gl_mixer.c`, `ports/sdl/gl_present.c`) or
to the pace (`ports/sdl/main.c`: `present`, `wait_for_frame`).

```
tools/pi4/build.sh
python3 tools/pi4/pi4_check.py build/bin/outrunners.assets
```

On Linux or in WSL; `build.sh` says what it needs and takes some minutes the first time. The check takes two or three:
ten runs of a minute, five at a time, each the title's menu, OPTIONS, its VIDEO page, FULL SCREEN off and on, the menu
again, ARCADE's car select and race, QUIT and the menu after it. It says a line for each scene and exits 1 when one is
not at 60.

## What is real and what is not

- The game is the release's code, with its scripts played at the game's own pace (`ORUNNERS_SCREEN_TEST`,
  `ports/sdl/test_screen.c`), and the driver is the Raspberry Pi 4's own, Mesa's v3d: the shaders are compiled as they
  are there, a frame is cut into the same jobs, and the game waits for the GPU where that driver has it wait.
- The GPU is `pi4.c`: it draws nothing and takes the time the pixels would, each one its shader's instructions, at 500
  MHz and 32 pixels a clock. The screen too: 60 Hz, three buffers, a frame at the first refresh after it is done.
- The time is a model's. `--scale` (1.2) is set by the one thing known of a real one: with it 2.0.6 does what its
  player saw at 1080p with CRT, a race at 60 and the menus at 55 to 58, and 60 in both with SHARP. So a run at 60 is not
  a promise of 60 on a real one; one that is not is a warning, and "the GPU" (ms a frame, of 16.67) says how far each
  scene is from the limit. The check wants a tenth to spare.
- One frame late in a scene passes, and is shown: this computer has one now and then, at no place in particular (run it
  again to know). A fault of one late frame in a scene, always the same, would pass with it.
- The instructions a pixel runs of the long shaders, which have ways it does not take, are in `pi4_check.py`
  (`SHADER_RUNS`) by the shader's size. One changed by more than a twelfth counts whole: look at it again there.

## To see it fail

2.0.6's drawing in today's game:

```
mkdir -p build/2.0.6
for file in gl_mixer.c gl_present.c gl_functions.h; do git show v2.0.6:ports/sdl/$file > build/2.0.6/$file; done
tools/pi4/build.sh 2.0.6 build/2.0.6
python3 tools/pi4/pi4_check.py build/bin/outrunners.assets --game 2.0.6 --pixels crt --sizes 1920x1080
```

The same menu is at 57 or 58 as the game starts, at "60" after FULL SCREEN off and on (the clock has the pace: the
game plays 60 and the screen shows some 50 of them), and at 58 again after a race.
