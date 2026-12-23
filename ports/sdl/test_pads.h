/**
 *    Name:        test_pads.h
 *    Description: a check's game controllers, played from a file (ORUNNERS_FOUR_TEST)
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 */
#ifndef ORUNNERS_TEST_PADS_H
#define ORUNNERS_TEST_PADS_H

#include "port_sdl.h"

#include <stdbool.h>

/* Reads the file and plugs its game controllers in (SDL's virtual ones); true when it asks for its frames without
   waiting for their time */
bool test_pads_open(void);

/* Whether the file asks for an option of the game's ("option NAME") */
bool test_pads_option(const char *name);

/* Whether the game takes game controller 'which' (while the file's play, no other) */
bool test_pads_takes(SDL_JoystickID which);

/* Each frame, before SDL's events: what is due; true at the end of the file's frames */
bool test_pads_frame(void);

/* Before the window shows a frame: a picture of it where the file asks for one */
void test_pads_picture(SDL_Renderer *renderer);

#endif
