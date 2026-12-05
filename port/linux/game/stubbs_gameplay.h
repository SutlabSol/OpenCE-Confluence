/*
STUBBS_GAMEPLAY.H

Stubbs the Zombie gameplay parity (3rd-person camera, Brain-Eat conversion,
4 zombie powers, Horde Whistle, Power HUD, a45_dance auto-pass) and Co-op/MP sync.
*/

#ifndef __STUBBS_GAMEPLAY_H
#define __STUBBS_GAMEPLAY_H
#pragma once

#include "cseries.h"

void stubbs_gameplay_initialize_for_new_map(void);
void stubbs_gameplay_dispose_from_old_map(void);
void stubbs_gameplay_tick(void);
void stubbs_gameplay_hud_draw(short local_player_index);
void stubbs_gameplay_draw_image_effect(void);
boolean stubbs_gameplay_is_proxy_unit(long unit_index);
boolean stubbs_gameplay_handle_proxy_unit_death(long unit_index);

boolean stubbs_gameplay_wants_third_person(short local_player_index);
boolean stubbs_gameplay_camera_override(
	short local_player_index,
	real_point3d const *head_position,
	real_vector3d const *aim_forward,
	real *out_depth,
	real_vector3d *out_offset);
boolean stubbs_gameplay_camera_override_target(
	short local_player_index,
	real_point3d *io_position,
	real_vector3d const *aim_forward,
	real *out_depth,
	real_vector3d *out_offset);

boolean stubbs_gameplay_player_has_powers(long player_index);
short stubbs_gameplay_get_power_charge(long player_index, short attack_index);
void stubbs_gameplay_set_power_charge(long player_index, short attack_index, short charge);
void stubbs_gameplay_trigger_hs_special_attack(long unit_index, short attack_index);
void stubbs_gameplay_trigger_hs_finishing_move(long unit_index);

boolean stubbs_gameplay_is_unit_unpossessable(long object_index);
void stubbs_gameplay_set_unit_unpossessable(long object_index, boolean flag);
boolean stubbs_gameplay_is_unit_unfinishable(long object_index);
void stubbs_gameplay_set_unit_unfinishable(long object_index, boolean flag);
boolean stubbs_gameplay_is_unit_cannot_die(long object_index);
void stubbs_gameplay_set_unit_cannot_die(long object_index, boolean flag);
boolean stubbs_gameplay_is_unit_cannot_lose_regions(long object_index);
void stubbs_gameplay_set_unit_cannot_lose_regions(long object_index, boolean flag);

/* Host/client distributed sync (_distributed_message_confluence_stubbs = 109,
   _distributed_message_confluence_stubbs_request = 110) */
void stubbs_gameplay_network_tick(void);
word stubbs_gameplay_state_entry_size(void);
word stubbs_gameplay_request_entry_size(void);
void stubbs_gameplay_handle_state(void const *entries, short count);
void stubbs_gameplay_handle_request(long machine_index, void const *entries, short count);

#endif /* __STUBBS_GAMEPLAY_H */
