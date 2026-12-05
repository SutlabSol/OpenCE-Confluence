/*
STUBBS_HS.C

78 Stubbs the Zombie PC HaloScript function evaluators & runtime state.
All parameter counts/types match the real Stubbs .map script node tables
after stubbs_cache.c HS type remapping.
*/

#include "cseries.h"
#include "errors.h"

#include "ai/ai.h"
#include "ai/ai_script.h"
#include "ai/actions.h"
#include "ai/actors.h"
#include "ai/props.h"
#include "cutscene/cinematics.h"
#include "effects/effects.h"
#include "game/game.h"
#include "game/players.h"
#include "hs/hs.h"
#include "hs/object_lists.h"
#include "input/input.h"
#include "interface/hud.h"
#include "items/weapons.h"
#include "main/main.h"
#include "math/real_math.h"
#include "memory/data.h"
#include "objects/damage.h"
#include "objects/object_definitions.h"
#include "objects/objects.h"
#include "physics/breakable_surfaces.h"
#include "physics/collision_model_definitions.h"
#include "scenario/scenario.h"
#include "scenario/scenario_definitions.h"
#include "structures/structure_bsp_definitions.h"
#include "tag_files/tag_groups.h"
#include "units/units.h"

#include "confluence_modes.h"
#include "stubbs_gameplay.h"
#include "stubbs_hs.h"
#include "stubbs_mp.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

enum
{
	STUBBS_ACTION_LATCH_TICKS = 30,
	STUBBS_MAX_DISGUISE_TRACK = 256,
	STUBBS_MAX_ACTIVATION_CAMERAS = 8,
	STUBBS_DISGUISE_POSSESSED = 1,
	STUBBS_DISGUISE_ZOMBIE = 2,
};

union stubbs_hs_arg
{
	long long_value;
	real real_value;
	short short_value;
	unsigned short unsigned_short_value;
	boolean boolean_value;
	char const *string_value;
};

union stubbs_real_long
{
	real real_value;
	long long_value;
};

static struct
{
	long action_latch_tick[NUMBER_OF_STUBBS_ACTIONS];
	boolean action_enabled[NUMBER_OF_STUBBS_ACTIONS];
	boolean player_test_enabled[2];
	boolean shove_enabled;
	boolean whistle_enabled;
	boolean respawn_enabled;
	word special_attack_hud_mask;
	boolean first_load_consumed;
	short active_image_effect;
	short prev_image_effect;
	long imef_blend_start_tick;
	long imef_blend_duration_ticks;
	boolean camera_video_enabled;
	short camera_video_point;
	long resurrection_ai_ref;
	short activation_cameras[STUBBS_MAX_ACTIVATION_CAMERAS];
	short activation_camera_count;

	/* Per-actor & per-encounter Stubbs disguise, unopposable, comm & vehicle movement state */
	long actor_handle[MAXIMUM_ACTORS];
	byte actor_known_mask[MAXIMUM_ACTORS];
	byte actor_knowable_mask[MAXIMUM_ACTORS];
	boolean actor_unopposable[MAXIMUM_ACTORS];
	boolean actor_comm_disabled[MAXIMUM_ACTORS];
	boolean actor_vehicle_move_pos[MAXIMUM_ACTORS];
	byte enc_known_set[STUBBS_MAX_DISGUISE_TRACK];
	byte enc_known_val[STUBBS_MAX_DISGUISE_TRACK];
	byte enc_knowable_set[STUBBS_MAX_DISGUISE_TRACK];
	byte enc_knowable_val[STUBBS_MAX_DISGUISE_TRACK];
	boolean enc_unopposable[STUBBS_MAX_DISGUISE_TRACK];
	boolean enc_comm_disabled[STUBBS_MAX_DISGUISE_TRACK];
	boolean enc_vehicle_move_pos[STUBBS_MAX_DISGUISE_TRACK];
} stubbs_hs_state;

static long stubbs_real_to_hs(
	real v)
{
	union stubbs_real_long u;
	u.real_value = v;
	return u.long_value;
}

static boolean stubbs_action_triggered(
	short action_id,
	boolean key_held)
{
	long now = game_time_get();

	if (action_id < 0 || action_id >= NUMBER_OF_STUBBS_ACTIONS)
		return FALSE;
	if (!stubbs_hs_state.action_enabled[action_id])
		return FALSE;
	if (key_held)
		return TRUE;
	if (stubbs_hs_state.action_latch_tick[action_id] >= 0 &&
		now - stubbs_hs_state.action_latch_tick[action_id] <= STUBBS_ACTION_LATCH_TICKS)
	{
		stubbs_hs_state.action_latch_tick[action_id] = NONE;
		return TRUE;
	}
	return FALSE;
}

void stubbs_hs_initialize_for_new_map(
	void)
{
	short i;

	memset(&stubbs_hs_state, 0, sizeof(stubbs_hs_state));
	for (i = 0; i < NUMBER_OF_STUBBS_ACTIONS; i++)
	{
		stubbs_hs_state.action_latch_tick[i] = NONE;
		stubbs_hs_state.action_enabled[i] = TRUE;
	}
	for (i = 0; i < (short)MAXIMUM_ACTORS; i++)
		stubbs_hs_state.actor_handle[i] = NONE;
	stubbs_hs_state.shove_enabled = TRUE;
	stubbs_hs_state.whistle_enabled = TRUE;
	stubbs_hs_state.respawn_enabled = TRUE;
	stubbs_hs_state.player_test_enabled[0] = TRUE;
	stubbs_hs_state.player_test_enabled[1] = TRUE;
	stubbs_hs_state.special_attack_hud_mask = 0xFFFFu;
	stubbs_hs_state.first_load_consumed = FALSE;
	stubbs_hs_state.active_image_effect = NONE;
	stubbs_hs_state.prev_image_effect = NONE;
	stubbs_hs_state.imef_blend_start_tick = NONE;
	stubbs_hs_state.imef_blend_duration_ticks = 0;
	stubbs_hs_state.camera_video_point = NONE;
	stubbs_hs_state.resurrection_ai_ref = NONE;
	stubbs_hs_state.activation_camera_count = 0;
}

static long stubbs_unit_disguise_type(struct unit_datum const *unit)
{
	if (!unit)
		return 0;
	if (unit->object.owner_team_index == 9)
		return STUBBS_DISGUISE_POSSESSED;
	if (unit->object.owner_team_index == 6 || unit->object.owner_team_index == 1)
		return STUBBS_DISGUISE_ZOMBIE;
	return 0;
}

