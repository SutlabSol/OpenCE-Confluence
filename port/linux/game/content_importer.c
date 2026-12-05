/*
CONTENT_IMPORTER.C

Clean-room C89 background importer for Stubbs the Zombie PC (v5).
*/

#include "cseries.h"
#include "../src/spv3_inflate.h"
#include "content_importer.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xtl.h>

#undef malloc
#undef free
#undef realloc
#undef fopen
#undef remove
#undef rename

extern void platform_translate_data_path(const char *xbox_path, char *host_path, unsigned long host_path_size);
extern int platform_disk_free_bytes(const char *path, unsigned long long *out_free_bytes);
extern int platform_ensure_directory_tree(const char *path);
extern int platform_enum_host_files(const char *host_dir,
	void (*callback)(const char *name, void *context), void *context);

#define IMPORT_IO_CHUNK 131072

enum
{
	CI_ZIP_LOCAL_SIG = 0x04034B50UL,
	CI_ZIP_CD_SIG = 0x02014B50UL,
	CI_ZIP_EOCD_SIG = 0x06054B50UL,
	CI_ZIP64_EOCD_SIG = 0x06064B50UL,
	CI_ZIP64_LOC_SIG = 0x07064B50UL,
	CI_ZIP_MAX_CD_BYTES = 16777216UL,
	CI_ZIP_METHOD_STORED = 0,
	CI_ZIP_METHOD_DEFLATE = 8
};

struct ci_zip_cd_entry
{
	char name[320];
	unsigned short method;
	unsigned long crc;
	unsigned long long comp_size;
	unsigned long long uncomp_size;
	unsigned long long lfh_offset;
};

struct ci_zip_cd
{
	struct ci_zip_cd_entry *items;
	int count;
};

struct ci_zip_stream
{
	FILE *in;
	FILE *out;
	unsigned long long comp_remaining;
	unsigned long long out_written;
	unsigned long crc;
	volatile long *cancel_flag;
};

struct content_import_job_state
{
	RTL_CRITICAL_SECTION lock;
	boolean lock_ready;
	HANDLE thread;
	volatile long cancel_requested;
	struct content_import_plan plan;
	struct content_import_progress progress;
};

static struct content_import_job_state ci_job;

static void ci_ensure_lock(void)
{
	if (!ci_job.lock_ready)
	{
		InitializeCriticalSection(&ci_job.lock);
		ci_job.lock_ready = TRUE;
	}
}

static unsigned short ci_rd_u16(const unsigned char *p)
{
	return (unsigned short)((unsigned short)p[0] | ((unsigned short)p[1] << 8));
}

static unsigned long ci_rd_u32(const unsigned char *p)
{
	return (unsigned long)p[0] | ((unsigned long)p[1] << 8) |
		((unsigned long)p[2] << 16) | ((unsigned long)p[3] << 24);
}

static unsigned long long ci_rd_u64(const unsigned char *p)
{
	return (unsigned long long)ci_rd_u32(p) |
		((unsigned long long)ci_rd_u32(p + 4) << 32);
}

static boolean ci_fseek64(FILE *f, unsigned long long off, int whence)
{
	return _fseeki64(f, (__int64)off, whence) == 0;
}

static boolean ci_ends_with_zip(const char *path)
{
	size_t len = path ? strlen(path) : 0;

	return len > 4 && _stricmp(path + len - 4, ".zip") == 0;
}

static boolean ci_zip_path_safe(const char *rel)
{
	const char *p;

	if (!rel || !rel[0])
		return FALSE;
	if (rel[0] == '/' || rel[0] == '\\' || (isalpha((unsigned char)rel[0]) && rel[1] == ':'))
		return FALSE;
	for (p = rel; *p; p++)
	{
		if (p[0] == '.' && p[1] == '.' &&
			(p == rel || p[-1] == '/' || p[-1] == '\\') &&
			(p[2] == 0 || p[2] == '/' || p[2] == '\\'))
		{
			return FALSE;
		}
	}
	return TRUE;
}

static void ci_zip_cd_free(struct ci_zip_cd *cd)
{
	if (!cd)
		return;
	free(cd->items);
	cd->items = NULL;
	cd->count = 0;
}

static boolean ci_file_size(const char *path, unsigned long long *out_size)
{
	FILE *f;
	__int64 end_pos;

	if (out_size)
		*out_size = 0;
	if (!path || !path[0])
		return FALSE;
	f = fopen(path, "rb");
	if (!f)
		return FALSE;
	if (_fseeki64(f, 0, SEEK_END) != 0 || (end_pos = _ftelli64(f)) < 0)
	{
		fclose(f);
		return FALSE;
	}
	fclose(f);
	if (out_size)
		*out_size = (unsigned long long)end_pos;
	return TRUE;
}

