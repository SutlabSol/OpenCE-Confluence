/*
STUBBS_MP.C

Stubbs the Zombie competitive multiplayer module:
- Runtime arena spawn & anchor synthesizer (valid BSP leaf validation, zero .map edits)
- Humans vs. Zombies (Infection integration + Alpha Stubbs vs. Lesser Infected)
- Human Punchbowl weapons + dynamic arena weapons & optional Punchbowl vehicles
- Zombie Powers modes (Alpha Only / All Zombies / Melee Only)
- Hand PvP modes (Hijack with outgoing friendly-fire turn / Stun / Off)
- Punchbowl KOTH & Oddball fallback arena support
*/

#include "cseries.h"
#include "ai/ai_scenario_definitions.h"
#include "ai/ai_script.h"
#include "effects/effects.h"
#include "game/game.h"
#include "game/game_engine.h"
#include "game/players.h"
#include "math/real_math.h"
#include "memory/data.h"
#include "networking/network_game_globals.h"
#include "objects/damage.h"
#include "objects/object_types.h"
#include "objects/objects.h"
#include "scenario/scenario.h"
#include "scenario/scenario_definitions.h"
#include "units/units.h"

#include "confluence_modes.h"
#include "infection.h"
#include "stubbs_cache.h"
#include "stubbs_mp.h"

#include <math.h>
#include <string.h>

enum
{
	STUBBS_MP_MAX_SPAWNS = 32,
	STUBBS_MP_MAX_WEAPON_ANCHORS = 12,
	STUBBS_MP_MAX_VEHICLE_ANCHORS = 4,
	STUBBS_MP_MAX_HIJACKS = 16,
	STUBBS_MP_MAX_STUNS = 16,
	STUBBS_MP_WEAPON_RESPAWN_TICKS = 900, /* 30 seconds */
	STUBBS_MP_HIJACK_TICKS = 120,         /* 4 seconds */
	STUBBS_MP_STUN_TICKS = 75,            /* 2.5 seconds */
	STUBBS_GAME_ENGINE_ALL = 12,
};

struct stubbs_mp_hijack
{
	byte victim_slot;
	byte attacker_slot;
	short ticks_left;
};

struct stubbs_mp_stun
{
	byte victim_slot;
	byte pad;
	short ticks_left;
};

static struct
{
	boolean active;
	boolean arena_objects_spawned;

	struct player_starting_location spawns[STUBBS_MP_MAX_SPAWNS];
	short spawn_count;

	real_point3d hill_anchor;
	boolean has_hill_anchor;
	real_point3d ball_anchor;
	boolean has_ball_anchor;

	real_point3d weapon_anchors[STUBBS_MP_MAX_WEAPON_ANCHORS];
	short weapon_anchor_count;
	long weapon_objects[STUBBS_MP_MAX_WEAPON_ANCHORS];
	long weapon_respawn_tick[STUBBS_MP_MAX_WEAPON_ANCHORS];

	real_point3d vehicle_anchors[STUBBS_MP_MAX_VEHICLE_ANCHORS];
	short vehicle_anchor_count;
	long vehicle_objects[STUBBS_MP_MAX_VEHICLE_ANCHORS];

	byte alpha_mask[HALO_PORT_MAXIMUM_NETWORK_PLAYERS / 8];
	struct stubbs_mp_hijack hijacks[STUBBS_MP_MAX_HIJACKS];
	struct stubbs_mp_stun stuns[STUBBS_MP_MAX_STUNS];
} stubbs_mp;

static real stubbs_mp_dist_sq(real_point3d const *a, real_point3d const *b)
{
	real dx = a->x - b->x;
	real dy = a->y - b->y;
	real dz = a->z - b->z;
	return dx * dx + dy * dy + dz * dz;
}

