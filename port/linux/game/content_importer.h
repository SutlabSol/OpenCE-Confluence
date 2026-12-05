/*
CONTENT_IMPORTER.H

Clean-room C89 folder-to-library importer for optional game titles in OpenCE
Confluence (Stubbs the Zombie PC -> stubbs_maps\).
Copies verified runtime cache files (.map) into the isolated library folder
via atomic .part staging on a background worker thread.
*/

#ifndef __CONTENT_IMPORTER_H
#define __CONTENT_IMPORTER_H

#include "cseries.h"

#define CONTENT_IMPORT_MAX_ENTRIES 128

enum content_import_target
{
	CONTENT_IMPORT_STUBBS = 0
};

enum content_import_state
{
	CONTENT_IMPORT_IDLE = 0,
	CONTENT_IMPORT_RUNNING = 1,
	CONTENT_IMPORT_DONE = 2,
	CONTENT_IMPORT_CANCELLED = 3,
	CONTENT_IMPORT_ERROR = 4
};

struct content_import_entry
{
	char src_path[512];
	char rel_name[96];
	unsigned long long file_bytes;
	unsigned long long zip_lfh_offset;
	unsigned long long zip_comp_size;
	unsigned long zip_crc;
	unsigned short zip_method;
	unsigned short zip_pad;
	boolean already_present;
};

struct content_import_plan
{
	int target;
	char source_dir[512];
	char dest_dir[512];
	boolean valid;
	boolean source_is_zip;
	char error_message[256];
	int entry_count;
	int already_present_count;
	int remaining_count;
	boolean has_ui_map;
	boolean has_resources;
	unsigned long long total_bytes;
	unsigned long long remaining_bytes;
	unsigned long long disk_free_bytes;
	boolean insufficient_space;
	struct content_import_entry entries[CONTENT_IMPORT_MAX_ENTRIES];
};

struct content_import_progress
{
	int target;
	int state;
	char source_dir[512];
	char dest_dir[512];
	char current_file[96];
	char current_status[96];
	char error_message[256];
	int files_done;
	int files_total;
	unsigned long long bytes_done;
	unsigned long long bytes_total;
	unsigned long long file_bytes_done;
	unsigned long long file_bytes_total;
};

void content_import_default_dest_dir(int target, char *out_dir, unsigned long cap);
boolean content_import_probe(int target, char const *picked_dir, struct content_import_plan *out_plan);
boolean content_import_start(struct content_import_plan const *plan);
void content_import_poll(struct content_import_progress *out_progress);
void content_import_cancel(void);
void content_import_reset(void);

#endif /* __CONTENT_IMPORTER_H */