static boolean ci_header_is_valid_v5_map(const unsigned char *hdr, size_t len, const char *leaf, boolean *is_ui)
{
	unsigned long ver;

	*is_ui = FALSE;
	if (!hdr || len < 16 || !leaf)
		return FALSE;
	ver = ci_rd_u32(hdr + 4);
	/* Stubbs PC: Halo v5 cache files ('daeh', version 5, uncompressed PC caches) */
	if (memcmp(hdr, "daeh", 4) == 0 && ver == 5)
	{
		if (_stricmp(leaf, "ui.map") == 0)
			*is_ui = TRUE;
		return TRUE;
	}
	return FALSE;
}

static boolean ci_is_valid_map_for_target(int target, const char *path, const char *leaf, boolean *is_resource, boolean *is_ui)
{
	FILE *f;
	unsigned char hdr[64];
	size_t n;

	*is_resource = FALSE;
	*is_ui = FALSE;
	if (!leaf || !path || target != CONTENT_IMPORT_STUBBS)
		return FALSE;

	f = fopen(path, "rb");
	if (!f)
		return FALSE;
	n = fread(hdr, 1, sizeof(hdr), f);
	fclose(f);
	return ci_header_is_valid_v5_map(hdr, n, leaf, is_ui);
}

struct ci_scan_ctx
{
	int target;
	const char *candidate_dir;
	struct content_import_plan *plan;
};

static int ci_ends_with_map(const char *name)
{
	size_t len = name ? strlen(name) : 0;

	return len > 4 && _stricmp(name + len - 4, ".map") == 0;
}

static void ci_scan_entry_cb(const char *name, void *context)
{
	struct ci_scan_ctx *ctx = (struct ci_scan_ctx *)context;
	struct content_import_plan *plan = ctx->plan;
	char full_src[512];
	char full_dst[512];
	boolean is_res = FALSE, is_ui = FALSE;
	unsigned long long sz = 0, dst_sz = 0;
	struct content_import_entry *e;

	if (!ci_ends_with_map(name))
		return;
	if (plan->entry_count >= CONTENT_IMPORT_MAX_ENTRIES)
		return;
	snprintf(full_src, sizeof(full_src), "%s\\%s", ctx->candidate_dir, name);
	if (!ci_is_valid_map_for_target(ctx->target, full_src, name, &is_res, &is_ui))
		return;
	if (!ci_file_size(full_src, &sz) || sz == 0)
		return;

	e = &plan->entries[plan->entry_count++];
	snprintf(e->src_path, sizeof(e->src_path), "%s", full_src);
	snprintf(e->rel_name, sizeof(e->rel_name), "%s", name);
	e->file_bytes = sz;
	if (is_ui)
		plan->has_ui_map = TRUE;
	if (is_res)
		plan->has_resources = TRUE;

	snprintf(full_dst, sizeof(full_dst), "%s\\%s", plan->dest_dir, name);
	if (ci_file_size(full_dst, &dst_sz) && dst_sz == sz)
	{
		e->already_present = TRUE;
		plan->already_present_count++;
	}
	else
	{
		e->already_present = FALSE;
		plan->remaining_count++;
		plan->remaining_bytes += sz;
	}
	plan->total_bytes += sz;
}

static boolean ci_scan_dir(int target, const char *candidate_dir, struct content_import_plan *plan)
{
	struct ci_scan_ctx ctx;

	plan->entry_count = 0;
	plan->already_present_count = 0;
	plan->remaining_count = 0;
	plan->has_ui_map = FALSE;
	plan->has_resources = FALSE;
	plan->total_bytes = 0;
	plan->remaining_bytes = 0;

	ctx.target = target;
	ctx.candidate_dir = candidate_dir;
	ctx.plan = plan;
	if (!platform_enum_host_files(candidate_dir, ci_scan_entry_cb, &ctx))
		return FALSE;
	return plan->entry_count > 0;
}

void content_import_default_dest_dir(int target, char *out_dir, unsigned long cap)
{
	char const *xbox_path = "d:\\stubbs_maps";

	(void)target;
	if (!out_dir || !cap)
		return;
	platform_translate_data_path(xbox_path, out_dir, cap);
}

