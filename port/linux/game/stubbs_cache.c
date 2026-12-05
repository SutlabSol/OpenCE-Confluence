/*
STUBBS_CACHE.C

Compacts Stubbs the Zombie PC (v5) tag structures in-place into standard
Halo 1 / OpenCE schemas prior to tag validation. Every Stubbs difference
shrinks in-place and is bounds-checked against the loaded tag cache window.
*/

#include "cache_file_formats.h"
#include "stubbs_cache.h"

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define STUBBS_NONE (-1)

static struct stubbs_map_registry stubbs_registry;

/* ---------- constants */

enum
{
	STUBBS_UNIT_BYTES = 0x174,
	STUBBS_UNIT_GAP_TO_BIPED = 0x2E8, /* Stubbs 0x464 - 0x17C */
	STUBBS_BIPED_TAIL_BYTES = 0x204,
	STUBBS_VEHICLE_TAIL_BYTES = 0x100,
	STUBBS_MELEE_BLOCK_STRIDE = 0xD0,
	STUBBS_UNIT_SEAT_BLOCK_STRIDE = 0x11C,
	STUBBS_MAX_UNIT_SEATS = 16,
	STUBBS_ACTV_COMPACT_SRC = 0x0B0,
	STUBBS_ACTV_COMPACT_DST = 0x064,
	STUBBS_ACTV_COMPACT_LEN = 0x1D4,
	STUBBS_UNIT_SEAT_SRC_BYTES = 0x80,
	STUBBS_UNIT_SEAT_DST_BYTES = 0x64,
	STUBBS_SOUND_REF_STRIDE = 0x14,
	STUBBS_WC_BYTES = 0xBC,
	STUBBS_WC_MAX_ANIMS = 55,
	STUBBS_ANIM_SET_BYTES = 0x1C,
	STUBBS_ANIM_SRC_BYTES = 0xBC,
	STUBBS_ANIM_DST_BYTES = 0xB4,
	STUBBS_COLL_MAT_SRC_BYTES = 0x90,
	STUBBS_COLL_MAT_DST_BYTES = 0x48,
	STUBBS_COLL_REG_SRC_BYTES = 0xE0,
	STUBBS_COLL_REG_DST_BYTES = 0x54,
	STUBBS_COLL_PERM_SRC_BYTES = 0x80,
	STUBBS_COLL_PERM_DST_BYTES = 0x20,
	STUBBS_SCNR_TITLE_SRC_BYTES = 0x104,
	STUBBS_SCNR_TITLE_DST_BYTES = 0x60,
	STUBBS_SCNR_ENCOUNTER_BYTES = 0xB0,
	STUBBS_SCNR_SQUAD_BYTES = 0xE8,
	STUBBS_MAX_MATERIAL_TYPES = 33,
	STUBBS_MAX_ACTOR_STATES = 12,
	STUBBS_ACTR_SRC_BYTES = 0x640,
	STUBBS_ACTR_DST_BYTES = 0x4F8,
	STUBBS_SCNR_SCRIPT_BYTES = 0x5C,
	STUBBS_SCNR_GLOBAL_BYTES = 0x5C,
	STUBBS_HS_SYNTAX_HDR_BYTES = 0x38,
	STUBBS_HS_SYNTAX_NODE_BYTES = 0x14,
	STUBBS_SRC_DAMAGE_ANIMS = 264,
	STUBBS_MAX_DAMAGE_ANIMS = 176,
	STUBBS_MAX_SOUND_CLASS = 50,
};

/* ---------- private helpers */

static void stubbs_move(
	void *dst,
	void const *src,
	size_t n)
{
	uint8_t *d = (uint8_t *)dst;
	uint8_t const *s = (uint8_t const *)src;
	size_t i;

	if (d == s || n == 0)
		return;
	if (d < s)
	{
		for (i = 0; i < n; i++)
			d[i] = s[i];
	}
	else
	{
		for (i = n; i > 0; i--)
			d[i - 1] = s[i - 1];
	}
}

