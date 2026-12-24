/**
 *    Name:        four_players.c
 *    Description: three or four players on one device: the second machine (second_machine.h) run beside the first one,
 *                 frame by frame, and linked with it in memory
 *    Version:     0.1.1
 *    Created:     23-12-2026
 *    Modified:    24-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    The second machine has a thread, made when the page of who plays opens (menu.c): it takes its assets out of the
 *    pack and goes through its start, its frames neither drawn nor waited for, to its title, and stops there until a
 *    race of three or four. In the race both go frame by frame: each draws its two screens, with the video's threads
 *    of its own beside it, the first one waits for the second's and shows the four, reads all the controls and hands
 *    the second one its two seats'; at the frame's end, with both stopped, each one's race records go to the other
 *    (console_link_take), one frame old for both always. The race over in both, the second one stops at its frame's
 *    end until the next: with one or two players nothing of it runs.
 */
#include "four_players.h"

#include "port_sdl.h"
#include "s32/program.h"

#include <stdio.h>
#include <string.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#define SECOND_WORKERS      2            /* the video's threads beside the second machine's own */
#define SECOND_STACK        (1u << 20)
#define SPARE_SAMPLES       2048         /* the second machine's sound not yet mixed */
#ifdef __SWITCH__
#define SECOND_CORE         1            /* (the first one's is 0; 3 is the system's) */
#define PRIORITY_RACING     0x2C         /* the first machine's and the video's threads' */
#define PRIORITY_STARTING   0x30         /* under them: its start takes nothing from the menu's frames */
#endif

typedef enum { SECOND_NONE, SECOND_STARTING, SECOND_READY, SECOND_RACING, SECOND_FAILED } second_state;

static struct
{
	char pack[1200];
	const second_machine *second;
	SDL_Thread *thread;
	SDL_Semaphore *go, *drawn, *inputs, *over;    /* its next frame; its screens drawn; its controls; its frame over */
	SDL_Semaphore *taken;                         /* its screens mixed by the port on the GPU */
	SDL_AtomicInt state;                          /* second_state: the thread's until SECOND_READY, then the port's */
	SDL_AtomicInt closing;
	uint16_t eeprom[S32_EEPROM_WORDS];
	uint8_t backup_ram[SECOND_BACKUP_RAM_SIZE];
	int players;
	bool stepping;                                /* this frame of the first machine's has one of the second's */
	bool held;                                    /* its thread waits for the port to take its screens (taken) */
	bool again;                                   /* RESTART: the race again once it is over in both */
	int16_t spare[SPARE_SAMPLES * 2];
	size_t spare_count;
	/* the pace log's (main.c), in the performance counter's: the first machine's waits for the second's screens and for
	   its frame, and the second's own time in its video and in all its frame */
	Uint64 screens_wait, frame_wait, video_time, frame_time, video_start, frame_start;
} four;

static second_state state(void)
{
	return (second_state)SDL_GetAtomicInt(&four.state);
}

/* ---- the second machine's thread ---- */

static bool on_shown(void)
{
	four.video_start = SDL_GetPerformanceCounter();
	return state() == SECOND_RACING;    /* (its start is not seen) */
}

static void on_drawn(void)
{
	const bool held = four.second->for_gpu();

	four.video_time += SDL_GetPerformanceCounter() - four.video_start;
	four.held = held;
	SDL_SignalSemaphore(four.drawn);
	if (held)
		SDL_WaitSemaphore(four.taken);
}

static void on_controls(void)
{
	if (state() == SECOND_RACING)
		SDL_WaitSemaphore(four.inputs);
}

static void on_over(void)
{
	if (state() == SECOND_STARTING)
	{
		if (SDL_GetAtomicInt(&four.closing))
		{
			four.second->stop();
			return;
		}
		if (!four.second->attract_mode())
			return;
#ifdef __SWITCH__
		svcSetThreadPriority(CUR_THREAD_HANDLE, PRIORITY_RACING);
#endif
		SDL_SetAtomicInt(&four.state, SECOND_READY);
	}
	else
	{
		four.frame_time += SDL_GetPerformanceCounter() - four.frame_start;
		SDL_SignalSemaphore(four.over);
	}
	SDL_WaitSemaphore(four.go);
	four.frame_start = SDL_GetPerformanceCounter();
	if (SDL_GetAtomicInt(&four.closing))
		four.second->stop();
}

