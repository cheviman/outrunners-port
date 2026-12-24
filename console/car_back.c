/**
 *    Name:        car_back.c
 *    Description: BACK on the car select: a car chosen let go again, and player 1's way back to the title
 *    Version:     0.1.0
 *    Created:     24-12-2026
 *    Modified:    24-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 *    The arcade's car select has no way back: a car confirmed stays (issue 91). Here each player's BACK lets go of
 *    their own car, choosing its transmission or waiting for the others, and they choose again with the time they
 *    had left (the countdown never gains any); player 1's, choosing and with no other player's car chosen, ends the
 *    game as the pause's QUIT GAME does. Called by car_select_run (console.c) on the car select's object.
 */
#include "console.h"
#include "console_internal.h"

#include "game.h"

#define SEATS            2
#define RACERS           8        /* the race's players at the most (game->race_copies) */
#define CHOOSING_CAR     4u       /* the car select's states: the car, */
#define CHOOSING_GEARS   5u       /* its transmission, */
#define WAITING_READY    8u       /* and ready, waiting for the other players */
#define TURNED           2u       /* choice_turn: the turntable stopped at the car chosen */
#define TURN_DELAY       0x0F     /* turn_delay as a turn of the table leaves it */
#define CAR_LIT          2u       /* turntable_car's state once chosen, its palette PICKED_PALETTE on */
#define PICKED_PALETTE   4u
#define ATTENDANT_LOOKS  1u       /* car_attendant's states: standing (walks to a car not in front of it), */
#define ATTENDANT_WALKS  2u       /* and walking (stands once there) */
#define COUPLE_LAYER     0xEFu    /* driver_couple's depth layer */
#define LEAST_TIME       30       /* a second of the countdown at least to choose again in */
#define WITHDRAWN_FRAMES 3        /* what a player is not ready for before their car is let go (withdraw) */

static struct
{
	uint8_t pressed;                 /* the seats (bit 0 the left) whose BACK was pressed */
	bool left;                       /* player 1's went back to the title (console_link_left) */
	uint16_t given[SEATS];           /* the time the game gave with the car, for its transmission */
	uint8_t withdrawn[SEATS];        /* frames left of a withdrawal */
	uint8_t shown[SEATS][RACERS];    /* the players' choices the seat's flags show */
} back;

void console_car_back(int seat)
{
	back.pressed |= (uint8_t)(1u << seat);
}

bool console_link_left(void)
{
	const bool left = back.left;

	back.left = false;
	return left;
}

void console_car_back_forget(void)
{
	back.pressed &= (uint8_t)~(1u << screen->index);
}

/* Whether any other player of the race has chosen a car, or (ready) every one of them is ready to race */
static bool others_chose(void)
{
	const struct race *const race = host_of(screen)->host_record;

	for (int racer = 0; racer < race->racer_count; racer++)
		if (race->race_order[racer] != screen->player && RACE_CAR_CHOICE(&game->race_copies[race->race_order[racer]]) != 0u)
			return true;
	return false;
}

static bool others_ready(void)
{
	const struct race *const race = host_of(screen)->host_record;

	for (int racer = 0; racer < race->racer_count; racer++)
		if (race->race_order[racer] != screen->player && game->race_copies[race->race_order[racer]].state.ready == 0u)
			return false;
	return true;
}

/* The screen's objects of that code ended (run_objects frees them) */
static void end_objects(uint32_t handler)
{
	for (uint32_t object = console_find_object(handler, 0u); object; object = console_find_object(handler, object))
		OBJECT(object)->flags = 0u;
}

/* The transmission's panels away: the layer under them back where the choice's object has moved it from, and its
   objects ended, the couple that gets into the car too */