static void stubbs_hs_ensure_actor_slot(long actor_index, struct actor_datum const *actor)
{
	long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(actor_index);
	byte known = (byte)(1u << STUBBS_DISGUISE_ZOMBIE); /* zombie known by default; possessed unknown */
	byte knowable = (byte)((1u << STUBBS_DISGUISE_POSSESSED) | (1u << STUBBS_DISGUISE_ZOMBIE));
	boolean unopp = FALSE;
	boolean comm_dis = FALSE;
	boolean veh_mp = FALSE;

	if (!VALID_INDEX(abs_idx, MAXIMUM_ACTORS) || !actor)
		return;
	if (stubbs_hs_state.actor_handle[abs_idx] == actor_index)
		return;

	if (actor->meta.encounter_index != NONE)
	{
		long enc_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(actor->meta.encounter_index);
		if (VALID_INDEX(enc_idx, STUBBS_MAX_DISGUISE_TRACK))
		{
			byte kset = stubbs_hs_state.enc_known_set[enc_idx];
			byte kval = stubbs_hs_state.enc_known_val[enc_idx];
			byte kbset = stubbs_hs_state.enc_knowable_set[enc_idx];
			byte kbval = stubbs_hs_state.enc_knowable_val[enc_idx];

			known = (byte)((known & (byte)~kset) | (kval & kset));
			knowable = (byte)((knowable & (byte)~kbset) | (kbval & kbset));
			unopp = stubbs_hs_state.enc_unopposable[enc_idx];
			comm_dis = stubbs_hs_state.enc_comm_disabled[enc_idx];
			veh_mp = stubbs_hs_state.enc_vehicle_move_pos[enc_idx];
		}
	}
	stubbs_hs_state.actor_handle[abs_idx] = actor_index;
	stubbs_hs_state.actor_known_mask[abs_idx] = known;
	stubbs_hs_state.actor_knowable_mask[abs_idx] = knowable;
	stubbs_hs_state.actor_unopposable[abs_idx] = unopp;
	stubbs_hs_state.actor_comm_disabled[abs_idx] = comm_dis;
	stubbs_hs_state.actor_vehicle_move_pos[abs_idx] = veh_mp;
}

