/*
STUBBS_CACHE.H

In-place tag structure normalizer and runtime tag registry / possess-seat
side-table for Stubbs the Zombie PC (v5) caches.
*/

#ifndef __STUBBS_CACHE_H
#define __STUBBS_CACHE_H
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum
{
	STUBBS_MAX_POSSESS_SEATS = 128,
	STUBBS_MAX_CONVERSIONS = 128,
	STUBBS_MAX_ACTV_VARIANTS = 256,
	STUBBS_MAX_HUMAN_BIPEDS = 64,
	STUBBS_MAX_ZOMBIE_BIPEDS = 64,
	STUBBS_MAX_MP_WEAPONS = 32,
	STUBBS_MAX_MP_VEHICLES = 16,
	STUBBS_MAX_LIMB_WEAPONS = 16,
	STUBBS_MAX_IMEF_EFFECTS = 32,
	STUBBS_MAX_TITLE_BITMAPS = 128,
};

struct stubbs_imef_entry
{
	int32_t tag_handle;
	char name[32];
	uint32_t flags;
	float tint_r;
	float tint_g;
	float tint_b;
	float intensity;
	float contrast;
};

struct stubbs_possess_seat
{
	int32_t unit_tag_index;
	int16_t seat_index;
	int16_t pad;
};

struct stubbs_conversion_pair
{
	int32_t human_tag_index;
	int32_t zombie_tag_index;
};

struct stubbs_actv_variant
{
	int32_t actv_tag_index;
	char variant_name[32];
};

struct stubbs_map_registry
{
	int valid;
	int32_t stubbs_biped_tag;
	int32_t hand_biped_tag;
	int32_t head_vehi_tag;
	int32_t gut_grenade_proj_tag;
	int32_t spew_proj_tag;
	int32_t flatulence_effe_tag;
	int32_t gut_detonation_effe_tag;
	int32_t spew_detonation_effe_tag;
	int32_t brain_eat_effe_tag;
	int32_t brain_eat_stealth_effe_tag;
	int32_t brain_eat_airborne_effe_tag;
	int32_t gut_ready_effe_tag;
	int32_t gut_throw_effe_tag;
	int32_t hand_ready_effe_tag;
	int32_t hand_throw_effe_tag;
	int32_t vomit_effe_tag;
	int32_t limb_hit_effe_tag;
	int32_t flatulence_jpt_tag;
	int32_t gut_jpt_tag;
	int32_t gut_attach_jpt_tag;
	int32_t head_jpt_tag;
	int32_t brain_eat_jpt_tag;
	int32_t melee_jpt_tags[3];
	int32_t limb_jpt_tag;
	int32_t whistle_snd_tag;
	int32_t spew_weap_tag;
	int32_t limb_weapons[STUBBS_MAX_LIMB_WEAPONS];
	int limb_weapon_count;
	int32_t default_zombie_actv_tag;
	struct stubbs_possess_seat possess_seats[STUBBS_MAX_POSSESS_SEATS];
	int possess_seat_count;
	struct stubbs_conversion_pair conversions[STUBBS_MAX_CONVERSIONS];
	int32_t conversion_zombie_actv[STUBBS_MAX_CONVERSIONS];
	int32_t conversion_limb_weap[STUBBS_MAX_CONVERSIONS];
	int conversion_count;
	struct stubbs_actv_variant actv_variants[STUBBS_MAX_ACTV_VARIANTS];
	int actv_variant_count;
	int32_t human_bipeds[STUBBS_MAX_HUMAN_BIPEDS];
	int human_biped_count;
	int32_t zombie_bipeds[STUBBS_MAX_ZOMBIE_BIPEDS];
	int zombie_biped_count;
	int32_t mp_weapons[STUBBS_MAX_MP_WEAPONS];
	int mp_weapon_count;
	int32_t mp_vehicles[STUBBS_MAX_MP_VEHICLES];
	int mp_vehicle_count;
	struct stubbs_imef_entry imef_table[STUBBS_MAX_IMEF_EFFECTS];
	int imef_count;
	int32_t imef_hand_warp_idx;
	int32_t imef_head_idx;
	int32_t title_bitmaps[STUBBS_MAX_TITLE_BITMAPS];
	int title_bitmap_count;
};

int stubbs_cache_normalize(
	uint8_t *tag_cache,
	uint32_t loaded_bytes);

void stubbs_sbsp_normalize(
	uint8_t *bsp,
	uint32_t bsp_size,
	uint32_t bsp_addr);

struct stubbs_map_registry const *stubbs_cache_registry_get(
	void);

void stubbs_cache_registry_reset(
	void);

int16_t stubbs_cache_find_possess_seat(
	int32_t unit_tag_index);

int32_t stubbs_cache_find_zombie_conversion(
	int32_t human_biped_tag_index);

int32_t stubbs_cache_find_zombie_actv(
	int32_t human_biped_tag_index);

int32_t stubbs_cache_find_limb_weapon(
	int32_t victim_biped_tag_index);

char const *stubbs_cache_find_actv_variant(
	int32_t actv_tag_index);

struct stubbs_imef_entry const *stubbs_cache_get_imef(
	short imef_index);

int32_t stubbs_cache_get_title_bitmap(
	short title_index);

#ifdef __cplusplus
}
#endif

#endif /* __STUBBS_CACHE_H */
