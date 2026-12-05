/*
CONFLUENCE_MODES.C

Mode detection, isolated network version namespaces, and Confluence mode
configuration helpers for OpenCE Confluence.
*/

#include "cseries.h"
#include "main/main.h"
#include "networking/network_game_globals.h"
#include "networking/network_game_manager.h"
#include "halo_port_limits.h"

#include "custom_edition_cache.h"
#include "spv3_extractor.h"
#include "opensauce_hs.h"
#include "confluence_modes.h"
#include "confluence_maps.h"

#include <ctype.h>
#include <string.h>

extern int config_boolean(char const *name);
extern long config_integer(char const *name);
extern char const *config_string(char const *name);

static short confluence_pending_mode = 0;

static boolean has_prefix_ci(char const *text, char const *prefix)
{
	size_t i;

	if (!text || !prefix)
		return FALSE;
	for (i = 0; prefix[i]; i++)
	{
		char a = (char)tolower((unsigned char)text[i]);
		char b = (char)tolower((unsigned char)prefix[i]);

		if (a != b)
		{
			if ((prefix[i] == '\\' || prefix[i] == '/') && (text[i] == '\\' || text[i] == '/'))
				continue;
			return FALSE;
		}
	}
	return TRUE;
}

static char const *bare_level_name(char const *map_name)
{
	char const *slash;
	char const *backslash;

	if (!map_name)
		return "";
	slash = strrchr(map_name, '/');
	backslash = strrchr(map_name, '\\');
	if (slash && backslash)
		return (slash > backslash ? slash : backslash) + 1;
	if (slash)
		return slash + 1;
	if (backslash)
		return backslash + 1;
	return map_name;
}

static char const *confluence_effective_map_name(char const *map_name)
{
	if (map_name && map_name[0])
		return map_name;
	if (game_connection() != _game_connection_local)
	{
		struct network_game *game = network_game_get_game();
		if (game && game->map.name[0])
			return game->map.name;
		map_name = main_get_multiplayer_map_name();
		if (map_name && map_name[0])
			return map_name;
	}
	map_name = main_get_map_name();
	if (map_name && map_name[0])
		return map_name;
	return NULL;
}

boolean confluence_is_spv3_map(char const *map_name)
{
	map_name = confluence_effective_map_name(map_name);
	if (!map_name || !map_name[0])
		return FALSE;
	return has_prefix_ci(map_name, SPV3_LEVEL_NAME_PREFIX);
}

boolean confluence_is_spv3_firefight_map(char const *map_name)
{
	char const *bare;

	map_name = confluence_effective_map_name(map_name);
	if (!confluence_is_spv3_map(map_name))
		return FALSE;
	bare = bare_level_name(map_name);
	return has_prefix_ci(bare, "spv3_engine_") || has_prefix_ci(bare, "spv3_rockslide_");
}

boolean confluence_is_stubbs_map(char const *map_name)
{
	map_name = confluence_effective_map_name(map_name);
	if (!map_name || !map_name[0])
		return FALSE;
	return has_prefix_ci(map_name, STUBBS_LEVEL_NAME_PREFIX);
}

boolean confluence_is_stubbs_dance_map(char const *map_name)
{
	char const *bare;

	map_name = confluence_effective_map_name(map_name);
	if (!confluence_is_stubbs_map(map_name))
		return FALSE;
	bare = bare_level_name(map_name);
	return !_stricmp(bare, "a45_dance") || !_stricmp(bare, "a45_dance.map");
}

enum confluence_mode confluence_mode_for_map(char const *map_name)
{
	if (confluence_is_spv3_map(map_name))
		return _confluence_mode_spv3;
	if (confluence_is_stubbs_map(map_name))
		return _confluence_mode_stubbs;
	return _confluence_mode_opence;
}

enum confluence_mode confluence_active_mode(void)
{
	if (main_menu_is_loaded())
	{
		if (spv3_full_ui_active())
			return _confluence_mode_spv3;
		if (stubbs_full_ui_active())
			return _confluence_mode_stubbs;
		return _confluence_mode_opence;
	}
	if (confluence_is_spv3_map(NULL))
		return _confluence_mode_spv3;
	if (confluence_is_stubbs_map(NULL))
		return _confluence_mode_stubbs;
	if (opensauce_map_active())
		return _confluence_mode_spv3;
	if (spv3_full_ui_active())
		return _confluence_mode_spv3;
	if (stubbs_full_ui_active())
		return _confluence_mode_stubbs;
	return _confluence_mode_opence;
}

int confluence_active_mode_id(void)
{
	return (int)confluence_active_mode();
}

unsigned int confluence_network_version_for_map(
	char const *map_name,
	int mcc,
	unsigned int vanilla_default)
{
	boolean ui_map = !map_name || !map_name[0] ||
		!_stricmp(map_name, "levels\\ui\\ui") || !_stricmp(map_name, "ui");
	enum confluence_mode mode = (main_menu_is_loaded() && ui_map) ?
		confluence_active_mode() :
		(map_name && map_name[0] ? confluence_mode_for_map(map_name) : confluence_active_mode());

	if (mode == _confluence_mode_opence && (spv3_full_ui_active() || stubbs_full_ui_active()))
		mode = confluence_active_mode();
	(void)mcc;
	if (mode == _confluence_mode_spv3)
		return CONFLUENCE_NET_VERSION_SPV3;
	if (mode == _confluence_mode_stubbs)
		return CONFLUENCE_NET_VERSION_STUBBS;
	return vanilla_default;
}