static uint32_t stubbs_read_u32(
	uint8_t const *p)
{
	uint32_t v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static int32_t stubbs_read_s32(
	uint8_t const *p)
{
	int32_t v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static int16_t stubbs_read_s16(
	uint8_t const *p)
{
	int16_t v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static void stubbs_write_u32(
	uint8_t *p,
	uint32_t v)
{
	memcpy(p, &v, sizeof(v));
}

static void stubbs_write_s32(
	uint8_t *p,
	int32_t v)
{
	memcpy(p, &v, sizeof(v));
}

static void stubbs_write_s16(
	uint8_t *p,
	int16_t v)
{
	memcpy(p, &v, sizeof(v));
}

static float stubbs_read_f32(
	uint8_t const *p)
{
	float v;
	memcpy(&v, p, sizeof(v));
	return v;
}

static void stubbs_write_f32(
	uint8_t *p,
	float v)
{
	memcpy(p, &v, sizeof(v));
}

static uint8_t *stubbs_ptr(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t addr,
	uint32_t size)
{
	uint32_t rel;

	if (!tag_cache || addr < CUSTOM_EDITION_TAG_CACHE_ADDRESS)
		return NULL;
	rel = addr - CUSTOM_EDITION_TAG_CACHE_ADDRESS;
	if ((uint64_t)rel + (uint64_t)size > (uint64_t)loaded_bytes)
		return NULL;
	return tag_cache + rel;
}

static uint8_t *stubbs_block(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint8_t const *blk_hdr,
	uint32_t elem_size,
	uint32_t *out_count)
{
	uint32_t count = stubbs_read_u32(blk_hdr + 0);
	uint32_t addr = stubbs_read_u32(blk_hdr + 4);
	uint64_t total_bytes;

	*out_count = 0;
	if (count == 0)
		return NULL;
	total_bytes = (uint64_t)count * (uint64_t)elem_size;
	if (total_bytes > loaded_bytes)
		return NULL;
	*out_count = count;
	return stubbs_ptr(tag_cache, loaded_bytes, addr, (uint32_t)total_bytes);
}

static uint32_t stubbs_empty_name_addr(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t name_addr)
{
	uint8_t const *s = stubbs_ptr(tag_cache, loaded_bytes, name_addr, 1U);
	uint32_t max_len;
	uint32_t i;

	if (!s)
		return name_addr;
	max_len = (loaded_bytes - (name_addr - CUSTOM_EDITION_TAG_CACHE_ADDRESS));
	if (max_len > 256U)
		max_len = 256U;
	for (i = 0; i < max_len; i++)
	{
		if (s[i] == 0)
			return name_addr + i;
	}
	return name_addr;
}

static int stubbs_stristr_ci(
	char const *haystack,
	char const *needle)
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

static char const *stubbs_tag_name_ptr(
	uint8_t const *tag_cache,
	uint32_t loaded_bytes,
	uint32_t name_addr)
{
	uint8_t const *s;
	uint32_t max_len;
	uint32_t i;

	if (!tag_cache || name_addr < CUSTOM_EDITION_TAG_CACHE_ADDRESS)
		return NULL;
	max_len = loaded_bytes - (name_addr - CUSTOM_EDITION_TAG_CACHE_ADDRESS);
	if (max_len > loaded_bytes || max_len == 0U)
		return NULL;
	s = tag_cache + (name_addr - CUSTOM_EDITION_TAG_CACHE_ADDRESS);
	if (max_len > 256U)
		max_len = 256U;
	for (i = 0; i < max_len; i++)
	{
		if (s[i] == 0)
			return (char const *)s;
	}
	return NULL;
}

static char const *stubbs_bare_tag_name(
	char const *path)
{
	char const *slash;
	char const *backslash;

	if (!path)
		return "";
	slash = strrchr(path, '/');
	backslash = strrchr(path, '\\');
	if (slash && backslash)
		return (slash > backslash ? slash : backslash) + 1;
	if (slash)
		return slash + 1;
	if (backslash)
		return backslash + 1;
	return path;
}

static void stubbs_registry_reset_fields(
	void)
{
	int i;

	memset(&stubbs_registry, 0, sizeof(stubbs_registry));
	stubbs_registry.stubbs_biped_tag = STUBBS_NONE;
	stubbs_registry.hand_biped_tag = STUBBS_NONE;
	stubbs_registry.head_vehi_tag = STUBBS_NONE;
	stubbs_registry.gut_grenade_proj_tag = STUBBS_NONE;
	stubbs_registry.spew_proj_tag = STUBBS_NONE;
	stubbs_registry.flatulence_effe_tag = STUBBS_NONE;
	stubbs_registry.gut_detonation_effe_tag = STUBBS_NONE;
	stubbs_registry.spew_detonation_effe_tag = STUBBS_NONE;
	stubbs_registry.brain_eat_effe_tag = STUBBS_NONE;
	stubbs_registry.brain_eat_stealth_effe_tag = STUBBS_NONE;
	stubbs_registry.brain_eat_airborne_effe_tag = STUBBS_NONE;
	stubbs_registry.gut_ready_effe_tag = STUBBS_NONE;
	stubbs_registry.gut_throw_effe_tag = STUBBS_NONE;
	stubbs_registry.hand_ready_effe_tag = STUBBS_NONE;
	stubbs_registry.hand_throw_effe_tag = STUBBS_NONE;
	stubbs_registry.vomit_effe_tag = STUBBS_NONE;
	stubbs_registry.limb_hit_effe_tag = STUBBS_NONE;
	stubbs_registry.flatulence_jpt_tag = STUBBS_NONE;
	stubbs_registry.gut_jpt_tag = STUBBS_NONE;
	stubbs_registry.gut_attach_jpt_tag = STUBBS_NONE;
	stubbs_registry.head_jpt_tag = STUBBS_NONE;
	stubbs_registry.brain_eat_jpt_tag = STUBBS_NONE;
	stubbs_registry.melee_jpt_tags[0] = STUBBS_NONE;
	stubbs_registry.melee_jpt_tags[1] = STUBBS_NONE;
	stubbs_registry.melee_jpt_tags[2] = STUBBS_NONE;
	stubbs_registry.limb_jpt_tag = STUBBS_NONE;
	stubbs_registry.whistle_snd_tag = STUBBS_NONE;
	stubbs_registry.spew_weap_tag = STUBBS_NONE;
	stubbs_registry.default_zombie_actv_tag = STUBBS_NONE;
	stubbs_registry.imef_hand_warp_idx = STUBBS_NONE;
	stubbs_registry.imef_head_idx = STUBBS_NONE;
	for (i = 0; i < STUBBS_MAX_CONVERSIONS; i++)
	{
		stubbs_registry.conversion_zombie_actv[i] = STUBBS_NONE;
		stubbs_registry.conversion_limb_weap[i] = STUBBS_NONE;
	}
	for (i = 0; i < STUBBS_MAX_TITLE_BITMAPS; i++)
		stubbs_registry.title_bitmaps[i] = STUBBS_NONE;
}

static void stubbs_registry_record_possess_seat(
	int32_t unit_tag_index,
	int16_t seat_index)
{
	int i;

	if (unit_tag_index == STUBBS_NONE || stubbs_registry.possess_seat_count >= STUBBS_MAX_POSSESS_SEATS)
		return;
	for (i = 0; i < stubbs_registry.possess_seat_count; i++)
	{
		if (stubbs_registry.possess_seats[i].unit_tag_index == unit_tag_index)
			return;
	}
	stubbs_registry.possess_seats[stubbs_registry.possess_seat_count].unit_tag_index = unit_tag_index;
	stubbs_registry.possess_seats[stubbs_registry.possess_seat_count].seat_index = seat_index;
	stubbs_registry.possess_seats[stubbs_registry.possess_seat_count].pad = 0;
	stubbs_registry.possess_seat_count++;
}

static int16_t stubbs_remap_team(
	int16_t team)
{
	if (team < 0)
		return 0;
	if (team == 10)
		return 5; /* scientist -> robot/living slot */
	if (team == 11)
		return 8; /* sheep -> unused drivers/army/prisoner slot */
	if (team > 11)
		return 8;
	return team;
}

static void stubbs_normalize_unit_tag(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	int32_t tag_handle,
	uint32_t data_addr,
	uint32_t name_addr,
	int is_biped)
{
	uint32_t src_size = is_biped ? 0x668U : 0x564U;
	uint32_t tail_size = is_biped ? STUBBS_BIPED_TAIL_BYTES : STUBBS_VEHICLE_TAIL_BYTES;
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, src_size);
	uint32_t empty_addr = stubbs_empty_name_addr(tag_cache, loaded_bytes, name_addr);
	uint8_t unit_out[STUBBS_UNIT_BYTES];
	uint32_t melee_count = 0;
	uint8_t const *melees;
	uint32_t seat_count = 0;
	uint8_t *seats;
	uint32_t si;
	int16_t val;

	if (!tag)
		return;

	memset(unit_out, 0, sizeof(unit_out));
	/* flags (0x04 B), default_team + constant_sound + child_damage_fraction (0x08 B) */
	memcpy(unit_out + 0x000, tag + 0x17C, 0x04);
	memcpy(unit_out + 0x004, tag + 0x1A0, 0x08);
	/* integrated_light_toggle through unit_camera + tracks (0x78 B) */
	memcpy(unit_out + 0x00C, tag + 0x1A8, 0x78);
	/* acceleration_scale through feign_death_repeat_chance (0x4C B) */
	memcpy(unit_out + 0x084, tag + 0x264, 0x4C);
	/* spawned_actor_variant through melee_damage & blip_type (0x5C B) */
	memcpy(unit_out + 0x0D0, tag + 0x2B0, 0x5C);
	/* melee_damage tag_reference at Halo 1 unit+0x10C (overall +0x288) from melee block +0x330 */
	melees = stubbs_block(tag_cache, loaded_bytes, tag + 0x330, STUBBS_MELEE_BLOCK_STRIDE, &melee_count);
	if (melees && melee_count >= 1U &&
		stubbs_read_u32(melees + 0x20) == 'jpt!' &&
		stubbs_read_s32(melees + 0x2C) != STUBBS_NONE)
	{
		memcpy(unit_out + 0x10C, melees + 0x20, 16);
	}
	else
	{
		stubbs_write_u32(unit_out + 0x10C, 'jpt!');
		stubbs_write_u32(unit_out + 0x110, empty_addr);
		stubbs_write_u32(unit_out + 0x114, 0U);
		stubbs_write_s32(unit_out + 0x118, STUBBS_NONE);
	}
	/* huds and dialogue_variants tag_blocks (0x18 B) */
	memcpy(unit_out + 0x12C, tag + 0x378, 0x18);
	/* grenade_velocity, grenade_type, grenade_count (0x08 B) */
	memcpy(unit_out + 0x144, tag + 0x324, 0x08);
	val = stubbs_read_s16(unit_out + 0x148);
	if (val < 0 || val > 1)
		stubbs_write_s16(unit_out + 0x148, 0);
	/* powered_seats, initial_weapons, seats tag_blocks (0x24 B) */
	memcpy(unit_out + 0x150, tag + 0x3C0, 0x24);

	/* Convert seats: split Stubbs u16 type + u16 flags, mark possess seats invisible */
	seats = stubbs_block(tag_cache, loaded_bytes, tag + 0x3D8, STUBBS_UNIT_SEAT_BLOCK_STRIDE, &seat_count);
	if (seats)
	{
		for (si = 0; si < seat_count && si < STUBBS_MAX_UNIT_SEATS; si++)
		{
			uint8_t *seat = seats + (size_t)si * STUBBS_UNIT_SEAT_BLOCK_STRIDE;
			uint32_t raw = stubbs_read_u32(seat + 0x00);
			uint16_t seat_type = (uint16_t)(raw & 0xFFFFU);
			uint16_t seat_flags = (uint16_t)(raw >> 16);
			uint32_t out_flags = (uint32_t)seat_flags | (seat_type == 1U ? 1U : 0U);

			/* Preserve Stubbs Possess seat identity in side-table before Halo seat flag masking. */
			if (seat_type == 1U)
				stubbs_registry_record_possess_seat(tag_handle, (int16_t)si);
			if (!is_biped && seat_type == 0U && (seat_flags & 0x04U))
				out_flags |= 0x10U; /* _unit_seat_third_person_camera_bit */

			stubbs_write_u32(seat + 0x00, out_flags);
		}
	}

	/* Map Stubbs teams (10=scientist -> 5, 11=sheep -> 8) cleanly into Halo's 0..9 */
	val = stubbs_read_s16(unit_out + 0x004);
	stubbs_write_s16(unit_out + 0x004, stubbs_remap_team(val));

	memcpy(tag + 0x17C, unit_out, STUBBS_UNIT_BYTES);
	stubbs_move(tag + 0x2F0, tag + 0x464, tail_size);

	if (is_biped)
	{
		char const *tag_name = stubbs_tag_name_ptr(tag_cache, loaded_bytes, name_addr);
		char const *bare = tag_name ? stubbs_bare_tag_name(tag_name) : "";

		if (!_stricmp(bare, "stubbs") || !_stricmp(bare, "young_stubbs"))
		{
			uint32_t bflags = stubbs_read_u32(tag + 0x2F4);
			stubbs_write_u32(tag + 0x2F4, bflags | 0x0002U); /* _biped_uses_player_physics_bit */
		}
	}

	if (is_biped && stubbs_read_u32(tag + 0x320) == 0U)
	{
		stubbs_write_u32(tag + 0x314, 'jpt!');
		stubbs_write_u32(tag + 0x318, empty_addr);
		stubbs_write_u32(tag + 0x31C, 0U);
		stubbs_write_s32(tag + 0x320, STUBBS_NONE);
	}
}

static void stubbs_normalize_actr(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, STUBBS_ACTR_SRC_BYTES);
	uint8_t out[STUBBS_ACTR_DST_BYTES];
	int16_t actor_type;
	uint32_t pf_radius;

	if (!tag)
		return;

	memset(out, 0, sizeof(out));
	memcpy(out + 0x000, tag + 0x000, 0x018);
	actor_type = stubbs_read_s16(out + 0x014);
	if (actor_type < 0 || actor_type >= 16)
		stubbs_write_s16(out + 0x014, 0);

	memcpy(out + 0x018, tag + 0x018, 0x010);
	memcpy(out + 0x028, tag + 0x030, 0x008);
	memcpy(out + 0x04C, tag + 0x05C, 0x020);
	memcpy(out + 0x06C, tag + 0x0B4, 0x00C);

	/* actor_moving_properties (0x080..0x0A3), including pathfinding_radius at +0x08C */
	memcpy(out + 0x080, tag + 0x0FC, 0x024);
	pf_radius = stubbs_read_u32(out + 0x08C);
	if ((pf_radius & 0x7FFFFFFFU) == 0U || (pf_radius & 0x80000000U) != 0U ||
		(pf_radius & 0x7F800000U) == 0x7F800000U)
	{
		stubbs_write_u32(out + 0x08C, 0x3E99999AU); /* 0.3f */
	}
	if (stubbs_read_u32(out + 0x0A0) == 0U)
		stubbs_write_u32(out + 0x0A0, 0x3F000000U); /* 0.5f */

	memcpy(out + 0x0A4, tag + 0x14C, 0x088);
	memcpy(out + 0x12C, tag + 0x1F4, 0x010);
	memcpy(out + 0x13C, tag + 0x204, 0x12C);
	memcpy(out + 0x268, tag + 0x330, 0x030);
	memcpy(out + 0x298, tag + 0x360, 0x038);
	memcpy(out + 0x2D0, tag + 0x3D0, 0x06C);
	memcpy(out + 0x33C, tag + 0x470, 0x03C);
	memcpy(out + 0x378, tag + 0x4CC, 0x040);
	memcpy(out + 0x3B8, tag + 0x50C, 0x040);
	memcpy(out + 0x3F8, tag + 0x56C, 0x040);
	memcpy(out + 0x4B8, tag + 0x62C, 0x010);

	memcpy(tag, out, sizeof(out));
}

static void stubbs_normalize_actv(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	int32_t tag_handle,
	uint32_t data_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x284U);
	char vname[32];

	if (!tag)
		return;
	memcpy(vname, tag + 0x050, 31);
	vname[31] = '\0';
	if (vname[0] != '\0' && tag_handle != STUBBS_NONE &&
		stubbs_registry.actv_variant_count < STUBBS_MAX_ACTV_VARIANTS)
	{
		struct stubbs_actv_variant *av = &stubbs_registry.actv_variants[stubbs_registry.actv_variant_count++];
		av->actv_tag_index = tag_handle;
		memcpy(av->variant_name, vname, sizeof(av->variant_name));
	}
	memset(tag + 0x034, 0, STUBBS_ACTV_COMPACT_DST - 0x034);
	stubbs_move(tag + STUBBS_ACTV_COMPACT_DST, tag + STUBBS_ACTV_COMPACT_SRC, STUBBS_ACTV_COMPACT_LEN);
}