static long stubbs_mp_player_by_slot(byte slot)
{
	struct data_iterator it;

	if (!player_data)
		return NONE;
	data_iterator_new(&it, player_data);
	while (data_iterator_next(&it))
	{
		if (DATUM_INDEX_TO_ABSOLUTE_INDEX(it.datum_index) == (long)slot)
			return it.datum_index;
	}
	return NONE;
}

static boolean stubbs_mp_add_spawn(real_point3d const *pt, real facing, real min_spacing)
{
	real min_sq = min_spacing * min_spacing;
	short i;
	struct player_starting_location *dst;

	if (!pt || stubbs_mp.spawn_count >= STUBBS_MP_MAX_SPAWNS)
		return FALSE;
	if (scenario_leaf_index_from_point(pt) == NONE)
		return FALSE;
	if (stubbs_mp.spawn_count > 0 && min_spacing > 0.0f)
	{
		for (i = 0; i < stubbs_mp.spawn_count; i++)
		{
			if (stubbs_mp_dist_sq(pt, &stubbs_mp.spawns[i].position) < min_sq)
				return FALSE;
		}
	}
	dst = &stubbs_mp.spawns[stubbs_mp.spawn_count];
	memset(dst, 0, sizeof(*dst));
	dst->position = *pt;
	dst->facing = facing;
	dst->team_index = (short)(stubbs_mp.spawn_count & 1);
	dst->structure_bsp_reference_index = 0;
	dst->game_types[0] = STUBBS_GAME_ENGINE_ALL;
	stubbs_mp.spawn_count++;
	return TRUE;
}

