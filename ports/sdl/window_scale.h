/**
 *    Name:        window_scale.h
 *    Description: a small window at the size the screen's scale asks for (Windows' 125 %, 200 %...): the first run's
 *                 and the package tools'
 *    Version:     0.1.0
 *    Created:     23-12-2026
 *    Modified:    23-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    SDL 3 tells Windows that the program minds the screen's scale by itself, where SDL 2 left Windows to stretch the
 *    window: a size in pixels is half as wide and high on a screen at 200 %. Elsewhere a window's size is the
 *    system's own units, or was never scaled: nothing to do.
 */
#ifndef ORUNNERS_WINDOW_SCALE_H
#define ORUNNERS_WINDOW_SCALE_H

#include "letters.h"

/* The window of 'width' x 'height' made larger by its screen's scale, what is drawn in it still in those units; the
   mouse's events need SDL_ConvertEventToRenderCoordinates */
static inline void scale_window(SDL_Window *window, SDL_Renderer *renderer, const letters *font, int width, int height)
{
#ifdef _WIN32
	const float scale = SDL_GetWindowDisplayScale(window);

	if (scale <= 1.0f)
		return;
	SDL_SetWindowSize(window, (int)((float)width * scale + 0.5f), (int)((float)height * scale + 0.5f));
	SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
	SDL_SetRenderLogicalPresentation(renderer, width, height, SDL_LOGICAL_PRESENTATION_LETTERBOX);
	SDL_SetTextureScaleMode(font->sheet, SDL_SCALEMODE_LINEAR);    /* (no whole number of times: even letters) */
#else
	(void)window, (void)renderer, (void)font, (void)width, (void)height;
#endif
}

#endif
