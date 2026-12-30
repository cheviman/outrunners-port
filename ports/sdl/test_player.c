/**
 *    Name:        test_player.c
 *    Description: a check's player (ORUNNERS_PLAYER_TEST, tools/check_player.py): the game played from another program,
 *                 which presses the game controllers', the keyboard's and the touch screen's controls and is told what
 *                 the screen says and what the game keeps
 *    Version:     0.1.1
 *    Created:     23-12-2026
 *    Modified:    30-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    It takes test_pads.c's place (test_pads.h). The game reads commands on its standard input, a line each, at a
 *    reading of the controls (one a frame of the game, and of a pause's), and does nothing else until 'run':
 *      plug PAD                    game controller PAD (1 to 8) plugged in
 *      unplug PAD
 *      press PAD BUTTON            SDL's names (a, b, start, dpleft, rightshoulder...); held until 'release'
 *      release PAD BUTTON
 *      axis PAD AXIS VALUE         leftx, righttrigger...: -32768 to 32767
 *      keydown KEY, keyup KEY      SDL's names of the keys ("Return", "Left"), their spaces as '_'
 *      finger ID WHAT X Y          down, move, up or cancel; X and Y 0 to 1 of the window
 *      drive 0|1                   the left seat's race driven: the gas and the wheel of controller 1
 *      quit                        the window closed
 *      background                  the system takes the game to the background, as SDL tells it on Android and iOS
 *      size WIDTH HEIGHT           the window's, a device's screen (160 pixels to an inch: 640 high, a tablet's)
 *      picture FILE                the next frame shown, a .bmp
 *      run N                       N readings of the controls, and then the answer: a line of JSON (tell)
 *    The end of the input ends the game, as closing its window does. The frames do not wait for their time.
 */
#include "test_pads.h"

#include <SDL3/SDL_system.h>

#include "console.h"
#include "console_draw.h"
#include "controls.h"
#include "game.h"
#include "s32/machine.h"
#include "s32/program.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PADS_MOST       8
#define TEXTS_MOST      96
#define BOOKKEEPING     0x1f00    /* what the window port keeps of the sound board's RAM (main.c's BACKUP_RAM_START) */
#define BOOKKEEPING_SIZE 0xfa

typedef struct
{
	int x, y, scale;
	unsigned colour;
	char text[48];
} seen_text;

static struct
{
	SDL_JoystickID ids[PADS_MOST];
	SDL_Joystick *pads[PADS_MOST];
	int left;                       /* the readings still to go before the next command */
	bool asked;                     /* a 'run' to answer */
	bool driving;
	bool sized;
	char picture[300];
	seen_text texts[2][TEXTS_MOST]; /* the frame's being drawn, and the last whole one's */
	int counts[2];
	uint64_t frames[2];
} test;

/* ---- what the screen says: every text the console draws (console/draw.c) ---- */

static void text_seen(int x, int y, int scale, uint16_t colour, const char *text)
{
	const uint64_t frame = program_frames();
	seen_text *seen;

	/* (a page's texts are drawn in one frame; the pause's and the network's wait's after it, their heading first) */
	if (frame != test.frames[0] || strcmp(text, "PAUSE") == 0 || strcmp(text, "WAIT") == 0)
	{
		if (test.counts[0])
		{
			memcpy(test.texts[1], test.texts[0], sizeof(test.texts[0]));
			test.counts[1] = test.counts[0];
			test.frames[1] = test.frames[0];
		}
		test.counts[0] = 0;
		test.frames[0] = frame;
	}
	if (test.counts[0] == TEXTS_MOST)
		return;
	seen = &test.texts[0][test.counts[0]++];
	seen->x = x;
	seen->y = y;
	seen->scale = scale;
	seen->colour = colour;
	snprintf(seen->text, sizeof(seen->text), "%s", text);
}

/* ---- the answer ---- */

static void tell_text(const char *text)
{
	putchar('"');
	for (; *text; text++)
	{
		if (*text == '"' || *text == '\\')
			putchar('\\');
		putchar((unsigned char)*text < 0x20 ? '?' : *text);
	}
	putchar('"');
}

