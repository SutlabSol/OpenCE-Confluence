/*
STUBBS_GAMEPLAY.C

Stubbs the Zombie gameplay parity & Co-op / MP power sync:
- 3rd-person over-shoulder camera & collision wall pullback
- Brain-Eat melee lunge/bite + AI Zombie Conversion (dynamic Co-op cap)
- 4 Zombie Powers ([F] Flatulence, [G] Gut Grenade, [2] Bowling Head, [3] Severed Hand & Possession + [Q] Abandon)
- [4] Horde Whistle rally
- Compact bottom-center Zombie-Green Power HUD strip + Possession & Dance Auto-Pass banners
- a45_dance -> a50_maul 3s auto-pass (suppressed in Versus MP)
- Network state & request packets (_distributed_message_confluence_stubbs = 109,
  _distributed_message_confluence_stubbs_request = 110)
*/

#include "cseries.h"
#include "errors.h"

#include "ai/ai.h"
#include "ai/ai_script.h"
#include "ai/actions.h"
#include "ai/actors.h"
#include "camera/director.h"
#include "cutscene/cinematics.h"
#include "effects/effects.h"
#include "game/game.h"
#include "game/game_engine.h"
#include "game/game_globals.h"
#include "game/players.h"
#include "input/input.h"
#include "interface/hud.h"
#include "interface/hud_messaging.h"
#include "interface/ui_widget.h"
#include "items/weapons.h"
#include "main/console.h"
#include "main/main.h"
#include "math/real_math.h"
#include "memory/data.h"
#include "models/model_animation_definitions.h"
#include "networking/network_game_globals.h"
#include "networking/network_game_manager.h"
#include "objects/damage.h"
#include "objects/object_definitions.h"
#include "objects/objects.h"
#include "physics/collision_model_definitions.h"
#include "physics/collisions.h"
#include "rasterizer/rasterizer_text.h"
#include "render/render.h"
#include "scenario/scenario.h"
#include "scenario/scenario_definitions.h"
#include "sound/game_sound.h"
#include "sound/sound_manager.h"
#include "text/draw_string.h"
#include "text/font_group.h"
#include "text/unicode.h"
#include "units/bipeds.h"
#include "units/unit_definitions.h"
#include "units/units.h"

#include "confluence_modes.h"
#include "infection.h"
#include "network_chat.h"
#include "network_coop.h"
#include "network_distributed.h"
#include "stubbs_cache.h"
#include "stubbs_gameplay.h"
#include "stubbs_hs.h"
#include "stubbs_hud_art.h"
#include "stubbs_mp.h"

#include <math.h>
#include <string.h>

enum
{
	STUBBS_GP_SYNC_VERSION = 1,
	STUBBS_HEAD_FUSE_TICKS = 240,     /* 8.0 seconds steerable bowling head */
	STUBBS_GRAPPLE_DURATION = 42,     /* 1.4 seconds synced brain-eat grapple */
	STUBBS_GRAPPLE_BITE_TICK = 18,
	STUBBS_GRAPPLE_KILL_TICK = 36,
	STUBBS_FART_STUN_TICKS = 150,     /* 5.0 seconds human gag/stun */
	STUBBS_GUT_FUSE_TICKS = 75,       /* 2.5 seconds sticky gut grenade fuse */
	STUBBS_RESURRECT_DELAY_TICKS = 75,/* 2.5 seconds delayed corpse rise */
	STUBBS_WHISTLE_RALLY_TICKS = 180, /* 6.0 seconds horde rally */
	STUBBS_MELEE_COMBO_WINDOW = 28,
	STUBBS_LIMB_MAX_USES = 6,
	STUBBS_MAX_ALLY_ZOMBIES = 64,
	STUBBS_MAX_PROTECTED_UNITS = 64,
	STUBBS_MAX_GUT_TRACK = 8,
	STUBBS_MAX_STUNNED = 32,
	STUBBS_MAX_PENDING_RES = 32,
	STUBBS_POWER_COST = 100,
	STUBBS_POWER_RECHARGE_PERIOD = 2, /* Versus MP only */
	STUBBS_SYNC_INTERVAL_TICKS = 4,

	STUBBS_REQ_FART = 1,
	STUBBS_REQ_GUT = 2,
	STUBBS_REQ_HEAD = 3,
	STUBBS_REQ_HAND = 4,
	STUBBS_REQ_ABANDON = 5,
	STUBBS_REQ_WHISTLE = 6,
	STUBBS_REQ_BRAIN_EAT = 7,
	STUBBS_REQ_EXIT_VEHICLE = 8,
	STUBBS_REQ_FINISH = 9,
	STUBBS_REQ_SHOVE = 10,
	STUBBS_REQ_MELEE_COMBO = 11,
	STUBBS_REQ_HAND_LEAP = 12,
};

struct distributed_confluence_stubbs_state
{
	byte version;
	byte dance_countdown_ticks;
	byte flags;
	byte mp_hand_pvp_mode;
	byte mp_powers_mode;
	byte mp_vehicles;
	byte reserved0;
	byte reserved1;
	byte alpha_mask[HALO_PORT_MAXIMUM_NETWORK_PLAYERS / 8];
	byte power_nibbles[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	byte hijack_victim[16];
	byte hijack_attacker[16];
};

struct distributed_confluence_stubbs_request
{
	byte version;
	byte player_slot;
	byte action;
	byte reserved;
	real_vector3d aim_forward;
};

static struct
{
	boolean active;
	boolean dance_map;