static int SDLCALL run_second(void *unused)
{
	static const second_machine_hooks hooks = { on_shown, on_drawn, on_controls, on_over };
	const second_machine_start with = { four.pack, four.eeprom, four.backup_ram, SECOND_WORKERS };
	const Uint64 started = SDL_GetTicks();
	const char *problem;

	(void)unused;
#ifdef __SWITCH__
	svcSetThreadCoreMask(CUR_THREAD_HANDLE, SECOND_CORE, 1u << SECOND_CORE);
	svcSetThreadPriority(CUR_THREAD_HANDLE, PRIORITY_STARTING);
#endif
	problem = four.second->start(&with, &hooks);
	if (problem)
	{
		fprintf(stderr, "four players: %s: %s\n", four.pack, problem);
		SDL_SetAtomicInt(&four.state, SECOND_FAILED);
		return 1;
	}
	fprintf(stderr, "four players: the second machine's assets in %u ms\n", (unsigned)(SDL_GetTicks() - started));
	four.second->run();
	return 0;
}

/* ---- the first machine's ---- */

void four_players_pack(const char *path)
{
	snprintf(four.pack, sizeof(four.pack), "%s", path);
}

bool four_players_on(void)
{
	return state() == SECOND_RACING;
}

int four_players_count(void)
{
	return four.players;
}

const second_machine *four_players_second(void)
{
	return four.second;
}

/* The second machine started, once: its settings and course records the first one's as they are now (the race's own
   settings are the first machine's, which its records carry) */
static void start_second(void)
{
	SDL_PropertiesID properties;

	four.second = second_machine_open();
	memcpy(four.eeprom, s32_board.eeprom.data, sizeof(four.eeprom));
	memcpy(four.backup_ram, &s32_board.shared_ram[SECOND_BACKUP_RAM_START], sizeof(four.backup_ram));
	four.go = SDL_CreateSemaphore(0);
	four.drawn = SDL_CreateSemaphore(0);
	four.taken = SDL_CreateSemaphore(0);
	four.inputs = SDL_CreateSemaphore(0);
	four.over = SDL_CreateSemaphore(0);
	SDL_SetAtomicInt(&four.state, SECOND_STARTING);
	properties = SDL_CreateProperties();
	SDL_SetPointerProperty(properties, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)run_second);
	SDL_SetStringProperty(properties, SDL_PROP_THREAD_CREATE_NAME_STRING, "second machine");
	SDL_SetNumberProperty(properties, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, SECOND_STACK);
	four.thread = SDL_CreateThreadWithProperties(properties);
	SDL_DestroyProperties(properties);
	if (!four.thread)
	{
		fprintf(stderr, "four players: no thread for the second machine: %s\n", SDL_GetError());
		SDL_SetAtomicInt(&four.state, SECOND_FAILED);
	}
}

static void waited(SDL_Semaphore *semaphore, Uint64 *time)
{
	const Uint64 start = SDL_GetPerformanceCounter();

	SDL_WaitSemaphore(semaphore);
	*time += SDL_GetPerformanceCounter() - start;
}

void four_players_drawn(void)
{
	if (four.stepping)
		waited(four.drawn, &four.screens_wait);
}

void four_players_place(const second_machine_place *place)
{
	if (state() == SECOND_RACING)
		four.second->set_place(place);
}

void four_players_taken(void)
{
	if (!four.stepping || !four.held)
		return;
	four.held = false;
	SDL_SignalSemaphore(four.taken);
}

void four_players_log_pace(int frames)
{
	const double each = 1000.0 / (double)SDL_GetPerformanceFrequency() / frames;

	/* (read between the frames: the second machine waits) */
	if (four.stepping)
		fprintf(stderr, "  the second machine's frame %.1f ms (its video %.1f); waited for its screens %.1f, for its end %.1f\n",
			(double)four.frame_time * each, (double)four.video_time * each, (double)four.screens_wait * each,
			(double)four.frame_wait * each);
	four.frame_time = four.video_time = four.screens_wait = four.frame_wait = 0;
}