static void stubbs_mp_harvest_arena(void)
{
	struct scenario *scenario = global_scenario_try_and_get();
	short i, j, k;

	if (!scenario)
		return;

	/* 1. Scenario player starting locations */
	for (i = 0; i < scenario->players.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; i++)
	{
		struct player_starting_location *loc = TAG_BLOCK_GET_ELEMENT(
			&scenario->players, i, struct player_starting_location);
		if (loc)
			stubbs_mp_add_spawn(&loc->position, loc->facing, 1.2f);
	}

	/* 2. AI encounter player spawns, squad actor starting locations & firing positions */
	for (i = 0; i < scenario->ai_encounters.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; i++)
	{
		struct encounter_definition *enc = TAG_BLOCK_GET_ELEMENT(
			&scenario->ai_encounters, i, struct encounter_definition);
		if (!enc)
			continue;

		for (j = 0; j < enc->player_starting_locations.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; j++)
		{
			struct player_starting_location *loc = TAG_BLOCK_GET_ELEMENT(
				&enc->player_starting_locations, j, struct player_starting_location);
			if (loc)
				stubbs_mp_add_spawn(&loc->position, loc->facing, 1.4f);
		}
		for (j = 0; j < enc->squads.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; j++)
		{
			struct squad_definition *sq = TAG_BLOCK_GET_ELEMENT(
				&enc->squads, j, struct squad_definition);
			if (!sq)
				continue;
			for (k = 0; k < sq->starting_locations.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; k++)
			{
				struct actor_starting_location *al = TAG_BLOCK_GET_ELEMENT(
					&sq->starting_locations, k, struct actor_starting_location);
				if (al)
					stubbs_mp_add_spawn(&al->position, al->facing, 2.2f);
			}
		}
		for (j = 0; j < enc->firing_positions.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; j++)
		{
			struct firing_position_definition *fp = TAG_BLOCK_GET_ELEMENT(
				&enc->firing_positions, j, struct firing_position_definition);
			if (fp)
				stubbs_mp_add_spawn(&fp->position, 0.0f, 3.0f);
		}
	}

	/* 3. Any netgame flags */
	for (i = 0; i < scenario->netgame_flags.count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; i++)
	{
		struct scenario_netgame_flag *flag = TAG_BLOCK_GET_ELEMENT(
			&scenario->netgame_flags, i, struct scenario_netgame_flag);
		if (flag)
			stubbs_mp_add_spawn(&flag->position, flag->facing, 1.5f);
	}

	/* 4. Scenario placed bipeds and scenery */
	if (stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS)
	{
		long elem_size = 0;
		struct tag_block *bipeds = scenario_get_object_type_scenario_datums(scenario, _object_type_biped, &elem_size);
		if (bipeds && elem_size > 0)
		{
			for (i = 0; i < bipeds->count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; i++)
			{
				struct scenario_object_datum *obj = (struct scenario_object_datum *)tag_block_get_element_with_size(
					bipeds, i, elem_size);
				if (obj)
					stubbs_mp_add_spawn(&obj->position, obj->rotation.yaw, 2.5f);
			}
		}
	}
	if (stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS)
	{
		long elem_size = 0;
		struct tag_block *scenery = scenario_get_object_type_scenario_datums(scenario, _object_type_scenery, &elem_size);
		if (scenery && elem_size > 0)
		{
			for (i = 0; i < scenery->count && stubbs_mp.spawn_count < STUBBS_MP_MAX_SPAWNS; i++)
			{
				struct scenario_object_datum *obj = (struct scenario_object_datum *)tag_block_get_element_with_size(
					scenery, i, elem_size);
				if (obj)
				{
					real_point3d pt = obj->position;
					pt.z += 0.15f;
					stubbs_mp_add_spawn(&pt, obj->rotation.yaw, 3.0f);
				}
			}
		}
	}

	/* 5. Radial ring expansion around first valid spawn if map is sparse */
	if (stubbs_mp.spawn_count > 0 && stubbs_mp.spawn_count < 8)
	{
		real_point3d const base = stubbs_mp.spawns[0].position;
		static real const radii[2] = { 2.5f, 5.0f };
		short r;
		for (r = 0; r < 2 && stubbs_mp.spawn_count < 16; r++)
		{
			for (i = 0; i < 8 && stubbs_mp.spawn_count < 16; i++)
			{
				real ang = (real)i * 0.78539816f;
				real_point3d pt = base;
				pt.x += (real)cos((double)ang) * radii[r];
				pt.y += (real)sin((double)ang) * radii[r];
				stubbs_mp_add_spawn(&pt, ang + 3.1415926f, 1.2f);
			}
		}
	}

	/* Fallback: if nothing passed leaf test, keep first scenario player unvalidated so spawn never fails completely */
	if (stubbs_mp.spawn_count == 0 && scenario->players.count > 0)
	{
		struct player_starting_location *loc = TAG_BLOCK_GET_ELEMENT(
			&scenario->players, 0, struct player_starting_location);
		if (loc)
		{
			struct player_starting_location *dst = &stubbs_mp.spawns[0];
			memset(dst, 0, sizeof(*dst));
			dst->position = loc->position;
			dst->facing = loc->facing;
			dst->game_types[0] = STUBBS_GAME_ENGINE_ALL;
			stubbs_mp.spawn_count = 1;
		}
	}

	if (stubbs_mp.spawn_count <= 0)
		return;

	/* Pick hill anchor closest to centroid of all harvested arena spawns */
	{
		real_point3d centroid = { 0.0f, 0.0f, 0.0f };
		short best_idx = 0;
		real best_dist = 1e30f;

		for (i = 0; i < stubbs_mp.spawn_count; i++)
		{
			centroid.x += stubbs_mp.spawns[i].position.x;
			centroid.y += stubbs_mp.spawns[i].position.y;
			centroid.z += stubbs_mp.spawns[i].position.z;
		}
		centroid.x /= (real)stubbs_mp.spawn_count;
		centroid.y /= (real)stubbs_mp.spawn_count;
		centroid.z /= (real)stubbs_mp.spawn_count;

		for (i = 0; i < stubbs_mp.spawn_count; i++)
		{
			real d = stubbs_mp_dist_sq(&stubbs_mp.spawns[i].position, &centroid);
			if (d < best_dist)
			{
				best_dist = d;
				best_idx = i;
			}
		}
		stubbs_mp.hill_anchor = stubbs_mp.spawns[best_idx].position;
		stubbs_mp.has_hill_anchor = TRUE;
		stubbs_mp.ball_anchor = stubbs_mp.spawns[stubbs_mp.spawn_count / 2].position;
		stubbs_mp.has_ball_anchor = TRUE;
	}

	/* Pick up to 12 evenly spaced weapon anchors */
	{
		short want = MIN(stubbs_mp.spawn_count, STUBBS_MP_MAX_WEAPON_ANCHORS);
		for (i = 0; i < want; i++)
		{
			short idx = (short)((i * stubbs_mp.spawn_count) / want);
			stubbs_mp.weapon_anchors[i] = stubbs_mp.spawns[idx].position;
			stubbs_mp.weapon_anchors[i].z += 0.25f;
		}
		stubbs_mp.weapon_anchor_count = want;
	}

	/* Pick up to 4 well-separated vehicle anchors */
	for (i = 0; i < stubbs_mp.spawn_count && stubbs_mp.vehicle_anchor_count < STUBBS_MP_MAX_VEHICLE_ANCHORS; i++)
	{
		boolean ok = TRUE;
		for (j = 0; j < stubbs_mp.vehicle_anchor_count; j++)
		{
			if (stubbs_mp_dist_sq(&stubbs_mp.spawns[i].position, &stubbs_mp.vehicle_anchors[j]) < 36.0f)
			{
				ok = FALSE;
				break;
			}
		}
		if (ok)
		{
			stubbs_mp.vehicle_anchors[stubbs_mp.vehicle_anchor_count] = stubbs_mp.spawns[i].position;
			stubbs_mp.vehicle_anchors[stubbs_mp.vehicle_anchor_count].z += 0.35f;
			stubbs_mp.vehicle_anchor_count++;
		}
	}
}