static boolean ci_zip_cd_open(const char *zip_path, struct ci_zip_cd *cd)
{
	unsigned long long fsize = 0;
	FILE *f;
	size_t tail_len;
	unsigned char *tail;
	long rel_off;
	unsigned long long eocd_off = 0;
	boolean found_eocd = FALSE;
	unsigned long long cd_size = 0;
	unsigned long long cd_offset = 0;
	unsigned char *cd_buf = NULL;
	unsigned long long pos = 0;
	int cap = 0;

	memset(cd, 0, sizeof(*cd));
	if (!ci_file_size(zip_path, &fsize) || fsize < 22ULL)
		return FALSE;
	f = fopen(zip_path, "rb");
	if (!f)
		return FALSE;

	tail_len = fsize < 65557ULL ? (size_t)fsize : 65557U;
	tail = (unsigned char *)malloc(tail_len);
	if (!tail)
	{
		fclose(f);
		return FALSE;
	}
	if (!ci_fseek64(f, fsize - (unsigned long long)tail_len, SEEK_SET) ||
		fread(tail, 1, tail_len, f) != tail_len)
	{
		free(tail);
		fclose(f);
		return FALSE;
	}

	for (rel_off = (long)tail_len - 22; rel_off >= 0; rel_off--)
	{
		if (ci_rd_u32(tail + rel_off) == CI_ZIP_EOCD_SIG)
		{
			unsigned short cmt_len = ci_rd_u16(tail + rel_off + 20);
			if ((unsigned long)rel_off + 22UL + (unsigned long)cmt_len == (unsigned long)tail_len)
			{
				const unsigned char *eocd = tail + rel_off;
				eocd_off = fsize - (unsigned long long)tail_len + (unsigned long long)rel_off;
				cd_size = (unsigned long long)ci_rd_u32(eocd + 12);
				cd_offset = (unsigned long long)ci_rd_u32(eocd + 16);
				found_eocd = TRUE;
				break;
			}
		}
	}
	free(tail);
	if (!found_eocd)
	{
		fclose(f);
		return FALSE;
	}

	if (eocd_off >= 20ULL)
	{
		unsigned char loc[20];
		if (ci_fseek64(f, eocd_off - 20ULL, SEEK_SET) &&
			fread(loc, 1, sizeof(loc), f) == sizeof(loc) &&
			ci_rd_u32(loc) == CI_ZIP64_LOC_SIG)
		{
			unsigned long long z64_off = ci_rd_u64(loc + 8);
			unsigned char z64[56];
			if (z64_off + 56ULL <= eocd_off &&
				ci_fseek64(f, z64_off, SEEK_SET) &&
				fread(z64, 1, sizeof(z64), f) == sizeof(z64) &&
				ci_rd_u32(z64) == CI_ZIP64_EOCD_SIG)
			{
				cd_size = ci_rd_u64(z64 + 40);
				cd_offset = ci_rd_u64(z64 + 48);
			}
		}
	}

	if (cd_size == 0ULL || cd_size > (unsigned long long)CI_ZIP_MAX_CD_BYTES ||
		cd_offset + cd_size > fsize)
	{
		fclose(f);
		return FALSE;
	}

	cd_buf = (unsigned char *)malloc((size_t)cd_size);
	if (!cd_buf)
	{
		fclose(f);
		return FALSE;
	}
	if (!ci_fseek64(f, cd_offset, SEEK_SET) ||
		fread(cd_buf, 1, (size_t)cd_size, f) != (size_t)cd_size)
	{
		free(cd_buf);
		fclose(f);
		return FALSE;
	}
	fclose(f);

	while (pos + 46ULL <= cd_size)
	{
		const unsigned char *rec = cd_buf + (size_t)pos;
		unsigned short method, nlen, xlen, clen;
		unsigned long crc32_val, comp32, uncomp32, lfh32;
		unsigned long long comp64, uncomp64, lfh64;
		struct ci_zip_cd_entry item;
		size_t copy_n, j;

		if (ci_rd_u32(rec) != CI_ZIP_CD_SIG)
			break;
		method = ci_rd_u16(rec + 10);
		crc32_val = ci_rd_u32(rec + 16);
		comp32 = ci_rd_u32(rec + 20);
		uncomp32 = ci_rd_u32(rec + 24);
		nlen = ci_rd_u16(rec + 28);
		xlen = ci_rd_u16(rec + 30);
		clen = ci_rd_u16(rec + 32);
		lfh32 = ci_rd_u32(rec + 42);
		if (pos + 46ULL + (unsigned long long)nlen + (unsigned long long)xlen + (unsigned long long)clen > cd_size)
			break;

		comp64 = (unsigned long long)comp32;
		uncomp64 = (unsigned long long)uncomp32;
		lfh64 = (unsigned long long)lfh32;
		if (xlen >= 4)
		{
			const unsigned char *ex = rec + 46 + nlen;
			unsigned short ep = 0;
			while (ep + 4 <= xlen)
			{
				unsigned short tag = ci_rd_u16(ex + ep);
				unsigned short esz = ci_rd_u16(ex + ep + 2);
				if (ep + 4 + esz > xlen)
					break;
				if (tag == 0x0001U)
				{
					unsigned short zp = ep + 4;
					if (uncomp32 == 0xFFFFFFFFUL && zp + 8 <= ep + 4 + esz)
					{
						uncomp64 = ci_rd_u64(ex + zp);
						zp += 8;
					}
					if (comp32 == 0xFFFFFFFFUL && zp + 8 <= ep + 4 + esz)
					{
						comp64 = ci_rd_u64(ex + zp);
						zp += 8;
					}
					if (lfh32 == 0xFFFFFFFFUL && zp + 8 <= ep + 4 + esz)
					{
						lfh64 = ci_rd_u64(ex + zp);
					}
				}
				ep = (unsigned short)(ep + 4 + esz);
			}
		}

		memset(&item, 0, sizeof(item));
		copy_n = nlen < sizeof(item.name) - 1 ? (size_t)nlen : sizeof(item.name) - 1;
		memcpy(item.name, rec + 46, copy_n);
		item.name[copy_n] = 0;
		for (j = 0; item.name[j]; j++)
		{
			if (item.name[j] == '\\')
				item.name[j] = '/';
		}
		item.method = method;
		item.crc = crc32_val;
		item.comp_size = comp64;
		item.uncomp_size = uncomp64;
		item.lfh_offset = lfh64;

		if (cd->count >= cap)
		{
			int next_cap = cap ? cap * 2 : 64;
			struct ci_zip_cd_entry *grown = (struct ci_zip_cd_entry *)realloc(
				cd->items, (size_t)next_cap * sizeof(*cd->items));
			if (!grown)
			{
				free(cd_buf);
				ci_zip_cd_free(cd);
				return FALSE;
			}
			cd->items = grown;
			cap = next_cap;
		}
		cd->items[cd->count++] = item;
		pos += 46ULL + (unsigned long long)nlen + (unsigned long long)xlen + (unsigned long long)clen;
	}

	free(cd_buf);
	return cd->count > 0;
}