boolean stubbs_hs_actor_ignores_unit(long actor_index, long unit_index, boolean currently_damaging_me)
{
	struct actor_datum const *actor;
	struct unit_datum const *unit;
	long abs_idx;
	long disguise;
	byte bit;

	if (confluence_active_mode() != _confluence_mode_stubbs || stubbs_mp_active())
		return FALSE;
	actor = actor_index != NONE ? actor_try_and_get(actor_index) : NULL;
	unit = unit_index != NONE ? unit_try_and_get(unit_index) : NULL;
	if (!actor || !unit)
		return FALSE;

	/* Never shoot player units during scripted cutscenes. */
	if (cinematic_in_progress() && unit->unit.player_index != NONE)
		return TRUE;

	/* Only living non-undead factions test disguises. */
	if (actor->meta.team_index == 6 || actor->meta.team_index == 1 || actor->meta.team_index == 9)
		return FALSE;

	disguise = stubbs_unit_disguise_type(unit);
	if (disguise != STUBBS_DISGUISE_POSSESSED && disguise != STUBBS_DISGUISE_ZOMBIE)
		return FALSE;

	abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(actor_index);
	if (!VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
		return FALSE;
	stubbs_hs_ensure_actor_slot(actor_index, actor);

	bit = (byte)(1u << disguise);
	if (stubbs_hs_state.actor_known_mask[abs_idx] & bit)
		return FALSE;
	if (currently_damaging_me && (stubbs_hs_state.actor_knowable_mask[abs_idx] & bit))
	{
		stubbs_hs_state.actor_known_mask[abs_idx] |= bit;
		return FALSE;
	}
	return TRUE;
}

boolean stubbs_hs_actor_all_enemies_unopposable(long actor_index)
{
	struct actor_datum const *actor;
	long abs_idx;

	if (confluence_active_mode() != _confluence_mode_stubbs || stubbs_mp_active())
		return FALSE;
	actor = actor_index != NONE ? actor_try_and_get(actor_index) : NULL;
	abs_idx = actor_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(actor_index) : NONE;
	if (!actor || !VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
		return FALSE;
	stubbs_hs_ensure_actor_slot(actor_index, actor);
	return stubbs_hs_state.actor_unopposable[abs_idx];
}

boolean stubbs_hs_actor_communication_enabled(long actor_index)
{
	struct actor_datum const *actor;
	long abs_idx;

	if (confluence_active_mode() != _confluence_mode_stubbs || stubbs_mp_active())
		return TRUE;
	actor = actor_index != NONE ? actor_try_and_get(actor_index) : NULL;
	abs_idx = actor_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(actor_index) : NONE;
	if (!actor || !VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
		return TRUE;
	stubbs_hs_ensure_actor_slot(actor_index, actor);
	return stubbs_hs_state.actor_comm_disabled[abs_idx] ? FALSE : TRUE;
}

boolean stubbs_hs_actor_vehicle_uses_move_positions(long actor_index)
{
	struct actor_datum const *actor;
	long abs_idx;

	if (confluence_active_mode() != _confluence_mode_stubbs || stubbs_mp_active())
		return FALSE;
	actor = actor_index != NONE ? actor_try_and_get(actor_index) : NULL;
	abs_idx = actor_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(actor_index) : NONE;
	if (!actor || !VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
		return FALSE;
	stubbs_hs_ensure_actor_slot(actor_index, actor);
	return stubbs_hs_state.actor_vehicle_move_pos[abs_idx];
}

long stubbs_hs_get_resurrection_group(void)
{
	return stubbs_hs_state.resurrection_ai_ref;
}

boolean stubbs_hs_player_respawn_enabled(void)
{
	if (confluence_active_mode() != _confluence_mode_stubbs)
		return TRUE;
	return stubbs_hs_state.respawn_enabled;
}

void stubbs_hs_get_image_effect_state(short *out_curr, short *out_prev, real *out_blend_t)
{
	long now = game_time_get();
	real t = 1.0f;

	if (stubbs_hs_state.imef_blend_duration_ticks > 0 &&
		stubbs_hs_state.imef_blend_start_tick != NONE)
	{
		long elapsed = now - stubbs_hs_state.imef_blend_start_tick;
		if (elapsed < 0)
			t = 0.0f;
		else if (elapsed < stubbs_hs_state.imef_blend_duration_ticks)
			t = (real)elapsed / (real)stubbs_hs_state.imef_blend_duration_ticks;
		else
			t = 1.0f;
	}
	if (out_curr) *out_curr = stubbs_hs_state.active_image_effect;
	if (out_prev) *out_prev = stubbs_hs_state.prev_image_effect;
	if (out_blend_t) *out_blend_t = t;
}

void stubbs_hs_clear_activation_cameras(
	void)
{
	stubbs_hs_state.activation_camera_count = 0;
}

void stubbs_hs_record_action(
	short action_id)
{
	if (action_id >= 0 && action_id < NUMBER_OF_STUBBS_ACTIONS)
		stubbs_hs_state.action_latch_tick[action_id] = game_time_get();
}

void stubbs_hs_reset_actions(
	void)
{
	short i;

	for (i = 0; i < NUMBER_OF_STUBBS_ACTIONS; i++)
		stubbs_hs_state.action_latch_tick[i] = NONE;
}

word stubbs_hs_special_attack_hud_mask(
	void)
{
	return stubbs_hs_state.special_attack_hud_mask;
}

/* ---------- Core / Object / Unit / Player (26) */

void stubbs_hs_object_get_health_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum const *obj = object_try_and_get(args[0].long_value);
		real health = obj ? obj->object.body_vitality : 0.0f;
		hs_return(thread_index, stubbs_real_to_hs(health));
	}
}

void stubbs_hs_object_set_current_vitality_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum *obj = object_try_and_get(args[0].long_value);
		if (obj)
		{
			obj->object.body_vitality = MAX(0.0f, args[1].real_value);
			obj->object.shield_vitality = MAX(0.0f, args[2].real_value);
			obj->object.force_shield_update = TRUE;
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_objects_set_current_vitality_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			long ref = NONE;
			long item_index;
			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE;
				item_index = object_list_get_next(list_index, &ref))
			{
				struct object_datum *obj = object_try_and_get(item_index);
				if (obj)
				{
					obj->object.body_vitality = MAX(0.0f, args[1].real_value);
					obj->object.shield_vitality = MAX(0.0f, args[2].real_value);
					obj->object.force_shield_update = TRUE;
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_object_set_maximum_vitality_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum *obj = object_try_and_get(args[0].long_value);
		if (obj)
		{
			real max_body = MAX(0.0f, args[1].real_value);
			real max_shield = MAX(0.0f, args[2].real_value);
			obj->object.maximum_body_vitality = max_body;
			obj->object.maximum_shield_vitality = max_shield;
			obj->object.body_vitality = max_body;
			obj->object.shield_vitality = max_shield;
			obj->object.force_shield_update = TRUE;
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_object_is_instance_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum const *obj = object_try_and_get(args[0].long_value);
		boolean matches = (obj && args[1].long_value != NONE && obj->definition_index == args[1].long_value) ? TRUE : FALSE;
		hs_return(thread_index, matches);
	}
}

void stubbs_hs_objects_in_volume_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long src_list = args[0].long_value;
		short vol_idx = args[1].short_value;
		long dst_list = object_list_new();
		if (src_list != NONE && dst_list != NONE && vol_idx >= 0)
		{
			long ref = NONE;
			long item_index;
			for (item_index = object_list_get_first(src_list, &ref);
				item_index != NONE;
				item_index = object_list_get_next(src_list, &ref))
			{
				if (object_try_and_get(item_index) &&
					scenario_trigger_volume_test_object(vol_idx, item_index))
				{
					object_list_add(dst_list, item_index);
				}
			}
		}
		hs_return(thread_index, dst_list);
	}
}

void stubbs_hs_objects_destroy_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			long ref = NONE;
			long item_index;
			long to_delete[128];
			short count = 0;
			short i;

			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE && count < (short)NUMBEROF(to_delete);
				item_index = object_list_get_next(list_index, &ref))
			{
				if (object_try_and_get(item_index))
					to_delete[count++] = item_index;
			}
			for (i = 0; i < count; i++)
			{
				if (object_try_and_get(to_delete[i]))
					object_delete(to_delete[i]);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_objects_cannot_take_damage_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			if (args[1].boolean_value)
				object_cannot_take_damage(list_index);
			else
				object_can_take_damage(list_index);
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_objects_cannot_die_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			long ref = NONE;
			long item_index;
			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE;
				item_index = object_list_get_next(list_index, &ref))
			{
				stubbs_gameplay_set_unit_cannot_die(item_index, args[1].boolean_value);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_objects_cannot_lose_regions_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			long ref = NONE;
			long item_index;
			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE;
				item_index = object_list_get_next(list_index, &ref))
			{
				stubbs_gameplay_set_unit_cannot_lose_regions(item_index, args[1].boolean_value);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_objects_cannot_be_possessed_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			long ref = NONE;
			long item_index;
			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE;
				item_index = object_list_get_next(list_index, &ref))
			{
				stubbs_gameplay_set_unit_unpossessable(item_index, args[1].boolean_value);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_objects_cannot_be_finished_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		if (list_index != NONE)
		{
			long ref = NONE;
			long item_index;
			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE;
				item_index = object_list_get_next(list_index, &ref))
			{
				stubbs_gameplay_set_unit_unfinishable(item_index, args[1].boolean_value);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_unit_set_weapon_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long unit_index = args[0].long_value;
		long weapon_def = args[1].long_value;
		struct unit_datum *unit = (struct unit_datum *)object_try_and_get_and_verify_type(unit_index, _object_mask_unit);

		if (unit)
		{
			unit_delete_all_weapons(unit_index);
			if (weapon_def != NONE)
			{
				struct object_placement_data placement;
				long weapon_index;

				object_placement_data_new(&placement, weapon_def, NONE);
				placement.position = unit->object.position;
				weapon_index = object_new(&placement);
				if (weapon_index != NONE && !unit_add_weapon_to_inventory(unit_index, weapon_index, 2))
					object_delete(weapon_index);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_unit_get_weapon_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct unit_datum const *unit =
			(struct unit_datum const *)object_try_and_get_and_verify_type(args[0].long_value, _object_mask_unit);
		long weapon_index = NONE;

		if (unit && VALID_INDEX(unit->unit.current_weapon_index, MAXIMUM_WEAPONS_PER_UNIT))
			weapon_index = unit->unit.weapon_object_indices[unit->unit.current_weapon_index];
		hs_return(thread_index, weapon_index);
	}
}

void stubbs_hs_unit_enter_vehicle_now_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		if (args[0].long_value != NONE && args[1].long_value != NONE)
			unit_scripting_enter_vehicle(args[0].long_value, args[1].long_value, args[2].string_value ? args[2].string_value : "");
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_unit_taking_damage_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum const *obj = object_try_and_get(args[0].long_value);
		boolean taking = (obj && (obj->object.recent_body_damage > 0.0f || obj->object.recent_shield_damage > 0.0f)) ? TRUE : FALSE;
		hs_return(thread_index, taking);
	}
}

