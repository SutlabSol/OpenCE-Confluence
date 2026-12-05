/*
SPV3_EXTRACTOR.H

Clean-room C89 streaming SPV3 distribution extractor for OpenCE Confluence.
Reads SPV3's data\manifest.bin (raw deflate XML) and extracts only the
required runtime payloads (.yelo maps, bitmaps.map, sounds.map, loc.map,
Bink videos, and SPV3 Lua runtime scripts) into isolated spv3_maps\
via atomic .part staging and running CRC-32 verification.
*/

#ifndef __SPV3_EXTRACTOR_H
#define __SPV3_EXTRACTOR_H

#include "cseries.h"

#define SPV3_MAX_PLAN_ENTRIES 256
#define SPV3_LOG_LINES 6

enum spv3_extract_state
{
	SPV3_EXTRACT_IDLE = 0,
	SPV3_EXTRACT_PROBING,
	SPV3_EXTRACT_RUNNING,
	SPV3_EXTRACT_DONE,
	SPV3_EXTRACT_CANCELLED,
	SPV3_EXTRACT_ERROR
};

enum spv3_entry_kind
{
	SPV3_ENTRY_MAP = 0,
	SPV3_ENTRY_RESOURCE,
	SPV3_ENTRY_BINK,
	SPV3_ENTRY_LUA
};

struct spv3_extract_entry
{
	char uuid_bin[96];
	char rel_dest[160];
	unsigned long long compressed_size;
	unsigned long long expected_size;
	unsigned long long zip_lfh_offset;
	unsigned long long zip_comp_size;
	unsigned long long zip_uncomp_size;
	unsigned short zip_method;
	unsigned char kind;
	boolean already_present;
};

struct spv3_extract_plan
{
	char source_data_dir[512];
	char dest_spv3_dir[512];
	boolean valid;
	boolean source_is_zip;
	char error_message[256];
	int total_packages_in_manifest;
	int skipped_non_runtime;
	int entry_count;
	int maps_count;
	int resources_count;
	int bink_count;
	int lua_count;
	int already_present_count;
	int remaining_count;
	unsigned long long total_bytes;
	unsigned long long remaining_bytes;
	unsigned long long disk_free_bytes;
	boolean insufficient_space;
	boolean missing_bins;
	struct spv3_extract_entry entries[SPV3_MAX_PLAN_ENTRIES];
};

struct spv3_extract_progress
{
	int state;
	char source_data_dir[512];
	char dest_spv3_dir[512];
	char current_file[128];
	char current_status[96];
	char error_message[256];
	int files_done;
	int files_total;
	unsigned long long bytes_done;
	unsigned long long bytes_total;
	unsigned long long file_bytes_done;
	unsigned long long file_bytes_total;
	int log_count;
	char log_lines[SPV3_LOG_LINES][128];
};

/* Finds SPV3's data\manifest.bin directory from config, user selection, or common
 * relative paths. Returns TRUE when out_data_dir is populated. */
boolean spv3_extract_find_installer(char *out_data_dir, unsigned long cap);

/* Overrides the installer directory (accepts either <root> containing data\manifest.bin
 * or <root>\data containing manifest.bin). Returns TRUE if manifest.bin exists there. */
boolean spv3_extract_set_source_dir(char const *picked_dir);

/* Clears any manually set source dir override. */
void spv3_extract_clear_source_dir(void);

/* Translates d:\spv3_maps (respecting GAME MAPS\) to host filesystem path. */
void spv3_extract_default_dest_dir(char *out_dest_dir, unsigned long cap);

/* Parses manifest.bin, classifies required runtime entries, checks free disk space,
 * and marks any already-extracted files whose sizes match. */
boolean spv3_extract_probe(
	char const *source_data_dir,
	char const *dest_spv3_dir,
	struct spv3_extract_plan *out_plan);

/* Starts background extraction thread for all non-present entries in `plan`. */
boolean spv3_extract_start(struct spv3_extract_plan const *plan);

/* Synchronous extraction helper (used by CLI / automated verification tests). */
boolean spv3_extract_run_sync(struct spv3_extract_plan const *plan, int max_files);

/* Copies a thread-safe progress snapshot. */
void spv3_extract_poll(struct spv3_extract_progress *out_progress);

/* Requests clean cancellation (deletes incomplete .part file, keeps finished files). */
void spv3_extract_cancel(void);

/* Resets finished/cancelled/error state back to IDLE when leaving the modal. */
void spv3_extract_reset(void);

/* Global UI title mode (Launchpad = 0, Halo CE = 1, SPV3 = 2, Stubbs = 3). */
long opence_ui_mode_get(void);
void opence_ui_mode_set(long mode);
boolean stubbs_full_ui_active(void);

/* Global SPV3 full UI mode toggle (routes ui -> spv3_maps\ui.yelo). */
boolean spv3_full_ui_active(void);
void spv3_full_ui_set(boolean active);

#endif /* __SPV3_EXTRACTOR_H */