static int16_t stubbs_anim_set_get(
	uint8_t const * const dir_ptrs[5],
	uint32_t const dir_counts[5],
	uint32_t set_count,
	uint32_t dir_idx,
	uint32_t src_idx)
{
	if (dir_idx >= 5U || dir_idx >= set_count || !dir_ptrs[dir_idx] || src_idx >= dir_counts[dir_idx])
		return (int16_t)STUBBS_NONE;
	return stubbs_read_s16(dir_ptrs[dir_idx] + (size_t)src_idx * 2U);
}

static void stubbs_normalize_antr(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr,
	uint32_t name_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x80U);
	uint32_t empty_addr = stubbs_empty_name_addr(tag_cache, loaded_bytes, name_addr);
	uint32_t sref_count = 0;
	uint8_t *srefs;
	uint32_t seat_count = 0;
	uint8_t *seats;
	uint32_t si;
	uint32_t count = 0;
	uint8_t *anims;
	int16_t fallback_idle = (int16_t)STUBBS_NONE;
	uint32_t i;
	uint32_t dmg_count;
	uint32_t dmg_addr;

	if (!tag)
		return;

	/* Convert sound-as-effect ('effe') references in +0x54 to empty 'snd!' refs */
	srefs = stubbs_block(tag_cache, loaded_bytes, tag + 0x054, STUBBS_SOUND_REF_STRIDE, &sref_count);
	if (srefs)
	{
		for (i = 0; i < sref_count; i++)
		{
			uint8_t *sr = srefs + (size_t)i * STUBBS_SOUND_REF_STRIDE;

			if (stubbs_read_u32(sr + 0x00) == 'effe')
			{
				stubbs_write_u32(sr + 0x10, stubbs_read_u32(sr + 0x0C));
				stubbs_write_u32(sr + 0x00, 'snd!');
				stubbs_write_u32(sr + 0x04, empty_addr);
				stubbs_write_u32(sr + 0x08, 0U);
				stubbs_write_s32(sr + 0x0C, STUBBS_NONE);
			}
			else
			{
				stubbs_write_s32(sr + 0x10, STUBBS_NONE);
			}
		}
	}

	/* Compact 264 Stubbs damage anims (6x44) to Halo's {0, 1, 4, 5} (176 entries) */
	dmg_count = stubbs_read_u32(tag + 0x03C);
	dmg_addr = stubbs_read_u32(tag + 0x040);
	if (dmg_count == STUBBS_SRC_DAMAGE_ANIMS)
	{
		uint8_t *dmg = stubbs_ptr(tag_cache, loaded_bytes, dmg_addr, STUBBS_SRC_DAMAGE_ANIMS * 2U);
		if (dmg)
		{
			stubbs_move(dmg + 88U * 2U, dmg + 176U * 2U, 88U * 2U);
			stubbs_write_u32(tag + 0x03C, STUBBS_MAX_DAMAGE_ANIMS);
		}
		else
		{
			stubbs_write_u32(tag + 0x03C, 0U);
		}
	}
	else if (dmg_count > STUBBS_MAX_DAMAGE_ANIMS)
	{
		stubbs_write_u32(tag + 0x03C, STUBBS_MAX_DAMAGE_ANIMS);
	}

	anims = stubbs_block(tag_cache, loaded_bytes, tag + 0x074, STUBBS_ANIM_SRC_BYTES, &count);
	seats = stubbs_block(tag_cache, loaded_bytes, tag + 0x00C, STUBBS_UNIT_SEAT_SRC_BYTES, &seat_count);
	if (seats)
	{
		for (si = 0; si < seat_count && fallback_idle == (int16_t)STUBBS_NONE; si++)
		{
			uint8_t *seat = seats + (size_t)si * STUBBS_UNIT_SEAT_SRC_BYTES;
			uint32_t wc_count = 0;
			uint8_t *classes = stubbs_block(tag_cache, loaded_bytes, seat + 0x58, STUBBS_WC_BYTES, &wc_count);
			uint32_t wi;

			for (wi = 0; wi < wc_count && classes; wi++)
			{
				uint8_t *wc = classes + (size_t)wi * STUBBS_WC_BYTES;
				uint32_t set_count = 0;
				uint8_t *sets = stubbs_block(tag_cache, loaded_bytes, wc + 0x98, STUBBS_ANIM_SET_BYTES, &set_count);
				if (sets && set_count >= 1U)
				{
					uint32_t ic = stubbs_read_u32(sets + 0x10);
					uint32_t ia = stubbs_read_u32(sets + 0x14);
					uint8_t *ptr = (ic > 0 && ic <= 256U) ? stubbs_ptr(tag_cache, loaded_bytes, ia, ic * 2U) : NULL;
					if (ptr)
					{
						int16_t candidate = stubbs_read_s16(ptr);
						if (candidate >= 0)
						{
							fallback_idle = candidate;
							break;
						}
					}
				}
			}
		}
		if (fallback_idle == (int16_t)STUBBS_NONE && anims && count > 0)
		{
			for (i = 0; i < count; i++)
			{
				char const *aname = (char const *)(anims + (size_t)i * STUBBS_ANIM_SRC_BYTES);
				if (stubbs_stristr_ci(aname, "idle") || stubbs_stristr_ci(aname, "stand"))
				{
					fallback_idle = (int16_t)i;
					break;
				}
			}
			if (fallback_idle == (int16_t)STUBBS_NONE)
				fallback_idle = 0;
		}
		for (si = 0; si < seat_count; si++)
		{
			uint8_t *seat = seats + (size_t)si * STUBBS_UNIT_SEAT_SRC_BYTES;
			char const *seat_label = (char const *)(seat + 0x00);
			int is_vehicle_seat = stubbs_stristr_ci(seat_label, "driver") || stubbs_stristr_ci(seat_label, "passenger");
			uint32_t wc_count = 0;
			uint8_t *classes = stubbs_block(tag_cache, loaded_bytes, seat + 0x58, STUBBS_WC_BYTES, &wc_count);
			uint32_t wi;

			if (classes)
			{
				for (wi = 0; wi < wc_count; wi++)
				{
					uint8_t *wc = classes + (size_t)wi * STUBBS_WC_BYTES;
					uint32_t set_count = 0;
					uint8_t *sets = stubbs_block(tag_cache, loaded_bytes, wc + 0x98, STUBBS_ANIM_SET_BYTES, &set_count);
					uint32_t out_count = 0;
					uint32_t s0_addr = 0;
					uint8_t *s0_buf = NULL;

					/* Relocate Stubbs weapon_class aiming_screen_bounds (+0x80..+0x97) to Halo 1 (+0x60..+0x77). */
					memcpy(wc + 0x60, wc + 0x80, 24);
					memset(wc + 0x78, 0, 32);

					if (sets && set_count >= 1)
					{
						uint8_t const *dir_ptrs[5];
						uint32_t dir_counts[5];
						uint32_t di;
						int16_t mapped[STUBBS_WC_MAX_ANIMS];
						uint32_t mi;

						for (di = 0; di < 5U; di++)
						{
							dir_ptrs[di] = NULL;
							dir_counts[di] = 0;
							if (di < set_count)
							{
								uint8_t const *set = sets + (size_t)di * STUBBS_ANIM_SET_BYTES;
								uint32_t ic = stubbs_read_u32(set + 0x10);
								uint32_t ia = stubbs_read_u32(set + 0x14);
								uint8_t *ptr = (ic > 0 && ic <= 256U) ?
									stubbs_ptr(tag_cache, loaded_bytes, ia, ic * 2U) : NULL;
								if (ptr)
								{
									dir_ptrs[di] = ptr;
									dir_counts[di] = ic;
									if (di == 0U)
									{
										s0_buf = ptr;
										s0_addr = ia;
									}
								}
							}
						}

						if (s0_buf && dir_counts[0] > 0)
						{
							for (mi = 0; mi < STUBBS_WC_MAX_ANIMS; mi++)
								mapped[mi] = (int16_t)STUBBS_NONE;

							mapped[0] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 0U);
							mapped[2] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 1U);
							mapped[3] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 2U);
							mapped[4] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 1U, 20U);
							mapped[5] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 2U, 20U);
							mapped[6] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 3U, 20U);
							mapped[7] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 4U, 20U);
							mapped[8] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 1U, 3U);
							mapped[9] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 2U, 3U);
							mapped[10] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 3U, 3U);
							mapped[11] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 4U, 3U);
							mapped[12] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 1U, 13U);
							mapped[16] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 7U);
							mapped[17] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 8U);
							mapped[18] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 9U);
							mapped[20] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 50U);
							mapped[21] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 54U);
							mapped[22] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 58U);
							mapped[23] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 16U);
							mapped[24] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 56U);
							mapped[25] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 14U);
							mapped[26] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 1U, 14U);
							mapped[27] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 21U);
							mapped[28] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 22U);
							mapped[29] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 23U);
							mapped[32] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 45U);
							mapped[33] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 67U);
							mapped[34] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 68U);
							mapped[35] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 1U, 5U);
							mapped[36] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 2U, 5U);
							mapped[37] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 3U, 5U);
							mapped[38] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 4U, 5U);
							mapped[39] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 32U);
							mapped[40] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 43U);
							mapped[41] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 44U);
							mapped[42] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 34U);
							mapped[46] = stubbs_anim_set_get(dir_ptrs, dir_counts, set_count, 0U, 46U);

							if (is_vehicle_seat)
							{
								if (mapped[0] == (int16_t)STUBBS_NONE && anims && count > 0)
								{
									size_t slen = strlen(seat_label);
									for (i = 0; i < count; i++)
									{
										char const *aname = (char const *)(anims + (size_t)i * STUBBS_ANIM_SRC_BYTES);
										if (slen > 0 && !_strnicmp(aname, seat_label, slen) && stubbs_stristr_ci(aname, "idle"))
										{
											mapped[0] = (int16_t)i;
											break;
										}
									}
									if (mapped[0] == (int16_t)STUBBS_NONE)
									{
										for (i = 0; i < count; i++)
										{
											char const *aname = (char const *)(anims + (size_t)i * STUBBS_ANIM_SRC_BYTES);
											if (stubbs_stristr_ci(aname, "-driver") && stubbs_stristr_ci(aname, "idle"))
											{
												mapped[0] = (int16_t)i;
												break;
											}
										}
									}
								}
								for (mi = 1U; mi < STUBBS_WC_MAX_ANIMS; mi++)
								{
									if (mapped[mi] >= 0 && anims && (uint32_t)mapped[mi] < count)
									{
										char const *aname = (char const *)(anims + (size_t)mapped[mi] * STUBBS_ANIM_SRC_BYTES);
										if (!_strnicmp(aname, "stand ", 6))
											mapped[mi] = (mi <= 11U) ? mapped[0] : (int16_t)STUBBS_NONE;
									}
								}
							}

							if (mapped[0] == (int16_t)STUBBS_NONE && fallback_idle >= 0)
								mapped[0] = fallback_idle;
							if (mapped[2] == (int16_t)STUBBS_NONE)
								mapped[2] = mapped[0];
							for (mi = 4U; mi <= 11U; mi++)
							{
								if (mapped[mi] == (int16_t)STUBBS_NONE)
									mapped[mi] = mapped[4] >= 0 ? mapped[4] : mapped[0];
							}

							out_count = dir_counts[0] > STUBBS_WC_MAX_ANIMS ? STUBBS_WC_MAX_ANIMS : dir_counts[0];
							for (mi = 0; mi < out_count; mi++)
								stubbs_write_s16(s0_buf + (size_t)mi * 2U, mapped[mi]);
						}
					}
					stubbs_write_u32(wc + 0x98, out_count);
					stubbs_write_u32(wc + 0x9C, out_count ? s0_addr : 0U);
					stubbs_write_u32(wc + 0xA0, 0U);
				}
			}
		}
		for (si = 0; si < seat_count; si++)
		{
			stubbs_move(
				seats + (size_t)si * STUBBS_UNIT_SEAT_DST_BYTES,
				seats + (size_t)si * STUBBS_UNIT_SEAT_SRC_BYTES,
				STUBBS_UNIT_SEAT_DST_BYTES);
		}
	}

	if (!anims)
		return;
	for (i = 0; i < count; i++)
	{
		uint8_t const *src = anims + (size_t)i * STUBBS_ANIM_SRC_BYTES;
		uint8_t *dst = anims + (size_t)i * STUBBS_ANIM_DST_BYTES;

		stubbs_move(dst, src, 0x38);
		stubbs_move(dst + 0x38, src + 0x40, 0x7C);
		/* Stubbs stores '&N' permutation indices at +0x2E (Halo 1's private_loop_frame_index).
		   Zero it so melee, shove, finishing-move, and hit-react animations return
		   _animation_restarted (2) and exit cleanly instead of looping forever. */
		stubbs_write_s16(dst + 0x2E, 0);
	}
}

