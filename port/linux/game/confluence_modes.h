/*
CONFLUENCE_MODES.H

Mode detection, isolated network version namespaces, and Confluence mode
configuration helpers for OpenCE Confluence (OpenCE v44, SPV3, Stubbs).
*/

#ifndef __CONFLUENCE_MODES_H
#define __CONFLUENCE_MODES_H

#include "cseries.h"

#define OPENCONFLUENCE_VERSION "0.3.1"

/* Network version namespaces below HALO_PORT_NETWORK_VERSION_OLDEST (43):
   vanilla OpenCE v43-v44 clients ignore them and never trigger false update prompts. */
#define CONFLUENCE_NET_VERSION_SPV3 11U
#define CONFLUENCE_NET_VERSION_STUBBS 12U

enum confluence_mode
{
	_confluence_mode_opence = 0,
	_confluence_mode_spv3 = 1,
	_confluence_mode_stubbs = 2,
};

enum stubbs_zombie_powers_mode
{
	_stubbs_zombie_powers_alpha_only = 0,
	_stubbs_zombie_powers_all_zombies = 1,
	_stubbs_zombie_powers_melee_only = 2,
};

enum stubbs_hand_pvp_mode
{
	_stubbs_hand_pvp_hijack = 0,
	_stubbs_hand_pvp_stun = 1,
	_stubbs_hand_pvp_off = 2,
};

/* Active Confluence title mode, checking UI mode and current level name. */
enum confluence_mode confluence_active_mode(void);
enum confluence_mode confluence_mode_for_map(char const *map_name);

boolean confluence_is_spv3_map(char const *map_name);
boolean confluence_is_spv3_firefight_map(char const *map_name);
boolean confluence_is_stubbs_map(char const *map_name);
boolean confluence_is_stubbs_dance_map(char const *map_name);

/* Network version helpers keeping vanilla OpenCE v44 100% isolated from SPV3/Stubbs. */
unsigned int confluence_network_version_for_map(
	char const *map_name,
	int mcc,
	unsigned int vanilla_default);
unsigned int confluence_local_network_version(void);
boolean confluence_network_version_plays(unsigned int version, int mcc);
boolean confluence_network_version_plays_for_map(
	char const *map_name,
	unsigned int version,
	int mcc);
int confluence_browser_allows_version(unsigned int version);

/* UI mode launch state (set when opening SPV3/Stubbs multiplayer flows). */
void confluence_set_pending_mp_mode(short mode);
short confluence_pending_mp_mode(void);
void confluence_reset_for_mode_switch(void);
char const *confluence_default_map_for_active_mode(void);

/* Config-backed SPV3/Stubbs gameplay ruleset accessors. */
long confluence_spv3_firefight_lives(void);
enum stubbs_zombie_powers_mode confluence_stubbs_zombie_powers(void);
enum stubbs_hand_pvp_mode confluence_stubbs_hand_pvp(void);
long confluence_stubbs_alpha_count(long total_players);
boolean confluence_stubbs_mp_vehicles(void);

#endif /* __CONFLUENCE_MODES_H */