static long stubbs_mp_spawn_object_at(long tag_index, real_point3d const *pos)
{
	struct object_placement_data placement;
	long obj;

	if (tag_index == NONE || !pos)
		return NONE;
	object_placement_data_new(&placement, tag_index, NONE);
	placement.position = *pos;
	obj = object_new(&placement);
	if (obj != NONE)
		object_set_automatic_deactivation(obj, FALSE);
	return obj;
}

static void stubbs_mp_spawn_initial_arena_objects(void)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	short i;

	if (!reg || !reg->valid)
		return;

	if (reg->mp_weapon_count > 0)
	{
		for (i = 0; i < stubbs_mp.weapon_anchor_count; i++)
		{
			long wtag = reg->mp_weapons[i % reg->mp_weapon_count];
			stubbs_mp.weapon_objects[i] = stubbs_mp_spawn_object_at(wtag, &stubbs_mp.weapon_anchors[i]);
			stubbs_mp.weapon_respawn_tick[i] = 0;
		}
	}
	if (confluence_stubbs_mp_vehicles() && reg->mp_vehicle_count > 0)
	{
		for (i = 0; i < stubbs_mp.vehicle_anchor_count; i++)
		{
			long vtag = reg->mp_vehicles[i % reg->mp_vehicle_count];
			stubbs_mp.vehicle_objects[i] = stubbs_mp_spawn_object_at(vtag, &stubbs_mp.vehicle_anchors[i]);
		}
	}
}

boolean stubbs_mp_active(void)
{
	return confluence_is_stubbs_map(NULL) && game_engine_running();
}

void stubbs_mp_initialize_for_new_map(void)
{
	short i;

	memset(&stubbs_mp, 0, sizeof(stubbs_mp));
	for (i = 0; i < STUBBS_MP_MAX_WEAPON_ANCHORS; i++)
		stubbs_mp.weapon_objects[i] = NONE;
	for (i = 0; i < STUBBS_MP_MAX_VEHICLE_ANCHORS; i++)
		stubbs_mp.vehicle_objects[i] = NONE;

	if (!stubbs_mp_active())
		return;

	stubbs_mp.active = TRUE;
	if (!network_game_distributed_client())
		ai_scripting_erase_all();
	stubbs_mp_harvest_arena();
}

