/**
 *    Name:        second_machine.h
 *    Description: a second copy of the console game in the same program: what the port calls of it
 *    Version:     0.1.1
 *    Created:     23-12-2026
 *    Modified:    24-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    The arcade's cabinet has two seats, and the game keeps everything of it in variables, one of each: two cabinets
 *    in one program are the game's libraries twice. The second copy's names stay inside it but for one,
 *    second_machine_open, which gives the functions the port uses of it: on the Switch its objects are joined into one
 *    whose other names are local (ports/switch/switch.cmake), in Windows' check build it is a library of its own
 *    (CMakeLists.txt, ORUNNERS_FOUR_TEST). It is run on a thread of its own by four_players.c.
 */
#ifndef ORUNNERS_SECOND_MACHINE_H
#define ORUNNERS_SECOND_MACHINE_H

#include "console.h"
#include "s32/machine.h"
#include "s32/video.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SECOND_BACKUP_RAM_START 0x1f00    /* what the game keeps of the sound board's RAM (main.c) */
#define SECOND_BACKUP_RAM_SIZE  0xfa

/* Where the port steps in, each frame of the second machine, on its thread */
typedef struct
{
	bool (*shown)(void);       /* its vertical blank: true to draw the frame, */
	void (*drawn)(void);       /* which is drawn; */
	void (*controls)(void);    /* its controls read; */
	void (*over)(void);        /* the frame over */
} second_machine_hooks;

/* What the first machine hands it as it starts */
typedef struct
{
	const char *pack;                                /* the assets pack's path */
	const uint16_t *eeprom;                          /* S32_EEPROM_WORDS: the settings */
	const uint8_t *backup_ram;                       /* SECOND_BACKUP_RAM_SIZE: the course records */
	int workers;                                     /* the video's threads beside its own */
} second_machine_start;

/* Where its screens are drawn and mixed: on the GPU by the port (gl_mixer.c), and its layers and sprites there too;
   'check' has its video draw them as well */
typedef struct
{
	bool gpu;
	bool layers;
	bool sprites;
	bool check;
} second_machine_place;

typedef struct
{
	/* set up, on its thread: NULL, or what went wrong; run until stop, called from the frame's end */
	const char *(*start)(const second_machine_start *with, const second_machine_hooks *hooks);
	void (*run)(void);
	void (*stop)(void);

	/* the frame's: the controls (of its own two seats), OPTIONS' settings, a screen's picture, the sound */
	void (*set_inputs)(const s32_inputs *inputs);
	void (*set_settings)(const console_window *settings);
	const uint32_t *(*frame)(int screen, int *width);
	const int16_t *(*sound)(size_t *frames);

	/* the GPU's: where its next frames are drawn (between two frames); whether the frame drawn is for the port to mix,
	   its mixing and its sprites (s32/video.h), which it reads before the machine goes on */
	void (*set_place)(const second_machine_place *place);
	bool (*for_gpu)(void);
	const s32_mixing *(*mixing)(int screen);
	const s32_sprite_ops *(*sprite_ops)(void);
	void (*sprite_ops_done)(void);
	bool (*wheel_motor)(int seat);

	/* console.h's of this copy */
	bool (*tyres_sliding)(int seat);
	bool (*attract_mode)(void);
	bool (*link_on_road)(void);
	void (*link_take_song)(uint8_t song, bool left_too);
	void (*car_back)(int seat);
	void (*quit_game)(void);
	bool (*side_map_shown)(void);
	void (*side_map_wanted)(bool wanted);
	void (*link_start)(int machine, int players, int seats);
	void (*link_records)(uint8_t records[CONSOLE_LINK_RECORDS]);
	void (*link_take)(const uint8_t records[CONSOLE_LINK_RECORDS]);
	bool (*link_playing)(void);
	void (*link_end)(void);
	void (*link_restart)(void);
} second_machine;

#if defined(_WIN32) && defined(ORUNNERS_SECOND_COPY)
__declspec(dllexport)
#endif
const second_machine *second_machine_open(void);

#endif