	short power_charge[HALO_PORT_MAXIMUM_NETWORK_PLAYERS][4];
	byte synced_power_nibbles[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long last_melee_tick[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long last_shove_tick[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	short melee_combo_step[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long melee_combo_window[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	short limb_uses_left[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];

	/* Active synced brain-eat grapple */
	long grapple_victim[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	short grapple_ticks[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	byte grapple_style[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	boolean grapple_finish_flag[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];

	/* Active player thrown head & hand scouts / possession */
	long head_obj[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long head_fuse[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long hand_obj[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long possessed_obj[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long possess_hand_visual[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long saved_stubbs_obj[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	short possessed_orig_team[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];

	/* Active sticky gut grenades */
	struct
	{
		long obj;
		long stick_target;
		real_vector3d stick_offset;
		short fuse_ticks;
		long owner_unit;
		long owner_player;
		short owner_team;
		boolean active;
	} gut_proj[STUBBS_MAX_GUT_TRACK];

	/* Stunned / gagged human victims */
	struct
	{
		long obj;
		short ticks_left;
		boolean active;
	} stunned[STUBBS_MAX_STUNNED];

	/* Delayed human-to-zombie corpse resurrection queue */
	struct
	{
		long corpse_obj;
		long human_tag;
		real_point3d pos;
		real_vector3d fwd;
		short team_index;
		short ticks_left;
		boolean active;
	} pending_res[STUBBS_MAX_PENDING_RES];

	/* Ally converted zombie tracking & Whistle horde rally */
	long ally_zombies[STUBBS_MAX_ALLY_ZOMBIES];
	short ally_zombie_count;
	real_point3d whistle_rally_pos;
	short whistle_rally_ticks;
	long recent_victim_obj[32];
	long recent_victim_tag[32];
	long recent_victim_team[32];
	real_point3d recent_victim_pos[32];
	boolean recent_victim_valid[32];
	short recent_victim_cursor;

	/* Protected scripted units */
	long unpossessable_objs[STUBBS_MAX_PROTECTED_UNITS];
	short unpossessable_count;
	long unfinishable_objs[STUBBS_MAX_PROTECTED_UNITS];
	short unfinishable_count;
	long cannot_die_objs[STUBBS_MAX_PROTECTED_UNITS];
	short cannot_die_count;
	long cannot_lose_regions_objs[STUBBS_MAX_PROTECTED_UNITS];
	short cannot_lose_regions_count;

	/* Edge detection for local keyboard inputs */
	boolean prev_key_f;
	boolean prev_key_g;
	boolean prev_key_2;
	boolean prev_key_3;
	boolean prev_key_q;
	boolean prev_key_4;
	boolean prev_key_v;
	boolean prev_key_e;
	boolean prev_key_lmb;
	boolean prev_key_rmb;
	boolean prev_dance_keys[4];
	short vehicle_seated_ticks;

	long last_sync_tick;
} stubbs_gp;

extern int platform_stubbs_key_down(int key_id);

static void stubbs_obj_set_add_remove(long *arr, short *count, long obj_idx, boolean add)
{
	short i;

	if (obj_idx == NONE)
		return;
	for (i = 0; i < *count; i++)
	{
		if (arr[i] == obj_idx)
		{
			if (!add)
			{
				arr[i] = arr[*count - 1];
				(*count)--;
			}
			return;
		}
	}
	if (add && *count < STUBBS_MAX_PROTECTED_UNITS)
		arr[(*count)++] = obj_idx;
}

static boolean stubbs_obj_set_contains(long const *arr, short count, long obj_idx)
{
	short i;

	if (obj_idx == NONE)
		return FALSE;
	for (i = 0; i < count; i++)
	{
		if (arr[i] == obj_idx)
			return TRUE;
	}
	return FALSE;
}

static long stubbs_gp_active_player_count(void)
{
	struct data_iterator it;
	struct player_datum *p;
	long n = 0;

	if (!player_data)
		return 1;
	data_iterator_new(&it, player_data);
	while ((p = (struct player_datum *)data_iterator_next(&it)) != NULL)
	{
		if (!p->quit_out_of_game)
			n++;
	}
	return n > 0 ? n : 1;
}

static short stubbs_gp_ally_zombie_cap(void)
{
	long players;

	if (stubbs_mp_active())
		return 0;
	if (!network_coop_active() && game_connection() == _game_connection_local)
		return 32;
	players = stubbs_gp_active_player_count();
	return (short)PIN(300L / players, 4L, (long)STUBBS_MAX_ALLY_ZOMBIES);
}

static boolean stubbs_tag_is_zombie_or_stubbs(long tag_index)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	int i;

	if (!reg || !reg->valid || tag_index == NONE)
		return TRUE;
	if (tag_index == reg->stubbs_biped_tag || tag_index == reg->hand_biped_tag || tag_index == reg->head_vehi_tag)
		return TRUE;
	for (i = 0; i < reg->zombie_biped_count; i++)
	{
		if (reg->zombie_bipeds[i] == tag_index)
			return TRUE;
	}
	return FALSE;
}

static boolean stubbs_tag_is_human(long tag_index)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	int i;

	if (!reg || !reg->valid || tag_index == NONE)
		return FALSE;
	for (i = 0; i < reg->human_biped_count; i++)
	{
		if (reg->human_bipeds[i] == tag_index)
			return TRUE;
	}
	return FALSE;
}

static real stubbs_dist3d(real_point3d const *a, real_point3d const *b)
{
	real dx = a->x - b->x;
	real dy = a->y - b->y;
	real dz = a->z - b->z;
	return (real)sqrt((double)dx * (double)dx + (double)dy * (double)dy + (double)dz * (double)dz);
}

static void stubbs_apply_aoe_damage(
	real_point3d const *center,
	real radius,
	real amount,
	long attacker_unit,
	long attacker_player,
	long jpt_tag,
	short attacker_team)
{
	struct data_iterator it;
	struct object_header_datum *hdr;

	if (!object_header_data)
		return;
	if (jpt_tag != NONE)
	{
		struct damage_data dd;
		damage_data_new(&dd, jpt_tag);
		dd.origin = *center;
		dd.epicenter = *center;
		dd.owner_object_index = attacker_unit;
		dd.owner_player_index = attacker_player;
		dd.owner_team_index = attacker_team;
		dd.scale = 1.0f;
		area_of_effect_cause_damage(&dd, NONE);
		return;
	}
	data_iterator_new(&it, object_header_data);
	while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
	{
		struct unit_datum *target;
		real d;

		if (it.datum_index == attacker_unit || hdr->type != _object_type_biped)
			continue;
		target = (struct unit_datum *)object_try_and_get(it.datum_index);
		if (!target || TEST_FLAG(target->object.damage_flags, _object_dead_bit))
			continue;
		if (target->object.owner_team_index == attacker_team &&
			!stubbs_mp_allow_hijacked_friendly_fire(attacker_player))
		{
			continue;
		}
		d = stubbs_dist3d(center, &target->object.position);
		if (d <= radius)
		{
			real falloff = 1.0f - (d / MAX(0.1f, radius)) * 0.5f;
			target->object.body_vitality = MAX(0.0f, target->object.body_vitality - amount * falloff);
			target->object.recent_body_damage += amount * falloff;
			if (target->object.body_vitality <= 0.0f && !stubbs_gameplay_is_unit_cannot_die(it.datum_index))
			{
				target->unit.attackers[0].game_time_stamp = (unsigned long)game_time_get();
				target->unit.attackers[0].damage_inflicted = amount * falloff;
				target->unit.attackers[0].object_index = attacker_unit;
				target->unit.attackers[0].player_index = attacker_player;
				unit_kill(it.datum_index);
			}
		}
	}
}

static long stubbs_find_nearest_enemy_biped(
	long self_unit_index,
	short self_team,
	real_point3d const *origin,
	real max_dist,
	boolean humans_only)
{
	struct data_iterator it;
	struct object_header_datum *hdr;
	long best = NONE;
	real best_d = max_dist;

	if (!object_header_data)
		return NONE;
	data_iterator_new(&it, object_header_data);
	while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
	{
		struct unit_datum const *u;
		real d;

		if (it.datum_index == self_unit_index || hdr->type != _object_type_biped)
			continue;
		u = (struct unit_datum const *)object_try_and_get(it.datum_index);
		if (!u || TEST_FLAG(u->object.damage_flags, _object_dead_bit))
			continue;
		if (u->object.owner_team_index == self_team)
			continue;
		if (humans_only && !stubbs_tag_is_human(u->definition_index))
			continue;
		d = stubbs_dist3d(origin, &u->object.position);
		if (d <= best_d)
		{
			best_d = d;
			best = it.datum_index;
		}
	}
	return best;
}

static boolean stubbs_unit_is_friendly_zombie_npc(
	struct unit_datum const *u,
	short self_team)
{
	if (!u || TEST_FLAG(u->object.damage_flags, _object_dead_bit) || u->unit.player_index != NONE)
		return FALSE;
	if (stubbs_tag_is_human(u->definition_index))
		return FALSE;
	if (u->object.owner_team_index == self_team ||
		u->object.owner_team_index == 1 ||
		u->object.owner_team_index == 6 ||
		stubbs_tag_is_zombie_or_stubbs(u->definition_index))
	{
		return TRUE;
	}
	return FALSE;
}

static long stubbs_find_nearest_friendly_zombie(
	long self_unit_index,
	short self_team,
	real_point3d const *origin,
	real_vector3d const *fwd_opt,
	real max_dist)
{
	struct data_iterator it;
	struct object_header_datum *hdr;
	long best = NONE;
	real best_d = max_dist;

	if (!object_header_data || !origin)
		return NONE;
	data_iterator_new(&it, object_header_data);
	while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
	{
		struct unit_datum const *u;
		real d;
		real dot = 1.0f;

		if (it.datum_index == self_unit_index || hdr->type != _object_type_biped)
			continue;
		u = (struct unit_datum const *)object_try_and_get(it.datum_index);
		if (!stubbs_unit_is_friendly_zombie_npc(u, self_team))
			continue;
		d = stubbs_dist3d(origin, &u->object.position);
		if (d > max_dist)
			continue;
		if (fwd_opt && d > 1.45f)
		{
			real dx = u->object.position.x - origin->x;
			real dy = u->object.position.y - origin->y;
			dot = dx * fwd_opt->i + dy * fwd_opt->j;
			if (dot < -0.15f)
				continue;
		}
		if (d <= best_d)
		{
			best_d = d;
			best = it.datum_index;
		}
	}
	return best;
}

static boolean stubbs_unit_attacked_by_zombie_or_player(
	struct unit_datum const *vu)
{
	short a;
	unsigned long now;

	if (!vu)
		return FALSE;
	now = (unsigned long)game_time_get();
	for (a = 0; a < MAXIMUM_ATTACKERS_PER_UNIT; a++)
	{
		struct unit_attacker const *att = &vu->unit.attackers[a];

		if (att->game_time_stamp == 0 || (now - att->game_time_stamp) > 300UL)
			continue;
		if (att->player_index != NONE)
			return TRUE;
		if (att->object_index != NONE)
		{
			struct unit_datum const *au = unit_try_and_get(att->object_index);
			if (au && (au->unit.player_index != NONE ||
				au->object.owner_team_index == 1 ||
				au->object.owner_team_index == 6 ||
				stubbs_tag_is_zombie_or_stubbs(au->definition_index)))
			{
				return TRUE;
			}
		}
	}
	return FALSE;
}

static void stubbs_swap_player_unit(long player_index, long target_unit_index)
{
	struct player_datum *player = player_try_and_get(player_index);
	struct unit_datum *unit = target_unit_index != NONE ? unit_try_and_get(target_unit_index) : NULL;
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;
	boolean is_possessed_host = (VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) &&
		!stubbs_mp_active() && stubbs_gp.possessed_obj[slot] == target_unit_index);

	if (!player || !unit)
		return;
	if (player->unit_index != NONE && player->unit_index != target_unit_index)
	{
		struct unit_datum *old_u = unit_try_and_get(player->unit_index);
		if (old_u)
		{
			old_u->unit.player_index = NONE;
			unit_set_actively_controlled(player->unit_index, FALSE);
		}
	}
	unit->object.owner_player_index = player_index;
	unit->object.owner_team_index = is_possessed_host ? 9 : (short)player->team_index;
	unit->unit.player_index = player_index;
	if (scenario_get_game_globals()->grenades.count == 0)
	{
		unit->unit.current_grenade_index = NONE;
		unit->unit.desired_grenade_index = NONE;
	}
	player->unit_index = target_unit_index;
	player->dead_unit_index = NONE;
	unit_set_actively_controlled(target_unit_index, TRUE);
	if (player->local_player_index != NONE)
		player_control_new_unit(player->local_player_index, target_unit_index);
}

static boolean stubbs_ci_substr(char const *hay, char const *needle)
{
	size_t nlen;
	char const *p;

	if (!hay || !needle || !*needle)
		return FALSE;
	nlen = strlen(needle);
	for (p = hay; *p; p++)
	{
		size_t i;
		for (i = 0; i < nlen && p[i]; i++)
		{
			if (tolower((unsigned char)p[i]) != tolower((unsigned char)needle[i]))
				break;
		}
		if (i == nlen)
			return TRUE;
	}
	return FALSE;
}

static boolean stubbs_unit_start_anim_matching(
	long unit_index,
	char const *exact_name,
	char const *sub1,
	char const *sub2)
{
	struct unit_datum const *u = unit_index != NONE ? unit_try_and_get(unit_index) : NULL;
	struct unit_definition const *udef;
	long ag_idx;
	struct animation_graph const *ag;
	long i;

	if (!u)
		return FALSE;
	udef = unit_definition_get(u->definition_index);
	ag_idx = udef ? udef->object.animation_graph.index : NONE;
	if (ag_idx == NONE)
		return FALSE;
	if (exact_name && exact_name[0] &&
		animation_graph_get_animation_by_name(ag_idx, exact_name) != NONE)
	{
		return unit_start_user_animation(unit_index, ag_idx, exact_name, TRUE);
	}
	if (!sub1 || !sub1[0])
		return FALSE;
	ag = animation_graph_definition_get(ag_idx);
	if (!ag)
		return FALSE;
	for (i = 0; i < ag->animations.count; i++)
	{
		struct animation const *anim = TAG_BLOCK_GET_ELEMENT(&ag->animations, i, struct animation);
		if (stubbs_ci_substr(anim->name, sub1) &&
			(!sub2 || !sub2[0] || stubbs_ci_substr(anim->name, sub2)))
		{
			return unit_start_user_animation(unit_index, ag_idx, anim->name, TRUE);
		}
	}
	return FALSE;
}

static void stubbs_set_region_damaged(
	long object_index,
	char const *region_sub,
	boolean damaged)
{
	static char perm_damaged[] = "~damaged";
	static char perm_default[] = "";
	struct object_datum const *obj = object_index != NONE ? object_try_and_get(object_index) : NULL;
	struct object_definition const *def;
	long coll_idx;
	struct collision_model const *cm;
	long i;

	if (!obj || !region_sub)
		return;
	def = object_definition_get(obj->definition_index);
	coll_idx = def ? def->object.collision_model.index : NONE;
	if (coll_idx == NONE)
		return;
	cm = collision_model_definition_get(coll_idx);
	if (!cm)
		return;
	for (i = 0; i < cm->resistance.regions.count; i++)
	{
		char const *rname = (char const *)tag_block_get_element_with_size(&cm->resistance.regions, i, 0x54);
		if (rname && stubbs_ci_substr(rname, region_sub))
			object_permute_region(object_index, damaged ? perm_damaged : perm_default, (short)i, TRUE);
	}
}

static boolean stubbs_tag_in_list(long tag_index, int32_t const *list, int count)
{
	int i;

	if (tag_index == NONE || !list)
		return FALSE;
	for (i = 0; i < count; i++)
	{
		if (list[i] == tag_index)
			return TRUE;
	}
	return FALSE;
}

static boolean stubbs_unit_is_holding_limb(long unit_index)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	struct unit_datum const *u = unit_index != NONE ? unit_try_and_get(unit_index) : NULL;
	long widx;
	struct object_datum const *wo;

	if (!reg || !u || !VALID_INDEX(u->unit.current_weapon_index, MAXIMUM_WEAPONS_PER_UNIT))
		return FALSE;
	widx = unit_inventory_get_weapon(unit_index, u->unit.current_weapon_index);
	wo = widx != NONE ? object_try_and_get(widx) : NULL;
	return (wo && stubbs_tag_in_list(wo->definition_index, reg->limb_weapons, reg->limb_weapon_count)) ? TRUE : FALSE;
}

static boolean stubbs_unit_has_nonlimb_weapon(long unit_index)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	struct unit_datum const *u = unit_index != NONE ? unit_try_and_get(unit_index) : NULL;
	long widx;
	struct object_datum const *wo;

	if (!reg || !u || !VALID_INDEX(u->unit.current_weapon_index, MAXIMUM_WEAPONS_PER_UNIT))
		return FALSE;
	widx = unit_inventory_get_weapon(unit_index, u->unit.current_weapon_index);
	wo = widx != NONE ? object_try_and_get(widx) : NULL;
	if (!wo)
		return FALSE;
	return stubbs_tag_in_list(wo->definition_index, reg->limb_weapons, reg->limb_weapon_count) ? FALSE : TRUE;
}

static void stubbs_recharge_powers_from_brain(long slot)
{
	static short const brain_gain[4] = { 100, 50, 34, 25 };
	short k;

	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;
	for (k = 0; k < 4; k++)
		stubbs_gp.power_charge[slot][k] = (short)MIN(STUBBS_POWER_COST, stubbs_gp.power_charge[slot][k] + brain_gain[k]);
}

static void stubbs_stun_human_unit(long victim_obj, short ticks)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	struct unit_datum *vu = victim_obj != NONE ? unit_try_and_get(victim_obj) : NULL;
	short i;
	short empty_slot = NONE;

	if (!vu || TEST_FLAG(vu->object.damage_flags, _object_dead_bit) || vu->unit.player_index != NONE)
		return;
	for (i = 0; i < STUBBS_MAX_STUNNED; i++)
	{
		if (stubbs_gp.stunned[i].active && stubbs_gp.stunned[i].obj == victim_obj)
		{
			if (ticks > stubbs_gp.stunned[i].ticks_left)
				stubbs_gp.stunned[i].ticks_left = ticks;
			return;
		}
		if (!stubbs_gp.stunned[i].active && empty_slot == NONE)
			empty_slot = i;
	}
	if (empty_slot == NONE)
		empty_slot = 0;
	stubbs_gp.stunned[empty_slot].active = TRUE;
	stubbs_gp.stunned[empty_slot].obj = victim_obj;
	stubbs_gp.stunned[empty_slot].ticks_left = ticks;
	if (reg && reg->vomit_effe_tag != NONE)
		effect_new_from_object(reg->vomit_effe_tag, NONE, victim_obj, NONE, 1.0f, 1.0f, NULL, NULL);
	stubbs_unit_start_anim_matching(victim_obj, NULL, "stunned", NULL);
}

static void stubbs_delete_possess_hand_visual(long slot)
{
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;
	if (stubbs_gp.possess_hand_visual[slot] != NONE)
	{
		if (object_try_and_get(stubbs_gp.possess_hand_visual[slot]))
		{
			object_detach(stubbs_gp.possess_hand_visual[slot]);
			object_delete(stubbs_gp.possess_hand_visual[slot]);
		}
		stubbs_gp.possess_hand_visual[slot] = NONE;
	}
}

static void stubbs_attach_hand_to_host(long slot, long host_obj)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	struct object_datum const *ho = host_obj != NONE ? object_try_and_get(host_obj) : NULL;
	struct object_marker m;
	char const *marker_name = NULL;
	struct object_placement_data placement;
	long vis_obj;

	if (!reg || reg->hand_biped_tag == NONE || !ho || !VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;
	stubbs_delete_possess_hand_visual(slot);
	if (object_get_marker_by_name(host_obj, "possess", &m, 1) > 0)
		marker_name = "possess";
	else if (object_get_marker_by_name(host_obj, "head", &m, 1) > 0)
		marker_name = "head";
	if (!marker_name)
		return;

	object_placement_data_new(&placement, reg->hand_biped_tag, NONE);
	placement.position = ho->object.position;
	vis_obj = object_new(&placement);
	if (vis_obj != NONE)
	{
		object_scripting_set_collideable(vis_obj, FALSE);
		object_attach_to_marker(host_obj, marker_name, vis_obj, "");
		stubbs_unit_start_anim_matching(vis_obj, "possess unarmed idle", "possess", "idle");
		stubbs_gp.possess_hand_visual[slot] = vis_obj;
	}
}

static void stubbs_abandon_possession_or_hand(long player_index)
{
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;
	struct player_datum *player;

	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;
	player = player_try_and_get(player_index);
	if (!player)
		return;

	stubbs_delete_possess_hand_visual(slot);

	if (stubbs_gp.hand_obj[slot] != NONE)
	{
		struct unit_datum *hu = unit_try_and_get(stubbs_gp.hand_obj[slot]);
		if (hu && hu->unit.player_index == player_index)
		{
			hu->unit.player_index = NONE;
			unit_set_actively_controlled(stubbs_gp.hand_obj[slot], FALSE);
		}
		if (player->unit_index == stubbs_gp.hand_obj[slot])
			player->unit_index = NONE;
		if (object_try_and_get(stubbs_gp.hand_obj[slot]))
			object_delete(stubbs_gp.hand_obj[slot]);
		stubbs_gp.hand_obj[slot] = NONE;
	}
	if (stubbs_gp.possessed_obj[slot] != NONE)
	{
		struct unit_datum *pu = unit_try_and_get(stubbs_gp.possessed_obj[slot]);
		if (pu && pu->unit.player_index == player_index)
		{
			pu->unit.player_index = NONE;
			unit_set_actively_controlled(stubbs_gp.possessed_obj[slot], FALSE);
		}
		if (player->unit_index == stubbs_gp.possessed_obj[slot])
			player->unit_index = NONE;
		if (pu && !TEST_FLAG(pu->object.damage_flags, _object_dead_bit))
			unit_kill_silent(stubbs_gp.possessed_obj[slot]);
		stubbs_gp.possessed_obj[slot] = NONE;
	}

	if (stubbs_gp.saved_stubbs_obj[slot] != NONE)
	{
		long saved = stubbs_gp.saved_stubbs_obj[slot];
		struct unit_datum *su = unit_try_and_get(saved);
		stubbs_gp.saved_stubbs_obj[slot] = NONE;
		if (su && !TEST_FLAG(su->object.damage_flags, _object_dead_bit))
		{
			object_set_visibility(saved, TRUE);
			stubbs_set_region_damaged(saved, "armleft", FALSE);
			stubbs_swap_player_unit(player_index, saved);
			stubbs_unit_start_anim_matching(saved, "stand unarmed regrow-3", "regrow-3", NULL);
		}
		else
		{
			player->unit_index = NONE;
			player->respawn_timer = 0;
		}
	}
}

boolean stubbs_gameplay_is_proxy_unit(long unit_index)
{
	struct unit_datum const *u;
	long pi;
	long slot;
	long saved;
	struct unit_datum const *su;

	if (!stubbs_gp.active || unit_index == NONE)
		return FALSE;
	u = unit_try_and_get(unit_index);
	pi = u ? u->unit.player_index : NONE;
	if (pi == NONE)
		return FALSE;
	slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(pi);
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return FALSE;
	if (stubbs_gp.hand_obj[slot] != unit_index && stubbs_gp.possessed_obj[slot] != unit_index)
		return FALSE;
	saved = stubbs_gp.saved_stubbs_obj[slot];
	if (saved == NONE)
		return FALSE;
	su = unit_try_and_get(saved);
	return (su && !TEST_FLAG(su->object.damage_flags, _object_dead_bit)) ? TRUE : FALSE;
}

boolean stubbs_gameplay_handle_proxy_unit_death(long unit_index)
{
	struct unit_datum *u;
	long pi;
	long slot;
	long saved;
	struct unit_datum *su;

	if (!stubbs_gp.active || unit_index == NONE || game_connection() == _game_connection_network_client)
		return FALSE;
	u = unit_try_and_get(unit_index);
	pi = u ? u->unit.player_index : NONE;
	if (pi == NONE)
		return FALSE;
	slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(pi);
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return FALSE;
	if (stubbs_gp.hand_obj[slot] != unit_index && stubbs_gp.possessed_obj[slot] != unit_index)
		return FALSE;

	stubbs_delete_possess_hand_visual(slot);
	if (stubbs_gp.hand_obj[slot] == unit_index)
		stubbs_gp.hand_obj[slot] = NONE;
	if (stubbs_gp.possessed_obj[slot] == unit_index)
		stubbs_gp.possessed_obj[slot] = NONE;
	u->unit.player_index = NONE;
	unit_set_actively_controlled(unit_index, FALSE);

	saved = stubbs_gp.saved_stubbs_obj[slot];
	stubbs_gp.saved_stubbs_obj[slot] = NONE;
	if (saved != NONE)
	{
		su = unit_try_and_get(saved);
		if (su && !TEST_FLAG(su->object.damage_flags, _object_dead_bit))
		{
			object_set_visibility(saved, TRUE);
			stubbs_set_region_damaged(saved, "armleft", FALSE);
			stubbs_swap_player_unit(pi, saved);
			stubbs_unit_start_anim_matching(saved, "stand unarmed regrow-3", "regrow-3", NULL);
			return TRUE;
		}
	}
	{
		struct player_datum *p = player_try_and_get(pi);
		if (p && p->unit_index == unit_index)
			p->unit_index = NONE;
	}
	return FALSE;
}

static void stubbs_set_horizontal_forward(
	real_vector3d *out_forward,
	real_vector3d const *aim_forward)
{
	real len2;

	out_forward->i = aim_forward->i;
	out_forward->j = aim_forward->j;
	out_forward->k = 0.0f;
	len2 = out_forward->i * out_forward->i + out_forward->j * out_forward->j;
	if (len2 > 1e-6f)
	{
		real inv = 1.0f / (real)sqrt((double)len2);
		out_forward->i *= inv;
		out_forward->j *= inv;
	}
	else
	{
		out_forward->i = 1.0f;
		out_forward->j = 0.0f;
	}
}

static long stubbs_spawn_ally_zombie(
	long human_tag_index,
	real_point3d const *pos,
	real_vector3d const *forward_opt,
	short team_index)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	long zombie_tag = NONE;
	long actv_tag = NONE;
	long res_group = NONE;
	short cap = stubbs_gp_ally_zombie_cap();
	struct object_placement_data placement;
	long zobj;

	if (!reg || !reg->valid || cap <= 0)
		return NONE;
	zombie_tag = stubbs_cache_find_zombie_conversion(human_tag_index);
	if (zombie_tag == NONE && reg->zombie_biped_count > 0)
		zombie_tag = reg->zombie_bipeds[0];
	if (zombie_tag == NONE)
		return NONE;

	while (stubbs_gp.ally_zombie_count >= cap && stubbs_gp.ally_zombie_count > 0)
	{
		long old_idx = stubbs_gp.ally_zombies[0];
		memmove(&stubbs_gp.ally_zombies[0], &stubbs_gp.ally_zombies[1],
			(size_t)(stubbs_gp.ally_zombie_count - 1) * sizeof(long));
		stubbs_gp.ally_zombie_count--;
		if (object_try_and_get(old_idx))
			object_delete(old_idx);
	}

	object_placement_data_new(&placement, zombie_tag, NONE);
	placement.position = *pos;
	placement.position.z += 0.1f;
	if (forward_opt)
		stubbs_set_horizontal_forward(&placement.forward, forward_opt);
	set_real_vector3d(&placement.up, 0.0f, 0.0f, 1.0f);
	placement.owner_team_index = team_index;
	zobj = object_new(&placement);
	if (zobj != NONE)
	{
		struct unit_datum *zu = unit_try_and_get(zobj);
		res_group = stubbs_hs_get_resurrection_group();
		actv_tag = stubbs_cache_find_zombie_actv(human_tag_index);
		if (res_group != NONE)
			ai_scripting_attach_unit(zobj, res_group);
		zu = unit_try_and_get(zobj);
		if (zu && zu->unit.actor_index == NONE && actv_tag != NONE)
		{
			actor_customize_unit(actv_tag, zobj);
			actor_create_for_unit(FALSE, zobj, actv_tag, NONE, NONE, FALSE, NONE, FALSE, 2, 2, NONE, 0);
		}
		if (zu)
		{
			zu->object.owner_team_index = team_index;
			if (zu->unit.actor_index != NONE)
				actor_set_team(zu->unit.actor_index, team_index);
		}
		stubbs_unit_start_anim_matching(zobj, "stand unarmed resurrect-front", "resurrect", NULL);
		if (stubbs_gp.ally_zombie_count < STUBBS_MAX_ALLY_ZOMBIES)
			stubbs_gp.ally_zombies[stubbs_gp.ally_zombie_count++] = zobj;
	}
	return zobj;
}

static void stubbs_enqueue_resurrection(
	long victim_obj,
	long human_tag_index,
	real_point3d const *pos,
	real_vector3d const *forward_opt,
	short team_index,
	short delay_ticks)
{
	short i;
	short empty_slot = NONE;

	if (stubbs_mp_active() || !pos)
		return;
	if (victim_obj != NONE)
	{
		for (i = 0; i < 32; i++)
		{
			if (stubbs_gp.recent_victim_valid[i] && stubbs_gp.recent_victim_obj[i] == victim_obj)
				stubbs_gp.recent_victim_valid[i] = FALSE;
		}
		for (i = 0; i < STUBBS_MAX_PENDING_RES; i++)
		{
			if (stubbs_gp.pending_res[i].active && stubbs_gp.pending_res[i].corpse_obj == victim_obj)
				return;
			if (!stubbs_gp.pending_res[i].active && empty_slot == NONE)
				empty_slot = i;
		}
	}
	else
	{
		for (i = 0; i < STUBBS_MAX_PENDING_RES; i++)
		{
			if (!stubbs_gp.pending_res[i].active)
			{
				empty_slot = i;
				break;
			}
		}
	}
	if (empty_slot == NONE)
		empty_slot = 0;
	stubbs_gp.pending_res[empty_slot].active = TRUE;
	stubbs_gp.pending_res[empty_slot].corpse_obj = victim_obj;
	stubbs_gp.pending_res[empty_slot].human_tag = human_tag_index;
	stubbs_gp.pending_res[empty_slot].pos = *pos;
	if (forward_opt)
		stubbs_gp.pending_res[empty_slot].fwd = *forward_opt;
	else
		set_real_vector3d(&stubbs_gp.pending_res[empty_slot].fwd, 1.0f, 0.0f, 0.0f);
	stubbs_gp.pending_res[empty_slot].team_index = team_index;
	stubbs_gp.pending_res[empty_slot].ticks_left = delay_ticks;
}

static void stubbs_track_recent_victim(long victim_obj, struct unit_datum const *vu)
{
	short s;

	if (victim_obj == NONE || !vu)
		return;
	for (s = 0; s < 32; s++)
	{
		if (stubbs_gp.recent_victim_valid[s] && stubbs_gp.recent_victim_obj[s] == victim_obj)
		{
			stubbs_gp.recent_victim_pos[s] = vu->object.position;
			return;
		}
	}
	s = stubbs_gp.recent_victim_cursor;
	stubbs_gp.recent_victim_obj[s] = victim_obj;
	stubbs_gp.recent_victim_tag[s] = vu->definition_index;
	stubbs_gp.recent_victim_team[s] = vu->object.owner_team_index;
	stubbs_gp.recent_victim_pos[s] = vu->object.position;
	stubbs_gp.recent_victim_valid[s] = TRUE;
	stubbs_gp.recent_victim_cursor = (short)((s + 1) & 31);
}

static void stubbs_detonate_head(long player_index, long slot)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	struct object_datum const *hobj;
	struct player_datum const *p = player_try_and_get(player_index);
	real_point3d pos;
	real_vector3d zero = { 0.0f, 0.0f, 0.0f };
	real_vector3d fwd = { 1.0f, 0.0f, 0.0f };
	char const *m = "";

	if (stubbs_gp.head_obj[slot] == NONE)
		return;
	hobj = object_try_and_get(stubbs_gp.head_obj[slot]);
	if (hobj)
	{
		pos = hobj->object.position;
		if (reg && reg->gut_detonation_effe_tag != NONE)
			effect_new_unattached_from_markers(reg->gut_detonation_effe_tag, NONE, &zero, 1, &m, &pos, &fwd, 1.0f, 1.0f, NULL, NULL, FALSE);
		stubbs_apply_aoe_damage(&pos, 4.2f, 0.95f, p ? p->unit_index : NONE, player_index,
			reg ? reg->head_jpt_tag : NONE, p ? (short)p->team_index : 0);
		object_delete(stubbs_gp.head_obj[slot]);
	}
	stubbs_gp.head_obj[slot] = NONE;
	stubbs_gp.head_fuse[slot] = 0;
	if (p && p->unit_index != NONE)
	{
		stubbs_set_region_damaged(p->unit_index, "head", FALSE);
		stubbs_unit_start_anim_matching(p->unit_index, "stand unarmed regrow-2", "regrow-2", NULL);
	}
}

static boolean stubbs_unit_in_vehicle(struct unit_datum const *unit)
{
	return unit &&
		unit->object.parent_object_index != NONE &&
		object_get_type(unit->object.parent_object_index) == _object_type_vehicle;
}

static void stubbs_handle_melee_combo(
	long player_index,
	long slot,
	struct unit_datum *unit,
	real_vector3d const *aim_fwd)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	long now = game_time_get();
	boolean holding_limb = stubbs_unit_is_holding_limb(player_index != NONE ? unit->object.owner_player_index : NONE);
	short step = 0;
	long victim;
	real_vector3d fwd2d;

	(void)holding_limb;
	holding_limb = stubbs_unit_is_holding_limb(player_try_and_get(player_index)->unit_index);
	if (now - stubbs_gp.last_melee_tick[slot] < 14)
		return;
	stubbs_gp.last_melee_tick[slot] = now;
	stubbs_hs_record_action(_stubbs_action_melee);
	stubbs_set_horizontal_forward(&fwd2d, aim_fwd);

	if (holding_limb)
	{
		stubbs_unit_start_anim_matching(unit->object.owner_player_index != NONE ? player_try_and_get(player_index)->unit_index : NONE,
			"stand limb melee", "limb melee", NULL);
		victim = stubbs_find_nearest_enemy_biped(player_try_and_get(player_index)->unit_index,
			(short)player_try_and_get(player_index)->team_index, &unit->object.position, 2.25f, FALSE);
		if (victim != NONE)
		{
			struct unit_datum *vu = unit_try_and_get(victim);
			real_vector3d imp;

			if (reg && reg->limb_hit_effe_tag != NONE)
				effect_new_from_object(reg->limb_hit_effe_tag, player_try_and_get(player_index)->unit_index, victim, NONE, 1.0f, 1.0f, NULL, NULL);
			if (reg && reg->limb_jpt_tag != NONE)
			{
				struct damage_data dd;
				damage_data_new(&dd, reg->limb_jpt_tag);
				dd.owner_object_index = player_try_and_get(player_index)->unit_index;
				dd.owner_player_index = player_index;
				dd.owner_team_index = (short)player_try_and_get(player_index)->team_index;
				dd.scale = 1.25f;
				object_cause_damage(&dd, victim, NONE, NONE, NONE, NULL);
			}
			else if (vu && !stubbs_gameplay_is_unit_cannot_die(victim))
			{
				vu->object.body_vitality = MAX(0.0f, vu->object.body_vitality - 0.55f);
				if (vu->object.body_vitality <= 0.0f)
					unit_kill(victim);
			}
			imp.i = fwd2d.i * 0.28f;
			imp.j = fwd2d.j * 0.28f;
			imp.k = 0.14f;
			biped_accelerate(victim, &imp);
			if (stubbs_gp.limb_uses_left[slot] > 0)
			{
				stubbs_gp.limb_uses_left[slot]--;
				if (stubbs_gp.limb_uses_left[slot] <= 0)
					unit_delete_all_weapons(player_try_and_get(player_index)->unit_index);
			}
		}
		return;
	}

	if (now <= stubbs_gp.melee_combo_window[slot])
		step = (short)((stubbs_gp.melee_combo_step[slot] + 1) % 3);
	else
		step = 0;
	stubbs_gp.melee_combo_step[slot] = step;
	stubbs_gp.melee_combo_window[slot] = now + STUBBS_MELEE_COMBO_WINDOW;

	{
		static char const *const combo_anims[3] = {
			"stand unarmed melee s-r&4",
			"stand unarmed melee-combo-2-l",
			"stand unarmed melee-combo-3&1"
		};
		long punit = player_try_and_get(player_index)->unit_index;
		if (!stubbs_unit_start_anim_matching(punit, combo_anims[step],
				step == 0 ? "melee s-r" : (step == 1 ? "melee-combo-2" : "melee-combo-3"), NULL))
		{
			unit_melee_attack_begin(punit, FALSE, NULL);
		}
		victim = stubbs_find_nearest_enemy_biped(punit, (short)player_try_and_get(player_index)->team_index,
			&unit->object.position, 2.0f, FALSE);
		if (victim != NONE)
		{
			struct unit_datum *vu = unit_try_and_get(victim);
			long vtag = vu ? vu->definition_index : NONE;
			boolean is_human = stubbs_tag_is_human(vtag);
			long jpt = (reg && step >= 0 && step < 3) ? reg->melee_jpt_tags[step] : NONE;

			if (jpt != NONE)
			{
				struct damage_data dd;
				damage_data_new(&dd, jpt);
				dd.owner_object_index = punit;
				dd.owner_player_index = player_index;
				dd.owner_team_index = (short)player_try_and_get(player_index)->team_index;
				dd.scale = 1.0f;
				object_cause_damage(&dd, victim, NONE, NONE, NONE, NULL);
			}
			else if (vu && !stubbs_gameplay_is_unit_cannot_die(victim))
			{
				real dmg = step == 2 ? 0.70f : (step == 1 ? 0.45f : 0.35f);
				vu->object.body_vitality = MAX(0.0f, vu->object.body_vitality - dmg);
				if (vu->object.body_vitality <= 0.0f)
					unit_kill(victim);
			}
			if (step == 2)
			{
				real_vector3d imp;
				imp.i = fwd2d.i * 0.25f;
				imp.j = fwd2d.j * 0.25f;
				imp.k = 0.12f;
				biped_accelerate(victim, &imp);
			}
			/* Arm-rip finisher on step-2 lethal hit against living humans */
			if (is_human && vu && TEST_FLAG(vu->object.damage_flags, _object_dead_bit) &&
				step == 2 && !stubbs_gameplay_is_unit_cannot_lose_regions(victim))
			{
				long lweap = stubbs_cache_find_limb_weapon(vtag);
				stubbs_set_region_damaged(victim, "armleft", TRUE);
				if (lweap != NONE)
				{
					struct object_placement_data wplace;
					long wobj;
					object_placement_data_new(&wplace, lweap, NONE);
					wplace.position = unit->object.position;
					wobj = object_new(&wplace);
					if (wobj != NONE)
					{
						if (unit_add_weapon_to_inventory(punit, wobj, 2))
							stubbs_gp.limb_uses_left[slot] = STUBBS_LIMB_MAX_USES;
						else
							object_delete(wobj);
					}
				}
			}
			if (is_human && vu && TEST_FLAG(vu->object.damage_flags, _object_dead_bit) &&
				vu->unit.player_index == NONE && !stubbs_mp_active())
			{
				real_point3d vp = vu->object.position;
				real_vector3d vf = vu->object.forward;
				stubbs_enqueue_resurrection(victim, vtag, &vp, &vf,
					(short)player_try_and_get(player_index)->team_index, STUBBS_RESURRECT_DELAY_TICKS);
			}
		}
	}
}

static void stubbs_finish_grapple(long player_index, long slot, boolean complete_kill)
{
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	struct player_datum *player = player_try_and_get(player_index);
	struct unit_datum *unit = (player && player->unit_index != NONE) ? unit_try_and_get(player->unit_index) : NULL;
	long victim = stubbs_gp.grapple_victim[slot];
	struct unit_datum *vu = victim != NONE ? unit_try_and_get(victim) : NULL;
	boolean is_finish = stubbs_gp.grapple_finish_flag[slot];

	stubbs_gp.grapple_victim[slot] = NONE;
	stubbs_gp.grapple_ticks[slot] = 0;
	stubbs_gp.grapple_finish_flag[slot] = FALSE;

	if (!complete_kill || !vu || !unit || !player)
		return;
	if (!TEST_FLAG(vu->object.damage_flags, _object_dead_bit))
	{
		long vtag = vu->definition_index;
		real_point3d vpos = vu->object.position;
		real_vector3d vfwd = vu->object.forward;
		if (is_finish)
		{
			stubbs_gameplay_set_unit_cannot_die(victim, FALSE);
			SET_FLAG(vu->object.damage_flags, _object_cannot_take_damage_bit, FALSE);
		}
		if (reg && reg->brain_eat_jpt_tag != NONE)
		{
			struct damage_data dd;
			damage_data_new(&dd, reg->brain_eat_jpt_tag);
			dd.owner_object_index = player->unit_index;
			dd.owner_player_index = player_index;
			dd.owner_team_index = (short)player->team_index;
			dd.scale = 2.0f;
			object_cause_damage(&dd, victim, NONE, NONE, NONE, NULL);
			if (!TEST_FLAG(vu->object.damage_flags, _object_dead_bit) &&
				(is_finish || !stubbs_gameplay_is_unit_cannot_die(victim)))
			{
				unit_kill(victim);
			}
		}
		else if (is_finish || !stubbs_gameplay_is_unit_cannot_die(victim))
		{
			unit_kill(victim);
		}
		if (TEST_FLAG(vu->object.damage_flags, _object_dead_bit) &&
			vu->unit.player_index == NONE && !stubbs_mp_active())
		{
			stubbs_enqueue_resurrection(victim, vtag, &vpos, &vfwd,
				(short)player->team_index, STUBBS_RESURRECT_DELAY_TICKS);
		}
	}
}

static void stubbs_execute_action_authoritative(
	long player_index,
	byte action,
	real_vector3d const *aim_forward_opt)
{
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;
	struct player_datum *player = player_index != NONE ? player_try_and_get(player_index) : NULL;
	struct unit_datum *unit;
	struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
	real_point3d head_pos;
	real_vector3d aim_fwd;

	if (!player || player->quit_out_of_game || !VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;

	if (action == STUBBS_REQ_ABANDON)
	{
		stubbs_hs_record_action(_stubbs_action_abandon);
		if (stubbs_gp.head_obj[slot] != NONE)
			stubbs_detonate_head(player_index, slot);
		else
			stubbs_abandon_possession_or_hand(player_index);
		return;
	}

	if (player->unit_index == NONE)
		return;
	unit = unit_try_and_get(player->unit_index);
	if (!unit || TEST_FLAG(unit->object.damage_flags, _object_dead_bit))
		return;

	if (action == STUBBS_REQ_EXIT_VEHICLE)
	{
		if (stubbs_unit_in_vehicle(unit))
		{
			if (!unit_try_and_exit_seat(player->unit_index))
			{
				unit->object.idle_ticks = 0;
				if (!unit_try_and_exit_seat(player->unit_index))
					unit_exit_seat_end(player->unit_index);
			}
		}
		return;
	}

	if (stubbs_unit_in_vehicle(unit))
		return;

	unit_get_head_position(player->unit_index, &head_pos);
	if (aim_forward_opt && magnitude3d(aim_forward_opt) > 0.1f)
		aim_fwd = *aim_forward_opt;
	else
		unit_get_aiming_vector(player->unit_index, &aim_fwd);

	/* While steering Bowling Head, LMB or [2] detonates; block other actions */
	if (stubbs_gp.head_obj[slot] != NONE)
	{
		if (action == STUBBS_REQ_HEAD || action == STUBBS_REQ_MELEE_COMBO || action == STUBBS_REQ_BRAIN_EAT)
		{
			stubbs_hs_record_action(_stubbs_action_head);
			stubbs_detonate_head(player_index, slot);
		}
		return;
	}

	/* While controlling Severed Hand, LMB / E leaps onto nearby human to possess */
	if (stubbs_gp.hand_obj[slot] == player->unit_index)
	{
		if (action == STUBBS_REQ_HAND_LEAP || action == STUBBS_REQ_MELEE_COMBO ||
			action == STUBBS_REQ_FINISH || action == STUBBS_REQ_BRAIN_EAT)
		{
			long near = stubbs_find_nearest_enemy_biped(player->unit_index, (short)player->team_index,
				&unit->object.position, 2.6f, TRUE);
			if (near != NONE)
			{
				struct unit_datum *nu = unit_try_and_get(near);
				if (nu && nu->unit.player_index != NONE && stubbs_mp_active())
				{
					stubbs_mp_handle_hand_pvp(player_index, nu->unit.player_index);
					stubbs_abandon_possession_or_hand(player_index);
				}
				else if (nu && stubbs_gameplay_is_unit_unpossessable(near))
				{
					real_vector3d kick;
					stubbs_unit_start_anim_matching(player->unit_index, "stand 1 mh possess-fail", "possess-fail", NULL);
					stubbs_unit_start_anim_matching(near, "stand 0 mh possess-fail-h", "possess-fail", NULL);
					kick.i = -aim_fwd.i * 0.15f;
					kick.j = -aim_fwd.j * 0.15f;
					kick.k = 0.12f;
					biped_accelerate(player->unit_index, &kick);
				}
				else if (nu && nu->unit.player_index == NONE)
				{
					stubbs_hs_record_action(_stubbs_action_possess);
					stubbs_unit_start_anim_matching(player->unit_index, "stand 1 mh possess-succeed", "possess-succeed", NULL);
					stubbs_unit_start_anim_matching(near, "stand 0 mh possess-succeed-h", "possess-succeed", NULL);
					if (object_try_and_get(stubbs_gp.hand_obj[slot]))
						object_delete(stubbs_gp.hand_obj[slot]);
					stubbs_gp.hand_obj[slot] = NONE;
					stubbs_gp.possessed_obj[slot] = near;
					stubbs_gp.possessed_orig_team[slot] = nu->object.owner_team_index;
					stubbs_swap_player_unit(player_index, near);
					stubbs_attach_hand_to_host(slot, near);
				}
			}
			else
			{
				real_vector3d leap;
				leap.i = aim_fwd.i * 0.24f;
				leap.j = aim_fwd.j * 0.24f;
				leap.k = 0.16f;
				biped_accelerate(player->unit_index, &leap);
			}
			return;
		}
		if (action == STUBBS_REQ_HAND)
		{
			stubbs_abandon_possession_or_hand(player_index);
			return;
		}
		return;
	}

	if (action == STUBBS_REQ_WHISTLE)
	{
		short i;
		stubbs_hs_record_action(_stubbs_action_whistle);
		stubbs_unit_start_anim_matching(player->unit_index, "stand unarmed whistle", "whistle", NULL);
		if (reg && reg->whistle_snd_tag != NONE)
		{
			real_point3d zero_pt = { 0.0f, 0.0f, 0.0f };
			real_vector3d fwd_vec = { 1.0f, 0.0f, 0.0f };
			object_impulse_sound_new(player->unit_index, reg->whistle_snd_tag, NONE, &zero_pt, &fwd_vec, 1.0f);
		}
		stubbs_gp.whistle_rally_pos = unit->object.position;
		stubbs_gp.whistle_rally_ticks = STUBBS_WHISTLE_RALLY_TICKS;
		for (i = 0; i < stubbs_gp.ally_zombie_count; i++)
		{
			struct unit_datum *zu = unit_try_and_get(stubbs_gp.ally_zombies[i]);
			if (zu && !TEST_FLAG(zu->object.damage_flags, _object_dead_bit))
			{
				real_vector3d to_p;
				real d;
				vector_from_points3d(&zu->object.position, &unit->object.position, &to_p);
				d = magnitude3d(&to_p);
				if (d > 1.5f)
				{
					zu->object.forward.i = to_p.i / d;
					zu->object.forward.j = to_p.j / d;
					zu->object.forward.k = 0.0f;
				}
			}
		}
		return;
	}

	if (action == STUBBS_REQ_SHOVE)
	{
		long now = game_time_get();
		struct data_iterator it;
		struct object_header_datum *hdr;
		real_vector3d push_fwd;
		boolean shoved_any = FALSE;

		stubbs_hs_record_action(_stubbs_action_shove);
		if (now - stubbs_gp.last_shove_tick[slot] < 15)
			return;
		stubbs_gp.last_shove_tick[slot] = now;
		stubbs_set_horizontal_forward(&push_fwd, &aim_fwd);
		stubbs_unit_start_anim_matching(player->unit_index, "stand unarmed shove&1", "shove", NULL);

		if (object_header_data)
		{
			data_iterator_new(&it, object_header_data);
			while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
			{
				struct unit_datum const *zu;
				real dx, dy, dist, dot;

				if (it.datum_index == player->unit_index || hdr->type != _object_type_biped)
					continue;
				zu = (struct unit_datum const *)object_try_and_get(it.datum_index);
				if (!stubbs_unit_is_friendly_zombie_npc(zu, (short)player->team_index))
					continue;
				dx = zu->object.position.x - unit->object.position.x;
				dy = zu->object.position.y - unit->object.position.y;
				dist = (real)sqrt((double)dx * (double)dx + (double)dy * (double)dy);
				if (dist > 2.6f)
					continue;
				dot = (dist > 1e-4f) ? ((dx / dist) * push_fwd.i + (dy / dist) * push_fwd.j) : 1.0f;
				if (dist <= 1.45f || dot > 0.0f)
				{
					real_vector3d impulse;
					real ox = push_fwd.i;
					real oy = push_fwd.j;
					if (dist <= 1.45f && dist > 1e-4f && dot < 0.25f)
					{
						ox = dx / dist;
						oy = dy / dist;
					}
					impulse.i = ox * 0.34f;
					impulse.j = oy * 0.34f;
					impulse.k = 0.12f;
					biped_accelerate(it.datum_index, &impulse);
					shoved_any = TRUE;
				}
			}
		}
		if (!shoved_any)
			unit_melee_attack_begin(player->unit_index, FALSE, NULL);
		return;
	}

	if (action == STUBBS_REQ_MELEE_COMBO)
	{
		if (stubbs_gp.grapple_victim[slot] != NONE || stubbs_gp.possessed_obj[slot] != NONE ||
			stubbs_unit_has_nonlimb_weapon(player->unit_index))
		{
			return;
		}
		if (stubbs_mp_active() && infection_enabled() && !infection_player_is_zombie(player_index))
			return;
		stubbs_handle_melee_combo(player_index, slot, unit, &aim_fwd);
		return;
	}

	if (action == STUBBS_REQ_BRAIN_EAT || action == STUBBS_REQ_FINISH)
	{
		boolean is_finish = (action == STUBBS_REQ_FINISH);
		long now = game_time_get();
		long victim;
		short k;

		if (stubbs_gp.grapple_victim[slot] != NONE || stubbs_gp.possessed_obj[slot] != NONE)
			return;
		if (stubbs_mp_active() && infection_enabled() && !infection_player_is_zombie(player_index))
			return;
		stubbs_hs_record_action(_stubbs_action_melee);
		if (!is_finish && now - stubbs_gp.last_melee_tick[slot] < 16)
			return;
		stubbs_gp.last_melee_tick[slot] = now;

		victim = stubbs_find_nearest_enemy_biped(player->unit_index, (short)player->team_index, &unit->object.position, 2.2f, TRUE);
		if (victim != NONE && !stubbs_gameplay_is_unit_unfinishable(victim))
		{
			struct unit_datum *vu = unit_try_and_get(victim);
			boolean already_grappled = FALSE;

			for (k = 0; k < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; k++)
			{
				if (stubbs_gp.grapple_victim[k] == victim)
				{
					already_grappled = TRUE;
					break;
				}
			}
			if (vu && !already_grappled)
			{
				struct biped_datum const *sbip = (struct biped_datum const *)unit;
				real_vector3d to_v;
				real dot_fwd;
				byte style = 0;
				real_vector3d zero = { 0.0f, 0.0f, 0.0f };

				if (sbip && TEST_FLAG(sbip->biped.flags, _biped_airborne_bit))
					style = 2;
				else
				{
					real_vector3d s_f, v_f;
					stubbs_set_horizontal_forward(&s_f, &unit->object.forward);
					stubbs_set_horizontal_forward(&v_f, &vu->object.forward);
					dot_fwd = s_f.i * v_f.i + s_f.j * v_f.j;
					if (dot_fwd > 0.35f)
						style = 1;
				}

				/* In Versus MP stay responsive/instant so PvP brain-eats don't freeze attackers; in Campaign/Co-op run synced 1:1 grapple! */
				if (stubbs_mp_active() || is_finish)
				{
					/* Still start synced grapple in Co-op/SP! */
				}
				vector_from_points3d(&vu->object.position, &unit->object.position, &to_v);
				to_v.k = 0.0f;
				if (magnitude3d(&to_v) > 0.05f)
				{
					real_vector3d dir;
					real_point3d snap_pos;
					real_vector3d up = { 0.0f, 0.0f, 1.0f };
					stubbs_set_horizontal_forward(&dir, &to_v);
					if (style == 1)
					{
						snap_pos = vu->object.position;
						snap_pos.x -= vu->object.forward.i * 0.68f;
						snap_pos.y -= vu->object.forward.j * 0.68f;
						dir = vu->object.forward;
					}
					else
					{
						real_vector3d rev;
						snap_pos = vu->object.position;
						snap_pos.x += dir.i * 0.80f;
						snap_pos.y += dir.j * 0.80f;
						rev.i = -dir.i;
						rev.j = -dir.j;
						rev.k = 0.0f;
						object_set_position(victim, &vu->object.position, &dir, &up);
						dir = rev;
					}
					object_set_position(player->unit_index, &snap_pos, &dir, &up);
				}
				unit->object.translational_velocity = zero;
				vu->object.translational_velocity = zero;

				if (!stubbs_unit_start_anim_matching(player->unit_index,
						style == 2 ? "stand 0 zl finishing-move" : "stand 0 zm finishing-move&1",
						"finishing-move", NULL))
				{
					unit_melee_attack_begin(player->unit_index, FALSE, NULL);
				}
				stubbs_unit_start_anim_matching(victim,
					style == 2 ? "stand 1 zm airborne-kill-h" : "stand 1 zm finishing-move-h&1",
					style == 2 ? "airborne-kill-h" : "finishing-move-h", NULL);

				stubbs_gp.grapple_victim[slot] = victim;
				stubbs_gp.grapple_ticks[slot] = 1;
				stubbs_gp.grapple_style[slot] = style;
				stubbs_gp.grapple_finish_flag[slot] = is_finish;
				return;
			}
		}
		unit_melee_attack_begin(player->unit_index, FALSE, NULL);
		return;
	}

	if (!stubbs_gameplay_player_has_powers(player_index))
		return;

	switch (action)
	{
	case STUBBS_REQ_FART:
	{
		struct data_iterator it;
		struct object_header_datum *hdr;
		stubbs_hs_record_action(_stubbs_action_flatulence);
		if (stubbs_gp.power_charge[slot][0] < STUBBS_POWER_COST)
			return;
		stubbs_gp.power_charge[slot][0] = 0;
		stubbs_unit_start_anim_matching(player->unit_index, "stand unarmed attack-0", "attack-0", NULL);
		if (reg && reg->flatulence_effe_tag != NONE)
			effect_new_from_object(reg->flatulence_effe_tag, player->unit_index, player->unit_index, NONE, 1.0f, 1.0f, NULL, NULL);
		stubbs_apply_aoe_damage(&unit->object.position, 5.2f, 0.08f, player->unit_index, player_index,
			reg ? reg->flatulence_jpt_tag : NONE, (short)player->team_index);
		if (object_header_data)
		{
			data_iterator_new(&it, object_header_data);
			while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
			{
				struct unit_datum const *tu;
				if (it.datum_index == player->unit_index || hdr->type != _object_type_biped)
					continue;
				tu = (struct unit_datum const *)object_try_and_get(it.datum_index);
				if (!tu || TEST_FLAG(tu->object.damage_flags, _object_dead_bit) || tu->unit.player_index != NONE)
					continue;
				if (tu->object.owner_team_index == (short)player->team_index)
					continue;
				if (stubbs_tag_is_human(tu->definition_index) &&
					stubbs_dist3d(&unit->object.position, &tu->object.position) <= 5.5f)
				{
					stubbs_stun_human_unit(it.datum_index, STUBBS_FART_STUN_TICKS);
				}
			}
		}
		break;
	}

	case STUBBS_REQ_GUT:
		stubbs_hs_record_action(_stubbs_action_grenade);
		if (stubbs_gp.power_charge[slot][1] < STUBBS_POWER_COST)
			return;
		stubbs_gp.power_charge[slot][1] = 0;
		stubbs_unit_start_anim_matching(player->unit_index, "stand unarmed attack-1", "attack-1", NULL);
		if (reg && reg->gut_throw_effe_tag != NONE)
			effect_new_from_object(reg->gut_throw_effe_tag, player->unit_index, player->unit_index, NONE, 1.0f, 1.0f, NULL, NULL);
		if (reg && reg->gut_grenade_proj_tag != NONE)
		{
			struct object_placement_data placement;
			long gobj;
			object_placement_data_new(&placement, reg->gut_grenade_proj_tag, player->unit_index);
			placement.position = head_pos;
			placement.position.x += aim_fwd.i * 0.45f;
			placement.position.y += aim_fwd.j * 0.45f;
			placement.position.z += aim_fwd.k * 0.45f;
			stubbs_set_horizontal_forward(&placement.forward, &aim_fwd);
			set_real_vector3d(&placement.up, 0.0f, 0.0f, 1.0f);
			placement.owner_player_index = player_index;
			placement.owner_team_index = (short)player->team_index;
			gobj = object_new(&placement);
			if (gobj != NONE)
			{
				struct object_datum *go = object_try_and_get(gobj);
				short gi;
				short gslot = NONE;
				if (go)
				{
					go->object.translational_velocity.i = aim_fwd.i * 0.42f;
					go->object.translational_velocity.j = aim_fwd.j * 0.42f;
					go->object.translational_velocity.k = aim_fwd.k * 0.42f + 0.10f;
				}
				for (gi = 0; gi < STUBBS_MAX_GUT_TRACK; gi++)
				{
					if (!stubbs_gp.gut_proj[gi].active)
					{
						gslot = gi;
						break;
					}
				}
				if (gslot == NONE)
					gslot = 0;
				stubbs_gp.gut_proj[gslot].active = TRUE;
				stubbs_gp.gut_proj[gslot].obj = gobj;
				stubbs_gp.gut_proj[gslot].stick_target = NONE;
				stubbs_gp.gut_proj[gslot].fuse_ticks = STUBBS_GUT_FUSE_TICKS;
				stubbs_gp.gut_proj[gslot].owner_unit = player->unit_index;
				stubbs_gp.gut_proj[gslot].owner_player = player_index;
				stubbs_gp.gut_proj[gslot].owner_team = (short)player->team_index;
			}
		}
		else
		{
			real_point3d impact = head_pos;
			impact.x += aim_fwd.i * 4.5f;
			impact.y += aim_fwd.j * 4.5f;
			impact.z += aim_fwd.k * 1.5f;
			stubbs_apply_aoe_damage(&impact, 3.8f, 0.85f, player->unit_index, player_index,
				reg ? reg->gut_jpt_tag : NONE, (short)player->team_index);
		}
		break;

	case STUBBS_REQ_HEAD:
		stubbs_hs_record_action(_stubbs_action_head);
		if (stubbs_gp.head_obj[slot] != NONE)
		{
			stubbs_detonate_head(player_index, slot);
			return;
		}
		if (stubbs_gp.power_charge[slot][2] < STUBBS_POWER_COST)
			return;
		stubbs_gp.power_charge[slot][2] = 0;
		stubbs_unit_start_anim_matching(player->unit_index, "stand unarmed attack-2", "attack-2", NULL);
		if (reg && reg->head_vehi_tag != NONE)
		{
			struct object_placement_data placement;
			long hobj;
			object_placement_data_new(&placement, reg->head_vehi_tag, player->unit_index);
			placement.position = unit->object.position;
			placement.position.x += aim_fwd.i * 0.65f;
			placement.position.y += aim_fwd.j * 0.65f;
			placement.position.z += 0.55f;
			stubbs_set_horizontal_forward(&placement.forward, &aim_fwd);
			set_real_vector3d(&placement.up, 0.0f, 0.0f, 1.0f);
			placement.owner_player_index = player_index;
			placement.owner_team_index = (short)player->team_index;
			hobj = object_new(&placement);
			if (hobj != NONE)
			{
				struct object_datum *ho = object_try_and_get(hobj);
				if (ho)
				{
					ho->object.translational_velocity.i = aim_fwd.i * 0.28f;
					ho->object.translational_velocity.j = aim_fwd.j * 0.28f;
					ho->object.translational_velocity.k = aim_fwd.k * 0.14f + 0.04f;
				}
				stubbs_set_region_damaged(player->unit_index, "head", TRUE);
				stubbs_gp.head_obj[slot] = hobj;
				stubbs_gp.head_fuse[slot] = STUBBS_HEAD_FUSE_TICKS;
			}
		}
		else
		{
			real_point3d impact = head_pos;
			impact.x += aim_fwd.i * 5.0f;
			impact.y += aim_fwd.j * 5.0f;
			stubbs_apply_aoe_damage(&impact, 4.2f, 0.90f, player->unit_index, player_index,
				reg ? reg->head_jpt_tag : NONE, (short)player->team_index);
		}
		break;

	case STUBBS_REQ_HAND:
	{
		stubbs_hs_record_action(_stubbs_action_hand);
		stubbs_hs_record_action(_stubbs_action_possess);
		if (stubbs_gp.possessed_obj[slot] != NONE)
		{
			stubbs_abandon_possession_or_hand(player_index);
			return;
		}
		if (stubbs_gp.power_charge[slot][3] < STUBBS_POWER_COST)
			return;

		/* Retail 1:1 Severed Hand always throws the controllable climbing Hand scout */
		if (reg && reg->hand_biped_tag != NONE && stubbs_gp.hand_obj[slot] == NONE)
		{
			struct object_placement_data placement;
			long hobj;

			stubbs_unit_start_anim_matching(player->unit_index, "stand unarmed attack-3", "attack-3", NULL);
			if (reg->hand_throw_effe_tag != NONE)
				effect_new_from_object(reg->hand_throw_effe_tag, player->unit_index, player->unit_index, NONE, 1.0f, 1.0f, NULL, NULL);
			object_placement_data_new(&placement, reg->hand_biped_tag, player->unit_index);
			placement.position = unit->object.position;
			placement.position.x += aim_fwd.i * 0.85f;
			placement.position.y += aim_fwd.j * 0.85f;
			placement.position.z += 0.35f;
			stubbs_set_horizontal_forward(&placement.forward, &aim_fwd);
			set_real_vector3d(&placement.up, 0.0f, 0.0f, 1.0f);
			placement.owner_team_index = (short)player->team_index;
			hobj = object_new(&placement);
			if (hobj != NONE)
			{
				stubbs_set_region_damaged(player->unit_index, "armleft", TRUE);
				stubbs_gp.power_charge[slot][3] = 0;
				stubbs_gp.saved_stubbs_obj[slot] = player->unit_index;
				stubbs_gp.hand_obj[slot] = hobj;
				stubbs_swap_player_unit(player_index, hobj);
			}
		}
		break;
	}

	default:
		break;
	}
}

static void stubbs_client_send_request(byte action)
{
	struct
	{
		struct distributed_message_header header;
		struct distributed_confluence_stubbs_request req;
	} msg;
	long lp = local_player_get_player_index(0);
	struct player_datum const *p = lp != NONE ? player_try_and_get(lp) : NULL;

	if (!p || lp == NONE || game_connection() != _game_connection_network_client)
		return;
	csmemset(&msg, 0, sizeof(msg));
	msg.req.version = STUBBS_GP_SYNC_VERSION;
	msg.req.player_slot = (byte)DATUM_INDEX_TO_ABSOLUTE_INDEX(lp);
	msg.req.action = action;
	if (p->unit_index != NONE)
		unit_get_aiming_vector(p->unit_index, &msg.req.aim_forward);
	else
		msg.req.aim_forward.i = 1.0f;
	distributed_send(&msg, _distributed_message_confluence_stubbs_request, 1, sizeof(msg), _distributed_to_host_reliably);
}

/* ---------- public lifecycle & gameplay hooks */

static boolean stubbs_gameplay_is_ui_shell(void)
{
	struct scenario const *scen = global_scenario_try_and_get();
	return main_menu_is_active() || !scen || scen->type == _scenario_type_main_menu;
}

void stubbs_gameplay_initialize_for_new_map(void)
{
	short i;

	memset(&stubbs_gp, 0, sizeof(stubbs_gp));
	stubbs_gp.active = (!stubbs_gameplay_is_ui_shell() && confluence_is_stubbs_map(NULL)) ? TRUE : FALSE;
	stubbs_gp.last_sync_tick = NONE;
	for (i = 0; i < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; i++)
	{
		short p;
		stubbs_gp.head_obj[i] = NONE;
		stubbs_gp.hand_obj[i] = NONE;
		stubbs_gp.possessed_obj[i] = NONE;
		stubbs_gp.possess_hand_visual[i] = NONE;
		stubbs_gp.saved_stubbs_obj[i] = NONE;
		stubbs_gp.grapple_victim[i] = NONE;
		stubbs_gp.last_melee_tick[i] = -100;
		stubbs_gp.last_shove_tick[i] = -100;
		for (p = 0; p < 4; p++)
			stubbs_gp.power_charge[i][p] = STUBBS_POWER_COST;
	}
	if (!stubbs_gp.active || stubbs_gameplay_is_ui_shell())
		return;

	stubbs_gp.dance_map = (confluence_is_stubbs_dance_map(NULL) && !stubbs_mp_active()) ? TRUE : FALSE;
	stubbs_hs_initialize_for_new_map();
}

void stubbs_gameplay_dispose_from_old_map(void)
{
	memset(&stubbs_gp, 0, sizeof(stubbs_gp));
	stubbs_hs_initialize_for_new_map();
}

void stubbs_gameplay_tick(void)
{
	boolean kf, kg, k2, k3, kq, k4, kv, ke, klmb, krmb;
	long lp;
	boolean is_client;

	if (!stubbs_gp.active || stubbs_gameplay_is_ui_shell())
		return;

	is_client = (game_connection() == _game_connection_network_client);

	/* Track dead human AI bipeds on host/SP for delayed zombie resurrection */
	if (!is_client && !stubbs_mp_active() && object_header_data)
	{
		struct data_iterator it;
		struct object_header_datum *hdr;
		short slot_idx;

		/* Tick active human stuns (Flatulence gag/cough stun) */
		for (slot_idx = 0; slot_idx < STUBBS_MAX_STUNNED; slot_idx++)
		{
			struct unit_datum *su;
			if (!stubbs_gp.stunned[slot_idx].active)
				continue;
			su = unit_try_and_get(stubbs_gp.stunned[slot_idx].obj);
			stubbs_gp.stunned[slot_idx].ticks_left--;
			if (!su || TEST_FLAG(su->object.damage_flags, _object_dead_bit) ||
				stubbs_gp.stunned[slot_idx].ticks_left <= 0)
			{
				stubbs_gp.stunned[slot_idx].active = FALSE;
				stubbs_gp.stunned[slot_idx].obj = NONE;
				continue;
			}
			su->unit.throttle.i = 0.0f;
			su->unit.throttle.j = 0.0f;
			su->unit.throttle.k = 0.0f;
			su->object.translational_velocity.i *= 0.5f;
			su->object.translational_velocity.j *= 0.5f;
			if (su->unit.actor_index != NONE)
			{
				struct actor_datum *act = actor_try_and_get(su->unit.actor_index);
				if (act)
				{
					act->orders.combat.abort_burst = TRUE;
					act->orders.combat.shoot_at_target = FALSE;
					if (act->state.mode > 1)
						act->state.mode = 1;
				}
			}
			if ((stubbs_gp.stunned[slot_idx].ticks_left % 35) == 0)
				stubbs_unit_start_anim_matching(stubbs_gp.stunned[slot_idx].obj, NULL, "stunned", NULL);
		}

		/* Tick sticky gut grenades */
		for (slot_idx = 0; slot_idx < STUBBS_MAX_GUT_TRACK; slot_idx++)
		{
			struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
			struct object_datum *go;
			real_point3d pos;
			real_vector3d zero = { 0.0f, 0.0f, 0.0f };
			real_vector3d fwd = { 1.0f, 0.0f, 0.0f };
			char const *m = "";

			if (!stubbs_gp.gut_proj[slot_idx].active)
				continue;
			go = object_try_and_get(stubbs_gp.gut_proj[slot_idx].obj);
			stubbs_gp.gut_proj[slot_idx].fuse_ticks--;
			if (!go)
			{
				stubbs_gp.gut_proj[slot_idx].active = FALSE;
				continue;
			}
			if (stubbs_gp.gut_proj[slot_idx].stick_target == NONE)
			{
				long near = stubbs_find_nearest_enemy_biped(stubbs_gp.gut_proj[slot_idx].owner_unit,
					stubbs_gp.gut_proj[slot_idx].owner_team, &go->object.position, 0.85f, TRUE);
				if (near != NONE)
				{
					struct unit_datum const *nu = unit_try_and_get(near);
					stubbs_gp.gut_proj[slot_idx].stick_target = near;
					if (nu && reg && reg->gut_attach_jpt_tag != NONE)
					{
						struct damage_data dd;
						damage_data_new(&dd, reg->gut_attach_jpt_tag);
						dd.owner_object_index = stubbs_gp.gut_proj[slot_idx].owner_unit;
						dd.owner_player_index = stubbs_gp.gut_proj[slot_idx].owner_player;
						dd.owner_team_index = stubbs_gp.gut_proj[slot_idx].owner_team;
						dd.scale = 1.0f;
						object_cause_damage(&dd, near, NONE, NONE, NONE, NULL);
					}
					if (nu && nu->unit.actor_index != NONE)
					{
						struct action_state_data fstate;
						if (action_flee_setup(nu->unit.actor_index, 9, NONE, TRUE, FALSE, FALSE, &fstate.flee))
							actor_action_change(nu->unit.actor_index, _actor_action_flee, &fstate);
					}
				}
			}
			if (stubbs_gp.gut_proj[slot_idx].stick_target != NONE)
			{
				struct unit_datum const *su = unit_try_and_get(stubbs_gp.gut_proj[slot_idx].stick_target);
				if (su && !TEST_FLAG(su->object.damage_flags, _object_dead_bit))
				{
					real_point3d attach_pt = su->object.position;
					real_vector3d up = { 0.0f, 0.0f, 1.0f };
					attach_pt.z += 0.45f;
					object_set_position(stubbs_gp.gut_proj[slot_idx].obj, &attach_pt, &su->object.forward, &up);
					go->object.translational_velocity = zero;
				}
				else
				{
					stubbs_gp.gut_proj[slot_idx].stick_target = NONE;
				}
			}
			if (stubbs_gp.gut_proj[slot_idx].fuse_ticks <= 0)
			{
				pos = go->object.position;
				if (reg && reg->gut_detonation_effe_tag != NONE)
					effect_new_unattached_from_markers(reg->gut_detonation_effe_tag, NONE, &zero, 1, &m, &pos, &fwd, 1.0f, 1.0f, NULL, NULL, FALSE);
				stubbs_apply_aoe_damage(&pos, 3.8f, 0.90f, stubbs_gp.gut_proj[slot_idx].owner_unit,
					stubbs_gp.gut_proj[slot_idx].owner_player, reg ? reg->gut_jpt_tag : NONE,
					stubbs_gp.gut_proj[slot_idx].owner_team);
				object_delete(stubbs_gp.gut_proj[slot_idx].obj);
				stubbs_gp.gut_proj[slot_idx].active = FALSE;
			}
		}

		/* Tick delayed human-corpse-to-zombie resurrections */
		for (slot_idx = 0; slot_idx < STUBBS_MAX_PENDING_RES; slot_idx++)
		{
			if (!stubbs_gp.pending_res[slot_idx].active)
				continue;
			if (stubbs_gp.pending_res[slot_idx].corpse_obj != NONE)
			{
				struct unit_datum const *cu = unit_try_and_get(stubbs_gp.pending_res[slot_idx].corpse_obj);
				if (!cu)
				{
					stubbs_gp.pending_res[slot_idx].active = FALSE;
					continue;
				}
				stubbs_gp.pending_res[slot_idx].pos = cu->object.position;
				stubbs_gp.pending_res[slot_idx].fwd = cu->object.forward;
			}
			stubbs_gp.pending_res[slot_idx].ticks_left--;
			if (stubbs_gp.pending_res[slot_idx].ticks_left <= 0)
			{
				long cobj = stubbs_gp.pending_res[slot_idx].corpse_obj;
				long zobj = stubbs_spawn_ally_zombie(
					stubbs_gp.pending_res[slot_idx].human_tag,
					&stubbs_gp.pending_res[slot_idx].pos,
					&stubbs_gp.pending_res[slot_idx].fwd,
					stubbs_gp.pending_res[slot_idx].team_index);
				if (zobj != NONE && cobj != NONE)
				{
					struct unit_datum const *cu = unit_try_and_get(cobj);
					if (cu && cu->unit.player_index == NONE)
						object_delete(cobj);
				}
				stubbs_gp.pending_res[slot_idx].active = FALSE;
			}
		}

		/* Tick Horde Whistle AI rally */
		if (stubbs_gp.whistle_rally_ticks > 0)
		{
			short ai;
			stubbs_gp.whistle_rally_ticks--;
			for (ai = 0; ai < stubbs_gp.ally_zombie_count; ai++)
			{
				struct unit_datum *zu = unit_try_and_get(stubbs_gp.ally_zombies[ai]);
				real_vector3d to_rally;
				real d;
				if (!zu || TEST_FLAG(zu->object.damage_flags, _object_dead_bit))
					continue;
				vector_from_points3d(&zu->object.position, &stubbs_gp.whistle_rally_pos, &to_rally);
				d = magnitude3d(&to_rally);
				if (d > 2.4f && d <= 30.0f)
				{
					zu->unit.desired_facing_vector.i = to_rally.i / d;
					zu->unit.desired_facing_vector.j = to_rally.j / d;
					zu->unit.desired_facing_vector.k = 0.0f;
					zu->unit.throttle.i = 1.0f;
					zu->unit.throttle.j = 0.0f;
					zu->unit.throttle.k = 0.0f;
					if (zu->unit.actor_index != NONE)
					{
						struct actor_datum *act = actor_try_and_get(zu->unit.actor_index);
						if (act && act->target.target_prop_index == NONE)
						{
							act->orders.move.destination.destination_type = _destination_raw_location;
							act->orders.move.destination.raw.point = stubbs_gp.whistle_rally_pos;
							act->orders.move.destination.raw.surface_index = NONE;
							act->orders.move.destination.keep_moving = TRUE;
						}
					}
				}
			}
		}

		/* Never sample or convert cutscene removals/deaths into ambient zombies */
		if (cinematic_in_progress())
		{
			for (slot_idx = 0; slot_idx < 32; slot_idx++)
				stubbs_gp.recent_victim_valid[slot_idx] = FALSE;
		}
		else
		{
			/* Clean dead entries in recent victim list -> queue for delayed resurrection if killed by player or zombie */
			for (slot_idx = 0; slot_idx < 32; slot_idx++)
			{
				struct unit_datum const *vu;

				if (!stubbs_gp.recent_victim_valid[slot_idx])
					continue;
				vu = unit_try_and_get(stubbs_gp.recent_victim_obj[slot_idx]);
				if (!vu)
				{
					stubbs_gp.recent_victim_valid[slot_idx] = FALSE;
					continue;
				}
				if (TEST_FLAG(vu->object.damage_flags, _object_dead_bit))
				{
					long vobj = stubbs_gp.recent_victim_obj[slot_idx];
					long vtag = stubbs_gp.recent_victim_tag[slot_idx];
					real_point3d vpos = vu->object.position;
					real_vector3d vfwd = vu->object.forward;
					long ztag = stubbs_cache_find_zombie_conversion(vtag);
					boolean skip_proxy = !stubbs_unit_attacked_by_zombie_or_player(vu);
					short pslot;

					for (pslot = 0; !skip_proxy && pslot < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; pslot++)
					{
						if (vobj != NONE &&
							(stubbs_gp.possessed_obj[pslot] == vobj || stubbs_gp.saved_stubbs_obj[pslot] == vobj))
						{
							skip_proxy = TRUE;
							break;
						}
					}
					stubbs_gp.recent_victim_valid[slot_idx] = FALSE;
					if (!skip_proxy && ztag != NONE && player_data)
					{
						struct data_iterator pit;
						struct player_datum *p;
						data_iterator_new(&pit, player_data);
						while ((p = (struct player_datum *)data_iterator_next(&pit)) != NULL)
						{
							struct unit_datum const *pu = p->unit_index != NONE ? unit_try_and_get(p->unit_index) : NULL;
							if (pu && stubbs_dist3d(&pu->object.position, &vpos) <= 28.0f)
							{
								stubbs_enqueue_resurrection(vobj, vtag, &vpos, &vfwd,
									(short)p->team_index, STUBBS_RESURRECT_DELAY_TICKS);
								break;
							}
						}
					}
				}
				else
				{
					stubbs_gp.recent_victim_pos[slot_idx] = vu->object.position;
				}
			}

			/* Periodically sample nearby living convertible human AI bipeds */
			if ((game_time_get() % 6) == 0)
			{
				data_iterator_new(&it, object_header_data);
				while ((hdr = (struct object_header_datum *)data_iterator_next(&it)) != NULL)
				{
					struct unit_datum const *hu;
					short s;
					boolean tracked = FALSE;
					if (hdr->type != _object_type_biped)
						continue;
					hu = (struct unit_datum const *)object_try_and_get(it.datum_index);
					if (!hu || hu->unit.player_index != NONE || TEST_FLAG(hu->object.damage_flags, _object_dead_bit))
						continue;
					if (stubbs_cache_find_zombie_conversion(hu->definition_index) == NONE)
						continue;
					for (s = 0; s < 32; s++)
					{
						if (stubbs_gp.recent_victim_valid[s] && stubbs_gp.recent_victim_obj[s] == it.datum_index)
						{
							tracked = TRUE;
							break;
						}
					}
					if (!tracked)
					{
						short k = stubbs_gp.recent_victim_cursor;
						stubbs_gp.recent_victim_obj[k] = it.datum_index;
						stubbs_gp.recent_victim_tag[k] = hu->definition_index;
						stubbs_gp.recent_victim_team[k] = hu->object.owner_team_index;
						stubbs_gp.recent_victim_pos[k] = hu->object.position;
						stubbs_gp.recent_victim_valid[k] = TRUE;
						stubbs_gp.recent_victim_cursor = (short)((k + 1) & 31);
					}
				}
			}
		}

		/* Clamp cannot_die protected units */
		for (slot_idx = 0; slot_idx < stubbs_gp.cannot_die_count; slot_idx++)
		{
			struct object_datum *po = object_try_and_get(stubbs_gp.cannot_die_objs[slot_idx]);
			if (po && po->object.body_vitality < 0.05f && !TEST_FLAG(po->object.damage_flags, _object_dead_bit))
				po->object.body_vitality = 0.05f;
		}
		(void)it;
		(void)hdr;
	}

	/* Local player input sampling via live SDL state (ignored while chat typing, console, or UI menus are open) */
	kf = platform_stubbs_key_down(0) != 0;
	kg = platform_stubbs_key_down(1) != 0;
	k2 = platform_stubbs_key_down(2) != 0;
	k3 = platform_stubbs_key_down(3) != 0;
	k4 = platform_stubbs_key_down(4) != 0;
	kq = platform_stubbs_key_down(5) != 0;
	kv = platform_stubbs_key_down(6) != 0;
	ke = platform_stubbs_key_down(7) != 0;
	klmb = platform_stubbs_key_down(12) != 0;
	krmb = platform_stubbs_key_down(13) != 0;

	{
		boolean ui_clear = !network_chat_typing() && !console_is_active() && !ui_widgets_active();
		boolean allow_input = ui_clear && !cinematic_in_progress();
		boolean local_in_vehicle = FALSE;
		boolean dance_down[4];
		short d;

		/* Sample dance keys even during a45_dance interactive cinematics on rising edge */
		for (d = 0; d < 4; d++)
		{
			dance_down[d] = (ui_clear && platform_stubbs_key_down(8 + d) != 0) ? TRUE : FALSE;
			if (dance_down[d] && !stubbs_gp.prev_dance_keys[d])
				stubbs_hs_record_action((short)(_stubbs_action_dance_up + d));
			stubbs_gp.prev_dance_keys[d] = dance_down[d];
		}

		lp = local_player_get_player_index(0);
		if (lp != NONE)
		{
			struct player_datum const *lpd = player_try_and_get(lp);
			struct unit_datum const *lu = (lpd && lpd->unit_index != NONE) ? unit_try_and_get(lpd->unit_index) : NULL;
			local_in_vehicle = stubbs_unit_in_vehicle(lu);
		}
		stubbs_gp.vehicle_seated_ticks = local_in_vehicle
			? (short)MIN(stubbs_gp.vehicle_seated_ticks + 1, 1000)
			: 0;

		if (allow_input && !local_in_vehicle && ke && !stubbs_gp.prev_key_e)
		{
			stubbs_hs_record_action(_stubbs_action_shove);
			stubbs_hs_record_action(_stubbs_action_vehicle_enter);
			stubbs_hs_record_action(_stubbs_action_possess);
		}

		if (lp != NONE && allow_input)
		{
			long lslot = DATUM_INDEX_TO_ABSOLUTE_INDEX(lp);
			struct player_datum const *epd = player_try_and_get(lp);
			long lunit = epd ? epd->unit_index : NONE;
			boolean controlling_head = VALID_INDEX(lslot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) && stubbs_gp.head_obj[lslot] != NONE;
			boolean controlling_hand = VALID_INDEX(lslot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) && stubbs_gp.hand_obj[lslot] != NONE && stubbs_gp.hand_obj[lslot] == lunit;
			boolean possessing = VALID_INDEX(lslot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) && stubbs_gp.possessed_obj[lslot] != NONE;
			boolean has_nonlimb_weap = (!controlling_head && !controlling_hand) ? stubbs_unit_has_nonlimb_weapon(lunit) : FALSE;
			byte action = 0;

			if (local_in_vehicle)
			{
				if (ke && !stubbs_gp.prev_key_e && stubbs_gp.vehicle_seated_ticks >= 15)
					action = STUBBS_REQ_EXIT_VEHICLE;
			}
			else
			{
				if (kf && !stubbs_gp.prev_key_f) action = STUBBS_REQ_FART;
				else if ((kg && !stubbs_gp.prev_key_g) ||
					(!possessing && !controlling_hand && !has_nonlimb_weap && krmb && !stubbs_gp.prev_key_rmb))
				{
					action = STUBBS_REQ_GUT;
				}
				else if (k2 && !stubbs_gp.prev_key_2) action = STUBBS_REQ_HEAD;
				else if (k3 && !stubbs_gp.prev_key_3) action = STUBBS_REQ_HAND;
				else if (kq && !stubbs_gp.prev_key_q) action = STUBBS_REQ_ABANDON;
				else if (k4 && !stubbs_gp.prev_key_4) action = STUBBS_REQ_WHISTLE;
				else if (ke && !stubbs_gp.prev_key_e)
				{
					struct unit_datum const *eu = lunit != NONE ? unit_try_and_get(lunit) : NULL;
					if (controlling_hand)
					{
						action = STUBBS_REQ_HAND_LEAP;
					}
					else if (!possessing && eu && stubbs_find_nearest_enemy_biped(lunit, (short)epd->team_index, &eu->object.position, 2.0f, TRUE) != NONE)
					{
						action = STUBBS_REQ_FINISH;
					}
					else if (eu)
					{
						real_vector3d efwd;
						unit_get_aiming_vector(lunit, &efwd);
						if (stubbs_find_nearest_friendly_zombie(lunit, (short)epd->team_index, &eu->object.position, &efwd, 2.6f) != NONE)
							action = STUBBS_REQ_SHOVE;
					}
				}
				if (action == 0 && kv && !stubbs_gp.prev_key_v)
					action = STUBBS_REQ_BRAIN_EAT;
				if (action == 0 && klmb && !stubbs_gp.prev_key_lmb)
				{
					if (controlling_head)
						action = STUBBS_REQ_HEAD;
					else if (controlling_hand)
						action = STUBBS_REQ_HAND_LEAP;
					else if (!possessing && !has_nonlimb_weap)
						action = STUBBS_REQ_MELEE_COMBO;
				}
			}

			if (action != 0)
			{
				if (is_client)
					stubbs_client_send_request(action);
				else
					stubbs_execute_action_authoritative(lp, action, NULL);
			}
		}
	}

	stubbs_gp.prev_key_f = kf;
	stubbs_gp.prev_key_g = kg;
	stubbs_gp.prev_key_2 = k2;
	stubbs_gp.prev_key_3 = k3;
	stubbs_gp.prev_key_q = kq;
	stubbs_gp.prev_key_4 = k4;
	stubbs_gp.prev_key_v = kv;
	stubbs_gp.prev_key_e = ke;
	stubbs_gp.prev_key_lmb = klmb;
	stubbs_gp.prev_key_rmb = krmb;

	if (is_client)
		return;

	/* Authoritative power recharge (MP only), synced grapple, rolling bowling head, hand/possession upkeep */
	if (player_data)
	{
		struct data_iterator it;
		struct player_datum *p;
		boolean recharge_tick = ((game_time_get() % STUBBS_POWER_RECHARGE_PERIOD) == 0);

		data_iterator_new(&it, player_data);
		while ((p = (struct player_datum *)data_iterator_next(&it)) != NULL)
		{
			long slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(it.datum_index);
			short k;

			if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
				continue;
			if (p->quit_out_of_game)
			{
				if (stubbs_gp.grapple_victim[slot] != NONE)
					stubbs_finish_grapple(it.datum_index, slot, FALSE);
				if (stubbs_gp.possessed_obj[slot] != NONE || stubbs_gp.hand_obj[slot] != NONE)
					stubbs_abandon_possession_or_hand(it.datum_index);
				if (stubbs_gp.head_obj[slot] != NONE)
				{
					if (object_try_and_get(stubbs_gp.head_obj[slot]))
						object_delete(stubbs_gp.head_obj[slot]);
					stubbs_gp.head_obj[slot] = NONE;
					stubbs_gp.head_fuse[slot] = 0;
				}
				continue;
			}

			/* Campaign charges powers ONLY by eating brains; Versus MP keeps gradual recharge */
			if (recharge_tick && stubbs_mp_active())
			{
				for (k = 0; k < 4; k++)
				{
					if (stubbs_gp.power_charge[slot][k] < STUBBS_POWER_COST)
						stubbs_gp.power_charge[slot][k]++;
				}
			}

			/* Active synced Brain-Eat grapple progression */
			if (stubbs_gp.grapple_victim[slot] != NONE)
			{
				struct unit_datum *pu = p->unit_index != NONE ? unit_try_and_get(p->unit_index) : NULL;
				struct unit_datum *vu = unit_try_and_get(stubbs_gp.grapple_victim[slot]);

				stubbs_gp.grapple_ticks[slot]++;
				if (!pu || !vu || TEST_FLAG(pu->object.damage_flags, _object_dead_bit) ||
					TEST_FLAG(vu->object.damage_flags, _object_dead_bit) ||
					stubbs_gp.grapple_ticks[slot] > STUBBS_GRAPPLE_DURATION)
				{
					stubbs_finish_grapple(it.datum_index, slot, FALSE);
				}
				else
				{
					pu->unit.throttle.i = 0.0f;
					pu->unit.throttle.j = 0.0f;
					pu->unit.throttle.k = 0.0f;
					vu->unit.throttle.i = 0.0f;
					vu->unit.throttle.j = 0.0f;
					vu->unit.throttle.k = 0.0f;
					vu->object.translational_velocity.i = 0.0f;
					vu->object.translational_velocity.j = 0.0f;

					if (stubbs_gp.grapple_ticks[slot] == STUBBS_GRAPPLE_BITE_TICK)
					{
						struct stubbs_map_registry const *reg = stubbs_cache_registry_get();
						long b_effe = NONE;
						if (reg)
						{
							if (stubbs_gp.grapple_style[slot] == 1)
								b_effe = reg->brain_eat_stealth_effe_tag;
							else if (stubbs_gp.grapple_style[slot] == 2)
								b_effe = reg->brain_eat_airborne_effe_tag;
							if (b_effe == NONE)
								b_effe = reg->brain_eat_effe_tag;
						}
						if (b_effe != NONE)
							effect_new_from_object(b_effe, p->unit_index, stubbs_gp.grapple_victim[slot], NONE, 1.0f, 1.0f, NULL, NULL);
						if (!stubbs_gameplay_is_unit_cannot_die(p->unit_index))
							pu->object.body_vitality = MIN(1.0f, pu->object.body_vitality + 0.40f);
						stubbs_recharge_powers_from_brain(slot);
					}
					if (stubbs_gp.grapple_ticks[slot] >= STUBBS_GRAPPLE_KILL_TICK)
						stubbs_finish_grapple(it.datum_index, slot, TRUE);
				}
			}

			/* Active steerable Bowling Head rolling, wall bounce, and proximity/fuse detonation */
			if (stubbs_gp.head_obj[slot] != NONE)
			{
				struct object_datum *ho = object_try_and_get(stubbs_gp.head_obj[slot]);
				struct unit_datum *pu = p->unit_index != NONE ? unit_try_and_get(p->unit_index) : NULL;
				if (pu)
				{
					pu->unit.throttle.i = 0.0f;
					pu->unit.throttle.j = 0.0f;
					pu->unit.throttle.k = 0.0f;
				}
				stubbs_gp.head_fuse[slot]--;
				if (!ho || stubbs_gp.head_fuse[slot] <= 0)
				{
					stubbs_detonate_head(it.datum_index, slot);
				}
				else
				{
					real yaw = 0.0f;
					boolean yaw_set = FALSE;
					real fwd_in = 1.0f;
					real strafe_in = 0.0f;
					short li;
					real_point3d next_pos;
					real_vector3d fwd_dir, right_dir, step_vec, probe_down, head_up;
					struct collision_result col;
					long near;

					for (li = 0; li < MAXIMUM_NUMBER_OF_LOCAL_PLAYERS; li++)
					{
						if (local_player_get_player_index(li) == it.datum_index)
						{
							real_euler_angles2d const *fa = player_control_get_facing_angles(li);
							if (fa)
							{
								yaw = fa->yaw;
								yaw_set = TRUE;
							}
							if (platform_stubbs_key_down(9) != 0) fwd_in = 0.35f;
							else if (platform_stubbs_key_down(8) != 0) fwd_in = 1.25f;
							if (platform_stubbs_key_down(10) != 0) strafe_in += 0.65f;
							if (platform_stubbs_key_down(11) != 0) strafe_in -= 0.65f;
							break;
						}
					}
					if (!yaw_set)
						yaw = (real)atan2((double)ho->object.forward.j, (double)ho->object.forward.i);

					fwd_dir.i = (real)cos((double)yaw);
					fwd_dir.j = (real)sin((double)yaw);
					fwd_dir.k = 0.0f;
					right_dir.i = -fwd_dir.j;
					right_dir.j = fwd_dir.i;
					right_dir.k = 0.0f;

					step_vec.i = (fwd_dir.i * fwd_in + right_dir.i * strafe_in) * 0.22f;
					step_vec.j = (fwd_dir.j * fwd_in + right_dir.j * strafe_in) * 0.22f;
					step_vec.k = 0.0f;

					next_pos = ho->object.position;
					if (collision_test_vector(_collision_test_environment_flags, &next_pos, &step_vec, stubbs_gp.head_obj[slot], &col))
					{
						real dot = step_vec.i * col.plane.n.i + step_vec.j * col.plane.n.j;
						next_pos.x += step_vec.i * MAX(0.0f, col.t - 0.1f);
						next_pos.y += step_vec.j * MAX(0.0f, col.t - 0.1f);
						if (dot < 0.0f)
						{
							step_vec.i -= 2.0f * dot * col.plane.n.i;
							step_vec.j -= 2.0f * dot * col.plane.n.j;
						}
					}
					else
					{
						next_pos.x += step_vec.i;
						next_pos.y += step_vec.j;
					}

					{
						real_point3d sky = next_pos;
						sky.z += 0.6f;
						probe_down.i = 0.0f;
						probe_down.j = 0.0f;
						probe_down.k = -2.2f;
						if (collision_test_vector(_collision_test_environment_flags, &sky, &probe_down, stubbs_gp.head_obj[slot], &col))
							next_pos.z = sky.z + probe_down.k * col.t + 0.14f;
						else
							next_pos.z -= 0.08f;
					}
					set_real_vector3d(&head_up, 0.0f, 0.0f, 1.0f);
					stubbs_set_horizontal_forward(&fwd_dir, &step_vec);
					object_set_position(stubbs_gp.head_obj[slot], &next_pos, &fwd_dir, &head_up);
					ho->object.translational_velocity.i = step_vec.i;
					ho->object.translational_velocity.j = step_vec.j;
					ho->object.translational_velocity.k = 0.0f;

					near = stubbs_find_nearest_enemy_biped(p->unit_index, (short)p->team_index, &next_pos, 1.25f, FALSE);
					if (near != NONE)
						stubbs_detonate_head(it.datum_index, slot);
				}
			}

			/* Active Severed Hand: unlimited duration; only exits if hand or saved Stubbs dies */
			if (stubbs_gp.hand_obj[slot] != NONE)
			{
				struct unit_datum const *hu = unit_try_and_get(stubbs_gp.hand_obj[slot]);
				struct unit_datum const *su = stubbs_gp.saved_stubbs_obj[slot] != NONE ? unit_try_and_get(stubbs_gp.saved_stubbs_obj[slot]) : NULL;
				if (!hu || TEST_FLAG(hu->object.damage_flags, _object_dead_bit) ||
					!su || TEST_FLAG(su->object.damage_flags, _object_dead_bit))
				{
					stubbs_abandon_possession_or_hand(it.datum_index);
				}
			}

			/* Active Possessed Host: unlimited duration; only exits on host death, Stubbs death, or Q abandon */
			if (stubbs_gp.possessed_obj[slot] != NONE)
			{
				struct unit_datum const *pu = unit_try_and_get(stubbs_gp.possessed_obj[slot]);
				struct unit_datum const *su = stubbs_gp.saved_stubbs_obj[slot] != NONE ? unit_try_and_get(stubbs_gp.saved_stubbs_obj[slot]) : NULL;
				if (!pu || TEST_FLAG(pu->object.damage_flags, _object_dead_bit) ||
					!su || TEST_FLAG(su->object.damage_flags, _object_dead_bit))
				{
					stubbs_abandon_possession_or_hand(it.datum_index);
				}
			}
		}
	}
}

boolean stubbs_gameplay_wants_third_person(short local_player_index)
{
	long player_index;
	long slot;
	struct player_datum const *player;
	struct unit_datum const *unit;

	if (!stubbs_gp.active || stubbs_gameplay_is_ui_shell() || cinematic_in_progress())
		return FALSE;
	player_index = local_player_get_player_index(local_player_index);
	if (player_index == NONE)
		return FALSE;
	slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index);
	if (VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) && stubbs_gp.head_obj[slot] != NONE)
		return TRUE;
	player = player_try_and_get(player_index);
	if (!player || player->unit_index == NONE)
		return FALSE;
	unit = unit_try_and_get(player->unit_index);
	if (!unit || TEST_FLAG(unit->object.damage_flags, _object_dead_bit))
		return FALSE;
	if (stubbs_unit_in_vehicle(unit))
		return FALSE;
	if (unit->unit.desired_zoom_level > 0)
		return FALSE;
	return stubbs_tag_is_zombie_or_stubbs(unit->definition_index);
}

boolean stubbs_gameplay_camera_override_target(
	short local_player_index,
	real_point3d *io_target_position,
	real_vector3d const *aim_forward,
	real *out_depth,
	real_vector3d *out_offset)
{
	long player_index;
	long slot;
	struct player_datum const *player;
	real_vector3d desired_ray;
	struct collision_result col;
	real dist = 2.6f;
	long ignore_obj = NONE;

	if (!stubbs_gameplay_wants_third_person(local_player_index) || !io_target_position || !aim_forward || !out_depth || !out_offset)
		return FALSE;
	player_index = local_player_get_player_index(local_player_index);
	player = player_index != NONE ? player_try_and_get(player_index) : NULL;
	slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;
	ignore_obj = player ? player->unit_index : NONE;

	if (VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) && stubbs_gp.head_obj[slot] != NONE)
	{
		struct object_datum const *ho = object_try_and_get(stubbs_gp.head_obj[slot]);
		if (ho)
		{
			*io_target_position = ho->object.position;
			io_target_position->z += 0.35f;
			ignore_obj = stubbs_gp.head_obj[slot];
		}
	}

	desired_ray.i = -aim_forward->i * dist;
	desired_ray.j = -aim_forward->j * dist;
	desired_ray.k = -aim_forward->k * dist + 0.28f;
	if (collision_test_vector(_collision_test_environment_flags, io_target_position, &desired_ray, ignore_obj, &col))
		dist = MAX(0.65f, dist * MAX(0.25f, col.t - 0.08f));

	/* following_camera expects camera-local offset (not world-space -aim_forward*dist). */
	*out_depth = dist;
	out_offset->i = 0.0f;
	out_offset->j = 0.0f;
	out_offset->k = 0.28f;
	return TRUE;
}

boolean stubbs_gameplay_player_has_powers(long player_index)
{
	if (!stubbs_gp.active || player_index == NONE)
		return FALSE;
	if (stubbs_mp_active())
		return stubbs_mp_player_has_powers(player_index);
	return TRUE;
}

short stubbs_gameplay_get_power_charge(long player_index, short attack_index)
{
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) || attack_index < 0 || attack_index >= 4)
		return 0;
	return stubbs_gp.power_charge[slot][attack_index];
}

void stubbs_gameplay_set_power_charge(long player_index, short attack_index, short charge)
{
	long slot = player_index != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index) : NONE;
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) || attack_index < 0 || attack_index >= 4)
		return;
	stubbs_gp.power_charge[slot][attack_index] = (short)PIN(charge, 0, STUBBS_POWER_COST);
}