void stubbs_mp_dispose_from_old_map(void)
{
	memset(&stubbs_mp, 0, sizeof(stubbs_mp));
}

void stubbs_mp_tick(void)
{
	long now = game_time_get();
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	short i;

	if (!stubbs_mp.active || !stubbs_mp_active())
		return;
	if (network_game_distributed_client())
		return;

	if (!stubbs_mp.arena_objects_spawned && now >= 1)
	{
		stubbs_mp.arena_objects_spawned = TRUE;
		ai_scripting_erase_all();
		stubbs_mp_spawn_initial_arena_objects();
	}

	/* Periodic arena weapon respawn (every 60 ticks check + 900 ticks delay after pickup/loss) */
	if (stubbs_mp.arena_objects_spawned && (now % 60) == 0 && reg && reg->valid && reg->mp_weapon_count > 0)
	{
		for (i = 0; i < stubbs_mp.weapon_anchor_count; i++)
		{
			boolean needs_respawn = FALSE;
			if (stubbs_mp.weapon_objects[i] == NONE)
			{
				needs_respawn = TRUE;
			}
			else
			{
				struct object_datum *obj = object_try_and_get(stubbs_mp.weapon_objects[i]);
				if (!obj || obj->object.parent_object_index != NONE)
					needs_respawn = TRUE;
			}
			if (needs_respawn)
			{
				if (stubbs_mp.weapon_respawn_tick[i] == 0)
					stubbs_mp.weapon_respawn_tick[i] = now + STUBBS_MP_WEAPON_RESPAWN_TICKS;
				else if (now >= stubbs_mp.weapon_respawn_tick[i])
				{
					long wtag = reg->mp_weapons[i % reg->mp_weapon_count];
					stubbs_mp.weapon_objects[i] = stubbs_mp_spawn_object_at(wtag, &stubbs_mp.weapon_anchors[i]);
					stubbs_mp.weapon_respawn_tick[i] = 0;
				}
			}
			else
			{
				stubbs_mp.weapon_respawn_tick[i] = 0;
			}
		}
	}

	/* Active Hand PvP hijacks: orient hijacked player toward nearest human teammate & fire */
	for (i = 0; i < STUBBS_MP_MAX_HIJACKS; i++)
	{
		long vp_idx;
		struct player_datum *vp;
		struct unit_datum *vu;
		struct data_iterator it;
		struct player_datum *other;
		long best_unit = NONE;
		real best_dsq = 1e30f;

		if (stubbs_mp.hijacks[i].ticks_left <= 0)
			continue;
		stubbs_mp.hijacks[i].ticks_left--;
		vp_idx = stubbs_mp_player_by_slot(stubbs_mp.hijacks[i].victim_slot);
		vp = vp_idx != NONE ? player_try_and_get(vp_idx) : NULL;
		vu = (vp && !vp->quit_out_of_game && vp->unit_index != NONE) ? unit_try_and_get(vp->unit_index) : NULL;
		if (!vu || TEST_FLAG(vu->object.damage_flags, _object_dead_bit) || stubbs_mp.hijacks[i].ticks_left <= 0)
		{
			stubbs_mp.hijacks[i].ticks_left = 0;
			continue;
		}
		if (player_data)
		{
			data_iterator_new(&it, player_data);
			while ((other = (struct player_datum *)data_iterator_next(&it)) != NULL)
			{
				struct unit_datum *ou;
				real dsq;
				if (it.datum_index == vp_idx || other->quit_out_of_game || other->unit_index == NONE)
					continue;
				if (other->team_index != vp->team_index)
					continue;
				ou = unit_try_and_get(other->unit_index);
				if (!ou || TEST_FLAG(ou->object.damage_flags, _object_dead_bit))
					continue;
				dsq = stubbs_mp_dist_sq(&vu->object.position, &ou->object.position);
				if (dsq < best_dsq)
				{
					best_dsq = dsq;
					best_unit = other->unit_index;
				}
			}
		}
		if (best_unit != NONE)
		{
			struct unit_datum *tu = unit_try_and_get(best_unit);
			if (tu)
			{
				real_vector3d dir;
				dir.i = tu->object.position.x - vu->object.position.x;
				dir.j = tu->object.position.y - vu->object.position.y;
				dir.k = tu->object.position.z - vu->object.position.z;
				if (normalize3d(&dir) > 0.001f)
				{
					vu->unit.desired_aiming_vector = dir;
					vu->unit.desired_facing_vector = dir;
					vu->unit.desired_looking_vector = dir;
				}
			}
		}
		if ((now & 3) != 0)
		{
			SET_FLAG(vu->unit.control_flags, _unit_control_weapon_primary_trigger_bit, TRUE);
			vu->unit.primary_trigger = 1.0f;
		}
	}

	/* Active Hand PvP stuns: suppress speed and damp horizontal motion */
	for (i = 0; i < STUBBS_MP_MAX_STUNS; i++)
	{
		long vp_idx;
		struct player_datum *vp;
		struct unit_datum *vu;

		if (stubbs_mp.stuns[i].ticks_left <= 0)
			continue;
		stubbs_mp.stuns[i].ticks_left--;
		vp_idx = stubbs_mp_player_by_slot(stubbs_mp.stuns[i].victim_slot);
		vp = vp_idx != NONE ? player_try_and_get(vp_idx) : NULL;
		vu = (vp && !vp->quit_out_of_game && vp->unit_index != NONE) ? unit_try_and_get(vp->unit_index) : NULL;
		if (!vu || TEST_FLAG(vu->object.damage_flags, _object_dead_bit) || stubbs_mp.stuns[i].ticks_left <= 0)
		{
			if (vp && vp->speed_multiplier < 0.9f)
				vp->speed_multiplier = 1.0f;
			stubbs_mp.stuns[i].ticks_left = 0;
			continue;
		}
		vp->speed_multiplier = 0.25f;
		vu->object.translational_velocity.i *= 0.4f;
		vu->object.translational_velocity.j *= 0.4f;
	}
}