static void tell_bytes(const char *name, const uint8_t *bytes, size_t size)
{
	printf(",\"%s\":\"", name);
	for (size_t at = 0; at < size; at++)
		printf("%02x", bytes[at]);
	putchar('"');
}

static void tell(void)
{
	const console_window *const kept = &console_window_settings;
	int count = 0, width = 0, height = 0;
	SDL_Window **windows = SDL_GetWindows(&count);
	SDL_Window *const window = count ? windows[0] : NULL;

	SDL_free(windows);
	if (window)
		SDL_GetWindowSize(window, &width, &height);
	printf("{\"frame\":%" PRIu64 ",\"mode\":[%d,%d],\"step\":[%d,%d],\"window\":[%d,%d],\"full\":%d", program_frames(),
		SCREEN(SCREEN_1)->game_mode, SCREEN(SCREEN_2)->game_mode, SCREEN(SCREEN_1)->game_step, SCREEN(SCREEN_2)->game_step,
		width, height, window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) ? 1 : 0);
	printf(",\"cars\":[%d,%d]", RACE(RACE_1)->state.car_choice_and_model & 0xFFu,
		RACE(RACE_2)->state.car_choice_and_model & 0xFFu);    /* (0: none chosen) */
	printf(",\"can_pause\":%d,\"speed\":%d,\"sound\":[%d,%d]", console_can_pause(), RACE(RACE_1)->state.speed,
		s32_board.shared_ram[0], s32_board.shared_ram[1]);
	printf(",\"settings\":{\"window_scale\":%d,\"full_screen\":%d,\"pixels\":%d,\"wide\":%d,\"vsync\":%d,\"two_players\":%d,"
		"\"volume\":%d,\"music_volume\":%d,\"effects_volume\":%d,\"voice_volume\":%d,\"all_songs\":%d,\"both_radios\":%d,"
		"\"room_code\":%d,\"fps\":%d,\"dead_zone\":%d,\"sensitivity\":%d,\"wheel_rotation\":%d,\"steering_speed\":%d,"
		"\"centring\":%d,\"vibration\":%d,\"tyre_slip\":%d,\"phone_vibration\":%d,\"name\":", kept->window_scale,
		kept->full_screen, kept->pixels, kept->wide, kept->vsync, kept->vertical, kept->volume, kept->music_volume,
		kept->effects_volume, kept->voice_volume, kept->all_songs, kept->both_radios, kept->room_code, kept->fps,
		kept->dead_zone, kept->sensitivity, kept->wheel_rotation, kept->steering_speed, kept->centring, kept->vibration,
		kept->tyre_slip, kept->phone_vibration);
	tell_text(kept->name);
	printf("},\"controls\":[");
	for (int player = 0; player < CONTROL_PLAYERS; player++)
		for (int control = 0; control < CONTROLS; control++)
		{
			const control_binding *const binding = &control_bindings[player][control];

			printf("%s[%d,%d,%d,%d,%d]", player || control ? "," : "", binding->keys[0], binding->keys[1],
				binding->buttons[0], binding->buttons[1], binding->buttons[2]);
		}
	putchar(']');
	tell_bytes("eeprom", (const uint8_t *)s32_board.eeprom.data, S32_EEPROM_WORDS * 2);
	tell_bytes("bookkeeping", &s32_board.shared_ram[BOOKKEEPING], BOOKKEEPING_SIZE);
	{
		/* the last whole frame's texts (the pause's are whole here); none once they are some frames old (the pages are
		   drawn every other one) */
		const uint64_t frame = program_frames();
		const int whole = test.frames[0] < frame || frame - test.frames[1] > 4
			|| (test.counts[0] && strcmp(test.texts[0][0].text, "PAUSE") == 0) ? 0 : 1;

		printf(",\"texts\":[");
		if (frame - test.frames[whole] <= 4)
			for (int index = 0; index < test.counts[whole]; index++)
			{
				const seen_text *const seen = &test.texts[whole][index];

				printf("%s[%d,%d,%d,%u,", index ? "," : "", seen->x, seen->y, seen->scale, seen->colour);
				tell_text(seen->text);
				putchar(']');
			}
		printf("]}\n");
	}
	fflush(stdout);
}