static boolean ci_zip_lfh_info(
	FILE *f,
	unsigned long long lfh_offset,
	unsigned long long *out_payload_off,
	unsigned short *out_flags,
	unsigned long *out_crc)
{
	unsigned char lfh[30];
	unsigned short nlen, xlen;

	if (!ci_fseek64(f, lfh_offset, SEEK_SET) || fread(lfh, 1, 30, f) != 30)
		return FALSE;
	if (ci_rd_u32(lfh) != CI_ZIP_LOCAL_SIG)
		return FALSE;
	nlen = ci_rd_u16(lfh + 26);
	xlen = ci_rd_u16(lfh + 28);
	*out_payload_off = lfh_offset + 30ULL + (unsigned long long)nlen + (unsigned long long)xlen;
	if (out_flags)
		*out_flags = ci_rd_u16(lfh + 6);
	if (out_crc)
		*out_crc = ci_rd_u32(lfh + 14);
	return TRUE;
}

static int ci_zip_read_cb(void *ctx, void *buf, unsigned long cap, unsigned long *out_read)
{
	struct ci_zip_stream *z = (struct ci_zip_stream *)ctx;
	unsigned long want;
	size_t got;

	if (out_read)
		*out_read = 0;
	if (z->cancel_flag && *z->cancel_flag)
		return 0;
	if (z->comp_remaining == 0ULL)
		return 1;
	want = z->comp_remaining < (unsigned long long)cap ? (unsigned long)z->comp_remaining : cap;
	got = fread(buf, 1, want, z->in);
	z->comp_remaining -= (unsigned long long)got;
	if (out_read)
		*out_read = (unsigned long)got;
	return got > 0 || want == 0;
}

static int ci_zip_write_cb(void *ctx, const void *buf, unsigned long len)
{
	struct ci_zip_stream *z = (struct ci_zip_stream *)ctx;

	if (z->cancel_flag && *z->cancel_flag)
		return 0;
	if (len == 0UL)
		return 1;
	if (fwrite(buf, 1, len, z->out) != len)
		return 0;
	z->crc = spv3_crc32_update(z->crc, buf, len);
	z->out_written += (unsigned long long)len;
	EnterCriticalSection(&ci_job.lock);
	ci_job.progress.file_bytes_done = z->out_written;
	ci_job.progress.bytes_done += (unsigned long long)len;
	LeaveCriticalSection(&ci_job.lock);
	return 1;
}