short stubbs_mp_spawn_count(void)
{
	return stubbs_mp.spawn_count;
}

struct player_starting_location *stubbs_mp_spawn_get(short index)
{
	if (!VALID_INDEX(index, stubbs_mp.spawn_count))
		return NULL;
	return &stubbs_mp.spawns[index];
}

long stubbs_mp_select_player_biped(long player_index)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : 0;

	if (!reg || !reg->valid)
		return NONE;
	if (infection_enabled())
	{
		if (infection_player_is_zombie(player_index))
		{
			if (stubbs_mp_player_is_alpha(player_index))
				return reg->stubbs_biped_tag;
			if (reg->zombie_biped_count > 0)
				return reg->zombie_bipeds[(slot >= 0 ? slot : 0) % reg->zombie_biped_count];
			return reg->stubbs_biped_tag;
		}
		if (reg->human_biped_count > 0)
			return reg->human_bipeds[(slot >= 0 ? slot : 0) % reg->human_biped_count];
	}
	return reg->stubbs_biped_tag;
}

void stubbs_mp_give_human_weapons(long player_index)
{
	struct player_datum *player = player_try_and_get(player_index);
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : 0;
	short k, give_count;

	if (network_game_distributed_client() || !player || player->unit_index == NONE)
		return;
	if (!reg || !reg->valid || reg->mp_weapon_count <= 0)
		return;

	give_count = (short)MIN(2, reg->mp_weapon_count);
	for (k = 0; k < give_count; k++)
	{
		long wtag = reg->mp_weapons[((slot >= 0 ? slot : 0) + k) % reg->mp_weapon_count];
		struct object_placement_data placement;
		long wobj;

		if (wtag == NONE)
			continue;
		object_placement_data_new(&placement, wtag, NONE);
		wobj = object_new(&placement);
		if (wobj != NONE)
		{
			if (!unit_add_weapon_to_inventory(player->unit_index, wobj, k == 0 ? 2 : 0))
				object_delete(wobj);
		}
	}
}