static void stubbs_normalize_matg(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x1ACU);
	uint32_t cam_count = 0;
	uint8_t *cam;
	uint32_t mat_count;

	if (!tag)
		return;
	cam = stubbs_block(tag_cache, loaded_bytes, tag + 0x104, 20U, &cam_count);
	if (cam && cam_count >= 1)
		stubbs_move(cam, cam + 4, 16);

	mat_count = stubbs_read_u32(tag + 0x194);
	if (mat_count > STUBBS_MAX_MATERIAL_TYPES)
		stubbs_write_u32(tag + 0x194, STUBBS_MAX_MATERIAL_TYPES);
}

static void stubbs_normalize_proj(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x24CU);
	uint32_t count;

	if (!tag)
		return;
	count = stubbs_read_u32(tag + 0x240);
	if (count > STUBBS_MAX_MATERIAL_TYPES)
		stubbs_write_u32(tag + 0x240, STUBBS_MAX_MATERIAL_TYPES);
}

static void stubbs_normalize_jpt(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr,
	uint32_t name_addr)
{
	char const *name = stubbs_tag_name_ptr(tag_cache, loaded_bytes, name_addr);
	uint8_t *tag;

	if (!name || !stubbs_stristr_ci(name, "photo_flash"))
		return;
	tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x48U);
	if (!tag)
		return;
	/* Tone down bright white camera flashbulbs in a10_plaza so the frame stays readable. */
	stubbs_write_s16(tag + 0x24, 1);
	stubbs_write_f32(tag + 0x34, 0.18f);
	stubbs_write_s16(tag + 0x38, 1);
	stubbs_write_f32(tag + 0x44, 0.38f);
}