void stubbs_hs_unit_special_attack_get_count_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct unit_datum const *unit =
			(struct unit_datum const *)object_try_and_get_and_verify_type(args[0].long_value, _object_mask_unit);
		long player_index = unit ? unit->unit.player_index : NONE;
		short count = stubbs_gameplay_get_power_charge(player_index, args[1].short_value);
		hs_return(thread_index, count);
	}
}

void stubbs_hs_unit_special_attack_set_count_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct unit_datum const *unit =
			(struct unit_datum const *)object_try_and_get_and_verify_type(args[0].long_value, _object_mask_unit);
		long player_index = unit ? unit->unit.player_index : NONE;
		stubbs_gameplay_set_power_charge(player_index, args[1].short_value, args[2].short_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_unit_special_attack_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_gameplay_trigger_hs_special_attack(args[0].long_value, args[1].short_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_unit_special_attack_animated_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_gameplay_trigger_hs_special_attack(args[0].long_value, args[1].short_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_unit_finishing_move_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_gameplay_trigger_hs_finishing_move(args[0].long_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_player_set_profile_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		if (args[0].long_value != NONE && args[1].short_value >= 0)
			player_add_equipment(args[0].long_value, args[1].short_value, args[2].boolean_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_player_set_weapons_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		if (args[0].long_value != NONE && args[1].short_value >= 0)
			player_add_equipment(args[0].long_value, args[1].short_value, args[2].boolean_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_player_force_respawn_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	if (!network_game_distributed_client() && player_data)
	{
		struct data_iterator it;
		struct player_datum *p;
		data_iterator_new(&it, player_data);
		while ((p = (struct player_datum *)data_iterator_next(&it)) != NULL)
		{
			if (!p->quit_out_of_game && p->unit_index == NONE)
				p->respawn_timer = 0;
		}
	}
	hs_return(thread_index, 0);
}

void stubbs_hs_player_enable_respawn_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_hs_state.respawn_enabled = args[0].boolean_value != FALSE;
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_player_move_origin_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum *src = object_try_and_get(args[0].long_value);
		struct object_datum *dst = object_try_and_get(args[1].long_value);
		if (src && dst)
			object_set_position(args[0].long_value, &dst->object.position, &dst->object.forward, &dst->object.up);
		hs_return(thread_index, 0);
	}
}

/* ---------- Action Tests (17) */

extern int platform_stubbs_key_down(int key_id);

void stubbs_hs_player_action_test_flatulence_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_flatulence, platform_stubbs_key_down(0) != 0));
}

void stubbs_hs_player_action_test_hand_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_hand, platform_stubbs_key_down(3) != 0));
}

void stubbs_hs_player_action_test_head_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_head, platform_stubbs_key_down(2) != 0));
}

void stubbs_hs_player_action_test_grenade_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_grenade, platform_stubbs_key_down(1) != 0));
}

void stubbs_hs_player_action_test_possess_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_possess, platform_stubbs_key_down(7) != 0));
}

void stubbs_hs_player_action_test_abandon_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_abandon, platform_stubbs_key_down(5) != 0));
}

void stubbs_hs_player_action_test_shove_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_shove, platform_stubbs_key_down(7) != 0));
}

void stubbs_hs_player_action_test_shove_enabled_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_hs_state.shove_enabled);
}

void stubbs_hs_player_action_test_whistle_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_whistle, platform_stubbs_key_down(4) != 0));
}

void stubbs_hs_player_action_test_whistle_enabled_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_hs_state.whistle_enabled);
}

void stubbs_hs_player_action_test_melee_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_melee,
		platform_stubbs_key_down(6) != 0 || platform_stubbs_key_down(12) != 0));
}

void stubbs_hs_player_action_test_vehicle_enter_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_vehicle_enter, platform_stubbs_key_down(7) != 0));
}

void stubbs_hs_player_action_test_dance_up_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_dance_up, FALSE));
}

void stubbs_hs_player_action_test_dance_down_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_dance_down, FALSE));
}

void stubbs_hs_player_action_test_dance_left_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_dance_left, FALSE));
}

void stubbs_hs_player_action_test_dance_right_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, stubbs_action_triggered(_stubbs_action_dance_right, FALSE));
}

void stubbs_hs_player_action_test_enable_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		short idx = args[0].short_value;
		boolean en = args[1].boolean_value != FALSE;
		if (idx >= 0 && idx < 2)
			stubbs_hs_state.player_test_enabled[idx] = en;
		hs_return(thread_index, 0);
	}
}

/* ---------- FX / AI / World / UI (35) */