void stubbs_gameplay_trigger_hs_special_attack(long unit_index, short attack_index)
{
	struct unit_datum const *u = unit_try_and_get(unit_index);
	long pi = u ? u->unit.player_index : NONE;
	static byte const map_req[4] = { STUBBS_REQ_FART, STUBBS_REQ_GUT, STUBBS_REQ_HEAD, STUBBS_REQ_HAND };

	if (pi != NONE && attack_index >= 0 && attack_index < 4)
		stubbs_execute_action_authoritative(pi, map_req[attack_index], NULL);
}

void stubbs_gameplay_trigger_hs_finishing_move(long unit_index)
{
	struct unit_datum const *u = unit_try_and_get(unit_index);
	if (u && u->unit.player_index != NONE)
		stubbs_execute_action_authoritative(u->unit.player_index, STUBBS_REQ_FINISH, NULL);
}

boolean stubbs_gameplay_is_unit_unpossessable(long object_index)
{
	return stubbs_obj_set_contains(stubbs_gp.unpossessable_objs, stubbs_gp.unpossessable_count, object_index);
}
void stubbs_gameplay_set_unit_unpossessable(long object_index, boolean flag)
{
	stubbs_obj_set_add_remove(stubbs_gp.unpossessable_objs, &stubbs_gp.unpossessable_count, object_index, flag);
}
boolean stubbs_gameplay_is_unit_unfinishable(long object_index)
{
	return stubbs_obj_set_contains(stubbs_gp.unfinishable_objs, stubbs_gp.unfinishable_count, object_index);
}
void stubbs_gameplay_set_unit_unfinishable(long object_index, boolean flag)
{
	stubbs_obj_set_add_remove(stubbs_gp.unfinishable_objs, &stubbs_gp.unfinishable_count, object_index, flag);
}
boolean stubbs_gameplay_is_unit_cannot_die(long object_index)
{
	return stubbs_obj_set_contains(stubbs_gp.cannot_die_objs, stubbs_gp.cannot_die_count, object_index);
}
void stubbs_gameplay_set_unit_cannot_die(long object_index, boolean flag)
{
	stubbs_obj_set_add_remove(stubbs_gp.cannot_die_objs, &stubbs_gp.cannot_die_count, object_index, flag);
}
boolean stubbs_gameplay_is_unit_cannot_lose_regions(long object_index)
{
	return stubbs_obj_set_contains(stubbs_gp.cannot_lose_regions_objs, stubbs_gp.cannot_lose_regions_count, object_index);
}
void stubbs_gameplay_set_unit_cannot_lose_regions(long object_index, boolean flag)
{
	stubbs_obj_set_add_remove(stubbs_gp.cannot_lose_regions_objs, &stubbs_gp.cannot_lose_regions_count, object_index, flag);
}

