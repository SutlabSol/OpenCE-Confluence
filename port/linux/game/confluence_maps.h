/*
CONFLUENCE_MAPS.H

Catalogs installed SPV3 (Campaign & Firefight) and Stubbs the Zombie
(Co-op Campaign & Competitive Versus) maps into isolated menu display index
ranges cleanly clear of vanilla OpenCE / Custom Edition (0x4000-0x6400) and
menu string tables (0x7000+).
*/

#ifndef __CONFLUENCE_MAPS_H
#define __CONFLUENCE_MAPS_H

#include "cseries.h"

enum confluence_map_list_kind
{
	_confluence_list_spv3_campaign = 0,
	_confluence_list_spv3_firefight = 1,
	_confluence_list_stubbs_coop = 2,
	_confluence_list_stubbs_versus = 3,
	CONFLUENCE_LIST_COUNT
};

#define CONFLUENCE_SPV3_DIFFICULTY_DISPLAY_BASE 0x6700
#define CONFLUENCE_SPV3_DIFFICULTY_COUNT        4
#define CONFLUENCE_SPV3_CAMPAIGN_DISPLAY_BASE   0x6800
#define CONFLUENCE_SPV3_FIREFIGHT_DISPLAY_BASE  0x6A00
#define CONFLUENCE_STUBBS_COOP_DISPLAY_BASE     0x6C00
#define CONFLUENCE_STUBBS_VERSUS_DISPLAY_BASE   0x6E00
#define CONFLUENCE_MAPS_PER_LIST                256

void confluence_maps_scan(void);

short confluence_maps_count(enum confluence_map_list_kind list_kind);
short confluence_maps_display_index(enum confluence_map_list_kind list_kind, short entry);
boolean confluence_maps_is_display_index(short display_index);
short confluence_maps_find_display_index(char const *level_name);

char const *confluence_maps_level_name(short display_index);
wchar_t *confluence_maps_name(short display_index);
wchar_t *confluence_maps_description(short display_index);
boolean confluence_maps_is_campaign_display_index(short display_index);
short confluence_maps_preview_frame(short display_index);

#endif /* __CONFLUENCE_MAPS_H */