static void stubbs_write_tinted_argb_if_nonzero(
	uint8_t *argb)
{
	float a = stubbs_read_f32(argb + 0);
	float r = stubbs_read_f32(argb + 4);
	float g = stubbs_read_f32(argb + 8);
	float b = stubbs_read_f32(argb + 12);

	if (a > 0.001f || r > 0.001f || g > 0.001f || b > 0.001f)
	{
		stubbs_write_f32(argb + 0, 0.30f);
		stubbs_write_f32(argb + 4, 0.15f);
		stubbs_write_f32(argb + 8, 0.48f);
		stubbs_write_f32(argb + 12, 0.55f);
	}
}

static void stubbs_normalize_sotr(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr,
	uint32_t name_addr)
{
	char const *name = stubbs_tag_name_ptr(tag_cache, loaded_bytes, name_addr);
	uint8_t *tag;
	uint32_t count = 0;
	uint8_t *stages;
	uint32_t i;

	if (!name || !stubbs_stristr_ci(name, "wye") || !stubbs_stristr_ci(name, "forcefield"))
		return;
	tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x6CU);
	if (!tag)
		return;
	stages = stubbs_block(tag_cache, loaded_bytes, tag + 0x60, 0x70U, &count);
	if (!stages)
		return;
	for (i = 0; i < count; i++)
	{
		uint8_t *stage = stages + (size_t)i * 0x70U;
		stubbs_write_tinted_argb_if_nonzero(stage + 0x0C);
		stubbs_write_tinted_argb_if_nonzero(stage + 0x1C);
		if (stubbs_read_s16(stage + 0x56) >= 2)
			stubbs_write_s16(stage + 0x56, 0);
	}
}

static void stubbs_normalize_coll(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr,
	uint32_t name_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x298U);
	char const *name = stubbs_tag_name_ptr(tag_cache, loaded_bytes, name_addr);
	uint32_t count = 0;
	uint8_t *elems;
	uint32_t i;

	if (!tag)
		return;
	if (name && stubbs_stristr_ci(name, "wye"))
	{
		/* Ensure Wye scientist collision/model shield regions vanish on death or shield depletion. */
		stubbs_write_u32(tag + 0x00, stubbs_read_u32(tag + 0x00) | 0x14U);
	}
	elems = stubbs_block(tag_cache, loaded_bytes, tag + 0x234, STUBBS_COLL_MAT_SRC_BYTES, &count);
	if (elems)
	{
		for (i = 0; i < count; i++)
		{
			uint8_t const *src = elems + (size_t)i * STUBBS_COLL_MAT_SRC_BYTES;
			uint8_t *dst = elems + (size_t)i * STUBBS_COLL_MAT_DST_BYTES;
			int16_t mat_type;

			stubbs_move(dst, src, 0x3C);
			memcpy(dst + 0x3C, src + 0x4C, 4);
			memset(dst + 0x40, 0, 8);
			mat_type = stubbs_read_s16(dst + 0x24);
			if (mat_type < 0 || mat_type >= STUBBS_MAX_MATERIAL_TYPES)
				stubbs_write_s16(dst + 0x24, 0);
		}
	}

	elems = stubbs_block(tag_cache, loaded_bytes, tag + 0x240, STUBBS_COLL_REG_SRC_BYTES, &count);
	if (elems)
	{
		for (i = 0; i < count; i++)
		{
			uint8_t const *src = elems + (size_t)i * STUBBS_COLL_REG_SRC_BYTES;
			uint8_t *dst = elems + (size_t)i * STUBBS_COLL_REG_DST_BYTES;
			uint32_t perm_count = 0;
			uint8_t *perms = stubbs_block(tag_cache, loaded_bytes, src + 0xD4, STUBBS_COLL_PERM_SRC_BYTES, &perm_count);
			uint32_t pi;

			if (perms)
			{
				for (pi = 0; pi < perm_count; pi++)
				{
					stubbs_move(
						perms + (size_t)pi * STUBBS_COLL_PERM_DST_BYTES,
						perms + (size_t)pi * STUBBS_COLL_PERM_SRC_BYTES,
						STUBBS_COLL_PERM_DST_BYTES);
				}
			}
			stubbs_move(dst, src, 0x38);
			stubbs_move(dst + 0x38, src + 0x88, 16);
			stubbs_move(dst + 0x48, src + 0xD4, 12);
		}
	}
}

static int16_t stubbs_remap_hs_type(
	int16_t t)
{
	/* Stubbs inserts _hs_type_image_effect at 32 (shifting 33..37 by +1)
	   and _hs_type_enum_ai_disguise at 38 (shifting 39..50 by +2). */
	if (t == 32 || t == 38)
		return 7; /* _hs_type_short_integer (inert Stubbs-only literal) */
	if (t >= 33 && t <= 37)
		return (int16_t)(t - 1);
	if (t >= 39 && t <= 50)
		return (int16_t)(t - 2);
	return t;
}

static void stubbs_normalize_scnr(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x5B0U);
	uint32_t title_count = 0;
	uint8_t *titles;
	uint32_t ti;
	uint32_t enc_count = 0;
	uint8_t *encs;
	uint32_t ei;
	uint32_t script_count = 0;
	uint8_t *scripts;
	uint32_t global_count = 0;
	uint8_t *globals;
	uint32_t syn_size;
	uint32_t syn_addr;

	if (!tag)
		return;
	/* Repack Stubbs cutscene_chapter_titles from 0x104 -> 0x60 bytes */
	titles = stubbs_block(tag_cache, loaded_bytes, tag + 0x4FC, STUBBS_SCNR_TITLE_SRC_BYTES, &title_count);
	if (titles)
	{
		for (ti = 0; ti < title_count; ti++)
		{
			uint8_t const *src = titles + (size_t)ti * STUBBS_SCNR_TITLE_SRC_BYTES;
			uint8_t *dst = titles + (size_t)ti * STUBBS_SCNR_TITLE_DST_BYTES;

			if (ti < STUBBS_MAX_TITLE_BITMAPS)
			{
				uint32_t bgroup = stubbs_read_u32(src + 0x50);
				int32_t btag = stubbs_read_s32(src + 0x5C);
				stubbs_registry.title_bitmaps[ti] = (bgroup == 'bitm' && btag != 0 && btag != STUBBS_NONE) ? btag : STUBBS_NONE;
				stubbs_registry.title_bitmap_count = (int)(ti + 1U);
			}
			stubbs_move(dst, src, 0x50U);
			memset(dst + 0x50U, 0, STUBBS_SCNR_TITLE_DST_BYTES - 0x50U);
		}
	}
	else
	{
		stubbs_write_u32(tag + 0x4FC, 0);
		stubbs_write_u32(tag + 0x500, 0);
	}

	encs = stubbs_block(tag_cache, loaded_bytes, tag + 0x42C, STUBBS_SCNR_ENCOUNTER_BYTES, &enc_count);
	if (encs)
	{
		for (ei = 0; ei < enc_count; ei++)
		{
			uint8_t *enc = encs + (size_t)ei * STUBBS_SCNR_ENCOUNTER_BYTES;
			int16_t team = stubbs_read_s16(enc + 0x24);
			uint32_t sq_count = 0;
			uint8_t *squads = stubbs_block(tag_cache, loaded_bytes, enc + 0x80, STUBBS_SCNR_SQUAD_BYTES, &sq_count);
			uint32_t si;

			stubbs_write_s16(enc + 0x24, stubbs_remap_team(team));

			if (!squads)
				continue;
			for (si = 0; si < sq_count; si++)
			{
				uint8_t *sq = squads + (size_t)si * STUBBS_SCNR_SQUAD_BYTES;
				int16_t init_st = stubbs_read_s16(sq + 0x24);
				int16_t def_st = stubbs_read_s16(sq + 0x26);

				if (init_st < STUBBS_NONE || init_st >= STUBBS_MAX_ACTOR_STATES)
					stubbs_write_s16(sq + 0x24, STUBBS_NONE);
				if (def_st < STUBBS_NONE || def_st >= STUBBS_MAX_ACTOR_STATES)
					stubbs_write_s16(sq + 0x26, STUBBS_NONE);
			}
		}
	}

	scripts = stubbs_block(tag_cache, loaded_bytes, tag + 0x49C, STUBBS_SCNR_SCRIPT_BYTES, &script_count);
	if (scripts)
	{
		uint32_t si;
		for (si = 0; si < script_count; si++)
		{
			uint8_t *sc = scripts + (size_t)si * STUBBS_SCNR_SCRIPT_BYTES;
			stubbs_write_s16(sc + 0x22, stubbs_remap_hs_type(stubbs_read_s16(sc + 0x22)));
		}
	}

	globals = stubbs_block(tag_cache, loaded_bytes, tag + 0x4A8, STUBBS_SCNR_GLOBAL_BYTES, &global_count);
	if (globals)
	{
		uint32_t gi;
		for (gi = 0; gi < global_count; gi++)
		{
			uint8_t *gl = globals + (size_t)gi * STUBBS_SCNR_GLOBAL_BYTES;
			stubbs_write_s16(gl + 0x20, stubbs_remap_hs_type(stubbs_read_s16(gl + 0x20)));
		}
	}

	syn_size = stubbs_read_u32(tag + 0x474);
	syn_addr = stubbs_read_u32(tag + 0x480);
	if (syn_size >= STUBBS_HS_SYNTAX_HDR_BYTES && syn_addr != 0U)
	{
		uint8_t *syn = stubbs_ptr(tag_cache, loaded_bytes, syn_addr, syn_size);
		if (syn)
		{
			uint16_t node_count = (uint16_t)stubbs_read_s16(syn + 0x2E);
			if ((uint64_t)STUBBS_HS_SYNTAX_HDR_BYTES +
				(uint64_t)node_count * (uint64_t)STUBBS_HS_SYNTAX_NODE_BYTES <= (uint64_t)syn_size)
			{
				uint16_t ni;
				for (ni = 0; ni < node_count; ni++)
				{
					uint8_t *node = syn + STUBBS_HS_SYNTAX_HDR_BYTES +
						(size_t)ni * STUBBS_HS_SYNTAX_NODE_BYTES;
					uint16_t salt = (uint16_t)stubbs_read_s16(node + 0x00);
					int16_t orig_type;
					int16_t new_type;
					uint16_t flags;

					if (salt == 0U)
						continue;
					orig_type = stubbs_read_s16(node + 0x04);
					new_type = stubbs_remap_hs_type(orig_type);
					stubbs_write_s16(node + 0x04, new_type);
					flags = (uint16_t)stubbs_read_s16(node + 0x06);
					if ((flags & 1U) != 0U && (flags & 4U) == 0U && orig_type != 2)
					{
						int16_t ctype = stubbs_read_s16(node + 0x02);
						if (orig_type == 32)
						{
							int32_t raw_handle = stubbs_read_s32(node + 0x10);
							int16_t imef_idx = STUBBS_NONE;
							int k;

							for (k = 0; k < stubbs_registry.imef_count; k++)
							{
								if (stubbs_registry.imef_table[k].tag_handle == raw_handle)
								{
									imef_idx = (int16_t)k;
									break;
								}
							}
							stubbs_write_s16(node + 0x02, 7);
							stubbs_write_s32(node + 0x10, (int32_t)imef_idx);
						}
						else if (orig_type == 38)
						{
							/* Preserve disguise enum value (1=possessed, 2=zombie) as short_integer */
							stubbs_write_s16(node + 0x02, 7);
							stubbs_write_u32(node + 0x10, (uint32_t)(uint16_t)stubbs_read_s16(node + 0x10));
						}
						else
						{
							stubbs_write_s16(node + 0x02, stubbs_remap_hs_type(ctype));
							if (new_type == 33)
							{
								int16_t team_val = stubbs_read_s16(node + 0x10);
								stubbs_write_s16(node + 0x10, stubbs_remap_team(team_val));
							}
							else if (new_type == 34)
							{
								int16_t st_val = stubbs_read_s16(node + 0x10);
								if (st_val < 0 || st_val >= 12)
									stubbs_write_s16(node + 0x10, 2);
							}
						}
					}
				}
			}
		}
	}
}