static byte stubbs_float_to_byte(float v)
{
	if (v <= 0.0f) return 0;
	if (v >= 1.0f) return 255;
	return (byte)(v * 255.0f + 0.5f);
}

void stubbs_gameplay_draw_image_effect(void)
{
	long cur_idx = NONE;
	long blend_idx = NONE;
	real blend_frac = 0.0f;
	struct stubbs_imef_entry const *e0;
	struct stubbs_imef_entry const *e1;
	struct stubbs_map_registry const *reg;
	rectangle2d wb;
	float x0, y0, x1, y1;
	float tr, tg, tb, inten;
	byte a_tint;
	unsigned long wash_argb;

	if (!stubbs_gp.active || stubbs_gameplay_is_ui_shell() || ui_widgets_active())
		return;

	reg = stubbs_cache_registry_get();
	stubbs_hs_get_image_effect_state(&cur_idx, &blend_idx, &blend_frac);
	if (cur_idx == NONE)
	{
		long lp = local_player_get_player_index(0);
		long slot = lp != NONE ? DATUM_INDEX_TO_ABSOLUTE_INDEX(lp) : NONE;
		if (VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS) && reg)
		{
			if (stubbs_gp.hand_obj[slot] != NONE && reg->imef_hand_warp_idx != NONE)
				cur_idx = reg->imef_hand_warp_idx;
			else if (stubbs_gp.head_obj[slot] != NONE && reg->imef_head_idx != NONE)
				cur_idx = reg->imef_head_idx;
		}
	}
	if (cur_idx == NONE)
		return;
	e0 = stubbs_cache_get_imef(cur_idx);
	if (!e0)
		return;
	e1 = blend_idx != NONE ? stubbs_cache_get_imef(blend_idx) : NULL;

	tr = e0->tint_r;
	tg = e0->tint_g;
	tb = e0->tint_b;
	inten = e0->intensity > 0.01f ? e0->intensity : 0.25f;
	if (e1)
	{
		float t = (float)PIN(blend_frac, 0.0f, 1.0f);
		float i1 = e1->intensity > 0.01f ? e1->intensity : 0.25f;
		tr = tr * (1.0f - t) + e1->tint_r * t;
		tg = tg * (1.0f - t) + e1->tint_g * t;
		tb = tb * (1.0f - t) + e1->tint_b * t;
		inten = inten * (1.0f - t) + i1 * t;
	}

	wb = render.camera.window_bounds;
	x0 = (float)wb.x0;
	y0 = (float)wb.y0;
	x1 = (float)wb.x1;
	y1 = (float)wb.y1;

	a_tint = stubbs_float_to_byte(MIN(0.32f, inten * 0.26f));
	wash_argb = ((unsigned long)a_tint << 24) |
		((unsigned long)stubbs_float_to_byte(tr) << 16) |
		((unsigned long)stubbs_float_to_byte(tg) << 8) |
		(unsigned long)stubbs_float_to_byte(tb);
	stubbs_hud_art_draw_rect_blend(x0, y0, x1, y1, wash_argb, 0);

	{
		byte a_vig = stubbs_float_to_byte(MIN(0.55f, 0.22f + inten * 0.25f));
		unsigned long vig_argb = ((unsigned long)a_vig << 24) |
			((unsigned long)stubbs_float_to_byte(tr * 0.35f) << 16) |
			((unsigned long)stubbs_float_to_byte(tg * 0.35f) << 8) |
			(unsigned long)stubbs_float_to_byte(tb * 0.35f);
		stubbs_hud_art_draw_vignette(x0, y0, x1, y1, vig_argb);
	}
	if ((e0->flags & 2u) != 0 || (e1 && (e1->flags & 2u) != 0))
	{
		unsigned long scan_argb = ((unsigned long)0x38UL << 24) | 0x00101810UL;
		stubbs_hud_art_draw_scanlines(x0, y0, x1, y1, scan_argb, (float)(game_time_get() % 64) * 0.03f);
	}
}

