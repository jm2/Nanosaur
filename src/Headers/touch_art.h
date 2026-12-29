//
// touch_art.h
// Procedural artwork for the touch overlay, styled after Nanosaur's own HUD:
// dark jungle-green discs with the logo's bevelled green rim, and amber glyphs
// matching the infobar lettering. Pure CPU code (no GL) so tests can run it.
//

#pragma once

#include <stdint.h>
#include "touch_controls.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TOUCH_ART_CELL_SIZE		256
#define TOUCH_ART_GRID			4
#define TOUCH_ART_ATLAS_SIZE	(TOUCH_ART_CELL_SIZE * TOUCH_ART_GRID)

typedef enum
{
	kTouchArt_ButtonBase = 0,
	kTouchArt_ButtonBasePressed,
	kTouchArt_StickRing,
	kTouchArt_StickNub,
	kTouchArt_GlyphArrowUp,			// ArrowDown = vertical flip
	kTouchArt_GlyphArrowLeft,		// ArrowRight = horizontal flip
	kTouchArt_GlyphConfirm,
	kTouchArt_GlyphBack,
	kTouchArt_GlyphAttack,
	kTouchArt_GlyphJump,
	kTouchArt_GlyphPickUp,
	kTouchArt_GlyphJetUp,
	kTouchArt_GlyphJetDown,
	kTouchArt_GlyphNextWeapon,
	kTouchArt_GlyphCamera,
	kTouchArt_GlyphPause,
	NUM_TOUCH_ART_CELLS
} TouchArtCell;

typedef struct
{
	float u0, v0, u1, v1;
} TouchArtUV;

// Renders every cell into a tightly packed RGBA8 buffer of
// TOUCH_ART_ATLAS_SIZE x TOUCH_ART_ATLAS_SIZE pixels (straight alpha).
void TouchArt_BuildAtlas(uint8_t* rgba);

// Texture coordinates of a cell, with optional mirroring.
TouchArtUV TouchArt_GetCellUV(TouchArtCell cell, bool flipX, bool flipY);

// Atlas cell and mirroring for a layout glyph. Returns false for kTouchGlyph_None.
bool TouchArt_GetGlyphUV(TouchGlyph glyph, TouchArtUV* outUV);

#ifdef __cplusplus
}
#endif