static boolean ci_zip_peek_header(FILE *f, const struct ci_zip_cd_entry *ze, unsigned char *hdr, size_t want_len)
{
	unsigned long long payload_off = 0;
	struct ci_zip_stream zs;
	struct spv3_inflate_reader *r;
	size_t total = 0;

	if (!ci_zip_lfh_info(f, ze->lfh_offset, &payload_off, NULL, NULL) ||
		!ci_fseek64(f, payload_off, SEEK_SET))
	{
		return FALSE;
	}
	if (ze->method == CI_ZIP_METHOD_STORED)
	{
		if (ze->uncomp_size < (unsigned long long)want_len)
			return FALSE;
		return fread(hdr, 1, want_len, f) == want_len;
	}
	if (ze->method != CI_ZIP_METHOD_DEFLATE)
		return FALSE;

	memset(&zs, 0, sizeof(zs));
	zs.in = f;
	zs.comp_remaining = ze->comp_size;
	r = spv3_inflate_reader_open(ci_zip_read_cb, &zs);
	if (!r)
		return FALSE;
	while (total < want_len)
	{
		unsigned long got = 0;
		if (!spv3_inflate_reader_read(r, hdr + total, (unsigned long)(want_len - total), &got) || got == 0)
			break;
		total += (size_t)got;
	}
	spv3_inflate_reader_close(r);
	return total == want_len;
}

static boolean ci_plan_has_leaf(const struct content_import_plan *plan, const char *leaf)
{
	int i;

	for (i = 0; i < plan->entry_count; i++)
	{
		if (_stricmp(plan->entries[i].rel_name, leaf) == 0)
			return TRUE;
	}
	return FALSE;
}

static boolean ci_probe_zip(int target, const char *zip_path, struct content_import_plan *out_plan)
{
	struct ci_zip_cd cd;
	FILE *f;
	int i;

	if (target != CONTENT_IMPORT_STUBBS)
		return FALSE;
	if (!ci_zip_cd_open(zip_path, &cd))
		return FALSE;
	f = fopen(zip_path, "rb");
	if (!f)
	{
		ci_zip_cd_free(&cd);
		return FALSE;
	}

	out_plan->source_is_zip = TRUE;
	snprintf(out_plan->source_dir, sizeof(out_plan->source_dir), "%s", zip_path);

	for (i = 0; i < cd.count && out_plan->entry_count < CONTENT_IMPORT_MAX_ENTRIES; i++)
	{
		const struct ci_zip_cd_entry *ze = &cd.items[i];
		const char *slash;
		const char *leaf;
		unsigned char hdr[16];
		boolean is_ui = FALSE;
		char full_dst[512];
		unsigned long long dst_sz = 0;
		struct content_import_entry *e;

		if (!ci_zip_path_safe(ze->name) || ze->uncomp_size < 64ULL)
			continue;
		if (ze->method != CI_ZIP_METHOD_STORED && ze->method != CI_ZIP_METHOD_DEFLATE)
			continue;
		slash = strrchr(ze->name, '/');
		leaf = slash ? slash + 1 : ze->name;
		if (!leaf[0] || strlen(leaf) >= sizeof(e->rel_name) || !ci_ends_with_map(leaf))
			continue;
		if (ci_plan_has_leaf(out_plan, leaf))
			continue;
		if (!ci_zip_peek_header(f, ze, hdr, sizeof(hdr)) ||
			!ci_header_is_valid_v5_map(hdr, sizeof(hdr), leaf, &is_ui))
		{
			continue;
		}

		e = &out_plan->entries[out_plan->entry_count++];
		memset(e, 0, sizeof(*e));
		snprintf(e->src_path, sizeof(e->src_path), "%s", ze->name);
		snprintf(e->rel_name, sizeof(e->rel_name), "%s", leaf);
		e->file_bytes = ze->uncomp_size;
		e->zip_lfh_offset = ze->lfh_offset;
		e->zip_comp_size = ze->comp_size;
		e->zip_crc = ze->crc;
		e->zip_method = ze->method;
		if (is_ui)
			out_plan->has_ui_map = TRUE;

		snprintf(full_dst, sizeof(full_dst), "%s\\%s", out_plan->dest_dir, leaf);
		if (ci_file_size(full_dst, &dst_sz) && dst_sz == ze->uncomp_size)
		{
			e->already_present = TRUE;
			out_plan->already_present_count++;
		}
		else
		{
			e->already_present = FALSE;
			out_plan->remaining_count++;
			out_plan->remaining_bytes += ze->uncomp_size;
		}
		out_plan->total_bytes += ze->uncomp_size;
	}

	fclose(f);
	ci_zip_cd_free(&cd);
	return out_plan->entry_count > 0;
}