void stubbs_gameplay_hud_draw(short local_player_index)
{
	long player_index;
	long slot;
	long font_index;
	struct font_header *font;
	short height;
	rectangle2d bounds;
	real_argb_color green = { 1.0f, 0.49f, 1.0f, 0.31f };  /* Zombie-Green #7CFF4F */
	real_argb_color amber = { 1.0f, 1.0f, 0.80f, 0.30f };
	real_argb_color muted = { 0.82f, 0.62f, 0.72f, 0.62f };
	boolean is_client;
	boolean in_cine;

	if (!stubbs_gp.active || stubbs_gameplay_is_ui_shell() || ui_widgets_active())
		return;
	in_cine = cinematic_in_progress();
	if (in_cine && !(stubbs_gp.dance_map && !stubbs_mp_active()))
		return;
	player_index = local_player_get_player_index(local_player_index);
	if (player_index == NONE)
		return;
	slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index);
	if (!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;

	font_index = tag_loaded(FONT_GROUP_TAG, "ui\\small_ui");
	if (font_index == NONE)
		font_index = hud_get_font_index();
	if (font_index == NONE)
		return;
	font = font_definition_get(font_index);
	height = (short)(font->ascending_height + font->descending_height);
	is_client = (game_connection() == _game_connection_network_client);

	/* Interactive Dance Battle prompt overlay (visible during dance sequences above cinematic letterbox) */
	if (stubbs_gp.dance_map && !stubbs_mp_active())
	{
		rectangle2d wb = render.camera.window_bounds;
		float cx = 0.5f * (float)(wb.x0 + wb.x1);
		float win_h = (float)(wb.y1 - wb.y0);
		float pw = MIN(520.0f, (float)(wb.x1 - wb.x0) - 32.0f);
		float ph = (float)height + 16.0f;
		float px0 = cx - pw * 0.5f;
		float py0 = (float)wb.y0 + win_h * 0.145f;
		float py1 = py0 + ph;

		stubbs_hud_art_draw_rect(px0 - 2.0f, py0 - 2.0f, px0 + pw + 2.0f, py1 + 2.0f, 0xEE56B83CUL);
		stubbs_hud_art_draw_rect(px0, py0, px0 + pw, py1, 0xD8111610UL);
		bounds.x0 = (short)(px0 + 8.0f);
		bounds.x1 = (short)(px0 + pw - 8.0f);
		bounds.y0 = (short)(py0 + 5.0f);
		bounds.y1 = (short)(py1 + 4.0f);
		draw_string_set_draw_mode(font_index, NONE, 2 /* center */, 0, &green);
		rasterizer_text_set_scale(1.0f, 0.0f, 0.0f);
		rasterizer_draw_unicode_string(&bounds, NULL, NULL, 0, L"DANCE BATTLE:  [W] UP   [S] DOWN   [A] LEFT   [D] RIGHT");
	}

	if (in_cine || !stubbs_gameplay_player_has_powers(player_index))
		return;

	/* Retro 1950s Stubbs Ability Badge Dock or Vehicle Control Pill */
	{
		struct player_datum const *pdat = player_try_and_get(player_index);
		struct unit_datum const *udat = (pdat && pdat->unit_index != NONE) ? unit_try_and_get(pdat->unit_index) : NULL;
		boolean in_vehicle = stubbs_unit_in_vehicle(udat);
		boolean possessing = is_client
			? ((stubbs_gp.synced_power_nibbles[slot] & 16u) != 0)
			: (stubbs_gp.possessed_obj[slot] != NONE || stubbs_gp.hand_obj[slot] != NONE);
		rectangle2d wb = render.camera.window_bounds;
		float win_w = (float)(wb.x1 - wb.x0);
		float win_h = (float)(wb.y1 - wb.y0);
		float ui_s = win_h / 540.0f;
		float left_safe;
		float right_safe;

		if (ui_s < 0.85f)
			ui_s = 0.85f;
		left_safe = (float)wb.x0 + MAX(108.0f, win_w * 0.145f);
		right_safe = (float)wb.x1 - 10.0f;

		if (in_vehicle)
		{
			float avail = MAX(200.0f, right_safe - left_safe);
			float pill_w = MIN(310.0f * ui_s, avail);
			float pill_h = (float)height + 12.0f;
			float px0 = right_safe - pill_w;
			float px1 = right_safe;
			float py1 = (float)wb.y1 - 6.0f * ui_s;
			float py0 = py1 - pill_h;
			real_argb_color cream_green = { 1.0f, 0.82f, 1.0f, 0.56f };

			stubbs_hud_art_draw_rect(px0 - 2.0f, py0 - 2.0f, px1 + 2.0f, py1 + 2.0f, 0xEE56B83CUL);
			stubbs_hud_art_draw_rect(px0, py0, px1, py1, 0xD8121810UL);
			stubbs_hud_art_draw_rect(px0 + 2.0f, py0 + 1.0f, px1 - 2.0f, py0 + 3.0f, 0x66F5ECC8UL);
			bounds.x0 = (short)(px0 + 4.0f);
			bounds.x1 = (short)(px1 - 4.0f);
			bounds.y0 = (short)(py0 + 4.0f);
			bounds.y1 = (short)(py1 - 2.0f);
			draw_string_set_draw_mode(font_index, NONE, 2 /* center */, 0, &cream_green);
			rasterizer_text_set_scale(1.0f, 0.0f, 0.0f);
			rasterizer_draw_unicode_string(&bounds, NULL, NULL, 0, L"LMB: FIRE CANNON  |  E: EXIT");
			return;
		}

		{
			static wchar_t const *const key_labels[6] = { L"F", L"G", L"2", L"3", L"4", L"V" };
			float avail = MAX(180.0f, right_safe - left_safe);
			float icon_sz = 26.0f * ui_s;
			float tile_pad_x = 4.0f * ui_s;
			float gap = 4.0f * ui_s;
			float dock_pad_x = 6.0f * ui_s;
			float dock_pad_y = 4.0f * ui_s;
			float bar_h = MAX(3.5f, 3.5f * ui_s);
			float key_h = (float)height + 2.0f;
			float tile_w = icon_sz + tile_pad_x * 2.0f;
			float total_w = 6.0f * tile_w + 5.0f * gap + dock_pad_x * 2.0f;
			float dock_x0;
			float dock_y0;
			float dock_y1;
			float tile_h;
			int i;

			if (total_w > avail)
			{
				float shrink = avail / total_w;
				icon_sz *= shrink;
				tile_pad_x *= shrink;
				gap *= shrink;
				dock_pad_x *= shrink;
				tile_w = icon_sz + tile_pad_x * 2.0f;
				total_w = 6.0f * tile_w + 5.0f * gap + dock_pad_x * 2.0f;
			}
			tile_h = 3.0f * ui_s + icon_sz + 2.5f * ui_s + bar_h + 2.5f * ui_s + key_h + 1.5f * ui_s;
			dock_x0 = right_safe - total_w;
			dock_y1 = (float)wb.y1 - 6.0f * ui_s;
			dock_y0 = dock_y1 - (tile_h + dock_pad_y * 2.0f);

			if (possessing)
			{
				float ab_w = MIN(avail, MAX(total_w, 350.0f * ui_s));
				float ab_h = (float)height + 10.0f;
				float ab_x0 = right_safe - ab_w;
				float ab_y1 = dock_y0 - 5.0f * ui_s;
				float ab_y0 = ab_y1 - ab_h;
				stubbs_hud_art_draw_rect(ab_x0 - 1.5f, ab_y0 - 1.5f, ab_x0 + ab_w + 1.5f, ab_y1 + 1.5f, 0xEECC9A3CUL);
				stubbs_hud_art_draw_rect(ab_x0, ab_y0, ab_x0 + ab_w, ab_y1, 0xDD1A140EUL);
				bounds.x0 = (short)(ab_x0 + 4.0f);
				bounds.x1 = (short)(ab_x0 + ab_w - 4.0f);
				bounds.y0 = (short)(ab_y0 + 3.0f);
				bounds.y1 = (short)(ab_y1 - 2.0f);
				draw_string_set_draw_mode(font_index, NONE, 2 /* center */, 0, &amber);
				rasterizer_text_set_scale(1.0f, 0.0f, 0.0f);
				rasterizer_draw_unicode_string(&bounds, NULL, NULL, 0, L"POSSESSING HOST  |  Q: ABANDON");
			}

			/* Outer 1950s atomic-comic tray */
			stubbs_hud_art_draw_rect(dock_x0 - 2.0f, dock_y0 - 2.0f, dock_x0 + total_w + 2.0f, dock_y1 + 2.0f, 0xDD448834UL);
			stubbs_hud_art_draw_rect(dock_x0, dock_y0, dock_x0 + total_w, dock_y1, 0xCC111610UL);
			stubbs_hud_art_draw_rect(dock_x0 + 2.0f, dock_y0 + 1.0f, dock_x0 + total_w - 2.0f, dock_y0 + 2.5f, 0x55E8E2C0UL);
			stubbs_hud_art_draw_rect(dock_x0 + 2.0f, dock_y1 - 2.5f, dock_x0 + total_w - 2.0f, dock_y1 - 1.0f, 0x777CFF4FUL);

			for (i = 0; i < STUBBS_HUD_ICON_COUNT; i++)
			{
				float frac = 1.0f;
				boolean ready;
				float tx0 = dock_x0 + dock_pad_x + (float)i * (tile_w + gap);
				float tx1 = tx0 + tile_w;
				float ty0 = dock_y0 + dock_pad_y;
				float ty1 = ty0 + tile_h;
				float ix0 = tx0 + tile_pad_x;
				float iy0 = ty0 + 3.0f * ui_s;
				float by0 = iy0 + icon_sz + 2.5f * ui_s;
				float ky0 = by0 + bar_h + 2.5f * ui_s;
				real_argb_color key_cream = { 1.0f, 0.96f, 0.94f, 0.80f };

				if (i < 4)
				{
					if (is_client)
					{
						byte nib = stubbs_gp.synced_power_nibbles[slot];
						frac = (nib & (1u << i)) != 0 ? 1.0f : 0.25f;
					}
					else
					{
						frac = (float)stubbs_gp.power_charge[slot][i] / (float)STUBBS_POWER_COST;
					}
					if (frac < 0.0f) frac = 0.0f;
					if (frac > 1.0f) frac = 1.0f;
				}
				ready = (frac >= 0.999f);

				/* Tile recessed card + glowing rim when ready */
				stubbs_hud_art_draw_rect(tx0 - 1.0f, ty0 - 1.0f, tx1 + 1.0f, ty1 + 1.0f, ready ? 0xEE7CFF4FUL : 0x88394832UL);
				stubbs_hud_art_draw_rect(tx0, ty0, tx1, ty1, ready ? 0xD81B2518UL : 0xCC121611UL);
				stubbs_hud_art_draw_icon(i, ix0, iy0, ix0 + icon_sz, iy0 + icon_sz, ready ? 0xFFFFFFFFUL : 0xAA8A9B85UL);

				/* Live power recharge bar */
				stubbs_hud_art_draw_rect(ix0, by0, ix0 + icon_sz, by0 + bar_h, 0xCC0A0E09UL);
				if (frac > 0.02f)
				{
					stubbs_hud_art_draw_rect(
						ix0 + 1.0f,
						by0 + 1.0f,
						ix0 + 1.0f + (icon_sz - 2.0f) * frac,
						by0 + bar_h - 1.0f,
						ready ? 0xFF7CFF4FUL : 0xCC95BA3CUL);
				}

				/* Cream-on-charcoal retro keycap badge */
				stubbs_hud_art_draw_rect(tx0 + 2.0f, ky0, tx1 - 2.0f, ky0 + key_h, 0xEE0B0E0AUL);
				stubbs_hud_art_draw_rect(tx0 + 2.0f, ky0, tx1 - 2.0f, ky0 + 1.0f, ready ? 0xAA7CFF4FUL : 0x66495842UL);
				bounds.x0 = (short)tx0;
				bounds.x1 = (short)tx1;
				bounds.y0 = (short)(ky0 + 2.0f);
				bounds.y1 = (short)(ky0 + key_h);
				draw_string_set_draw_mode(font_index, NONE, 2 /* center */, 0, ready ? &key_cream : &muted);
				rasterizer_text_set_scale(1.0f, 0.0f, 0.0f);
				rasterizer_draw_unicode_string(&bounds, NULL, NULL, 0, key_labels[i]);
			}
		}
	}
}

