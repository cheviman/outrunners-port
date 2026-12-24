/**
 *    Name:        test_screen.h
 *    Description: a check's screen, 60 Hz and any size, with a made-up Raspberry Pi 4 behind it (ORUNNERS_SCREEN_TEST)
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 */
#ifndef ORUNNERS_TEST_SCREEN_H
#define ORUNNERS_TEST_SCREEN_H

#include "port_sdl.h"

#include <stdbool.h>
#include <stdint.h>

#define TEST_SCREEN_HZ 60.0f

/* The screen's size, TEST_SCREEN in the environment ("1920x1080", its own where it is not there) */
void test_screen_size(int *width, int *height);

/* Each frame, before it: FULL SCREEN as OPTIONS > VIDEO has it, the window the whole screen or two thirds of it */
void test_screen_window(SDL_Window *window, bool full_screen);

/* A frame handed to the screen: back when a real one would be, with the GPU's time and its buffers (tools/pi4/pi4.c).
   'screen_paced', whose pace the game has: the screen's or the clock's; 'left_out', its frames not shown so far */
void test_screen_present(SDL_Renderer *renderer, bool screen_paced, uint64_t frame, uint32_t left_out);

/* Whether the game ends in this frame, as the pause's QUIT ends it (TEST_QUIT in the environment, the frame's number):
   back to the title's menu from a race */
bool test_screen_quits(uint64_t frame);

#endif