static void stubbs_normalize_snd(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr)
{
	static uint8_t const valid_classes[51] =
	{
		1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0,
		0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 0, 1, 1,
		1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 1
	};
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x10U);
	int16_t cls;

	if (!tag)
		return;
	cls = stubbs_read_s16(tag + 0x04);
	if (cls < 0)
		cls = 0;
	if (cls > STUBBS_MAX_SOUND_CLASS)
		cls = STUBBS_MAX_SOUND_CLASS;
	while (cls > 0 && !valid_classes[cls])
		cls--;
	stubbs_write_s16(tag + 0x04, cls);
}

static void stubbs_normalize_wphi(
	uint8_t *tag_cache,
	uint32_t loaded_bytes,
	uint32_t data_addr)
{
	uint8_t *tag = stubbs_ptr(tag_cache, loaded_bytes, data_addr, 0x17CU);

	if (!tag)
		return;
	/* Stubbs stores flags + 'imef' tag_reference at wphi+0xAC instead of Halo 1's screen_effects block */
	memset(tag + 0x0AC, 0, 12);
}

static void stubbs_collect_imef_prepass(
	uint8_t const *tag_cache,
	uint32_t loaded_bytes,
	int32_t tag_count)
{
	int32_t i;

	for (i = 0; i < tag_count && stubbs_registry.imef_count < STUBBS_MAX_IMEF_EFFECTS; i++)
	{
		uint8_t const *entry = tag_cache + 0x28U + (size_t)i * 0x20U;
		uint32_t group_tag = stubbs_read_u32(entry + 0x00);
		int32_t handle = stubbs_read_s32(entry + 0x0C);
		uint32_t name_addr = stubbs_read_u32(entry + 0x10);
		uint32_t data_addr = stubbs_read_u32(entry + 0x14);
		char const *name = stubbs_tag_name_ptr(tag_cache, loaded_bytes, name_addr);
		char const *bare = name ? stubbs_bare_tag_name(name) : NULL;
		uint8_t const *tag;
		struct stubbs_imef_entry *im;

		if (group_tag != 'imef' || data_addr == 0U || handle == STUBBS_NONE || !bare)
			continue;
		tag = (uint8_t const *)stubbs_ptr((uint8_t *)tag_cache, loaded_bytes, data_addr, 0x64U);
		if (!tag)
			continue;
		im = &stubbs_registry.imef_table[stubbs_registry.imef_count];
		memset(im, 0, sizeof(*im));
		im->tag_handle = handle;
		strncpy(im->name, bare, sizeof(im->name) - 1);
		im->name[sizeof(im->name) - 1] = '\0';
		im->flags = stubbs_read_u32(tag + 0x3C);
		im->tint_r = stubbs_read_f32(tag + 0x24);
		im->tint_g = stubbs_read_f32(tag + 0x28);
		im->tint_b = stubbs_read_f32(tag + 0x2C);
		im->intensity = stubbs_read_f32(tag + 0x54);
		im->contrast = stubbs_read_f32(tag + 0x50);
		if (!_stricmp(bare, "hand_warp"))
			stubbs_registry.imef_hand_warp_idx = stubbs_registry.imef_count;
		else if (!_stricmp(bare, "head"))
			stubbs_registry.imef_head_idx = stubbs_registry.imef_count;
		stubbs_registry.imef_count++;
	}
}