boolean stubbs_mp_player_has_powers(long player_index)
{
	enum stubbs_zombie_powers_mode mode = confluence_stubbs_zombie_powers();

	if (mode == _stubbs_zombie_powers_melee_only)
		return FALSE;
	if (infection_enabled())
	{
		if (!infection_player_is_zombie(player_index))
			return FALSE;
		if (mode == _stubbs_zombie_powers_all_zombies)
			return TRUE;
		return stubbs_mp_player_is_alpha(player_index);
	}
	return TRUE;
}

boolean stubbs_mp_player_is_alpha(long player_index)
{
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;

	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return FALSE;
	return (stubbs_mp.alpha_mask[slot >> 3] & (byte)(1u << (slot & 7))) != 0;
}

void stubbs_mp_set_alpha_player(long player_slot, boolean is_alpha)
{
	if (!VALID_INDEX(player_slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;
	if (is_alpha)
		stubbs_mp.alpha_mask[player_slot >> 3] |= (byte)(1u << (player_slot & 7));
	else
		stubbs_mp.alpha_mask[player_slot >> 3] &= (byte)~(1u << (player_slot & 7));
}

void stubbs_mp_get_alpha_mask(byte *out_mask, long byte_count)
{
	if (!out_mask || byte_count <= 0)
		return;
	memset(out_mask, 0, (size_t)byte_count);
	memcpy(out_mask, stubbs_mp.alpha_mask, (size_t)MIN(byte_count, (long)sizeof(stubbs_mp.alpha_mask)));
}

void stubbs_mp_apply_alpha_mask(byte const *in_mask, long byte_count)
{
	if (!in_mask || byte_count <= 0)
		return;
	memcpy(stubbs_mp.alpha_mask, in_mask, (size_t)MIN(byte_count, (long)sizeof(stubbs_mp.alpha_mask)));
}

boolean stubbs_mp_handle_hand_pvp(long attacker_player_index, long target_player_index)
{
	long a_slot = attacker_player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(attacker_player_index) : NONE;
	long t_slot = target_player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(target_player_index) : NONE;
	struct player_datum *tp = player_try_and_get(target_player_index);
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	enum stubbs_hand_pvp_mode mode = confluence_stubbs_hand_pvp();
	short i;

	if (!stubbs_mp_active() || !tp || tp->unit_index == NONE ||
		!VALID_INDEX(a_slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) ||
		!VALID_INDEX(t_slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
	{
		return FALSE;
	}

	if (mode == _stubbs_hand_pvp_hijack)
	{
		for (i = 0; i < STUBBS_MP_MAX_HIJACKS; i++)
		{
			if (stubbs_mp.hijacks[i].ticks_left <= 0 || stubbs_mp.hijacks[i].victim_slot == (byte)t_slot)
			{
				stubbs_mp.hijacks[i].victim_slot = (byte)t_slot;
				stubbs_mp.hijacks[i].attacker_slot = (byte)a_slot;
				stubbs_mp.hijacks[i].ticks_left = STUBBS_MP_HIJACK_TICKS;
				return TRUE;
			}
		}
		return TRUE;
	}
	else if (mode == _stubbs_hand_pvp_stun)
	{
		for (i = 0; i < STUBBS_MP_MAX_STUNS; i++)
		{
			if (stubbs_mp.stuns[i].ticks_left <= 0 || stubbs_mp.stuns[i].victim_slot == (byte)t_slot)
			{
				stubbs_mp.stuns[i].victim_slot = (byte)t_slot;
				stubbs_mp.stuns[i].ticks_left = STUBBS_MP_STUN_TICKS;
				break;
			}
		}
	}

	/* Stun (0.25) or Off (0.30 claw swipe damage) */
	if (reg && reg->brain_eat_jpt_tag != NONE)
	{
		struct object_datum const *to = object_try_and_get(tp->unit_index);
		if (to)
		{
			struct player_datum *ap = player_try_and_get(attacker_player_index);
			struct damage_data dd;
			damage_data_new(&dd, reg->brain_eat_jpt_tag);
			dd.origin = to->object.position;
			dd.epicenter = dd.origin;
			dd.owner_player_index = attacker_player_index;
			dd.owner_object_index = ap ? ap->unit_index : NONE;
			dd.owner_team_index = ap ? (short)ap->team_index : 1;
			dd.scale = (mode == _stubbs_hand_pvp_stun) ? 0.35f : 0.45f;
			object_cause_damage(&dd, tp->unit_index, NONE, NONE, NONE, NULL);
		}
	}
	else
	{
		struct unit_datum *tu = unit_try_and_get(tp->unit_index);
		if (tu)
		{
			real dmg = (mode == _stubbs_hand_pvp_stun) ? 0.25f : 0.30f;
			tu->object.body_vitality = MAX(0.0f, tu->object.body_vitality - dmg);
			if (tu->object.body_vitality <= 0.0f)
				unit_kill(tp->unit_index);
		}
	}
	return TRUE;
}

boolean stubbs_mp_allow_hijacked_friendly_fire(long attacker_player_index)
{
	long slot;
	short i;

	if (!stubbs_mp.active || attacker_player_index == NONE)
		return FALSE;
	slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(attacker_player_index);
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return FALSE;
	for (i = 0; i < STUBBS_MP_MAX_HIJACKS; i++)
	{
		if (stubbs_mp.hijacks[i].ticks_left > 0 && stubbs_mp.hijacks[i].victim_slot == (byte)slot)
			return TRUE;
	}
	return FALSE;
}

void stubbs_mp_get_hijacks(byte *out_victims, byte *out_attackers, short max_count)
{
	short i;

	if (out_victims && max_count > 0)
		memset(out_victims, 0xFF, (size_t)max_count);
	if (out_attackers && max_count > 0)
		memset(out_attackers, 0xFF, (size_t)max_count);
	if (!out_victims || !out_attackers || max_count <= 0)
		return;
	for (i = 0; i < MIN(max_count, (short)STUBBS_MP_MAX_HIJACKS); i++)
	{
		if (stubbs_mp.hijacks[i].ticks_left > 0)
		{
			out_victims[i] = stubbs_mp.hijacks[i].victim_slot;
			out_attackers[i] = stubbs_mp.hijacks[i].attacker_slot;
		}
	}
}

void stubbs_mp_apply_hijacks(byte const *in_victims, byte const *in_attackers, short max_count)
{
	short i;

	if (!in_victims || !in_attackers || max_count <= 0)
		return;
	for (i = 0; i < STUBBS_MP_MAX_HIJACKS; i++)
	{
		if (i < max_count && in_victims[i] != 0xFF && in_attackers[i] != 0xFF)
		{
			stubbs_mp.hijacks[i].victim_slot = in_victims[i];
			stubbs_mp.hijacks[i].attacker_slot = in_attackers[i];
			stubbs_mp.hijacks[i].ticks_left = STUBBS_MP_HIJACK_TICKS;
		}
		else
		{
			stubbs_mp.hijacks[i].ticks_left = 0;
		}
	}
}

boolean stubbs_mp_get_hill_fallback(real_point3d *out_center)
{
	if (!stubbs_mp.has_hill_anchor)
		return FALSE;
	if (out_center)
		*out_center = stubbs_mp.hill_anchor;
	return TRUE;
}

boolean stubbs_mp_get_ball_fallback(real_point3d *out_pos)
{
	if (!stubbs_mp.has_ball_anchor)
		return FALSE;
	if (out_pos)
		*out_pos = stubbs_mp.ball_anchor;
	return TRUE;
}