boolean content_import_probe(int target, char const *picked_dir, struct content_import_plan *out_plan)
{
	static const char *const suffixes[] = { "", "\\maps", "\\Maps", "\\Data\\maps", "\\data\\maps" };
	unsigned long long disk_free = 0;
	int i;

	if (!out_plan)
		return FALSE;
	memset(out_plan, 0, sizeof(*out_plan));
	out_plan->target = target;
	content_import_default_dest_dir(target, out_plan->dest_dir, sizeof(out_plan->dest_dir));

	if (!picked_dir || !picked_dir[0])
	{
		snprintf(out_plan->error_message, sizeof(out_plan->error_message),
			"Click PICK .ZIP... or PICK FOLDER to select Stubbs PC.");
		return FALSE;
	}

	if (ci_ends_with_zip(picked_dir))
	{
		if (!ci_probe_zip(target, picked_dir, out_plan))
		{
			snprintf(out_plan->error_message, sizeof(out_plan->error_message),
				"No Stubbs PC (v5) .map files found in that .zip.");
			return FALSE;
		}
	}
	else
	{
		for (i = 0; i < (int)(sizeof(suffixes) / sizeof(suffixes[0])); i++)
		{
			char candidate[512];
			size_t len;

			snprintf(candidate, sizeof(candidate), "%s%s", picked_dir, suffixes[i]);
			len = strlen(candidate);
			while (len > 3 && (candidate[len - 1] == '\\' || candidate[len - 1] == '/'))
				candidate[--len] = 0;
			if (ci_scan_dir(target, candidate, out_plan))
			{
				snprintf(out_plan->source_dir, sizeof(out_plan->source_dir), "%s", candidate);
				break;
			}
		}

		if (out_plan->entry_count == 0)
		{
			snprintf(out_plan->error_message, sizeof(out_plan->error_message),
				"No Stubbs PC (v5) .map files found in that folder.");
			return FALSE;
		}
	}

	if (platform_disk_free_bytes(out_plan->dest_dir, &disk_free))
	{
		out_plan->disk_free_bytes = disk_free;
		if (out_plan->remaining_bytes > 0 && disk_free < out_plan->remaining_bytes + 64ULL * 1024ULL * 1024ULL)
			out_plan->insufficient_space = TRUE;
	}
	out_plan->valid = TRUE;
	return TRUE;
}

static boolean ci_extract_one_from_zip(
	const struct content_import_plan *plan,
	const struct content_import_entry *e,
	const char *part_path,
	unsigned char *buf,
	size_t buf_sz)
{
	FILE *in, *out;
	unsigned long long payload_off = 0;
	unsigned short flags = 0;
	unsigned long lfh_crc = 0;
	unsigned long expected_crc;
	struct ci_zip_stream zs;
	boolean ok = FALSE;

	in = fopen(plan->source_dir, "rb");
	out = fopen(part_path, "wb");
	if (!in || !out)
	{
		if (in) fclose(in);
		if (out) fclose(out);
		remove(part_path);
		return FALSE;
	}

	if (!ci_zip_lfh_info(in, e->zip_lfh_offset, &payload_off, &flags, &lfh_crc) ||
		!ci_fseek64(in, payload_off, SEEK_SET))
	{
		fclose(in);
		fclose(out);
		remove(part_path);
		return FALSE;
	}

	memset(&zs, 0, sizeof(zs));
	zs.in = in;
	zs.out = out;
	zs.comp_remaining = e->zip_comp_size;
	zs.crc = spv3_crc32_update(0UL, NULL, 0UL);
	zs.cancel_flag = &ci_job.cancel_requested;

	if (e->zip_method == CI_ZIP_METHOD_STORED)
	{
		unsigned long long left = e->file_bytes;
		ok = TRUE;
		while (left > 0)
		{
			size_t want = left < (unsigned long long)buf_sz ? (size_t)left : buf_sz;
			size_t got;
			if (ci_job.cancel_requested)
			{
				ok = FALSE;
				break;
			}
			got = fread(buf, 1, want, in);
			if (got != want || !ci_zip_write_cb(&zs, buf, (unsigned long)got))
			{
				ok = FALSE;
				break;
			}
			left -= (unsigned long long)got;
		}
	}
	else if (e->zip_method == CI_ZIP_METHOD_DEFLATE)
	{
		ok = spv3_inflate_raw_cb(ci_zip_read_cb, ci_zip_write_cb, &zs) != 0;
	}

	fclose(in);
	fclose(out);

	expected_crc = e->zip_crc ? e->zip_crc : ((flags & 0x08U) == 0 ? lfh_crc : 0UL);
	if (!ok || ci_job.cancel_requested ||
		zs.out_written != e->file_bytes ||
		(expected_crc != 0UL && zs.crc != expected_crc))
	{
		remove(part_path);
		return FALSE;
	}
	return TRUE;
}

