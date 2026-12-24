/**
 *    Name:        four_players.h
 *    Description: three or four players on one device: the second machine run beside the first one, frame by frame
 *    Version:     0.1.1
 *    Created:     23-12-2026
 *    Modified:    24-12-2026
 *    Author:      Sebastian Toyos
 *
 *    license:BSD-3-Clause
 */
#ifndef ORUNNERS_FOUR_PLAYERS_H
#define ORUNNERS_FOUR_PLAYERS_H

#include "second_machine.h"

/* Where the assets pack was found: the second machine reads it again */
void four_players_pack(const char *path);

/* True from a race's start on both machines to its end on both: the window shows their four screens */
bool four_players_on(void);

/* The players of the last race started on both, three or four */
int four_players_count(void);

/* The second machine (while four_players_on), its thread waiting for the first one: between four_players_drawn and
   four_players_inputs, and from four_players_frame to its end */
const second_machine *four_players_second(void);

/* The first machine's frame: its own two screens drawn, the second one's waited for; its controls read, the second
   one's handed over ('settings': OPTIONS' as they are) */
void four_players_drawn(void);
void four_players_inputs(const s32_inputs *inputs, const console_window *settings);

/* The first machine's frame over: the second one's waited for; its sound added to 'mix', 'frames' stereo samples */
void four_players_frame_over(void);
void four_players_add_sound(int16_t *mix, size_t frames);

/* Then the race's: the race records from one to the other, a race started or over, the second machine got ready while
   the page of who plays is open. And, the pause over if there was one, the second one's next frame */
void four_players_link(void);
void four_players_next_frame(void);

/* console_car_back of the second machine's seat (0 the third player's), while it races */
void four_players_car_back(int seat);

/* The pause's, on both machines */
bool four_players_can_pause(void);
void four_players_quit(void);
void four_players_restart(void);

/* The program ends */
void four_players_close(void);

/* Where the second machine's next frames are drawn (between two frames) */
void four_players_place(const second_machine_place *place);

/* The second machine's screens taken, where the port mixes them on the GPU: it goes on with its frame, which changes
   what they are drawn from. Once a frame, or more */
void four_players_taken(void);

/* The pace log's line of the second machine, over the last 'frames' (between two frames alone) */
void four_players_log_pace(int frames);

#endif