static void end_gears(void)
{
	static const uint32_t gears[] = {
		FUNCTION_transmission_choice_run, FUNCTION_automatic_panel_show, FUNCTION_manual_panel_show,
		FUNCTION_transmission_label_start_automatic, FUNCTION_transmission_label_start_manual,
		FUNCTION_transmission_label_follow, FUNCTION_driver_couple_start, FUNCTION_waiting_banner_show
	};
	const uint32_t choice = console_find_object(FUNCTION_transmission_choice_run, 0u);

	if (choice)
	{
		host_of(current_object)->car_select.second_scroll_x_address[0] -= OBJECT(choice)->x;
		host_of(current_object)->car_select.second_scroll_y_address[0] -= OBJECT(choice)->y;
	}
	for (size_t index = 0; index < sizeof(gears) / sizeof(gears[0]); index++)
		end_objects(gears[index]);
	for (uint32_t object = console_find_object(FUNCTION_draw_object, 0u); object;
		object = console_find_object(FUNCTION_draw_object, object))
		if (OBJECT(object)->depth_layer == COUPLE_LAYER)
			OBJECT(object)->flags = 0u;
}

/* The car chosen is the turntable's again, not lit, and the attendant walks back from the side of the
   transmission */
static void put_car_back(void)
{
	const uint32_t attendant = console_find_object(FUNCTION_car_attendant_run, 0u);

	for (uint32_t car = console_find_object(FUNCTION_turntable_car_show, 0u); car;
		car = console_find_object(FUNCTION_turntable_car_show, car))
		if (OBJECT(car)->state == CAR_LIT)
		{
			if (OBJECT(car)->turntable_car.car == player_car->model)
				OBJECT(car)->palette -= PICKED_PALETTE;
			OBJECT(car)->state = CAR_LIT - 1u;
		}
	if (attendant && OBJECT(attendant)->state > ATTENDANT_WALKS)
	{
		/* (its angle has its place at the side once it poses there) */
		if (OBJECT(attendant)->state == ATTENDANT_WALKS + 1u)
			OBJECT(attendant)->car_attendant.angle += (uint16_t)OBJECT(attendant)->car_attendant.side_offset;
		OBJECT(attendant)->car_attendant.side_offset = 0;
		OBJECT(attendant)->state = OBJECT(attendant)->car_attendant.angle == current_object->car_select.angle
			? ATTENDANT_WALKS : ATTENDANT_LOOKS;
	}
}

/* The car select back to its state 4: the car let go, for the other players too, and the heading, the
   instructions and the captions as its state 3 shows them */
static void choose_again(void)
{
	static const uint32_t shown[] = {
		FUNCTION_select_car_heading_show, FUNCTION_select_instruction_show, FUNCTION_car_caption_show,
		FUNCTION_car_gears_caption_show
	};
	struct object *const select = current_object;
	struct race *const race = host_of(screen)->race;
	struct object *object;

	end_gears();
	put_car_back();
	for (size_t index = 0; index < sizeof(shown) / sizeof(shown[0]); index++)
		end_objects(shown[index]);
	object = start_object();
	object->handler = FUNCTION_select_car_heading_show;
	host_of(object)->select_car_heading.car_select = select;
	object = start_object();
	object->handler = FUNCTION_car_caption_show;
	host_of(object)->car_caption.car_select = select;

	RACE_SET_CAR_CHOICE(race, 0u);
	race->state.ready = 0u;
	player_car->transmission = 0u;
	select->car_select.car_chosen = 0u;
	select->car_select.transmission_chosen = 0u;
	select->car_select.choice_turn = 0u;
	select->car_select.turn = 0;
	select->car_select.turn_delay = TURN_DELAY;
	select->car_select.confirm_delay = 0u;
	select->car_select.time_left -= back.given[screen->index];
	back.given[screen->index] = 0u;
	select->state = CHOOSING_CAR;
	request_sound(MENU_SOUND);
}

/* The flags over the cars the others chose: all of them ended when a player let go of theirs, and
   car_select_entries_run starts those there are again */
