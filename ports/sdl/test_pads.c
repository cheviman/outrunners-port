/**
 *    Name:        test_pads.c
 *    Description: a check's game controllers, played from a file (ORUNNERS_FOUR_TEST): what several players do, with
 *                 no controllers at hand and none of the window's keys
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    A FRAME is a reading of the controllers: one a frame of the game, and of a pause's.
 *    The file is TEST_PADS in the environment, or on the Switch tests/pads.txt in the game's folder. A line each:
 *      pads N                      how many game controllers there are
 *      fast                        the frames without waiting for their time
 *      option NAME                 cpu-mixer, cpu-layers, cpu-sprites or gpu-check, as the game's own (the Switch has none)
 *      FRAME PAD press BUTTON      SDL's names (a, b, start, dpleft, rightshoulder...), for 6 frames
 *      FRAME PAD axis AXIS VALUE   leftx, righttrigger...: -32768 to 32767, till the next one
 *      FRAME PAD unplug
 *      FRAME 0 picture FILE        a .bmp of the window
 *      FRAME 0 end                 the game closed
 */
#include "test_pads.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PADS_MOST   8
#define EVENTS_MOST 512
#define PRESS_SPAN  6
#define OPTIONS_MOST 8

typedef struct
{
	uint64_t frame;
	int pad;            /* from 1 */
	char what[16], name[200];
	int value;
} pad_event;

static struct
{
	char options[OPTIONS_MOST][16];
	int option_count;
	SDL_JoystickID ids[PADS_MOST];
	SDL_Joystick *pads[PADS_MOST];
	pad_event events[EVENTS_MOST];
	int count;
	uint64_t frame;
	bool fast;
} test;

bool test_pads_option(const char *name)
{
	for (int option = 0; option < test.option_count; option++)
		if (strcmp(test.options[option], name) == 0)
			return true;
	return false;
}

bool test_pads_open(void)
{
	const char *path = SDL_getenv("TEST_PADS");
	char line[300];
	int pads = 0;
	FILE *input;

#ifdef __SWITCH__
	path = "sdmc:/switch/outrunners/tests/pads.txt";
#endif
	input = path ? fopen(path, "r") : NULL;
	if (!input)
		return false;
	while (fgets(line, sizeof(line), input) && test.count < EVENTS_MOST)
	{
		pad_event *const event = &test.events[test.count];
		unsigned long long frame;

		if (strncmp(line, "fast", 4) == 0)
			test.fast = true;
		if (sscanf(line, "option %15s", test.options[test.option_count]) == 1 && test.option_count < OPTIONS_MOST - 1)
		{
			test.option_count++;
			continue;
		}
		if (sscanf(line, "pads %d", &pads) == 1 || sscanf(line, "%llu %d %15s %199s %d", &frame, &event->pad, event->what,
			event->name, &event->value) < 3)
			continue;
		event->frame = frame;
		test.count++;
	}
	fclose(input);
	for (int pad = 0; pad < pads && pad < PADS_MOST; pad++)
	{
		SDL_VirtualJoystickDesc wanted;

		SDL_INIT_INTERFACE(&wanted);
		wanted.type = SDL_JOYSTICK_TYPE_GAMEPAD;
		wanted.naxes = SDL_GAMEPAD_AXIS_COUNT;
		wanted.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
		wanted.name = "Test pad";
		/* (the Switch's own controllers are SDL's 1 to 8, whatever numbers SDL gives the others) */
		while ((test.ids[pad] = SDL_AttachVirtualJoystick(&wanted)) != 0 && test.ids[pad] <= 8)
			SDL_DetachVirtualJoystick(test.ids[pad]);
		test.pads[pad] = SDL_OpenJoystick(test.ids[pad]);
		if (!test.pads[pad])
		{
			fprintf(stderr, "test pads: %s\n", SDL_GetError());
			continue;
		}
		SDL_SetJoystickVirtualAxis(test.pads[pad], SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
		SDL_SetJoystickVirtualAxis(test.pads[pad], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
	}
	return test.fast;
}

bool test_pads_takes(SDL_JoystickID which)
{
	bool any = false;

	for (int pad = 0; pad < PADS_MOST; pad++)
	{
		if (test.pads[pad] && test.ids[pad] == which)
			return true;
		any = any || test.ids[pad] != 0;
	}
	return !any;
}

bool test_pads_frame(void)
{
	const uint64_t frame = ++test.frame;
	bool ended = false;

	for (int index = 0; index < test.count; index++)
	{
		const pad_event *const event = &test.events[index];
		SDL_Joystick *const pad = event->pad >= 1 && event->pad <= PADS_MOST ? test.pads[event->pad - 1] : NULL;

		if (strcmp(event->what, "end") == 0 && frame >= event->frame)
			ended = true;
		if (!pad)
			continue;
		if (strcmp(event->what, "press") == 0 && (frame == event->frame || frame == event->frame + PRESS_SPAN))
			SDL_SetJoystickVirtualButton(pad, SDL_GetGamepadButtonFromString(event->name), frame == event->frame);
		if (strcmp(event->what, "axis") == 0 && frame == event->frame)
			SDL_SetJoystickVirtualAxis(pad, SDL_GetGamepadAxisFromString(event->name), (Sint16)event->value);
		if (strcmp(event->what, "unplug") == 0 && frame == event->frame)
		{
			SDL_DetachVirtualJoystick(test.ids[event->pad - 1]);
			SDL_CloseJoystick(pad);
			test.pads[event->pad - 1] = NULL;
		}
	}
	return ended;
}

void test_pads_picture(SDL_Renderer *renderer)
{
	for (int index = 0; index < test.count; index++)
		if (test.events[index].frame == test.frame && strcmp(test.events[index].what, "picture") == 0)
		{
			SDL_Surface *const picture = SDL_RenderReadPixels(renderer, NULL);

			if (!picture || !SDL_SaveBMP(picture, test.events[index].name))
				fprintf(stderr, "test pads: %s: %s\n", test.events[index].name, SDL_GetError());
			SDL_DestroySurface(picture);
		}
}