void stubbs_gameplay_network_tick(void)
{
	struct
	{
		struct distributed_message_header header;
		struct distributed_confluence_stubbs_state state;
	} message;
	long now = game_time_get();
	short i;

	if (!stubbs_gp.active || game_connection() != _game_connection_network_server)
		return;
	if (!network_coop_active() && !stubbs_mp_active())
		return;
	if (stubbs_gp.last_sync_tick != NONE && now - stubbs_gp.last_sync_tick < STUBBS_SYNC_INTERVAL_TICKS)
		return;
	stubbs_gp.last_sync_tick = now;

	csmemset(&message, 0, sizeof(message));
	message.state.version = STUBBS_GP_SYNC_VERSION;
	message.state.dance_countdown_ticks = 0;
	message.state.flags = stubbs_mp_active() ? 1 : 0;
	message.state.mp_hand_pvp_mode = (byte)confluence_stubbs_hand_pvp();
	message.state.mp_powers_mode = (byte)confluence_stubbs_zombie_powers();
	message.state.mp_vehicles = confluence_stubbs_mp_vehicles() ? 1 : 0;
	stubbs_mp_get_alpha_mask(message.state.alpha_mask, sizeof(message.state.alpha_mask));
	stubbs_mp_get_hijacks(message.state.hijack_victim, message.state.hijack_attacker, 16);

	for (i = 0; i < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; i++)
	{
		byte nib = 0;
		if (stubbs_gp.power_charge[i][0] >= STUBBS_POWER_COST) nib |= 1u;
		if (stubbs_gp.power_charge[i][1] >= STUBBS_POWER_COST) nib |= 2u;
		if (stubbs_gp.power_charge[i][2] >= STUBBS_POWER_COST) nib |= 4u;
		if (stubbs_gp.power_charge[i][3] >= STUBBS_POWER_COST) nib |= 8u;
		if (stubbs_gp.possessed_obj[i] != NONE || stubbs_gp.hand_obj[i] != NONE) nib |= 16u;
		message.state.power_nibbles[i] = nib;
	}
	distributed_send(&message, _distributed_message_confluence_stubbs, 1, sizeof(message), _distributed_to_clients);
}

