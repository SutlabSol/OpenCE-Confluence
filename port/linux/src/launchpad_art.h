/*
LAUNCHPAD_ART.H

Runtime clean-room generator for the OpenCE Confluence Launchpad banners,
header, pill buttons, and footer textures. Extracts title logos and backdrop
previews dynamically from the user's installed caches at runtime without
bundling copyrighted assets in source control.
*/

#ifndef LAUNCHPAD_ART_H
#define LAUNCHPAD_ART_H

/* Generates and uploads an RGBA mipmapped GL texture for a Launchpad art key
 * (such as "header", "haloce_0", "haloce_1", "spv3_0", "spv3_1", "stubbs_0",
 * "stubbs_1", "btn_setup_0", "btn_setup_1", "btn_quit_0", "btn_quit_1", "footer"). */
unsigned int launchpad_art_texture(const char *spec, unsigned long *levels);

/* Receives decoded-ready Halo CE raw pixel bytes from the loaded ui.map
 * (is_logo=1 for halo_logo, is_logo=0 for sp_levels backdrop). */
void launchpad_art_set_haloce_bitmap(int is_logo, const unsigned char *data,
	unsigned long size, unsigned long width, unsigned long height, int format, int swizzled);

/* Frees cached decoded logos/backdrops so re-checks reflect newly imported files. */
void launchpad_art_clear_cached_sources(void);

#endif