void stubbs_hs_effect_new_on_flag_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long eff_def = args[0].long_value;
		short flag_idx = args[1].short_value;
		struct scenario *scnr = global_scenario_try_and_get();
		if (eff_def != NONE && scnr && flag_idx >= 0 && flag_idx < scnr->cutscene_flags.count)
		{
			struct scenario_cutscene_flag const *flag =
				TAG_BLOCK_GET_ELEMENT(&scnr->cutscene_flags, flag_idx, struct scenario_cutscene_flag);
			real_vector3d zero_vel = { 0.0f, 0.0f, 0.0f };
			real_point3d pt = flag->position;
			real_vector3d fwd;
			char const *marker = "";
			vector3d_from_angle(&fwd, flag->facing.yaw);
			effect_new_unattached_from_markers(eff_def, NONE, &zero_vel, 1, &marker, &pt, &fwd, 1.0f, 1.0f, NULL, NULL, FALSE);
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_effect_new_on_object_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		if (args[0].long_value != NONE && object_try_and_get(args[1].long_value))
			effect_new_from_object(args[0].long_value, NONE, args[1].long_value, NONE, 1.0f, 1.0f, NULL, NULL);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_apply_impulse_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		short vol_idx = args[0].short_value;
		short flag_idx = args[1].short_value;
		real mag = args[2].real_value;
		real dmg_scale = args[3].real_value;
		long jpt_def = args[4].long_value;
		struct scenario *scnr = global_scenario_try_and_get();
		real_point3d src_pos = { 0.0f, 0.0f, 0.0f };

		if (scnr && flag_idx >= 0 && flag_idx < scnr->cutscene_flags.count)
		{
			struct scenario_cutscene_flag const *flag =
				TAG_BLOCK_GET_ELEMENT(&scnr->cutscene_flags, flag_idx, struct scenario_cutscene_flag);
			src_pos = flag->position;
		}
		if (object_header_data && vol_idx >= 0)
		{
			struct data_iterator it;
			struct object_header_datum *hdr;
			data_iterator_new(&it, object_header_data);
			while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
			{
				if (scenario_trigger_volume_test_object(vol_idx, it.datum_index))
				{
					struct object_datum *obj = object_try_and_get(it.datum_index);
					if (obj)
					{
						real_vector3d dir;
						real d;
						vector_from_points3d(&src_pos, &obj->object.position, &dir);
						d = magnitude3d(&dir);
						if (d > 0.001f)
						{
							dir.i = (dir.i / d) * mag;
							dir.j = (dir.j / d) * mag;
							dir.k = ((dir.k / d) + 0.25f) * mag;
							obj->object.translational_velocity.i += dir.i * 0.05f;
							obj->object.translational_velocity.j += dir.j * 0.05f;
							obj->object.translational_velocity.k += dir.k * 0.05f;
						}
						if (jpt_def != NONE && dmg_scale > 0.0f)
						{
							struct damage_data dd;
							damage_data_new(&dd, jpt_def);
							dd.scale = dmg_scale;
							object_cause_damage(&dd, it.datum_index, NONE, NONE, NONE, NULL);
						}
					}
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_object_activation_add_camera_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		short cp_idx = args[0].short_value;
		struct scenario *scnr = global_scenario_try_and_get();
		struct structure_bsp *bsp = global_structure_bsp_get();

		if (scnr && cp_idx >= 0 && cp_idx < scnr->cutscene_camera_points.count)
		{
			struct scenario_cutscene_camera_point const *cp =
				TAG_BLOCK_GET_ELEMENT(&scnr->cutscene_camera_points, cp_idx, struct scenario_cutscene_camera_point);
			struct location loc;
			short k;
			boolean already = FALSE;

			for (k = 0; k < stubbs_hs_state.activation_camera_count; k++)
			{
				if (stubbs_hs_state.activation_cameras[k] == cp_idx)
				{
					already = TRUE;
					break;
				}
			}
			if (!already && stubbs_hs_state.activation_camera_count < STUBBS_MAX_ACTIVATION_CAMERAS)
				stubbs_hs_state.activation_cameras[stubbs_hs_state.activation_camera_count++] = cp_idx;

			scenario_location_from_point(&loc, &cp->position);
			if (bsp && loc.cluster_index >= 0 && loc.cluster_index < bsp->clusters.count)
			{
				unsigned long *pvs = structure_bsp_get_cluster_pvs(bsp, loc.cluster_index);

				object_pvs_set_camera_point(cp_idx);
				if (object_header_data && pvs)
				{
					struct data_iterator it;
					struct object_header_datum *hdr;

					data_iterator_new(&it, object_header_data);
					while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
					{
						struct object_datum const *obj = (struct object_datum const *)hdr->datum;
						if (obj &&
							!TEST_FLAG(hdr->flags, _object_header_active_bit) &&
							TEST_FLAG(hdr->flags, _object_header_connected_to_map_bit) &&
							obj->object.location.cluster_index >= 0 &&
							obj->object.location.cluster_index < bsp->clusters.count &&
							BIT_VECTOR_TEST_FLAG(pvs, obj->object.location.cluster_index))
						{
							object_activate(it.datum_index);
						}
					}
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_object_activation_add_object_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		if (args[0].long_value != NONE)
		{
			object_pvs_set_object(args[0].long_value);
			object_activate(args[0].long_value);
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_object_activation_clear_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	stubbs_hs_clear_activation_cameras();
	object_pvs_clear();
	hs_return(thread_index, 0);
}

static void stubbs_hs_trigger_flee(
	long ai_ref,
	boolean force_entry,
	short forced_ticks,
	boolean allow_occluded,
	real cower_chance)
{
	struct ai_script_actor_reference_iterator it;
	struct actor_datum *actor;

	ai_index_actor_iterator_new(ai_ref, &it);
	for (actor = ai_index_actor_iterator_next(&it);
		actor;
		actor = ai_index_actor_iterator_next(&it))
	{
		struct action_state_data state;

		if (actor->meta.swarm || actor->meta.unit_index == NONE)
			continue;
		if (action_flee_setup(
			it.actor_index,
			9, /* panic blind */
			actor->target.target_prop_index,
			force_entry,
			FALSE,
			allow_occluded,
			&state.flee))
		{
			if (forced_ticks > 0)
				state.flee.forced_flee_ticks = forced_ticks;
			if (cower_chance > 0.0f)
			{
				long roll = (DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index) * 37L + game_time_get()) % 100L;
				if ((real)roll < cower_chance * 100.0f)
					state.flee.flee_stationary_ticks = forced_ticks > 0 ? forced_ticks : 90;
			}
			actor_action_change(it.actor_index, _actor_action_flee, &state);
		}
	}
}

void stubbs_hs_ai_set_resurrection_group_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_hs_state.resurrection_ai_ref = args[0].long_value;
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_begin_flee_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_hs_trigger_flee(args[0].long_value, args[1].boolean_value, args[2].short_value, FALSE, 0.0f);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_begin_flee_with_cower_chance_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_hs_trigger_flee(args[0].long_value, args[1].boolean_value, args[2].short_value,
			args[3].boolean_value, args[4].real_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_end_flee_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct ai_script_actor_reference_iterator it;
		struct actor_datum *actor;

		ai_index_actor_iterator_new(args[0].long_value, &it);
		for (actor = ai_index_actor_iterator_next(&it);
			actor;
			actor = ai_index_actor_iterator_next(&it))
		{
			if (actor->state.action == _actor_action_flee)
			{
				actor->state.action_data.flee.forced_flee_ticks = 0;
				actor->state.action_data.flee.flee_stationary_ticks = 0;
				actor->state.action_data.flee.done_fleeing = TRUE;
				if (actor->meta.unit_index != NONE)
					unit_stop_running_blindly(actor->meta.unit_index);
				actor_action_set_default_state(it.actor_index, NONE);
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_enable_communication_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long ai_ref = args[0].long_value;
		boolean disabled = args[1].boolean_value == FALSE;
		struct ai_script_actor_reference_iterator it;
		struct actor_datum *actor;

		if (((unsigned long)ai_ref >> 30) == 0)
		{
			long enc_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(ai_ref);
			if (VALID_INDEX(enc_idx, STUBBS_MAX_DISGUISE_TRACK))
				stubbs_hs_state.enc_comm_disabled[enc_idx] = disabled;
		}
		ai_index_actor_iterator_new(ai_ref, &it);
		for (actor = ai_index_actor_iterator_next(&it);
			actor;
			actor = ai_index_actor_iterator_next(&it))
		{
			long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index);
			if (VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
			{
				stubbs_hs_ensure_actor_slot(it.actor_index, actor);
				stubbs_hs_state.actor_comm_disabled[abs_idx] = disabled;
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_set_disguise_knowable_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long ai_ref = args[0].long_value;
		short disguise = args[1].short_value;
		boolean knowable = args[2].boolean_value != FALSE;

		if (disguise == STUBBS_DISGUISE_POSSESSED || disguise == STUBBS_DISGUISE_ZOMBIE)
		{
			byte bit = (byte)(1u << disguise);
			struct ai_script_actor_reference_iterator it;
			struct actor_datum *actor;

			if (((unsigned long)ai_ref >> 30) == 0)
			{
				long enc_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(ai_ref);
				if (VALID_INDEX(enc_idx, STUBBS_MAX_DISGUISE_TRACK))
				{
					stubbs_hs_state.enc_knowable_set[enc_idx] |= bit;
					if (knowable)
						stubbs_hs_state.enc_knowable_val[enc_idx] |= bit;
					else
						stubbs_hs_state.enc_knowable_val[enc_idx] &= (byte)~bit;
				}
			}
			ai_index_actor_iterator_new(ai_ref, &it);
			for (actor = ai_index_actor_iterator_next(&it);
				actor;
				actor = ai_index_actor_iterator_next(&it))
			{
				long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index);
				if (VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
				{
					stubbs_hs_ensure_actor_slot(it.actor_index, actor);
					if (knowable)
						stubbs_hs_state.actor_knowable_mask[abs_idx] |= bit;
					else
						stubbs_hs_state.actor_knowable_mask[abs_idx] &= (byte)~bit;
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_set_disguise_known_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long ai_ref = args[0].long_value;
		short disguise = args[1].short_value;
		boolean known = args[2].boolean_value != FALSE;

		if (disguise == STUBBS_DISGUISE_POSSESSED || disguise == STUBBS_DISGUISE_ZOMBIE)
		{
			byte bit = (byte)(1u << disguise);
			struct ai_script_actor_reference_iterator it;
			struct actor_datum *actor;

			if (((unsigned long)ai_ref >> 30) == 0)
			{
				long enc_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(ai_ref);
				if (VALID_INDEX(enc_idx, STUBBS_MAX_DISGUISE_TRACK))
				{
					stubbs_hs_state.enc_known_set[enc_idx] |= bit;
					if (known)
						stubbs_hs_state.enc_known_val[enc_idx] |= bit;
					else
						stubbs_hs_state.enc_known_val[enc_idx] &= (byte)~bit;
				}
			}
			ai_index_actor_iterator_new(ai_ref, &it);
			for (actor = ai_index_actor_iterator_next(&it);
				actor;
				actor = ai_index_actor_iterator_next(&it))
			{
				long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index);
				if (VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
				{
					stubbs_hs_ensure_actor_slot(it.actor_index, actor);
					if (known)
					{
						stubbs_hs_state.actor_known_mask[abs_idx] |= bit;
					}
					else
					{
						struct prop_iterator pit;
						struct prop_datum *prop;

						stubbs_hs_state.actor_known_mask[abs_idx] &= (byte)~bit;
						prop_iterator_new(&pit, it.actor_index);
						for (prop = prop_iterator_next(&pit);
							prop;
							prop = prop_iterator_next(&pit))
						{
							struct unit_datum const *pu = prop->unit_index != NONE ?
								unit_try_and_get(prop->unit_index) : NULL;
							if (stubbs_unit_disguise_type(pu) == disguise)
							{
								prop->ignore = TRUE;
								if (actor->target.target_prop_index == pit.index)
								{
									actor->target.target_prop_index = NONE;
									if (actor->state.mode > 2)
										actor->state.mode = 2; /* drop from combat to alert */
								}
							}
						}
					}
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_disguise_knowledge_count_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long ai_ref = args[0].long_value;
		short disguise = args[1].short_value;
		short count = 0;

		if (disguise == STUBBS_DISGUISE_POSSESSED || disguise == STUBBS_DISGUISE_ZOMBIE)
		{
			byte bit = (byte)(1u << disguise);
			struct ai_script_actor_reference_iterator it;
			struct actor_datum *actor;

			ai_index_actor_iterator_new(ai_ref, &it);
			for (actor = ai_index_actor_iterator_next(&it);
				actor;
				actor = ai_index_actor_iterator_next(&it))
			{
				long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index);
				if (VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
				{
					stubbs_hs_ensure_actor_slot(it.actor_index, actor);
					if (stubbs_hs_state.actor_known_mask[abs_idx] & bit)
						count++;
				}
			}
		}
		hs_return(thread_index, count);
	}
}

void stubbs_hs_ai_set_all_enemies_unopposable_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long ai_ref = args[0].long_value;
		boolean unopp = args[1].boolean_value != FALSE;
		struct ai_script_actor_reference_iterator it;
		struct actor_datum *actor;

		if (((unsigned long)ai_ref >> 30) == 0)
		{
			long enc_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(ai_ref);
			if (VALID_INDEX(enc_idx, STUBBS_MAX_DISGUISE_TRACK))
				stubbs_hs_state.enc_unopposable[enc_idx] = unopp;
		}
		ai_index_actor_iterator_new(ai_ref, &it);
		for (actor = ai_index_actor_iterator_next(&it);
			actor;
			actor = ai_index_actor_iterator_next(&it))
		{
			long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index);
			if (VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
			{
				struct prop_iterator pit;
				struct prop_datum *prop;

				stubbs_hs_ensure_actor_slot(it.actor_index, actor);
				stubbs_hs_state.actor_unopposable[abs_idx] = unopp;
				prop_iterator_new(&pit, it.actor_index);
				for (prop = prop_iterator_next(&pit);
					prop;
					prop = prop_iterator_next(&pit))
				{
					if (prop->enemy && !prop->dead)
						prop->unopposable_enemy = unopp;
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_ai_vehicle_use_movement_positions_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long ai_ref = args[0].long_value;
		boolean enable = args[1].boolean_value != FALSE;
		struct ai_script_actor_reference_iterator it;
		struct actor_datum *actor;

		if (((unsigned long)ai_ref >> 30) == 0)
		{
			long enc_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(ai_ref);
			if (VALID_INDEX(enc_idx, STUBBS_MAX_DISGUISE_TRACK))
				stubbs_hs_state.enc_vehicle_move_pos[enc_idx] = enable;
		}
		ai_index_actor_iterator_new(ai_ref, &it);
		for (actor = ai_index_actor_iterator_next(&it);
			actor;
			actor = ai_index_actor_iterator_next(&it))
		{
			long abs_idx = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.actor_index);
			if (VALID_INDEX(abs_idx, MAXIMUM_ACTORS))
			{
				stubbs_hs_ensure_actor_slot(it.actor_index, actor);
				stubbs_hs_state.actor_vehicle_move_pos[abs_idx] = enable;
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_map_completed_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
		hs_return(thread_index, TRUE);
}

void stubbs_hs_modulo_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long a = args[0].long_value;
		long b = args[1].long_value;
		hs_return(thread_index, (b != 0 && !(a == (-2147483647L - 1L) && b == -1L)) ? (a % b) : 0);
	}
}

void stubbs_hs_objects_distance_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long list_index = args[0].long_value;
		long target_index = args[1].long_value;
		real minimum_distance = -1.0f;

		if (list_index != NONE && target_index != NONE && object_try_and_get(target_index))
		{
			real_point3d target_pos;
			long ref = NONE;
			long item_index;

			object_get_origin(target_index, &target_pos);
			for (item_index = object_list_get_first(list_index, &ref);
				item_index != NONE;
				item_index = object_list_get_next(list_index, &ref))
			{
				real_point3d item_pos;
				real dx;
				real dy;
				real dz;
				real dist;

				if (!object_try_and_get(item_index))
					continue;
				object_get_origin(item_index, &item_pos);
				dx = item_pos.x - target_pos.x;
				dy = item_pos.y - target_pos.y;
				dz = item_pos.z - target_pos.z;
				dist = (real)sqrt((double)dx * (double)dx + (double)dy * (double)dy + (double)dz * (double)dz);
				if (minimum_distance < 0.0f || dist < minimum_distance)
					minimum_distance = dist;
			}
		}
		hs_return(thread_index, stubbs_real_to_hs(minimum_distance));
	}
}

void stubbs_hs_object_distance_to_camera_point_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		short cp_idx = args[0].short_value;
		long obj_idx = args[1].long_value;
		real distance = -1.0f;
		struct scenario *scnr = global_scenario_try_and_get();

		if (scnr && cp_idx >= 0 && cp_idx < scnr->cutscene_camera_points.count && object_try_and_get(obj_idx))
		{
			struct scenario_cutscene_camera_point const *cp =
				TAG_BLOCK_GET_ELEMENT(&scnr->cutscene_camera_points, cp_idx, struct scenario_cutscene_camera_point);
			real_point3d pos;
			real dx;
			real dy;
			real dz;
			object_get_origin(obj_idx, &pos);
			dx = pos.x - cp->position.x;
			dy = pos.y - cp->position.y;
			dz = pos.z - cp->position.z;
			distance = (real)sqrt((double)dx * (double)dx + (double)dy * (double)dy + (double)dz * (double)dz);
		}
		hs_return(thread_index, stubbs_real_to_hs(distance));
	}
}

void stubbs_hs_object_region_destroyed_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum const *obj = object_try_and_get(args[0].long_value);
		char const *region_name = args[1].string_value;
		boolean destroyed = FALSE;

		if (obj && obj->object.regions_destroyed_flags != 0)
		{
			if (!region_name || !region_name[0])
			{
				destroyed = TRUE;
			}
			else
			{
				struct object_definition const *def = object_definition_get(obj->definition_index);
				long coll_idx = def ? def->object.collision_model.index : NONE;

				if (coll_idx != NONE)
				{
					struct collision_model const *cm = collision_model_definition_get(coll_idx);
					long i;

					for (i = 0; i < cm->resistance.regions.count; i++)
					{
						char const *rname = (char const *)tag_block_get_element_with_size(
							&cm->resistance.regions, i, 0x54);
						if (rname && !_stricmp(rname, region_name) &&
							TEST_FLAG(obj->object.regions_destroyed_flags, i))
						{
							destroyed = TRUE;
							break;
						}
					}
				}
			}
		}
		hs_return(thread_index, destroyed);
	}
}

void stubbs_hs_object_clone_state_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum *dst = object_try_and_get(args[0].long_value);
		struct object_datum const *src = object_try_and_get(args[1].long_value);
		if (dst && src)
		{
			object_set_position(args[0].long_value, &src->object.position, &src->object.forward, &src->object.up);
			dst->object.scale = src->object.scale;
			dst->object.regions_destroyed_flags = src->object.regions_destroyed_flags;
			memcpy(dst->object.region_permutations, src->object.region_permutations,
				sizeof(dst->object.region_permutations));
			memcpy(dst->object.base_change_colors, src->object.base_change_colors,
				sizeof(dst->object.base_change_colors));
			memcpy(dst->object.outgoing_change_colors, src->object.outgoing_change_colors,
				sizeof(dst->object.outgoing_change_colors));
			if (args[2].boolean_value)
			{
				dst->object.body_vitality = src->object.body_vitality;
				dst->object.shield_vitality = src->object.shield_vitality;
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_object_set_function_value_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct object_datum *obj = object_try_and_get(args[0].long_value);
		char const *fn = args[1].string_value;
		if (obj && fn && fn[0])
		{
			char ch = (char)tolower((unsigned char)fn[0]);
			short idx = (ch >= 'a' && ch <= 'd') ? (short)(ch - 'a') : 0;
			obj->object.outgoing_function_values[idx] = args[2].real_value;
		}
		hs_return(thread_index, 0);
	}
}

static boolean stubbs_str_contains_ci(char const *hay, char const *needle, size_t nlen)
{
	char const *p;

	if (!hay || !needle || nlen == 0U)
		return FALSE;
	for (p = hay; *p; p++)
	{
		size_t k;
		for (k = 0; k < nlen && p[k]; k++)
		{
			if (tolower((unsigned char)p[k]) != tolower((unsigned char)needle[k]))
				break;
		}
		if (k == nlen)
			return TRUE;
	}
	return FALSE;
}

static boolean stubbs_material_matches_query(char const *shader_name, char const *query)
{
	char const *q = query;

	if (!query || !query[0])
		return TRUE;
	if (!shader_name || !shader_name[0])
		return FALSE;
	while (*q)
	{
		size_t len = 0;
		while (*q == ' ' || *q == '_' || *q == '-')
			q++;
		if (!*q)
			break;
		while (q[len] && q[len] != ' ' && q[len] != '_' && q[len] != '-')
			len++;
		if (len >= 3 && stubbs_str_contains_ci(shader_name, q, len))
			return TRUE;
		q += len;
	}
	return FALSE;
}

void stubbs_hs_breakable_surfaces_broken_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		struct structure_bsp *bsp = global_structure_bsp_get();
		char const *query = args[0].string_value;
		boolean broken = FALSE;

		if (bsp)
		{
			long li;
			boolean any_broken = FALSE;
			boolean matched_name = FALSE;

			for (li = 0; li < bsp->lightmaps.count && !broken; li++)
			{
				struct structure_lightmap const *lm = TAG_BLOCK_GET_ELEMENT(
					&bsp->lightmaps, li, struct structure_lightmap);
				long mi;

				for (mi = 0; mi < lm->materials.count; mi++)
				{
					struct structure_material const *mat = TAG_BLOCK_GET_ELEMENT(
						&lm->materials, mi, struct structure_material);
					if (mat->breakable_surface_index != NONE &&
						!breakable_surface_extant(mat->breakable_surface_index))
					{
						char const *sname = mat->shader.index != NONE ? tag_get_name(mat->shader.index) : "";
						any_broken = TRUE;
						if (stubbs_material_matches_query(sname, query))
						{
							broken = TRUE;
							matched_name = TRUE;
							break;
						}
					}
				}
			}
			if (!matched_name && any_broken && bsp->breakable_surfaces.count == 1)
				broken = TRUE;
		}
		hs_return(thread_index, broken);
	}
}

void stubbs_hs_show_hud_help_text_for_player_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		long lp0 = local_player_get_player_index(0);
		struct player_datum const *p0 = lp0 != NONE ? player_try_and_get(lp0) : NULL;
		long player0_unit = p0 ? p0->unit_index : NONE;
		if (args[1].long_value == NONE || args[1].long_value == player0_unit)
			scripted_show_hud_help_text(args[0].boolean_value);
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_hud_show_special_attack_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		short idx = args[0].short_value;
		if (idx >= 0 && idx < 16)
		{
			if (args[1].boolean_value)
				stubbs_hs_state.special_attack_hud_mask |= (word)(1u << idx);
			else
				stubbs_hs_state.special_attack_hud_mask &= (word)~(1u << idx);
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_cinematic_clear_title_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		short i;
		if (cinematic_globals)
		{
			for (i = 0; i < 4; i++)
			{
				if (cinematic_globals->queued_titles[i].title_index == args[0].short_value || args[0].short_value == NONE)
				{
					cinematic_globals->queued_titles[i].title_index = NONE;
					cinematic_globals->queued_titles[i].time = 0;
				}
			}
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_image_effect_set_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_hs_state.prev_image_effect = stubbs_hs_state.active_image_effect;
		stubbs_hs_state.active_image_effect = args[0].short_value;
		stubbs_hs_state.imef_blend_start_tick = NONE;
		stubbs_hs_state.imef_blend_duration_ticks = 0;
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_image_effect_end_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	stubbs_hs_state.prev_image_effect = NONE;
	stubbs_hs_state.active_image_effect = NONE;
	stubbs_hs_state.imef_blend_start_tick = NONE;
	stubbs_hs_state.imef_blend_duration_ticks = 0;
	hs_return(thread_index, 0);
}

void stubbs_hs_image_effect_start_blend_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		real secs = args[1].real_value;
		stubbs_hs_state.prev_image_effect = stubbs_hs_state.active_image_effect;
		stubbs_hs_state.active_image_effect = args[0].short_value;
		stubbs_hs_state.imef_blend_start_tick = game_time_get();
		stubbs_hs_state.imef_blend_duration_ticks = secs > 0.0f ? (long)(secs * 30.0f) : 0;
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_camera_video_set_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		stubbs_hs_state.camera_video_point = args[0].short_value;
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_camera_video_enable_evaluate(short function_index, long thread_index, boolean initialize)
{
	union stubbs_hs_arg const *args =
		(union stubbs_hs_arg const *)hs_macro_function_evaluate(function_index, thread_index, initialize);
	if (args)
	{
		boolean en = args[0].boolean_value != FALSE;
		stubbs_hs_state.camera_video_enabled = en;
		if (en && stubbs_hs_state.camera_video_point >= 0)
		{
			struct scenario *scnr = global_scenario_try_and_get();
			struct structure_bsp *bsp = global_structure_bsp_get();
			if (scnr && bsp && stubbs_hs_state.camera_video_point < scnr->cutscene_camera_points.count)
			{
				struct scenario_cutscene_camera_point const *cp =
					TAG_BLOCK_GET_ELEMENT(&scnr->cutscene_camera_points, stubbs_hs_state.camera_video_point,
						struct scenario_cutscene_camera_point);
				struct location loc;

				scenario_location_from_point(&loc, &cp->position);
				if (loc.cluster_index >= 0 && loc.cluster_index < bsp->clusters.count)
				{
					unsigned long *pvs = structure_bsp_get_cluster_pvs(bsp, loc.cluster_index);
					object_pvs_set_camera_point(stubbs_hs_state.camera_video_point);
					if (object_header_data && pvs)
					{
						struct data_iterator it;
						struct object_header_datum *hdr;
						data_iterator_new(&it, object_header_data);
						while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
						{
							struct object_datum const *obj = (struct object_datum const *)hdr->datum;
							if (obj &&
								!TEST_FLAG(hdr->flags, _object_header_active_bit) &&
								TEST_FLAG(hdr->flags, _object_header_connected_to_map_bit) &&
								obj->object.location.cluster_index >= 0 &&
								obj->object.location.cluster_index < bsp->clusters.count &&
								BIT_VECTOR_TEST_FLAG(pvs, obj->object.location.cluster_index))
							{
								object_activate(it.datum_index);
							}
						}
					}
				}
			}
		}
		else if (!en && stubbs_hs_state.activation_camera_count == 0)
		{
			object_pvs_clear();
		}
		hs_return(thread_index, 0);
	}
}

void stubbs_hs_attract_mode_enable_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, 0);
}

void stubbs_hs_main_menu_show_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	hs_return(thread_index, 0);
}

void stubbs_hs_ui_map_first_load_evaluate(short function_index, long thread_index, boolean initialize)
{
	(void)function_index;
	(void)initialize;
	stubbs_hs_state.first_load_consumed = TRUE;
	hs_return(thread_index, FALSE);
}
