/*
STUBBS_MP.H

Stubbs the Zombie competitive multiplayer arena generator, Humans vs. Zombies
mode rules, Alpha vs. Lesser Infected tiers, and Hand PvP modes (zero .map edits).
*/

#ifndef __STUBBS_MP_H
#define __STUBBS_MP_H
#pragma once

#include "cseries.h"
#include "scenario/scenario_definitions.h"

boolean stubbs_mp_active(void);

void stubbs_mp_initialize_for_new_map(void);
void stubbs_mp_dispose_from_old_map(void);
void stubbs_mp_tick(void);

short stubbs_mp_spawn_count(void);
struct player_starting_location *stubbs_mp_spawn_get(short index);
long stubbs_mp_select_player_biped(long player_index);
void stubbs_mp_give_human_weapons(long player_index);

boolean stubbs_mp_player_has_powers(long player_index);
boolean stubbs_mp_player_is_alpha(long player_index);
void stubbs_mp_set_alpha_player(long player_slot, boolean is_alpha);
void stubbs_mp_get_alpha_mask(byte *out_mask, long byte_count);
void stubbs_mp_apply_alpha_mask(byte const *in_mask, long byte_count);

boolean stubbs_mp_handle_hand_pvp(long attacker_player_index, long target_player_index);
boolean stubbs_mp_allow_hijacked_friendly_fire(long attacker_player_index);
void stubbs_mp_get_hijacks(byte *out_victims, byte *out_attackers, short max_count);
void stubbs_mp_apply_hijacks(byte const *in_victims, byte const *in_attackers, short max_count);

boolean stubbs_mp_get_hill_fallback(real_point3d *out_center);
boolean stubbs_mp_get_ball_fallback(real_point3d *out_pos);

#endif /* __STUBBS_MP_H */