static void stubbs_populate_registry(
	uint8_t const *tag_cache,
	uint32_t loaded_bytes,
	int32_t tag_count)
{
	struct
	{
		int32_t handle;
		char const *bare;
	} bipeds[256];
	struct
	{
		int32_t handle;
		char const *bare;
	} actvs[256];
	struct
	{
		int32_t handle;
		char const *bare;
	} limbs[STUBBS_MAX_LIMB_WEAPONS];
	int biped_n = 0;
	int actv_n = 0;
	int limb_n = 0;
	int32_t i;
	int a;
	int b;

	for (i = 0; i < tag_count; i++)
	{
		uint8_t const *entry = tag_cache + 0x28U + (size_t)i * 0x20U;
		uint32_t group_tag = stubbs_read_u32(entry + 0x00);
		int32_t handle = stubbs_read_s32(entry + 0x0C);
		uint32_t name_addr = stubbs_read_u32(entry + 0x10);
		uint32_t data_addr = stubbs_read_u32(entry + 0x14);
		char const *name = stubbs_tag_name_ptr(tag_cache, loaded_bytes, name_addr);
		char const *bare = name ? stubbs_bare_tag_name(name) : NULL;

		if (data_addr == 0U || !name || handle == STUBBS_NONE)
			continue;

		switch (group_tag)
		{
		case 'bipd':
		{
			int is_zombie = stubbs_stristr_ci(bare, "_zombie");
			int is_hand = !_stricmp(bare, "hand");
			int is_stubbs = (!_stricmp(bare, "stubbs") || (!_stricmp(bare, "young_stubbs") && stubbs_registry.stubbs_biped_tag == STUBBS_NONE));

			if (biped_n < (int)(sizeof(bipeds) / sizeof(bipeds[0])))
			{
				bipeds[biped_n].handle = handle;
				bipeds[biped_n].bare = bare;
				biped_n++;
			}
			if (!_stricmp(bare, "stubbs"))
				stubbs_registry.stubbs_biped_tag = handle;
			else if (is_stubbs)
				stubbs_registry.stubbs_biped_tag = handle;
			else if (is_hand && stubbs_registry.hand_biped_tag == STUBBS_NONE)
				stubbs_registry.hand_biped_tag = handle;
			else if (is_zombie)
			{
				if (stubbs_registry.zombie_biped_count < STUBBS_MAX_ZOMBIE_BIPEDS)
					stubbs_registry.zombie_bipeds[stubbs_registry.zombie_biped_count++] = handle;
			}
			else if (!stubbs_stristr_ci(bare, "wye_cinema") &&
				!stubbs_stristr_ci(bare, "sheep") &&
				!stubbs_stristr_ci(bare, "pumpbot"))
			{
				if (stubbs_registry.human_biped_count < STUBBS_MAX_HUMAN_BIPEDS)
					stubbs_registry.human_bipeds[stubbs_registry.human_biped_count++] = handle;
			}
			break;
		}
		case 'vehi':
			if (!_stricmp(bare, "head"))
				stubbs_registry.head_vehi_tag = handle;
			else if (stubbs_stristr_ci(name, "vehicles\\") && !stubbs_stristr_ci(bare, "_ui"))
			{
				if (stubbs_registry.mp_vehicle_count < STUBBS_MAX_MP_VEHICLES)
					stubbs_registry.mp_vehicles[stubbs_registry.mp_vehicle_count++] = handle;
			}
			break;
		case 'proj':
			if (stubbs_stristr_ci(name, "gut_grenade") && stubbs_registry.gut_grenade_proj_tag == STUBBS_NONE)
				stubbs_registry.gut_grenade_proj_tag = handle;
			else if (!_stricmp(bare, "spew") && stubbs_registry.spew_proj_tag == STUBBS_NONE)
				stubbs_registry.spew_proj_tag = handle;
			break;
		case 'actv':
			if (actv_n < (int)(sizeof(actvs) / sizeof(actvs[0])))
			{
				actvs[actv_n].handle = handle;
				actvs[actv_n].bare = bare;
				actv_n++;
			}
			if (stubbs_stristr_ci(bare, "_zombie") && stubbs_registry.default_zombie_actv_tag == STUBBS_NONE)
				stubbs_registry.default_zombie_actv_tag = handle;
			break;
		case 'effe':
			if (!_stricmp(bare, "flatulence") && stubbs_registry.flatulence_effe_tag == STUBBS_NONE)
				stubbs_registry.flatulence_effe_tag = handle;
			else if (!_stricmp(bare, "gut_grenade_detonation") && stubbs_registry.gut_detonation_effe_tag == STUBBS_NONE)
				stubbs_registry.gut_detonation_effe_tag = handle;
			else if (!_stricmp(bare, "gut_ready") && stubbs_registry.gut_ready_effe_tag == STUBBS_NONE)
				stubbs_registry.gut_ready_effe_tag = handle;
			else if (!_stricmp(bare, "gut_throw") && stubbs_registry.gut_throw_effe_tag == STUBBS_NONE)
				stubbs_registry.gut_throw_effe_tag = handle;
			else if (!_stricmp(bare, "hand_ready") && stubbs_registry.hand_ready_effe_tag == STUBBS_NONE)
				stubbs_registry.hand_ready_effe_tag = handle;
			else if (!_stricmp(bare, "hand_throw") && stubbs_registry.hand_throw_effe_tag == STUBBS_NONE)
				stubbs_registry.hand_throw_effe_tag = handle;
			else if (!_stricmp(bare, "spew_detonation") && stubbs_registry.spew_detonation_effe_tag == STUBBS_NONE)
				stubbs_registry.spew_detonation_effe_tag = handle;
			else if (!_stricmp(bare, "braineating") && stubbs_registry.brain_eat_effe_tag == STUBBS_NONE)
				stubbs_registry.brain_eat_effe_tag = handle;
			else if (!_stricmp(bare, "braineating_stealthkill") && stubbs_registry.brain_eat_stealth_effe_tag == STUBBS_NONE)
				stubbs_registry.brain_eat_stealth_effe_tag = handle;
			else if (!_stricmp(bare, "braineating_airbornekill1") && stubbs_registry.brain_eat_airborne_effe_tag == STUBBS_NONE)
				stubbs_registry.brain_eat_airborne_effe_tag = handle;
			else if (!_stricmp(bare, "vomit") && stubbs_registry.vomit_effe_tag == STUBBS_NONE)
				stubbs_registry.vomit_effe_tag = handle;
			else if (!_stricmp(bare, "hit_spray") && stubbs_stristr_ci(name, "limbs\\") && stubbs_registry.limb_hit_effe_tag == STUBBS_NONE)
				stubbs_registry.limb_hit_effe_tag = handle;
			break;
		case 'jpt!':
			if ((!_stricmp(bare, "gas_wave") || !_stricmp(bare, "flatulence_rumble")) &&
				stubbs_registry.flatulence_jpt_tag == STUBBS_NONE)
			{
				stubbs_registry.flatulence_jpt_tag = handle;
			}
			else if ((!_stricmp(bare, "gut_blast") || !_stricmp(bare, "blast_area")) &&
				stubbs_registry.gut_jpt_tag == STUBBS_NONE)
			{
				stubbs_registry.gut_jpt_tag = handle;
			}
			else if (!_stricmp(bare, "gut_attach") && stubbs_registry.gut_attach_jpt_tag == STUBBS_NONE)
				stubbs_registry.gut_attach_jpt_tag = handle;
			else if (stubbs_stristr_ci(name, "head") && stubbs_registry.head_jpt_tag == STUBBS_NONE)
				stubbs_registry.head_jpt_tag = handle;
			else if ((!_stricmp(bare, "zombie_special_melee") || !_stricmp(bare, "zombie_melee")) &&
				stubbs_registry.brain_eat_jpt_tag == STUBBS_NONE)
			{
				stubbs_registry.brain_eat_jpt_tag = handle;
			}
			else if (!_stricmp(bare, "melee") && stubbs_stristr_ci(name, "stubbs\\"))
				stubbs_registry.melee_jpt_tags[0] = handle;
			else if (!_stricmp(bare, "melee_combo2") && stubbs_stristr_ci(name, "stubbs\\"))
				stubbs_registry.melee_jpt_tags[1] = handle;
			else if (!_stricmp(bare, "melee_combo3") && stubbs_stristr_ci(name, "stubbs\\"))
				stubbs_registry.melee_jpt_tags[2] = handle;
			else if (!_stricmp(bare, "limb_damage"))
				stubbs_registry.limb_jpt_tag = handle;
			break;
		case 'weap':
			if (stubbs_stristr_ci(name, "limbs\\"))
			{
				if (stubbs_registry.limb_weapon_count < STUBBS_MAX_LIMB_WEAPONS)
					stubbs_registry.limb_weapons[stubbs_registry.limb_weapon_count++] = handle;
				if (limb_n < STUBBS_MAX_LIMB_WEAPONS)
				{
					limbs[limb_n].handle = handle;
					limbs[limb_n].bare = bare;
					limb_n++;
				}
			}
			else if (stubbs_stristr_ci(name, "spew\\spew") || stubbs_stristr_ci(name, "peepee"))
			{
				if (stubbs_registry.spew_weap_tag == STUBBS_NONE)
					stubbs_registry.spew_weap_tag = handle;
			}
			else if (!stubbs_stristr_ci(name, "loader") &&
				stubbs_registry.mp_weapon_count < STUBBS_MAX_MP_WEAPONS)
			{
				stubbs_registry.mp_weapons[stubbs_registry.mp_weapon_count++] = handle;
			}
			break;
		case 'snd!':
			if (stubbs_stristr_ci(name, "whistle") && stubbs_registry.whistle_snd_tag == STUBBS_NONE)
				stubbs_registry.whistle_snd_tag = handle;
			break;
		default:
			break;
		}
	}

	if (stubbs_registry.head_jpt_tag == STUBBS_NONE)
		stubbs_registry.head_jpt_tag = stubbs_registry.gut_jpt_tag;

	/* Pair <base> biped with <base>_zombie biped, <base>_zombie actv, and <base>_armleft weapon. */
	for (a = 0; a < biped_n && stubbs_registry.conversion_count < STUBBS_MAX_CONVERSIONS; a++)
	{
		size_t blen = strlen(bipeds[a].bare);

		if (stubbs_stristr_ci(bipeds[a].bare, "_zombie"))
			continue;
		for (b = 0; b < biped_n; b++)
		{
			if (strlen(bipeds[b].bare) == blen + 7U &&
				!_strnicmp(bipeds[b].bare, bipeds[a].bare, blen) &&
				!_stricmp(bipeds[b].bare + blen, "_zombie"))
			{
				int cidx = stubbs_registry.conversion_count;
				int k;

				stubbs_registry.conversions[cidx].human_tag_index = bipeds[a].handle;
				stubbs_registry.conversions[cidx].zombie_tag_index = bipeds[b].handle;
				stubbs_registry.conversion_zombie_actv[cidx] = STUBBS_NONE;
				stubbs_registry.conversion_limb_weap[cidx] = STUBBS_NONE;
				for (k = 0; k < actv_n; k++)
				{
					if (strlen(actvs[k].bare) == blen + 7U &&
						!_strnicmp(actvs[k].bare, bipeds[a].bare, blen) &&
						!_stricmp(actvs[k].bare + blen, "_zombie"))
					{
						stubbs_registry.conversion_zombie_actv[cidx] = actvs[k].handle;
						break;
					}
				}
				for (k = 0; k < limb_n; k++)
				{
					if (!_strnicmp(limbs[k].bare, bipeds[a].bare, blen) &&
						limbs[k].bare[blen] == '_')
					{
						stubbs_registry.conversion_limb_weap[cidx] = limbs[k].handle;
						break;
					}
				}
				stubbs_registry.conversion_count++;
				break;
			}
		}
	}
	stubbs_registry.valid = 1;
}

