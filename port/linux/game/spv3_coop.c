/*
SPV3_COOP.C

SPV3 Campaign Co-op & Firefight Co-op runtime support:
- Multi-player armor ability execution (Sprint stamina/speed, Regen, Active Camo, per-player VISR isolation)
- Firefight shared Team Lives pool (overrides SPV3 cheat_deathless_player and suppresses dead_biped solo takeover)
- Mode-gated SPV3 OpenSauce state sync (gravity, active BSP lightmap/sky sets, Firefight lives & abilities)
*/

#include "cseries.h"
#include "camera/director.h"
#include "cutscene/cinematics.h"
#include "game/cheats.h"
#include "game/game.h"
#include "game/game_engine.h"
#include "game/players.h"
#include "hs/hs.h"
#include "interface/hud_messaging.h"
#include "interface/ui_widget.h"
#include "items/equipment.h"
#include "items/weapons.h"
#include "main/main.h"
#include "memory/data.h"
#include "networking/network_game_globals.h"
#include "networking/network_game_manager.h"
#include "objects/objects.h"
#include "physics/physics.h"
#include "rasterizer/rasterizer_text.h"
#include "render/render.h"
#include "scenario/scenario.h"
#include "scenario/scenario_definitions.h"
#include "tag_files/tag_groups.h"
#include "text/draw_string.h"
#include "text/font_group.h"
#include "text/unicode.h"
#include "units/units.h"

#include "confluence_modes.h"
#include "network_coop.h"
#include "network_distributed.h"
#include "opensauce_bsp_sets.h"
#include "opensauce_hs.h"
#include "spv3_coop.h"

#include <ctype.h>
#include <string.h>

enum
{
	SPV3_COOP_SYNC_VERSION = 2,
	SPV3_ABILITY_SPRINT_BIT = 0,
	SPV3_ABILITY_REGEN_BIT = 1,
	SPV3_ABILITY_CAMO_BIT = 2,
	SPV3_ABILITY_VISR_BIT = 3,
	SPV3_MAX_SPRINT_STAMINA_TICKS = 150, /* 5 seconds */
	SPV3_WIPE_GRACE_TICKS = 90,          /* 3 seconds */
	SPV3_SYNC_INTERVAL_TICKS = 5,
};

struct distributed_confluence_spv3_state
{
	byte version;
	byte is_firefight;
	byte firefight_wipe;
	byte flags;
	short firefight_lives;
	short firefight_max_lives;
	short bsp_index;
	short bsp_lightmap_index;
	short bsp_sky_set_index;
	byte loadout_ui_seq;
	byte host_loadout;
	real gravity;
	byte packed_abilities[HALO_PORT_MAXIMUM_NETWORK_PLAYERS / 2];
};

struct distributed_confluence_spv3_request
{
	byte version;
	byte player_slot;
	byte loadout;
	byte reserved;
};

