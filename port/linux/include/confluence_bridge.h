/*
CONFLUENCE_BRIDGE.H

Minimal pure-C declarations (zero cseries.h dependency) shared between
port/linux/src/ platform modules and port/linux/game/confluence_modes.c.
*/

#ifndef __CONFLUENCE_BRIDGE_H
#define __CONFLUENCE_BRIDGE_H

#define OPENCONFLUENCE_VERSION "0.3.3"

#define CONFLUENCE_MODE_OPENCE 0
#define CONFLUENCE_MODE_SPV3   1
#define CONFLUENCE_MODE_STUBBS 2

#define CONFLUENCE_NET_VERSION_SPV3   11U
#define CONFLUENCE_NET_VERSION_STUBBS 12U

int confluence_active_mode_id(void);
unsigned int confluence_network_version_for_map(
	const char *map_name,
	int mcc,
	unsigned int vanilla_default);
unsigned int confluence_local_network_version(void);
int confluence_network_version_plays(unsigned int version, int mcc);
int confluence_browser_allows_version(unsigned int version);

#endif /* __CONFLUENCE_BRIDGE_H */
