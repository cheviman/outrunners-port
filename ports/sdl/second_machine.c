/**
 *    Name:        second_machine.c
 *    Description: the second copy of the console game, set up and run for the port (second_machine.h)
 *    Version:     0.1.1
 *    Created:     23-12-2026
 *    Modified:    24-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    It is set up as main.c sets the first machine up, on the same assets pack and with the first one's settings and
 *    course records, and keeps nothing: no file is written from here.
 */
#include "second_machine.h"

#include "game/assets.h"
#include "s32/program.h"
#include "s32/video.h"
#include "s32/workers.h"
#include "sound/output.h"

#include <string.h>

#define WHEEL_MOTOR 0x10    /* output port D: the cabinet's wheel motor (forces.c) */

static second_machine_hooks port;
static const int16_t *mix;
static size_t mix_frames;

/* Where its frames are drawn, and the sprite buffers that hold what they should there: the sprites of a frame are drawn
   before it, into one of two buffers, and the video and the GPU have buffers of their own (as main.c's
   on_sprites_due) */
static second_machine_place place;
static bool on_gpu;    /* the frames mixed there */
static s32_mix_place sprites_place = S32_MIX_HERE;
static bool cpu_sprites_whole[2] = { true, true }, gpu_sprites_whole[2];

static void on_sprites_due(bool erase, bool draw)
{
	static int shown;

	if (erase)
	{
		cpu_sprites_whole[shown] = true;    /* (the video erases its own always) */
		gpu_sprites_whole[shown] = sprites_place != S32_MIX_HERE;
	}
	if (draw)
	{
		if (sprites_place == S32_MIX_ELSEWHERE)
			cpu_sprites_whole[shown] = false;
		else if (sprites_place == S32_MIX_HERE)
			gpu_sprites_whole[shown] = false;
		shown ^= 1;
	}
	s32_video_sprites(erase, draw);
}

/* The frame about to be drawn goes to the side the port wants once both sprite buffers are whole there; until then
   both sides draw the sprites */
static void choose_place(void)
{
	const bool *const whole = place.gpu ? gpu_sprites_whole : cpu_sprites_whole;
	const s32_mix_place there = place.check ? S32_MIX_BOTH : S32_MIX_ELSEWHERE;

	if (on_gpu != place.gpu && (!place.sprites || (whole[0] && whole[1])))
		on_gpu = place.gpu;
	if (on_gpu != place.gpu)
		sprites_place = S32_MIX_BOTH;
	else
		sprites_place = on_gpu && place.sprites ? there : S32_MIX_HERE;
	s32_video_mix_place(on_gpu ? there : S32_MIX_HERE);
	s32_video_layers_elsewhere(on_gpu && place.layers);
	s32_video_sprites_place(sprites_place);
}

static void set_place(const second_machine_place *wanted)
{
	place = *wanted;
}

static bool for_gpu(void)
{
	return on_gpu;
}

static void on_frame_shown(void)
{
	if (!port.shown())
		return;
	choose_place();
	s32_video_draw_frame();
	port.drawn();
}

static void on_controls_update(void)
{
	port.controls();
	console_set_sides();    /* (before VBLANK's sprites, as the first machine's) */
}

static void on_frame_done(void)
{
	int32_t gains[SOUND_CATEGORIES];

	console_sound_gains(gains);
	sound_set_gains(gains);
	if (s32_board.time_passes)
		s32_board.time_passes(s32_board.cycles);
	sound_end_frame(s32_board.cycles);
	mix = sound_frame_mix(&mix_frames);
	port.over();
}

static void on_irq_changed(bool asserted)
{
	program_irq_line(asserted);
}

static void on_log(const char *message)
{
	(void)message;
}

static const char *start(const second_machine_start *with, const second_machine_hooks *hooks)
{
	const char *const problem = assets_load_pack(with->pack);

	if (problem)
		return problem;
	port = *hooks;
	s32_workers_start(with->workers);
	s32_board.irq_changed = on_irq_changed;
	s32_board.controls_update = on_controls_update;
	s32_board.log = on_log;
	s32_board.frame_timing = true;
	s32_board.program_at = data_byte_at;
	s32_init(NULL);
	s32_video_init_graphics(assets_graphics());
	s32_board.frame_shown = on_frame_shown;
	s32_board.sprites_due = on_sprites_due;
	game_sound_open();
	sound_join_sides(true);
	sound_set_categories(console_sample_category);
	console_attach();
	memcpy(s32_board.eeprom.data, with->eeprom, sizeof(s32_board.eeprom.data));
	memcpy(&s32_board.shared_ram[SECOND_BACKUP_RAM_START], with->backup_ram, SECOND_BACKUP_RAM_SIZE);
	program_reset();
	program_frame_done = on_frame_done;
	return NULL;
}

static void set_inputs(const s32_inputs *inputs)
{
	s32_board.input = *inputs;
}

static void set_settings(const console_window *settings)
{
	console_window_settings = *settings;
	/* its sounds with no music nor voices: the same songs and the same DJ, a moment apart, play in the first one */
	console_window_settings.music_volume = 0;
	console_window_settings.voice_volume = 0;
}

static const int16_t *sound(size_t *frames)
{
	*frames = mix_frames;
	return mix;
}

static bool wheel_motor(int seat)
{
	return (s32_board.outputs[seat][0] & WHEEL_MOTOR) != 0;
}

const second_machine *second_machine_open(void)
{
	static const second_machine functions = {
		.start = start, .run = program_run, .stop = program_stop, .set_inputs = set_inputs, .set_settings = set_settings,
		.frame = s32_video_frame, .sound = sound, .wheel_motor = wheel_motor,
		.set_place = set_place, .for_gpu = for_gpu, .mixing = s32_video_mixing, .sprite_ops = s32_video_sprite_ops,
		.sprite_ops_done = s32_video_sprite_ops_done,
		.tyres_sliding = console_tyres_sliding, .attract_mode = console_attract_mode, .link_on_road = console_link_on_road,
		.link_take_song = console_link_take_song,
		.car_back = console_car_back, .quit_game = console_quit_game, .side_map_shown = console_side_map_shown,
		.side_map_wanted = console_side_map_wanted, .link_start = console_link_start,
		.link_records = console_link_records, .link_take = console_link_take, .link_playing = console_link_playing,
		.link_end = console_link_end, .link_restart = console_link_restart
	};

	return &functions;
}