void four_players_inputs(const s32_inputs *inputs, const console_window *settings)
{
	if (!four.stepping)
		return;
	four.second->set_inputs(inputs);
	four.second->set_settings(settings);
	SDL_SignalSemaphore(four.inputs);
}

void four_players_frame_over(void)
{
	size_t frames = 0;
	const int16_t *mix;

	if (!four.stepping)
		return;
	waited(four.over, &four.frame_wait);
	mix = four.second->sound(&frames);
	if (four.spare_count + frames > SPARE_SAMPLES)
		four.spare_count = 0;
	if (mix && frames <= SPARE_SAMPLES)
	{
		memcpy(four.spare + four.spare_count * 2, mix, frames * 2 * sizeof(int16_t));
		four.spare_count += frames;
	}
}

void four_players_add_sound(int16_t *mix, size_t frames)
{
	/* (a frame's samples are one more or one fewer by where each machine's time is: what is over stays for the next) */
	const size_t count = frames < four.spare_count ? frames : four.spare_count;

	for (size_t index = 0; index < count * 2; index++)
	{
		const int value = mix[index] + four.spare[index];

		mix[index] = (int16_t)(value > 32767 ? 32767 : (value < -32768 ? -32768 : value));
	}
	four.spare_count -= count;
	memmove(four.spare, four.spare + count * 2, four.spare_count * 2 * sizeof(int16_t));
}

static void start_race(void)
{
	const int seats = four.players - 2;

	four.second->set_settings(&console_window_settings);
	four.second->side_map_wanted(seats == 1);    /* (three players: the fourth screen the third one's route map) */
	console_link_start(1, four.players, 2);
	four.second->link_start(2, four.players, seats);
	four.again = false;
}

void four_players_link(void)
{
	uint8_t first[CONSOLE_LINK_RECORDS], second[CONSOLE_LINK_RECORDS];

	if (console_players_open() && state() == SECOND_NONE)
		start_second();
	console_players_ready(state() == SECOND_READY, state() == SECOND_FAILED);
	if (state() == SECOND_READY)
	{
		const int players = console_players_start();

		if (players < 3)
			return;
		four.players = players;
		four.spare_count = 0;
		start_race();
		SDL_SetAtomicInt(&four.state, SECOND_RACING);
		return;
	}
	if (!four.stepping)
		return;
	if (console_link_left())
		four.second->quit_game();    /* (player 1 back to the title from the car select) */
	console_link_records(first);
	four.second->link_records(second);
	console_link_take(second);
	four.second->link_take(first);
	console_link_take_song(console_link_song(), false);
	four.second->link_take_song(console_link_song(), true);
	if (console_link_playing() || four.second->link_playing())
		return;
	if (four.again)
	{
		start_race();
		return;
	}
	console_link_end();
	four.second->link_end();
	SDL_SetAtomicInt(&four.state, SECOND_READY);
}

void four_players_next_frame(void)
{
	four.stepping = state() == SECOND_RACING;
	if (four.stepping)
		SDL_SignalSemaphore(four.go);
}

bool four_players_can_pause(void)
{
	bool first, second;

	if (!four_players_on())
		return console_can_pause();
	first = console_link_on_road();
	second = four.second->link_on_road();
	/* (a machine whose race is over does not hold the other's pause off) */
	return (first && (second || !four.second->link_playing())) || (second && !console_link_playing());
}

void four_players_car_back(int seat)
{
	if (four_players_on())
		four.second->car_back(seat);
}

void four_players_quit(void)
{
	console_quit_game();
	if (four_players_on())
		four.second->quit_game();
}

void four_players_restart(void)
{
	if (!four_players_on())
	{
		console_restart_game();
		return;
	}
	four.again = true;
	console_link_restart();
	four.second->link_restart();
}

void four_players_close(void)
{
	if (!four.thread)
		return;
	SDL_SetAtomicInt(&four.closing, 1);
	SDL_SignalSemaphore(four.go);
	SDL_SignalSemaphore(four.taken);
	SDL_SignalSemaphore(four.inputs);
	SDL_WaitThread(four.thread, NULL);
	four.thread = NULL;
}