/* ---- the commands ---- */

static void plug(int pad)
{
	SDL_VirtualJoystickDesc wanted;

	if (test.pads[pad])
		return;
	SDL_INIT_INTERFACE(&wanted);
	wanted.type = SDL_JOYSTICK_TYPE_GAMEPAD;
	wanted.naxes = SDL_GAMEPAD_AXIS_COUNT;
	wanted.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
	wanted.name = "Test pad";
	test.ids[pad] = SDL_AttachVirtualJoystick(&wanted);
	test.pads[pad] = SDL_OpenJoystick(test.ids[pad]);
	if (!test.pads[pad])
	{
		fprintf(stderr, "test player: %s\n", SDL_GetError());
		return;
	}
	SDL_SetJoystickVirtualAxis(test.pads[pad], SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
	SDL_SetJoystickVirtualAxis(test.pads[pad], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
}

static void unplug(int pad)
{
	if (!test.pads[pad])
		return;
	SDL_DetachVirtualJoystick(test.ids[pad]);
	SDL_CloseJoystick(test.pads[pad]);
	test.pads[pad] = NULL;
	test.ids[pad] = 0;
}

/* A key as SDL has it down: its state, which has no way in but its own table, and its event */
static void key(char *name, bool down)
{
	SDL_Scancode code;
	SDL_Event event;

	for (char *letter = name; *letter; letter++)
		if (*letter == '_')
			*letter = ' ';
	code = SDL_GetScancodeFromName(name);
	if (code == SDL_SCANCODE_UNKNOWN)
	{
		fprintf(stderr, "test player: no key %s\n", name);
		return;
	}
	((bool *)SDL_GetKeyboardState(NULL))[code] = down;
	SDL_zero(event);
	event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
	event.key.scancode = code;
	event.key.key = SDL_GetKeyFromScancode(code, SDL_KMOD_NONE, false);
	event.key.down = down;
	SDL_PushEvent(&event);
}

static void finger(int id, const char *what, float x, float y)
{
	SDL_Event event;

	SDL_zero(event);
	event.type = strcmp(what, "down") == 0 ? SDL_EVENT_FINGER_DOWN : strcmp(what, "move") == 0 ? SDL_EVENT_FINGER_MOTION
		: strcmp(what, "cancel") == 0 ? SDL_EVENT_FINGER_CANCELED : SDL_EVENT_FINGER_UP;
	event.tfinger.touchID = 1;
	event.tfinger.fingerID = (SDL_FingerID)id;
	event.tfinger.x = x;
	event.tfinger.y = y;
	event.tfinger.pressure = 1.0f;
	SDL_PushEvent(&event);
}

/* A command; true at 'run' */
static bool command(char *line)
{
	char name[300];
	int pad = 0, value = 0;
	float x = 0.0f, y = 0.0f;
	const bool has_pad = sscanf(line, "%*s %d", &pad) == 1 && pad >= 1 && pad <= PADS_MOST;

	if (sscanf(line, "run %d", &value) == 1)
	{
		test.left = value > 0 ? value : 1;
		test.asked = true;
		return true;
	}
	if (strncmp(line, "quit", 4) == 0)
	{
		SDL_Event event;

		SDL_zero(event);
		event.type = SDL_EVENT_QUIT;
		SDL_PushEvent(&event);
	}
	else if (strncmp(line, "background", 10) == 0)
		SDL_OnApplicationWillEnterBackground();
	else if (strncmp(line, "plug", 4) == 0 && has_pad)
		plug(pad - 1);
	else if (strncmp(line, "unplug", 6) == 0 && has_pad)
		unplug(pad - 1);
	else if (sscanf(line, "press %d %299s", &pad, name) == 2 && has_pad && test.pads[pad - 1])
		SDL_SetJoystickVirtualButton(test.pads[pad - 1], SDL_GetGamepadButtonFromString(name), true);
	else if (sscanf(line, "release %d %299s", &pad, name) == 2 && has_pad && test.pads[pad - 1])
		SDL_SetJoystickVirtualButton(test.pads[pad - 1], SDL_GetGamepadButtonFromString(name), false);
	else if (sscanf(line, "axis %d %299s %d", &pad, name, &value) == 3 && has_pad && test.pads[pad - 1])
		SDL_SetJoystickVirtualAxis(test.pads[pad - 1], SDL_GetGamepadAxisFromString(name), (Sint16)value);
	else if (sscanf(line, "keydown %299s", name) == 1)
		key(name, true);
	else if (sscanf(line, "keyup %299s", name) == 1)
		key(name, false);
	else if (sscanf(line, "finger %d %299s %f %f", &value, name, &x, &y) == 4)
		finger(value, name, x, y);
	else if (sscanf(line, "drive %d", &value) == 1)
	{
		test.driving = value != 0;
		if (test.pads[0])
		{
			SDL_SetJoystickVirtualAxis(test.pads[0], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, test.driving ? 32767 : -32768);
			SDL_SetJoystickVirtualAxis(test.pads[0], SDL_GAMEPAD_AXIS_LEFTX, 0);
		}
	}
	else if (sscanf(line, "size %d %d", &pad, &value) == 2)
	{
		int count = 0;
		SDL_Window **windows = SDL_GetWindows(&count);

		if (count > 0)
			SDL_SetWindowSize(windows[0], pad, value);
		SDL_free(windows);
	}
	else if (sscanf(line, "picture %299[^\r\n]", name) == 1)
		snprintf(test.picture, sizeof(test.picture), "%s", name);
	else
		fprintf(stderr, "test player: %s", line);
	return false;
}

/* ---- test_pads.h ---- */

bool test_pads_option(const char *name)
{
	return strcmp(name, "cpu-mixer") == 0;
}

bool test_pads_open(void)
{
	console_text_seen = text_seen;
	setvbuf(stdout, NULL, _IOFBF, 1 << 16);
	return true;
}

bool test_pads_takes(SDL_JoystickID which)
{
	for (int pad = 0; pad < PADS_MOST; pad++)
		if (test.pads[pad] && test.ids[pad] == which)
			return true;
	return false;    /* (this computer's own are left out, with none of the check's too) */
}

bool test_pads_frame(void)
{
	char line[400];

#ifdef ORUNNERS_HANDHELD
	if (!test.sized)
	{
		/* (a device's window here is 1280 x 720, main.c's: a quarter of it is drawn in a quarter of the time) */
		int count = 0;
		SDL_Window **windows = SDL_GetWindows(&count);

		test.sized = count > 0 && SDL_SetWindowSize(windows[0], 640, 360);
		SDL_free(windows);
	}
#endif
	if (test.driving && test.pads[0])
		/* (the wheel back to the middle of the road; the port's stick turns it from its dead zone's edge) */
		SDL_SetJoystickVirtualAxis(test.pads[0], SDL_GAMEPAD_AXIS_LEFTX,
			(Sint16)SDL_clamp((console_test_autopilot() - 0x80) * 32767 / 0x70, -32767, 32767));
	if (test.left > 0 && --test.left > 0)
		return false;
	if (test.asked)
		tell();
	test.asked = false;
	while (fgets(line, sizeof(line), stdin))
		if (command(line))
			return false;
	return true;
}

void test_pads_picture(SDL_Renderer *renderer)
{
	SDL_Surface *picture;

	if (!test.picture[0])
		return;
	picture = SDL_RenderReadPixels(renderer, NULL);
	if (!picture || !SDL_SaveBMP(picture, test.picture))
		fprintf(stderr, "test player: %s: %s\n", test.picture, SDL_GetError());
	SDL_DestroySurface(picture);
	test.picture[0] = '\0';
}