static DWORD WINAPI ci_worker_thread(LPVOID param)
{
	struct content_import_plan plan;
	unsigned char *buf;
	int i;

	(void)param;
	EnterCriticalSection(&ci_job.lock);
	plan = ci_job.plan;
	LeaveCriticalSection(&ci_job.lock);

	platform_ensure_directory_tree(plan.dest_dir);
	buf = malloc(IMPORT_IO_CHUNK);
	if (!buf)
	{
		EnterCriticalSection(&ci_job.lock);
		ci_job.progress.state = CONTENT_IMPORT_ERROR;
		snprintf(ci_job.progress.error_message, sizeof(ci_job.progress.error_message), "Out of memory");
		LeaveCriticalSection(&ci_job.lock);
		return 0;
	}

	for (i = 0; i < plan.entry_count; i++)
	{
		const struct content_import_entry *e = &plan.entries[i];
		char dst_path[512];
		char part_path[528];
		FILE *in, *out;
		size_t n;
		boolean ok = TRUE;

		if (e->already_present)
			continue;
		if (ci_job.cancel_requested)
		{
			EnterCriticalSection(&ci_job.lock);
			ci_job.progress.state = CONTENT_IMPORT_CANCELLED;
			LeaveCriticalSection(&ci_job.lock);
			free(buf);
			return 0;
		}

		snprintf(dst_path, sizeof(dst_path), "%s\\%s", plan.dest_dir, e->rel_name);
		snprintf(part_path, sizeof(part_path), "%s.part", dst_path);

		EnterCriticalSection(&ci_job.lock);
		snprintf(ci_job.progress.current_file, sizeof(ci_job.progress.current_file), "%s", e->rel_name);
		snprintf(ci_job.progress.current_status, sizeof(ci_job.progress.current_status),
			plan.source_is_zip ? "EXTRACTING" : "COPYING");
		ci_job.progress.file_bytes_done = 0;
		ci_job.progress.file_bytes_total = e->file_bytes;
		LeaveCriticalSection(&ci_job.lock);

		if (plan.source_is_zip)
		{
			if (!ci_extract_one_from_zip(&plan, e, part_path, buf, IMPORT_IO_CHUNK))
			{
				EnterCriticalSection(&ci_job.lock);
				ci_job.progress.state = ci_job.cancel_requested ? CONTENT_IMPORT_CANCELLED : CONTENT_IMPORT_ERROR;
				if (!ci_job.cancel_requested)
					snprintf(ci_job.progress.error_message, sizeof(ci_job.progress.error_message),
						"Failed extracting %s from .zip", e->rel_name);
				LeaveCriticalSection(&ci_job.lock);
				free(buf);
				return 0;
			}
		}
		else
		{
			in = fopen(e->src_path, "rb");
			out = fopen(part_path, "wb");
			if (!in || !out)
			{
				if (in) fclose(in);
				if (out) fclose(out);
				remove(part_path);
				EnterCriticalSection(&ci_job.lock);
				ci_job.progress.state = CONTENT_IMPORT_ERROR;
				snprintf(ci_job.progress.error_message, sizeof(ci_job.progress.error_message),
					"Failed to open %s for copy", e->rel_name);
				LeaveCriticalSection(&ci_job.lock);
				free(buf);
				return 0;
			}

			while ((n = fread(buf, 1, IMPORT_IO_CHUNK, in)) > 0)
			{
				if (ci_job.cancel_requested)
				{
					ok = FALSE;
					break;
				}
				if (fwrite(buf, 1, n, out) != n)
				{
					ok = FALSE;
					break;
				}
				EnterCriticalSection(&ci_job.lock);
				ci_job.progress.file_bytes_done += (unsigned long long)n;
				ci_job.progress.bytes_done += (unsigned long long)n;
				LeaveCriticalSection(&ci_job.lock);
			}
			fclose(in);
			fclose(out);

			if (!ok || ci_job.cancel_requested)
			{
				remove(part_path);
				EnterCriticalSection(&ci_job.lock);
				ci_job.progress.state = ci_job.cancel_requested ? CONTENT_IMPORT_CANCELLED : CONTENT_IMPORT_ERROR;
				if (!ci_job.cancel_requested)
					snprintf(ci_job.progress.error_message, sizeof(ci_job.progress.error_message),
						"Write failed copying %s", e->rel_name);
				LeaveCriticalSection(&ci_job.lock);
				free(buf);
				return 0;
			}
		}

		remove(dst_path);
		if (rename(part_path, dst_path) != 0)
		{
			remove(part_path);
			EnterCriticalSection(&ci_job.lock);
			ci_job.progress.state = CONTENT_IMPORT_ERROR;
			snprintf(ci_job.progress.error_message, sizeof(ci_job.progress.error_message),
				"Could not commit %s", e->rel_name);
			LeaveCriticalSection(&ci_job.lock);
			free(buf);
			return 0;
		}

		EnterCriticalSection(&ci_job.lock);
		ci_job.progress.files_done++;
		LeaveCriticalSection(&ci_job.lock);
	}

	free(buf);
	EnterCriticalSection(&ci_job.lock);
	ci_job.progress.state = CONTENT_IMPORT_DONE;
	snprintf(ci_job.progress.current_status, sizeof(ci_job.progress.current_status), "IMPORT COMPLETE");
	LeaveCriticalSection(&ci_job.lock);
	return 0;
}