static struct
{
	boolean active;
	boolean is_firefight;
	boolean wipe_triggered;
	boolean respawn_script_slept;
	long firefight_lives;
	long firefight_max_lives;
	long wipe_grace_ticks;
	boolean player_was_alive[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	short sprint_stamina[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	byte ability_nibble[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	byte player_loadout[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	long player_equipped_unit[HALO_PORT_MAXIMUM_NETWORK_PLAYERS];
	byte loadout_ui_seq;
	byte host_loadout;
	byte last_sent_loadout_seq;
	byte last_sent_host_loadout;
	byte client_seen_loadout_seq;
	long last_sync_tick;
	short last_sent_lm;
	short last_sent_sky;
	short last_sent_bsp;
	short last_sent_lives;
} spv3_coop;

static int spv3_stristr(char const *haystack, char const *needle)
{
	size_t nlen;
	char const *p;

	if (!haystack || !needle || !*needle)
		return 0;
	nlen = strlen(needle);
	for (p = haystack; *p; p++)
	{
		size_t i;
		for (i = 0; i < nlen && p[i]; i++)
		{
			if (tolower((unsigned char)p[i]) != tolower((unsigned char)needle[i]))
				break;
		}
		if (i == nlen)
			return 1;
	}
	return 0;
}

static void spv3_detect_unit_abilities(struct unit_datum const *unit, byte *out_nibble)
{
	short wi;
	byte bits = 0;

	if (!unit)
	{
		*out_nibble = 0;
		return;
	}

	for (wi = 0; wi < MAXIMUM_WEAPONS_PER_UNIT; wi++)
	{
		long widx = unit->unit.weapon_object_indices[wi];
		struct object_datum const *wobj = widx != NONE ? object_try_and_get(widx) : NULL;
		char const *name = wobj ? tag_get_name(wobj->definition_index) : NULL;

		if (!name)
			continue;
		if (spv3_stristr(name, "_sprint"))
			bits |= (1u << SPV3_ABILITY_SPRINT_BIT);
	}
	if (unit->unit.equipment_object_index != NONE)
	{
		struct object_datum const *eobj = object_try_and_get(unit->unit.equipment_object_index);
		char const *ename = eobj ? tag_get_name(eobj->definition_index) : NULL;

		if (ename)
		{
			if (spv3_stristr(ename, "sprint"))
				bits |= (1u << SPV3_ABILITY_SPRINT_BIT);
			else if (spv3_stristr(ename, "regen"))
				bits |= (1u << SPV3_ABILITY_REGEN_BIT);
			else if (spv3_stristr(ename, "camo"))
				bits |= (1u << SPV3_ABILITY_CAMO_BIT);
			else if (spv3_stristr(ename, "visr"))
				bits |= (1u << SPV3_ABILITY_VISR_BIT);
		}
	}
	if (unit->unit.active_camouflage > 0.1f)
		bits |= (1u << SPV3_ABILITY_CAMO_BIT);
	*out_nibble = (byte)(bits & 0x0Fu);
}

void spv3_coop_initialize_for_new_map(void)
{
	short i;

	memset(&spv3_coop, 0, sizeof(spv3_coop));
	spv3_coop.active = confluence_is_spv3_map(NULL) != FALSE;
	if (!spv3_coop.active)
		return;

	spv3_coop.is_firefight = confluence_is_spv3_firefight_map(NULL) != FALSE;
	spv3_coop.firefight_max_lives = spv3_coop.is_firefight ? confluence_spv3_firefight_lives() : 0;
	spv3_coop.firefight_lives = spv3_coop.firefight_max_lives;
	spv3_coop.wipe_grace_ticks = SPV3_WIPE_GRACE_TICKS;
	spv3_coop.last_sync_tick = NONE;
	spv3_coop.last_sent_lm = NONE;
	spv3_coop.last_sent_sky = NONE;
	spv3_coop.last_sent_bsp = NONE;
	spv3_coop.last_sent_lives = NONE;
	for (i = 0; i < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; i++)
	{
		spv3_coop.sprint_stamina[i] = SPV3_MAX_SPRINT_STAMINA_TICKS;
		spv3_coop.player_equipped_unit[i] = NONE;
	}
}

void spv3_coop_dispose_from_old_map(void)
{
	memset(&spv3_coop, 0, sizeof(spv3_coop));
}

static long spv3_find_scenario_weapon_tag(char const *object_name)
{
	struct scenario const *scenario = global_scenario_try_and_get();
	short name_index = NONE;
	short ni;
	short wi;

	if (!scenario || !object_name || !object_name[0])
		return NONE;
	for (ni = 0; ni < scenario->object_names.count; ni++)
	{
		struct scenario_object_name const *on = TAG_BLOCK_GET_ELEMENT(
			&scenario->object_names, ni, struct scenario_object_name);
		if (on && _stricmp(on->name, object_name) == 0)
		{
			name_index = ni;
			break;
		}
	}
	if (name_index == NONE)
		return NONE;
	for (wi = 0; wi < scenario->weapons.count; wi++)
	{
		struct scenario_weapon_datum const *wd = TAG_BLOCK_GET_ELEMENT(
			&scenario->weapons, wi, struct scenario_weapon_datum);
		if (wd && wd->object.name_index == name_index &&
			VALID_INDEX(wd->object.palette_entry_index, scenario->weapon_palette.count))
		{
			struct scenario_object_palette_entry const *pal = TAG_BLOCK_GET_ELEMENT(
				&scenario->weapon_palette, wd->object.palette_entry_index, struct scenario_object_palette_entry);
			if (pal)
				return pal->reference.index;
		}
	}
	return NONE;
}

static void spv3_equip_player_loadout(long player_index, byte loadout)
{
	static char const *const loadout_weapons[5][2] = {
		{ "loadout_ar", "loadout_pistol" },
		{ "loadout_br", "loadout_smg" },
		{ "loadout_ar_socom", "loadout_pistol_socom" },
		{ "loadout_br_socom", "loadout_amped_smg" },
		{ "loadout_dmr", "loadout_spec_smg" },
	};
	struct player_datum const *player = player_try_and_get(player_index);
	struct unit_datum *unit;
	long slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(player_index);
	short k;

	if (!player || player->unit_index == NONE || loadout < 1 || loadout > 5 ||
		!VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;
	unit = unit_try_and_get(player->unit_index);
	if (!unit || TEST_FLAG(unit->object.damage_flags, _object_dead_bit))
		return;

	unit_delete_all_weapons(player->unit_index);
	for (k = 0; k < 2; k++)
	{
		long tag_index = spv3_find_scenario_weapon_tag(loadout_weapons[loadout - 1][k]);
		struct object_placement_data placement;
		long weapon_index;

		if (tag_index == NONE)
			continue;
		object_placement_data_new(&placement, tag_index, player->unit_index);
		weapon_index = object_new(&placement);
		if (weapon_index != NONE &&
			!unit_add_weapon_to_inventory(player->unit_index, weapon_index, k == 0))
		{
			object_delete(weapon_index);
		}
	}
	unit = unit_try_and_get(player->unit_index);
	if (unit)
	{
		if (unit->object.body_vitality < 1.0f)
			unit->object.body_vitality = 1.0f;
		if (unit->object.shield_vitality < 1.0f)
			unit->object.shield_vitality = 1.0f;
		if (unit->unit.grenade_counts[0] == 0)
			unit->unit.grenade_counts[0] = 2;
	}
	spv3_coop.player_equipped_unit[slot] = player->unit_index;
}

void spv3_coop_post_hs_tick(void)
{
	struct data_iterator iterator;
	struct player_datum *player;
	boolean host_coop;
	long living = 0;
	long total = 0;
	long first_living_unit = NONE;
	long player0_unit = NONE;

	if (!spv3_coop.active)
		return;

	host_coop = (game_connection() == _game_connection_network_server && network_coop_active());
	if (!host_coop && game_connection() == _game_connection_network_client)
		return;

	if (spv3_coop.is_firefight && host_coop)
	{
		long hl;

		/* SPV3 Firefight solo scripts toggle cheat_deathless_player and hijack the camera
		   into a dead_biped respawn loop on host death; use shared Team Lives & co-op spectating instead. */
		cheat.deathless_player = FALSE;
		if (!spv3_coop.respawn_script_slept)
		{
			hs_runtime_port_sleep_script("respawn_player");
			spv3_coop.respawn_script_slept = TRUE;
		}
		hl = hs_runtime_port_scenario_global_get("loadout");
		if (hl >= 1 && hl <= 5)
			spv3_coop.host_loadout = (byte)hl;
	}

	if (!player_data)
		return;

	if (spv3_coop.wipe_grace_ticks > 0)
		spv3_coop.wipe_grace_ticks--;

	data_iterator_new(&iterator, player_data);
	while ((player = (struct player_datum *)data_iterator_next(&iterator)) != NULL)
	{
		long slot = DATUM_INDEX_TO_ABSOLUTE_INDEX(iterator.datum_index);
		struct unit_datum *unit;
		boolean alive;
		boolean light_on;
		byte abilities = 0;

		if (player->quit_out_of_game || !VALID_INDEX(slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
			continue;

		total++;
		unit = player->unit_index != NONE ? unit_try_and_get(player->unit_index) : NULL;
		alive = (unit != NULL && !TEST_FLAG(unit->object.damage_flags, _object_dead_bit));

		if (spv3_coop.is_firefight && host_coop)
		{
			if (spv3_coop.player_was_alive[slot] && !alive)
			{
				if (spv3_coop.firefight_max_lives > 0 && spv3_coop.firefight_lives > 0)
					spv3_coop.firefight_lives--;
				spv3_coop.player_equipped_unit[slot] = NONE;
			}
			spv3_coop.player_was_alive[slot] = alive;
		}
		else
		{
			spv3_coop.player_was_alive[slot] = alive;
		}

		if (!alive)
		{
			spv3_coop.ability_nibble[slot] = 0;
			spv3_coop.sprint_stamina[slot] = SPV3_MAX_SPRINT_STAMINA_TICKS;
			continue;
		}

		living++;
		if (first_living_unit == NONE)
			first_living_unit = player->unit_index;
		if (slot == 0)
			player0_unit = player->unit_index;

		if (spv3_coop.is_firefight && host_coop &&
			spv3_coop.player_equipped_unit[slot] != player->unit_index)
		{
			if (player->local_player_index == NONE)
			{
				byte chosen = spv3_coop.player_loadout[slot] ? spv3_coop.player_loadout[slot] : spv3_coop.host_loadout;
				if (chosen < 1 || chosen > 5)
					chosen = !cinematic_in_progress() ? 1 : 0;
				if (chosen >= 1 && chosen <= 5)
					spv3_equip_player_loadout(iterator.datum_index, chosen);
			}
			else if (player->statistics.deaths > 0)
			{
				if (spv3_coop.host_loadout >= 1 && spv3_coop.host_loadout <= 5)
					spv3_equip_player_loadout(iterator.datum_index, spv3_coop.host_loadout);
			}
			else if (unit->unit.weapon_object_indices[0] != NONE)
			{
				spv3_coop.player_equipped_unit[slot] = player->unit_index;
			}
			unit = unit_try_and_get(player->unit_index);
		}

		spv3_detect_unit_abilities(unit, &abilities);
		spv3_coop.ability_nibble[slot] = abilities;

		/* Remote co-op players (slot > 0 / non-host): SPV3 HS scripts only run on player0,
		   so drive Sprint speed/stamina, Regen vitality, and Camo power in native C. */
		if (host_coop && player->local_player_index == NONE)
		{
			light_on = unit->unit.integrated_light_power > 0.5f ||
				TEST_FLAG(unit->unit.flags, _unit_integrated_light_on_bit);

			if (light_on && (abilities & (1u << SPV3_ABILITY_SPRINT_BIT)) != 0)
			{
				boolean moving = (fabsf(unit->unit.throttle.i) > 0.25f || fabsf(unit->unit.throttle.j) > 0.25f);
				if (moving && spv3_coop.sprint_stamina[slot] > 0)
				{
					player->speed_multiplier = 1.40f;
					spv3_coop.sprint_stamina[slot]--;
				}
				else
				{
					player->speed_multiplier = 1.0f;
					if (spv3_coop.sprint_stamina[slot] < SPV3_MAX_SPRINT_STAMINA_TICKS)
						spv3_coop.sprint_stamina[slot]++;
				}
			}
			else
			{
				if (player->speed_multiplier > 1.35f)
					player->speed_multiplier = 1.0f;
				if (spv3_coop.sprint_stamina[slot] < SPV3_MAX_SPRINT_STAMINA_TICKS)
					spv3_coop.sprint_stamina[slot]++;
			}

			if (light_on && (abilities & (1u << SPV3_ABILITY_REGEN_BIT)) != 0)
			{
				if (unit->object.body_vitality > 0.0f && unit->object.body_vitality < 1.0f)
					unit->object.body_vitality = MIN(1.0f, unit->object.body_vitality + 0.008f);
				if (unit->object.shield_vitality < 1.0f)
					unit->object.shield_vitality = MIN(1.0f, unit->object.shield_vitality + 0.012f);
			}

			if (light_on && (abilities & (1u << SPV3_ABILITY_CAMO_BIT)) != 0)
			{
				if (unit->unit.active_camouflage < 0.95f)
					unit->unit.active_camouflage = 1.0f;
			}
		}
	}

	if (spv3_coop.is_firefight && host_coop && (player0_unit != NONE || first_living_unit != NONE))
		hs_runtime_port_scenario_global_set("the_player", player0_unit != NONE ? player0_unit : first_living_unit);

	if (spv3_coop.is_firefight && host_coop && !spv3_coop.wipe_triggered &&
		spv3_coop.wipe_grace_ticks == 0 && total > 0 && living == 0 &&
		spv3_coop.firefight_max_lives > 0 && spv3_coop.firefight_lives <= 0)
	{
		spv3_coop.wipe_triggered = TRUE;
		main_lost_map();
	}
}

boolean spv3_coop_player_may_respawn(long player_index)
{
	(void)player_index;
	if (!spv3_coop.active || !spv3_coop.is_firefight)
		return TRUE;
	if (game_connection() != _game_connection_network_server || !network_coop_active())
		return TRUE;
	if (spv3_coop.firefight_max_lives <= 0)
		return TRUE;
	return spv3_coop.firefight_lives > 0;
}

boolean spv3_coop_suppress_dead_camera(void)
{
	return spv3_coop.active && spv3_coop.is_firefight && network_coop_active();
}

boolean spv3_coop_fast_spawn(void)
{
	return spv3_coop.active && spv3_coop.is_firefight && network_coop_active();
}

void spv3_coop_host_note_loadout_ui_opened(void)
{
	if (!spv3_coop.active || !spv3_coop.is_firefight ||
		game_connection() != _game_connection_network_server || !network_coop_active())
		return;
	if (++spv3_coop.loadout_ui_seq == 0)
		spv3_coop.loadout_ui_seq = 1;
}

boolean spv3_coop_client_handle_widget_script(char const *script_name)
{
	struct
	{
		struct distributed_message_header header;
		struct distributed_confluence_spv3_request req;
	} msg;
	long lp;

	if (!spv3_coop.active || !spv3_coop.is_firefight || !script_name ||
		game_connection() != _game_connection_network_client || !network_coop_active())
		return FALSE;
	if (strlen(script_name) != 11 || _strnicmp(script_name, "setloadout", 10) != 0 ||
		script_name[10] < '1' || script_name[10] > '5')
		return FALSE;

	lp = local_player_get_player_index(0);
	csmemset(&msg, 0, sizeof(msg));
	msg.req.version = SPV3_COOP_SYNC_VERSION;
	msg.req.player_slot = lp != NONE ? (byte)DATUM_INDEX_TO_ABSOLUTE_INDEX(lp) : 0;
	msg.req.loadout = (byte)(script_name[10] - '0');
	distributed_send(&msg, _distributed_message_confluence_spv3_request, 1,
		sizeof(msg), _distributed_to_host_reliably);
	return TRUE;
}

void spv3_coop_hud_draw(short local_player_index)
{
	long font_index;
	struct font_header *font;
	real_argb_color color = { 1.0f, 0.85f, 0.93f, 1.0f };
	rectangle2d bounds;
	short height;
	wchar_t text[64];

	(void)local_player_index;
	if (!spv3_coop.active || !spv3_coop.is_firefight || !network_coop_active() ||
		ui_widgets_active() || cinematic_in_progress())
		return;
	font_index = hud_get_font_index();
	if (font_index == NONE)
		return;
	font = font_definition_get(font_index);
	height = (short)(font->ascending_height + font->descending_height);

	if (spv3_coop.firefight_max_lives <= 0)
	{
		usnprintf(text, NUMBEROF(text) - 1, L"FIREFIGHT LIVES: UNLIMITED");
		color.red = 0.72f; color.green = 0.94f; color.blue = 1.0f;
	}
	else if (spv3_coop.firefight_lives > 0)
	{
		usnprintf(text, NUMBEROF(text) - 1, L"FIREFIGHT LIVES: %ld", spv3_coop.firefight_lives);
		if (spv3_coop.firefight_lives <= 2)
		{
			color.red = 1.0f; color.green = 0.72f; color.blue = 0.30f;
		}
	}
	else
	{
		usnprintf(text, NUMBEROF(text) - 1, L"FIREFIGHT: NO LIVES LEFT");
		color.red = 1.0f; color.green = 0.35f; color.blue = 0.35f;
	}
	text[NUMBEROF(text) - 1] = 0;

	{
		rectangle2d wb = render.camera.window_bounds;
		float win_w = (float)(wb.x1 - wb.x0);
		float win_h = (float)(wb.y1 - wb.y0);

		bounds = wb;
		bounds.x0 = (short)(wb.x0 + (short)(win_w * 0.042f));
		bounds.y0 = (short)(wb.y0 + (short)(win_h * 0.148f));
		bounds.y1 = (short)(bounds.y0 + height + 8);
	}
	draw_string_set_draw_mode(font_index, NONE, 0, 0, &color);
	rasterizer_text_set_scale(1.0f, 0.0f, 0.0f);
	rasterizer_draw_unicode_string(&bounds, NULL, NULL, 0, text);
}

void spv3_coop_host_tick(void)
{
	struct
	{
		struct distributed_message_header header;
		struct distributed_confluence_spv3_state state;
	} message;
	long now = game_time_get();
	short bsp_idx = global_structure_bsp_index_get();
	short lm_idx;
	short sky_idx;
	short i;
	boolean dirty;

	if (!spv3_coop.active || game_connection() != _game_connection_network_server || !network_coop_active())
		return;

	lm_idx = opensauce_bsp_sets_get_lightmap_index(bsp_idx);
	sky_idx = opensauce_bsp_sets_get_sky_index(bsp_idx);
	dirty = (spv3_coop.last_sync_tick == NONE ||
		spv3_coop.last_sent_bsp != bsp_idx ||
		spv3_coop.last_sent_lm != lm_idx ||
		spv3_coop.last_sent_sky != sky_idx ||
		spv3_coop.last_sent_lives != (short)spv3_coop.firefight_lives ||
		spv3_coop.last_sent_loadout_seq != spv3_coop.loadout_ui_seq ||
		spv3_coop.last_sent_host_loadout != spv3_coop.host_loadout ||
		now - spv3_coop.last_sync_tick >= SPV3_SYNC_INTERVAL_TICKS);
	if (!dirty)
		return;

	spv3_coop.last_sync_tick = now;
	spv3_coop.last_sent_bsp = bsp_idx;
	spv3_coop.last_sent_lm = lm_idx;
	spv3_coop.last_sent_sky = sky_idx;
	spv3_coop.last_sent_lives = (short)spv3_coop.firefight_lives;
	spv3_coop.last_sent_loadout_seq = spv3_coop.loadout_ui_seq;
	spv3_coop.last_sent_host_loadout = spv3_coop.host_loadout;

	csmemset(&message, 0, sizeof(message));
	message.state.version = SPV3_COOP_SYNC_VERSION;
	message.state.is_firefight = spv3_coop.is_firefight ? 1 : 0;
	message.state.firefight_wipe = spv3_coop.wipe_triggered ? 1 : 0;
	message.state.firefight_lives = spv3_coop.firefight_max_lives > 0 ?
		(short)PIN(spv3_coop.firefight_lives, 0, 32767) : -1;
	message.state.firefight_max_lives = (short)PIN(spv3_coop.firefight_max_lives, 0, 32767);
	message.state.bsp_index = bsp_idx;
	message.state.bsp_lightmap_index = lm_idx;
	message.state.bsp_sky_set_index = sky_idx;
	message.state.loadout_ui_seq = spv3_coop.loadout_ui_seq;
	message.state.host_loadout = spv3_coop.host_loadout;
	message.state.gravity = global_gravity;
	for (i = 0; i < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; i++)
	{
		if ((i & 1) == 0)
			message.state.packed_abilities[i >> 1] |= (byte)(spv3_coop.ability_nibble[i] & 0x0Fu);
		else
			message.state.packed_abilities[i >> 1] |= (byte)((spv3_coop.ability_nibble[i] & 0x0Fu) << 4);
	}
	distributed_send(&message, _distributed_message_confluence_spv3, 1, sizeof(message), _distributed_to_clients);
}

word spv3_coop_entry_size(void)
{
	return (word)sizeof(struct distributed_confluence_spv3_state);
}

void spv3_coop_handle_message(void const *entries, short count)
{
	struct distributed_confluence_spv3_state state;
	short i;

	if (!spv3_coop.active || !entries || count < 1 || game_connection() != _game_connection_network_client)
		return;
	csmemcpy(&state, entries, sizeof(state));
	if (state.version != SPV3_COOP_SYNC_VERSION)
		return;

	spv3_coop.is_firefight = state.is_firefight != 0;
	spv3_coop.wipe_triggered = state.firefight_wipe != 0;
	spv3_coop.firefight_max_lives = state.firefight_max_lives;
	spv3_coop.firefight_lives = state.firefight_lives;
	spv3_coop.host_loadout = state.host_loadout;

	if (distributed_real_valid(state.gravity) && state.gravity > 0.0001f && state.gravity < 1.0f)
		global_gravity = state.gravity;

	if (state.bsp_index >= 0)
		opensauce_bsp_sets_apply_indices(state.bsp_index, state.bsp_lightmap_index, state.bsp_sky_set_index);

	if (spv3_coop.is_firefight && state.loadout_ui_seq != 0 &&
		state.loadout_ui_seq != spv3_coop.client_seen_loadout_seq && !ui_widgets_active())
	{
		spv3_coop.client_seen_loadout_seq = state.loadout_ui_seq;
		opensauce_open_scripted_ui_widget("loadout_f");
	}

	for (i = 0; i < HALO_PORT_MAXIMUM_NETWORK_PLAYERS; i++)
	{
		byte packed = state.packed_abilities[i >> 1];
		spv3_coop.ability_nibble[i] = (i & 1) ? ((packed >> 4) & 0x0Fu) : (packed & 0x0Fu);
	}
}

word spv3_coop_request_entry_size(void)
{
	return (word)sizeof(struct distributed_confluence_spv3_request);
}

void spv3_coop_handle_request(long machine_index, void const *entries, short count)
{
	struct distributed_confluence_spv3_request req;
	long const *plist;
	short m;
	long matched_player = NONE;

	if (!spv3_coop.active || !spv3_coop.is_firefight || !entries || count < 1 ||
		game_connection() != _game_connection_network_server || !network_coop_active())
		return;
	csmemcpy(&req, entries, sizeof(req));
	if (req.version != SPV3_COOP_SYNC_VERSION || req.loadout < 1 || req.loadout > 5)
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
	if (matched_player == NONE || !VALID_INDEX(req.player_slot, HALO_PORT_MAXIMUM_NETWORK_PLAYERS))
		return;

	if (spv3_coop.player_loadout[req.player_slot] != req.loadout)
	{
		struct player_datum const *player = player_try_and_get(matched_player);

		spv3_coop.player_loadout[req.player_slot] = req.loadout;
		if (player && player->unit_index != NONE)
			spv3_equip_player_loadout(matched_player, req.loadout);
	}
}