/* ---------- public code */

struct stubbs_map_registry const *stubbs_cache_registry_get(
	void)
{
	return &stubbs_registry;
}

void stubbs_cache_registry_reset(
	void)
{
	stubbs_registry_reset_fields();
}

int16_t stubbs_cache_find_possess_seat(
	int32_t unit_tag_index)
{
	int i;

	if (!stubbs_registry.valid || unit_tag_index == STUBBS_NONE)
		return STUBBS_NONE;
	for (i = 0; i < stubbs_registry.possess_seat_count; i++)
	{
		if (stubbs_registry.possess_seats[i].unit_tag_index == unit_tag_index)
			return stubbs_registry.possess_seats[i].seat_index;
	}
	return STUBBS_NONE;
}

int32_t stubbs_cache_find_zombie_conversion(
	int32_t human_biped_tag_index)
{
	int i;

	if (!stubbs_registry.valid || human_biped_tag_index == STUBBS_NONE)
		return STUBBS_NONE;
	for (i = 0; i < stubbs_registry.conversion_count; i++)
	{
		if (stubbs_registry.conversions[i].human_tag_index == human_biped_tag_index)
			return stubbs_registry.conversions[i].zombie_tag_index;
	}
	return STUBBS_NONE;
}

int32_t stubbs_cache_find_zombie_actv(
	int32_t human_biped_tag_index)
{
	int i;

	if (!stubbs_registry.valid)
		return STUBBS_NONE;
	if (human_biped_tag_index != STUBBS_NONE)
	{
		for (i = 0; i < stubbs_registry.conversion_count; i++)
		{
			if (stubbs_registry.conversions[i].human_tag_index == human_biped_tag_index &&
				stubbs_registry.conversion_zombie_actv[i] != STUBBS_NONE)
			{
				return stubbs_registry.conversion_zombie_actv[i];
			}
		}
	}
	return stubbs_registry.default_zombie_actv_tag;
}

int32_t stubbs_cache_find_limb_weapon(
	int32_t victim_biped_tag_index)
{
	int i;

	if (!stubbs_registry.valid)
		return STUBBS_NONE;
	if (victim_biped_tag_index != STUBBS_NONE)
	{
		for (i = 0; i < stubbs_registry.conversion_count; i++)
		{
			if (stubbs_registry.conversions[i].human_tag_index == victim_biped_tag_index &&
				stubbs_registry.conversion_limb_weap[i] != STUBBS_NONE)
			{
				return stubbs_registry.conversion_limb_weap[i];
			}
		}
	}
	return stubbs_registry.limb_weapon_count > 0 ? stubbs_registry.limb_weapons[0] : STUBBS_NONE;
}

struct stubbs_imef_entry const *stubbs_cache_get_imef(
	short imef_index)
{
	if (!stubbs_registry.valid || imef_index < 0 || imef_index >= stubbs_registry.imef_count)
		return NULL;
	return &stubbs_registry.imef_table[imef_index];
}

char const *stubbs_cache_find_actv_variant(
	int32_t actv_tag_index)
{
	int i;

	if (actv_tag_index == STUBBS_NONE)
		return NULL;
	for (i = 0; i < stubbs_registry.actv_variant_count; i++)
	{
		if (stubbs_registry.actv_variants[i].actv_tag_index == actv_tag_index)
			return stubbs_registry.actv_variants[i].variant_name;
	}
	return NULL;
}

int32_t stubbs_cache_get_title_bitmap(
	short title_index)
{
	if (!stubbs_registry.valid || title_index < 0 || title_index >= stubbs_registry.title_bitmap_count)
		return STUBBS_NONE;
	return stubbs_registry.title_bitmaps[title_index];
}

int stubbs_cache_normalize(
	uint8_t *tag_cache,
	uint32_t loaded_bytes)
{
	int32_t tag_count;
	int32_t i;

	stubbs_registry_reset_fields();
	if (!tag_cache || loaded_bytes < 0x28U)
		return 0;
	memcpy(&tag_count, tag_cache + 0x0C, sizeof(tag_count));
	if (tag_count <= 0 || (uint64_t)tag_count > (uint64_t)((loaded_bytes - 0x28U) / 0x20U))
		return 0;

	stubbs_collect_imef_prepass(tag_cache, loaded_bytes, tag_count);

	for (i = 0; i < tag_count; i++)
	{
		uint8_t const *entry = tag_cache + 0x28U + (size_t)i * 0x20U;
		uint32_t group_tag = stubbs_read_u32(entry + 0x00);
		int32_t tag_handle = stubbs_read_s32(entry + 0x0C);
		uint32_t name_addr = stubbs_read_u32(entry + 0x10);
		uint32_t data_addr = stubbs_read_u32(entry + 0x14);

		if (data_addr == 0)
			continue;

		switch (group_tag)
		{
		case 'bipd':
			stubbs_normalize_unit_tag(tag_cache, loaded_bytes, tag_handle, data_addr, name_addr, 1);
			break;
		case 'vehi':
			stubbs_normalize_unit_tag(tag_cache, loaded_bytes, tag_handle, data_addr, name_addr, 0);
			break;
		case 'actr':
			stubbs_normalize_actr(tag_cache, loaded_bytes, data_addr);
			break;
		case 'actv':
			stubbs_normalize_actv(tag_cache, loaded_bytes, tag_handle, data_addr);
			break;
		case 'antr':
			stubbs_normalize_antr(tag_cache, loaded_bytes, data_addr, name_addr);
			break;
		case 'matg':
			stubbs_normalize_matg(tag_cache, loaded_bytes, data_addr);
			break;
		case 'proj':
			stubbs_normalize_proj(tag_cache, loaded_bytes, data_addr);
			break;
		case 'coll':
			stubbs_normalize_coll(tag_cache, loaded_bytes, data_addr, name_addr);
			break;
		case 'jpt!':
			stubbs_normalize_jpt(tag_cache, loaded_bytes, data_addr, name_addr);
			break;
		case 'sotr':
			stubbs_normalize_sotr(tag_cache, loaded_bytes, data_addr, name_addr);
			break;
		case 'scnr':
			stubbs_normalize_scnr(tag_cache, loaded_bytes, data_addr);
			break;
		case 'wphi':
			stubbs_normalize_wphi(tag_cache, loaded_bytes, data_addr);
			break;
		case 'snd!':
			stubbs_normalize_snd(tag_cache, loaded_bytes, data_addr);
			break;
		default:
			break;
		}
	}

	stubbs_populate_registry(tag_cache, loaded_bytes, tag_count);
	return 1;
}

void stubbs_sbsp_normalize(
	uint8_t *bsp,
	uint32_t bsp_size,
	uint32_t bsp_addr)
{
	uint32_t root_addr;
	uint32_t root_off;
	uint8_t *root;
	uint32_t cluster_count;
	uint32_t cluster_addr;
	uint32_t cluster_off;
	uint32_t i;

	if (!bsp || bsp_size < 0x18U)
		return;
	root_addr = stubbs_read_u32(bsp + 0x00);
	if (root_addr < bsp_addr)
		return;
	root_off = root_addr - bsp_addr;
	if ((uint64_t)root_off + 0x288U > (uint64_t)bsp_size)
		return;
	root = bsp + root_off;

	cluster_count = stubbs_read_u32(root + 0x134);
	cluster_addr = stubbs_read_u32(root + 0x138);
	if (cluster_count == 0U || cluster_addr < bsp_addr)
		return;
	cluster_off = cluster_addr - bsp_addr;
	if ((uint64_t)cluster_off + (uint64_t)cluster_count * 0x68U > (uint64_t)bsp_size)
		return;

	for (i = 0; i < cluster_count; i++)
	{
		uint8_t *c = bsp + cluster_off + (size_t)i * 0x68U;

		if (stubbs_read_u32(c + 0x48) == 0U && stubbs_read_u32(c + 0x44) != 0U)
			stubbs_write_u32(c + 0x44, 0U);
	}
}