boolean content_import_start(struct content_import_plan const *plan)
{
	if (!plan || !plan->valid || plan->insufficient_space)
		return FALSE;
	ci_ensure_lock();
	EnterCriticalSection(&ci_job.lock);
	if (ci_job.progress.state == CONTENT_IMPORT_RUNNING)
	{
		LeaveCriticalSection(&ci_job.lock);
		return TRUE;
	}
	if (ci_job.thread)
	{
		CloseHandle(ci_job.thread);
		ci_job.thread = NULL;
	}
	ci_job.cancel_requested = 0;
	ci_job.plan = *plan;
	memset(&ci_job.progress, 0, sizeof(ci_job.progress));
	ci_job.progress.target = plan->target;
	ci_job.progress.state = CONTENT_IMPORT_RUNNING;
	snprintf(ci_job.progress.source_dir, sizeof(ci_job.progress.source_dir), "%s", plan->source_dir);
	snprintf(ci_job.progress.dest_dir, sizeof(ci_job.progress.dest_dir), "%s", plan->dest_dir);
	ci_job.progress.files_total = plan->remaining_count;
	ci_job.progress.bytes_total = plan->remaining_bytes;
	if (plan->remaining_count == 0)
	{
		ci_job.progress.state = CONTENT_IMPORT_DONE;
		snprintf(ci_job.progress.current_status, sizeof(ci_job.progress.current_status), "ALL FILES ALREADY PRESENT");
		LeaveCriticalSection(&ci_job.lock);
		return TRUE;
	}
	ci_job.thread = CreateThread(NULL, 0, ci_worker_thread, NULL, 0, NULL);
	if (!ci_job.thread)
	{
		ci_job.progress.state = CONTENT_IMPORT_ERROR;
		snprintf(ci_job.progress.error_message, sizeof(ci_job.progress.error_message),
			"Failed to launch importer thread");
		LeaveCriticalSection(&ci_job.lock);
		return FALSE;
	}
	LeaveCriticalSection(&ci_job.lock);
	return TRUE;
}

void content_import_poll(struct content_import_progress *out_progress)
{
	if (!out_progress)
		return;
	ci_ensure_lock();
	EnterCriticalSection(&ci_job.lock);
	*out_progress = ci_job.progress;
	LeaveCriticalSection(&ci_job.lock);
}

void content_import_cancel(void)
{
	HANDLE t = NULL;

	ci_ensure_lock();
	EnterCriticalSection(&ci_job.lock);
	ci_job.cancel_requested = 1;
	t = ci_job.thread;
	LeaveCriticalSection(&ci_job.lock);
	if (t)
	{
		WaitForSingleObject(t, INFINITE);
		EnterCriticalSection(&ci_job.lock);
		if (ci_job.thread == t)
		{
			CloseHandle(ci_job.thread);
			ci_job.thread = NULL;
		}
		LeaveCriticalSection(&ci_job.lock);
	}
}

void content_import_reset(void)
{
	ci_ensure_lock();
	EnterCriticalSection(&ci_job.lock);
	if (ci_job.progress.state != CONTENT_IMPORT_RUNNING)
	{
		if (ci_job.thread)
		{
			CloseHandle(ci_job.thread);
			ci_job.thread = NULL;
		}
		memset(&ci_job.progress, 0, sizeof(ci_job.progress));
		ci_job.progress.state = CONTENT_IMPORT_IDLE;
	}
	LeaveCriticalSection(&ci_job.lock);
}
