/*
STUBBS_HS.H

78 Stubbs the Zombie PC HaloScript function evaluators & state helpers.
*/

#ifndef __STUBBS_HS_H
#define __STUBBS_HS_H
#pragma once

#include "cseries.h"

#ifdef __cplusplus
extern "C" {
#endif

enum stubbs_hs_action_id
{
	_stubbs_action_flatulence = 0,
	_stubbs_action_hand,
	_stubbs_action_head,
	_stubbs_action_grenade,
	_stubbs_action_possess,
	_stubbs_action_abandon,
	_stubbs_action_shove,
	_stubbs_action_whistle,
	_stubbs_action_melee,
	_stubbs_action_vehicle_enter,
	_stubbs_action_dance_up,
	_stubbs_action_dance_down,
	_stubbs_action_dance_left,
	_stubbs_action_dance_right,
	NUMBER_OF_STUBBS_ACTIONS
};

void stubbs_hs_initialize_for_new_map(void);
void stubbs_hs_clear_activation_cameras(void);
void stubbs_hs_record_action(short action_id);
void stubbs_hs_reset_actions(void);
word stubbs_hs_special_attack_hud_mask(void);
boolean stubbs_hs_actor_ignores_unit(long actor_index, long unit_index, boolean currently_damaging_me);
boolean stubbs_hs_actor_all_enemies_unopposable(long actor_index);
boolean stubbs_hs_actor_communication_enabled(long actor_index);
boolean stubbs_hs_actor_vehicle_uses_move_positions(long actor_index);
long stubbs_hs_get_resurrection_group(void);
boolean stubbs_hs_player_respawn_enabled(void);
void stubbs_hs_get_image_effect_state(short *out_curr, short *out_prev, real *out_blend_t);

/* Core / Object / Unit / Player (26) */
void stubbs_hs_object_get_health_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_set_current_vitality_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_set_current_vitality_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_set_maximum_vitality_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_is_instance_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_in_volume_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_destroy_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_cannot_take_damage_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_cannot_die_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_cannot_lose_regions_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_cannot_be_possessed_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_cannot_be_finished_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_set_weapon_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_get_weapon_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_enter_vehicle_now_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_taking_damage_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_special_attack_get_count_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_special_attack_set_count_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_special_attack_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_special_attack_animated_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_unit_finishing_move_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_set_profile_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_set_weapons_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_force_respawn_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_enable_respawn_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_move_origin_evaluate(short function_index, long thread_index, boolean initialize);

/* Action Tests (17) */
void stubbs_hs_player_action_test_flatulence_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_hand_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_head_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_grenade_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_possess_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_abandon_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_shove_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_shove_enabled_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_whistle_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_whistle_enabled_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_melee_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_vehicle_enter_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_dance_up_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_dance_down_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_dance_left_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_dance_right_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_player_action_test_enable_evaluate(short function_index, long thread_index, boolean initialize);

/* FX / AI / World / UI (35) */
void stubbs_hs_effect_new_on_flag_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_effect_new_on_object_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_apply_impulse_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_activation_add_camera_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_activation_add_object_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_activation_clear_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_set_resurrection_group_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_begin_flee_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_begin_flee_with_cower_chance_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_end_flee_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_enable_communication_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_set_disguise_knowable_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_set_disguise_known_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_disguise_knowledge_count_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_set_all_enemies_unopposable_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ai_vehicle_use_movement_positions_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_map_completed_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_modulo_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_objects_distance_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_distance_to_camera_point_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_region_destroyed_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_clone_state_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_object_set_function_value_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_breakable_surfaces_broken_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_show_hud_help_text_for_player_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_hud_show_special_attack_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_cinematic_clear_title_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_image_effect_set_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_image_effect_end_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_image_effect_start_blend_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_camera_video_set_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_camera_video_enable_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_attract_mode_enable_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_main_menu_show_evaluate(short function_index, long thread_index, boolean initialize);
void stubbs_hs_ui_map_first_load_evaluate(short function_index, long thread_index, boolean initialize);

#ifdef __cplusplus
}
#endif

#endif /* __STUBBS_HS_H */