word stubbs_gameplay_state_entry_size(void)
{
	return (word)sizeof(struct distributed_confluence_stubbs_state);
}

word stubbs_gameplay_request_entry_size(void)
{
	return (word)sizeof(struct distributed_confluence_stubbs_request);
}

void stubbs_gameplay_handle_state(void const *entries, short count)
{
	struct distributed_confluence_stubbs_state state;
	short i;

	if (!stubbs_gp.active || !entries || count < 1 || game_connection() != _game_connection_network_client)
		return;
	csmemcpy(&state, entries, sizeof(state));
	if (state.version != STUBBS_GP_SYNC_VERSION)
		return;

	csmemcpy(stubbs_gp.synced_power_nibbles, state.power_nibbles, sizeof(stubbs_gp.synced_power_nibbles));
	stubbs_mp_apply_alpha_mask(state.alpha_mask, sizeof(state.alpha_mask));
	stubbs_mp_apply_hijacks(state.hijack_victim, state.hijack_attacker, 16);

	for (i = 0; i < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; i++)
	{
		byte nib = state.power_nibbles[i];
		stubbs_gp.power_charge[i][0] = (nib & 1u) ? STUBBS_POWER_COST : 0;
		stubbs_gp.power_charge[i][1] = (nib & 2u) ? STUBBS_POWER_COST : 0;
		stubbs_gp.power_charge[i][2] = (nib & 4u) ? STUBBS_POWER_COST : 0;
		stubbs_gp.power_charge[i][3] = (nib & 8u) ? STUBBS_POWER_COST : 0;
	}
}

void stubbs_gameplay_handle_request(long machine_index, void const *entries, short count)
{
	struct distributed_confluence_stubbs_request req;
	long const *plist;
	short m;
	long matched_player = NONE;

	if (!stubbs_gp.active || !entries || count < 1 || game_connection() != _game_connection_network_server)
		return;
	csmemcpy(&req, entries, sizeof(req));
	if (req.version != STUBBS_GP_SYNC_VERSION)
		return;

	plist = machine_get_player_list(machine_index);
	if (!plist)
		return;
	for (m = 0; m < MAXIMUM_LOCAL_PLAYERS; m++)
	{
		long pi = plist[m];
		if (pi != NONE && (byte)DATUM_INDEX_TO_ABSOLUTE_INDEX(pi) == req.player_slot)
		{
			matched_player = pi;
			break;
		}
	}
	if (matched_player == NONE)
		return;
	stubbs_execute_action_authoritative(matched_player, req.action, &req.aim_forward);
}
