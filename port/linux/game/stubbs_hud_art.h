#ifndef STUBBS_HUD_ART_H
#define STUBBS_HUD_ART_H

enum
{
	STUBBS_HUD_ICON_FART = 0,
	STUBBS_HUD_ICON_GUT = 1,
	STUBBS_HUD_ICON_HEAD = 2,
	STUBBS_HUD_ICON_HAND = 3,
	STUBBS_HUD_ICON_RALLY = 4,
	STUBBS_HUD_ICON_BITE = 5,
	STUBBS_HUD_ICON_COUNT = 6
};

void stubbs_hud_art_draw_rect(
	float x0,
	float y0,
	float x1,
	float y1,
	unsigned long color_argb);

void stubbs_hud_art_draw_rect_blend(
	float x0,
	float y0,
	float x1,
	float y1,
	unsigned long color_argb,
	short blend_func);

void stubbs_hud_art_draw_vignette(
	float x0,
	float y0,
	float x1,
	float y1,
	unsigned long color_argb);

void stubbs_hud_art_draw_scanlines(
	float x0,
	float y0,
	float x1,
	float y1,
	unsigned long color_argb,
	float scroll_v);

void stubbs_hud_art_draw_icon(
	int icon_index,
	float x0,
	float y0,
	float x1,
	float y1,
	unsigned long tint_argb);

void stubbs_hud_art_dispose(
	void);

#endif