static void refresh_flags(void)
{
	static const uint32_t flags[] = {
		FUNCTION_choice_flag_start, FUNCTION_choice_flag_follow, FUNCTION_stacked_choice_flag_start,
		FUNCTION_stacked_choice_flag_follow, FUNCTION_choice_flag_number_start, FUNCTION_choice_flag_number_follow
	};
	const struct race *const race = host_of(screen)->host_record;
	const uint32_t entries = console_find_object(FUNCTION_car_select_entries_run, 0u);
	uint8_t *const shown = back.shown[screen->index];
	bool let_go = false;

	for (int place = 0; place < race->racer_count; place++)
	{
		const uint8_t racer = race->race_order[place];
		const uint8_t choice = RACE_CAR_CHOICE(&game->race_copies[racer]);

		let_go |= shown[racer] != 0u && choice != shown[racer];
		shown[racer] = choice;
	}
	if (!let_go || !entries)
		return;
	for (size_t index = 0; index < sizeof(flags) / sizeof(flags[0]); index++)
		end_objects(flags[index]);
	OBJECT(entries)->car_select_entries.shown_players &= 0xFFFFFF00u;
	for (int car = 0; car < 8; car++)
		host_of(OBJECT(entries))->car_select_entries.car_flags[car] = NULL;
}

/* A player ready lets go in two steps: not ready for some frames, their car still theirs, and then only if somebody
   else is not ready either. The race may have started meanwhile on the other machine, which had them ready
   (four players' two run a frame apart): then every other player is ready, and so are they again. True while
   the car select waits */
static bool withdraw(void)
{
	uint8_t *const frames = &back.withdrawn[screen->index];

	if (*frames == 0u)
		return false;
	if (--*frames != 0u)
		return true;
	if (others_ready())
		host_of(screen)->race->state.ready = 0xFFu;
	else
		choose_again();
	return false;
}

/* The race's entries over (race_entries_update closes them on their last frame): left open with no race, they showed
   the title's players the invitation to it, and the next game's START joined it. True once they are */
static bool entries_closed(void)
{
	if (RACE(RACE_1)->entry_frames > 1u)
		RACE(RACE_1)->entry_frames = 1u;
	return RACE(RACE_1)->entry_frames == 0u;
}

/* BACK, pressed on this seat: true once it is taken, false while it waits for the turntable to stop or for the
   entries to close */
static bool take_back(void)
{
	struct object *const select = current_object;
	const uint32_t state = select->state;

	if (state <= CHOOSING_CAR)
	{
		/* (a race of the network's is not one player's to end) */
		if (state != 0u && screen->player == 0u && !others_chose() && (!console_network_linked() || console_link_on()))
		{
			if (!entries_closed())
				return false;
			back.left = console_link_on();
			console_quit_game();
		}
		return true;
	}
	if (state > WAITING_READY || (int16_t)(select->car_select.time_left - back.given[screen->index]) < LEAST_TIME)
		return true;
	if (state == WAITING_READY)
	{
		/* (devices of the network's are more than WITHDRAWN_FRAMES apart) */
		if (!console_network_linked() || console_link_on())
		{
			host_of(screen)->race->state.ready = 0u;
			back.withdrawn[screen->index] = WITHDRAWN_FRAMES;
		}
		return true;
	}
	if (select->car_select.choice_turn != TURNED)
		return false;
	choose_again();
	return true;
}

void console_car_back_run(void (*car_select)(void))
{
	const int seat = screen->index;
	const uint8_t bit = (uint8_t)(1u << seat);
	const uint32_t state = current_object->state;
	const uint16_t time_left = current_object->car_select.time_left;

	if (state <= 1u)
	{
		memset(back.shown[seat], 0, sizeof(back.shown[seat]));
		back.given[seat] = 0u;
		back.withdrawn[seat] = 0u;
	}
	else
		refresh_flags();
	if (withdraw())
	{
		/* (as car_select_run's state 8 while it waits, with the player not ready) */
		current_object->car_select.time_left--;
		car_select_turn_to_choice();
		car_select_update_rowscroll();
		return;
	}
	if ((back.pressed & bit) && take_back())
		back.pressed &= (uint8_t)~bit;
	if (back.withdrawn[seat] != 0u)
		return;
	car_select();
	if (state == CHOOSING_CAR && current_object->state == CHOOSING_GEARS)
		back.given[seat] = (uint16_t)(current_object->car_select.time_left - (time_left - 1u));
}