unsigned int confluence_local_network_version(void)
{
	enum confluence_mode mode = confluence_active_mode();

	if (mode == _confluence_mode_spv3)
		return CONFLUENCE_NET_VERSION_SPV3;
	if (mode == _confluence_mode_stubbs)
		return CONFLUENCE_NET_VERSION_STUBBS;
	return HALO_PORT_NETWORK_VERSION;
}

boolean confluence_network_version_plays(unsigned int version, int mcc)
{
	enum confluence_mode mode = confluence_active_mode();

	if (mode == _confluence_mode_spv3)
		return version == CONFLUENCE_NET_VERSION_SPV3;
	if (mode == _confluence_mode_stubbs)
		return version == CONFLUENCE_NET_VERSION_STUBBS;
	return HALO_PORT_NETWORK_VERSION_PLAYS(version, mcc) ? TRUE : FALSE;
}

boolean confluence_network_version_plays_for_map(
	char const *map_name,
	unsigned int version,
	int mcc)
{
	boolean ui_map = !map_name || !map_name[0] ||
		!_stricmp(map_name, "levels\\ui\\ui") || !_stricmp(map_name, "ui");
	enum confluence_mode mode = (main_menu_is_loaded() && ui_map) ?
		confluence_active_mode() :
		(map_name && map_name[0] ? confluence_mode_for_map(map_name) : confluence_active_mode());

	if (mode == _confluence_mode_opence && (spv3_full_ui_active() || stubbs_full_ui_active()))
		mode = confluence_active_mode();
	if (mode == _confluence_mode_spv3)
		return version == CONFLUENCE_NET_VERSION_SPV3;
	if (mode == _confluence_mode_stubbs)
		return version == CONFLUENCE_NET_VERSION_STUBBS;
	return HALO_PORT_NETWORK_VERSION_PLAYS(version, mcc) ? TRUE : FALSE;
}

int confluence_browser_allows_version(unsigned int version)
{
	enum confluence_mode mode = confluence_active_mode();

	if (mode == _confluence_mode_spv3)
		return version == CONFLUENCE_NET_VERSION_SPV3 ? 1 : 0;
	if (mode == _confluence_mode_stubbs)
		return version == CONFLUENCE_NET_VERSION_STUBBS ? 1 : 0;
	return (version != CONFLUENCE_NET_VERSION_SPV3 &&
		version != CONFLUENCE_NET_VERSION_STUBBS) ? 1 : 0;
}

void confluence_set_pending_mp_mode(short mode)
{
	confluence_pending_mode = mode;
}

short confluence_pending_mp_mode(void)
{
	return confluence_pending_mode;
}

long confluence_spv3_firefight_lives(void)
{
	long lives = config_integer("spv3.firefight_lives");

	if (lives < 0)
		return 0;
	if (lives > 99)
		return 99;
	return lives;
}

enum stubbs_zombie_powers_mode confluence_stubbs_zombie_powers(void)
{
	char const *val = config_string("stubbs.zombie_powers");

	if (!csstrcasecmp(val, "all_zombies"))
		return _stubbs_zombie_powers_all_zombies;
	if (!csstrcasecmp(val, "melee_only"))
		return _stubbs_zombie_powers_melee_only;
	return _stubbs_zombie_powers_alpha_only;
}

enum stubbs_hand_pvp_mode confluence_stubbs_hand_pvp(void)
{
	char const *val = config_string("stubbs.hand_pvp_mode");

	if (!csstrcasecmp(val, "stun"))
		return _stubbs_hand_pvp_stun;
	if (!csstrcasecmp(val, "off"))
		return _stubbs_hand_pvp_off;
	return _stubbs_hand_pvp_hijack;
}

long confluence_stubbs_alpha_count(long total_players)
{
	long cfg = config_integer("stubbs.alpha_count");
	long alphas;

	if (cfg >= 1 && cfg <= 4)
		alphas = cfg;
	else
		alphas = MAX(1L, total_players / 8L);
	if (total_players > 1 && alphas >= total_players)
		alphas = total_players - 1;
	return MAX(1L, alphas);
}

boolean confluence_stubbs_mp_vehicles(void)
{
	return config_boolean("stubbs.mp_vehicles") ? TRUE : FALSE;
}

char const *confluence_default_map_for_active_mode(void)
{
	enum confluence_mode mode = confluence_active_mode();
	char const *name = NULL;

	if (mode == _confluence_mode_spv3)
	{
		confluence_maps_scan();
		if (confluence_maps_count(_confluence_list_spv3_campaign) > 0)
			name = confluence_maps_level_name(confluence_maps_display_index(_confluence_list_spv3_campaign, 0));
		else if (confluence_maps_count(_confluence_list_spv3_firefight) > 0)
			name = confluence_maps_level_name(confluence_maps_display_index(_confluence_list_spv3_firefight, 0));
	}
	else if (mode == _confluence_mode_stubbs)
	{
		confluence_maps_scan();
		if (confluence_maps_count(_confluence_list_stubbs_coop) > 0)
			name = confluence_maps_level_name(confluence_maps_display_index(_confluence_list_stubbs_coop, 0));
		else if (confluence_maps_count(_confluence_list_stubbs_versus) > 0)
			name = confluence_maps_level_name(confluence_maps_display_index(_confluence_list_stubbs_versus, 0));
	}
	if (name && name[0])
		return name;
	return "levels\\test\\carousel\\carousel";
}
