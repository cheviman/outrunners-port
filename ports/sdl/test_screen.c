/**
 *    Name:        test_screen.c
 *    Description: a check's screen, 60 Hz and any size, with a made-up Raspberry Pi 4 behind it (ORUNNERS_SCREEN_TEST)
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    The game runs with SDL's offscreen video on Mesa's own driver of the Raspberry Pi 4's GPU, over a device of
 *    tools/pi4's that draws nothing and takes the time the GPU would (tools/pi4/README.md). The device has the
 *    screen too: pi4_present, found among the program's libraries, so that nothing is linked for it.
 */
#define _GNU_SOURCE    /* (RTLD_DEFAULT) */
#include "test_screen.h"

#include <dlfcn.h>
#include <stdio.h>

void test_screen_size(int *width, int *height)
{
	const char *const asked = SDL_getenv("TEST_SCREEN");

	*width = 1920;
	*height = 1080;
	if (asked && sscanf(asked, "%dx%d", width, height) != 2)
		fprintf(stderr, "TEST_SCREEN: %s is no size\n", asked);
}

void test_screen_window(SDL_Window *window, bool full_screen)
{
	static int before = -1;
	int width, height;

	if (before == (int)full_screen)
		return;
	before = full_screen;
	test_screen_size(&width, &height);
	SDL_SetWindowSize(window, full_screen ? width : width * 2 / 3, full_screen ? height : height * 2 / 3);
}

void test_screen_present(SDL_Renderer *renderer, bool screen_paced, uint64_t frame, uint32_t left_out)
{
	static void (*present)(int paced, unsigned frame, unsigned left_out);
	static void (*flush)(void);
	static bool looked;

	if (!looked)
	{
		looked = true;
		*(void **)&present = dlsym(RTLD_DEFAULT, "pi4_present");
		*(void **)&flush = (void *)SDL_GL_GetProcAddress("glFlush");
		fprintf(stderr, "the screen: %s\n", present ? "tools/pi4's" : "none");
	}
	if (!present || !flush)
		return;
	SDL_FlushRenderer(renderer);
	flush();    /* (the last job to the GPU: a buffer that is no window's is not flushed as it is shown) */
	present(screen_paced, (unsigned)frame, left_out);
}

bool test_screen_quits(uint64_t frame)
{
	const char *const asked = SDL_getenv("TEST_QUIT");

	return asked && frame == SDL_strtoull(asked, NULL, 10);
}
