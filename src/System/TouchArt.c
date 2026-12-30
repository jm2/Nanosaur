//
// TouchArt.c
// Procedural touch-overlay artwork drawn with anti-aliased signed distance
// fields. The palette borrows from the NANOSAUR logo (bright green face over a
// dark green bevel) and the infobar's amber lettering.
//

#include "touch_art.h"
#include <math.h>
#include <string.h>

typedef struct { float r, g, b, a; } ArtColor;

typedef struct
{
	uint8_t*	pixels;		// atlas base
	int			cellX;		// top-left pixel of the cell in the atlas
	int			cellY;
} ArtCanvas;

static const float kPixel = 2.0f / (float) TOUCH_ART_CELL_SIZE;	// one texel in cell space ([-1, 1])

/****************************/
/*    SMALL MATH HELPERS    */
/****************************/

static float Clamp01(float v)
{
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float Mix(float a, float b, float t)
{
	return a + (b - a) * t;
}

static ArtColor MixColor(ArtColor a, ArtColor b, float t)
{
	t = Clamp01(t);
	return (ArtColor) { Mix(a.r, b.r, t), Mix(a.g, b.g, t), Mix(a.b, b.b, t), Mix(a.a, b.a, t) };
}

static ArtColor Hex(uint32_t rgb, float alpha)
{
	return (ArtColor) {
		((rgb >> 16) & 0xFF) / 255.0f,
		((rgb >> 8) & 0xFF) / 255.0f,
		(rgb & 0xFF) / 255.0f,
		alpha
	};
}

static float SmoothStep(float e0, float e1, float x)
{
	float t = Clamp01((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}

// Anti-aliased coverage of a signed distance (negative inside).
static float Coverage(float d)
{
	return Clamp01(0.5f - d / kPixel);
}

static float SdCircle(float x, float y, float cx, float cy, float r)
{
	float dx = x - cx;
	float dy = y - cy;
	return sqrtf(dx * dx + dy * dy) - r;
}

static float SdCapsule(float x, float y, float ax, float ay, float bx, float by, float r)
{
	float pax = x - ax, pay = y - ay;
	float bax = bx - ax, bay = by - ay;
	float h = Clamp01((pax * bax + pay * bay) / (bax * bax + bay * bay));
	float dx = pax - bax * h;
	float dy = pay - bay * h;
	return sqrtf(dx * dx + dy * dy) - r;
}

static float SdRoundRect(float x, float y, float cx, float cy, float hw, float hh, float r)
{
	float qx = fabsf(x - cx) - (hw - r);
	float qy = fabsf(y - cy) - (hh - r);
	float ox = qx > 0.0f ? qx : 0.0f;
	float oy = qy > 0.0f ? qy : 0.0f;
	float inside = qx > qy ? qx : qy;
	if (inside > 0.0f)
		inside = 0.0f;
	return sqrtf(ox * ox + oy * oy) + inside - r;
}

// Signed distance to a triangle (exact; vertices in any winding).
static float SdTriangle(float x, float y, float ax, float ay, float bx, float by, float cx, float cy)
{
	float vx[3] = { ax, bx, cx };
	float vy[3] = { ay, by, cy };
	float best = 1e9f;
	float sign = 0.0f;
	int crossings = 0;

	for (int i = 0, j = 2; i < 3; j = i++)
	{
		float ex = vx[j] - vx[i];
		float ey = vy[j] - vy[i];
		float wx = x - vx[i];
		float wy = y - vy[i];
		float h = Clamp01((wx * ex + wy * ey) / (ex * ex + ey * ey));
		float dx = wx - ex * h;
		float dy = wy - ey * h;
		float d2 = dx * dx + dy * dy;
		if (d2 < best)
			best = d2;

		// Even-odd point-in-polygon test
		if ((vy[i] > y) != (vy[j] > y))
		{
			float xCross = vx[i] + (y - vy[i]) * (vx[j] - vx[i]) / (vy[j] - vy[i]);
			if (x < xCross)
				crossings++;
		}
	}

	sign = (crossings & 1) ? -1.0f : 1.0f;
	return sign * sqrtf(best);
}

// Distance to an arc of radius r (centred on the origin) spanning angles
// [a0, a1] (radians, increasing clockwise because Y points down), thickness t.
static float SdArc(float x, float y, float r, float a0, float a1, float t)
{
	float ang = atan2f(y, x);
	while (ang < a0) ang += 6.2831853f;
	while (ang > a0 + 6.2831853f) ang -= 6.2831853f;

	if (ang <= a1)
		return fabsf(sqrtf(x * x + y * y) - r) - t;

	float d0 = SdCircle(x, y, r * cosf(a0), r * sinf(a0), 0.0f);
	float d1 = SdCircle(x, y, r * cosf(a1), r * sinf(a1), 0.0f);
	return (d0 < d1 ? d0 : d1) - t;
}

static float Union(float a, float b)
{
	return a < b ? a : b;
}

static float Subtract(float a, float b)
{
	return a > -b ? a : -b;
}

/****************************/
/*      PIXEL COMPOSITING   */
/****************************/

static void BlendOver(uint8_t* px, ArtColor src, float coverage)
{
	float sa = Clamp01(src.a * coverage);
	if (sa <= 0.0f)
		return;

	float da = px[3] / 255.0f;
	float outA = sa + da * (1.0f - sa);

	float dr = px[0] / 255.0f;
	float dg = px[1] / 255.0f;
	float db = px[2] / 255.0f;

	float r = (src.r * sa + dr * da * (1.0f - sa)) / outA;
	float g = (src.g * sa + dg * da * (1.0f - sa)) / outA;
	float b = (src.b * sa + db * da * (1.0f - sa)) / outA;

	px[0] = (uint8_t) (Clamp01(r) * 255.0f + 0.5f);
	px[1] = (uint8_t) (Clamp01(g) * 255.0f + 0.5f);
	px[2] = (uint8_t) (Clamp01(b) * 255.0f + 0.5f);
	px[3] = (uint8_t) (Clamp01(outA) * 255.0f + 0.5f);
}

static uint8_t* CanvasPixel(const ArtCanvas* canvas, int x, int y)
{
	return canvas->pixels + 4 * ((size_t) (canvas->cellY + y) * TOUCH_ART_ATLAS_SIZE + (size_t) (canvas->cellX + x));
}

static void CellToSpace(int px, int py, float* x, float* y)
{
	*x = ((float) px + 0.5f) * kPixel - 1.0f;
	*y = ((float) py + 0.5f) * kPixel - 1.0f;
}

/****************************/
/*      PALETTE             */
/****************************/

// Infobar amber lettering
static const uint32_t kGlyphTop		= 0xFFE36A;
static const uint32_t kGlyphBottom	= 0xF08A12;
static const uint32_t kGlyphOutline	= 0x1C0E02;

// NANOSAUR logo greens
static const uint32_t kRimLight		= 0x4CD65A;
static const uint32_t kRimDark		= 0x0B4416;
static const uint32_t kFaceCenter	= 0x15401D;
static const uint32_t kFaceEdge		= 0x061509;
static const uint32_t kOuterStroke	= 0x020A04;

/****************************/
/*      DISC CELLS          */
/****************************/

static void DrawDisc(const ArtCanvas* canvas, bool pressed)
{
	const float rOuter = 0.90f;
	const float rRim = 0.78f;

	ArtColor rimLight = pressed ? Hex(0x8CFF8C, 1.0f) : Hex(kRimLight, 1.0f);
	ArtColor rimDark = pressed ? Hex(0x1C7A2A, 1.0f) : Hex(kRimDark, 1.0f);
	ArtColor faceCenter = pressed ? Hex(0x2A7A34, 0.96f) : Hex(kFaceCenter, 0.92f);
	ArtColor faceEdge = pressed ? Hex(0x0E3414, 0.96f) : Hex(kFaceEdge, 0.92f);

	for (int py = 0; py < TOUCH_ART_CELL_SIZE; py++)
	{
		for (int px = 0; px < TOUCH_ART_CELL_SIZE; px++)
		{
			float x, y;
			CellToSpace(px, py, &x, &y);
			uint8_t* out = CanvasPixel(canvas, px, py);
			float dist = sqrtf(x * x + y * y);

			// Soft drop shadow (or a green glow when pressed)
			{
				float sd = sqrtf(x * x + (y - 0.04f) * (y - 0.04f));
				float shadow = 1.0f - SmoothStep(rOuter - 0.06f, 0.95f, sd);	// ends inside the cell (no mip bleed)
				ArtColor c = pressed ? Hex(0x3CFF5A, 0.55f) : Hex(0x000000, 0.50f);
				BlendOver(out, c, shadow);
			}

			// Dark outer stroke
			BlendOver(out, Hex(kOuterStroke, 1.0f), Coverage(dist - rOuter));

			// Bevelled rim: lit from the top-left like the logo lettering
			if (dist > 0.0001f)
			{
				float nx = x / dist;
				float ny = y / dist;
				float light = 0.5f + 0.5f * (-(nx + ny) * 0.70710678f);
				ArtColor rim = MixColor(rimDark, rimLight, light);
				BlendOver(out, rim, Coverage(dist - (rOuter - 0.03f)));
			}

			// Inner face: radial gradient, slightly translucent
			{
				float t = Clamp01(dist / rRim);
				ArtColor face = MixColor(faceCenter, faceEdge, t * t);
				BlendOver(out, face, Coverage(dist - rRim));
			}

			// Inner shadow under the top rim edge
			{
				float inner = SmoothStep(rRim - 0.10f, rRim, dist) * SmoothStep(0.2f, -0.6f, y);
				BlendOver(out, Hex(0x000000, 0.35f), inner * Coverage(dist - rRim));
			}

			// Specular glint on the upper-left of the face
			{
				float g = SdCircle(x, y, -0.22f, -0.30f, 0.40f);
				float glint = (1.0f - SmoothStep(-0.30f, 0.05f, g)) * 0.12f;
				BlendOver(out, Hex(0xFFFFFF, 1.0f), glint * Coverage(dist - rRim));
			}
		}
	}
}

static void DrawStickRing(const ArtCanvas* canvas)
{
	for (int py = 0; py < TOUCH_ART_CELL_SIZE; py++)
	{
		for (int px = 0; px < TOUCH_ART_CELL_SIZE; px++)
		{
			float x, y;
			CellToSpace(px, py, &x, &y);
			uint8_t* out = CanvasPixel(canvas, px, py);
			float dist = sqrtf(x * x + y * y);

			// Translucent well
			BlendOver(out, Hex(kFaceEdge, 0.38f), Coverage(dist - 0.86f));

			// Outer stroke + bevelled ring
			float ring = fabsf(dist - 0.88f) - 0.07f;
			BlendOver(out, Hex(kOuterStroke, 1.0f), Coverage(ring - 0.02f));
			if (dist > 0.0001f)
			{
				float light = 0.5f + 0.5f * (-(x + y) / dist * 0.70710678f);
				BlendOver(out, MixColor(Hex(kRimDark, 1.0f), Hex(kRimLight, 1.0f), light), Coverage(ring));
			}

			// Amber direction notches: forward/back/turn
			float notch = 1e9f;
			notch = Union(notch, SdTriangle(x, y, 0.0f, -0.74f, 0.09f, -0.60f, -0.09f, -0.60f));
			notch = Union(notch, SdTriangle(x, y, 0.0f, 0.74f, 0.09f, 0.60f, -0.09f, 0.60f));
			notch = Union(notch, SdTriangle(x, y, -0.74f, 0.0f, -0.60f, 0.09f, -0.60f, -0.09f));
			notch = Union(notch, SdTriangle(x, y, 0.74f, 0.0f, 0.60f, 0.09f, 0.60f, -0.09f));
			BlendOver(out, Hex(kGlyphOutline, 0.85f), Coverage(notch - 0.025f));
			BlendOver(out, MixColor(Hex(kGlyphTop, 0.9f), Hex(kGlyphBottom, 0.9f), (y + 1.0f) * 0.5f), Coverage(notch));
		}
	}
}

static void DrawStickNub(const ArtCanvas* canvas)
{
	for (int py = 0; py < TOUCH_ART_CELL_SIZE; py++)
	{
		for (int px = 0; px < TOUCH_ART_CELL_SIZE; px++)
		{
			float x, y;
			CellToSpace(px, py, &x, &y);
			uint8_t* out = CanvasPixel(canvas, px, py);
			float dist = sqrtf(x * x + y * y);

			// Shadow
			{
				float sd = sqrtf(x * x + (y - 0.06f) * (y - 0.06f));
				BlendOver(out, Hex(0x000000, 0.55f), 1.0f - SmoothStep(0.80f, 0.92f, sd));
			}

			BlendOver(out, Hex(kOuterStroke, 1.0f), Coverage(dist - 0.88f));

			if (dist > 0.0001f)
			{
				float light = 0.5f + 0.5f * (-(x + y) / dist * 0.70710678f);
				BlendOver(out, MixColor(Hex(kRimDark, 1.0f), Hex(kRimLight, 1.0f), light), Coverage(dist - 0.84f));
			}

			// Domed face, brighter than buttons so the thumb position reads at a glance
			{
				float t = Clamp01(dist / 0.70f);
				ArtColor face = MixColor(Hex(0x2F9A3C, 1.0f), Hex(0x0E3A16, 1.0f), t);
				BlendOver(out, face, Coverage(dist - 0.70f));
			}

			// Concentric grip ridges
			for (int ridge = 1; ridge <= 2; ridge++)
			{
				float r = 0.22f * (float) ridge;
				float d = fabsf(dist - r) - 0.018f;
				BlendOver(out, Hex(0x000000, 0.35f), Coverage(d));
			}

			// Amber centre stud
			BlendOver(out, Hex(kGlyphOutline, 0.9f), Coverage(dist - 0.14f));
			BlendOver(out, MixColor(Hex(kGlyphTop, 1.0f), Hex(kGlyphBottom, 1.0f), (y + 0.12f) / 0.24f), Coverage(dist - 0.11f));

			// Glint
			float g = SdCircle(x, y, -0.20f, -0.26f, 0.30f);
			BlendOver(out, Hex(0xFFFFFF, 0.16f), (1.0f - SmoothStep(-0.25f, 0.05f, g)) * Coverage(dist - 0.70f));
		}
	}
}

/****************************/
/*      GLYPH CELLS         */
/****************************/

typedef float (*GlyphSdf)(float x, float y);

static float GlyphArrowUp(float x, float y)
{
	float head = SdTriangle(x, y, 0.0f, -0.52f, 0.46f, 0.02f, -0.46f, 0.02f);
	float stem = SdRoundRect(x, y, 0.0f, 0.20f, 0.17f, 0.24f, 0.04f);
	return Union(head, stem) - 0.02f;
}

static float GlyphArrowLeft(float x, float y)
{
	return GlyphArrowUp(y, x);
}

static float GlyphConfirm(float x, float y)
{
	float a = SdCapsule(x, y, -0.38f, 0.02f, -0.10f, 0.30f, 0.095f);
	float b = SdCapsule(x, y, -0.10f, 0.30f, 0.40f, -0.30f, 0.095f);
	return Union(a, b);
}

static float GlyphBack(float x, float y)
{
	float a = SdCapsule(x, y, -0.32f, -0.32f, 0.32f, 0.32f, 0.095f);
	float b = SdCapsule(x, y, 0.32f, -0.32f, -0.32f, 0.32f, 0.095f);
	return Union(a, b);
}

static float GlyphAttack(float x, float y)
{
	// Targeting reticle
	float ring = fabsf(sqrtf(x * x + y * y) - 0.34f) - 0.065f;
	float d = ring;
	d = Union(d, SdCapsule(x, y, 0.0f, -0.56f, 0.0f, -0.18f, 0.058f));
	d = Union(d, SdCapsule(x, y, 0.0f, 0.18f, 0.0f, 0.56f, 0.058f));
	d = Union(d, SdCapsule(x, y, -0.56f, 0.0f, -0.18f, 0.0f, 0.058f));
	d = Union(d, SdCapsule(x, y, 0.18f, 0.0f, 0.56f, 0.0f, 0.058f));
	d = Union(d, SdCircle(x, y, 0.0f, 0.0f, 0.08f));
	return d;
}

static float GlyphJump(float x, float y)
{
	float d = 1e9f;
	for (int i = 0; i < 2; i++)
	{
		float oy = 0.32f * (float) i;
		d = Union(d, SdCapsule(x, y, -0.36f, 0.02f + oy - 0.10f, 0.0f, -0.32f + oy - 0.10f, 0.085f));
		d = Union(d, SdCapsule(x, y, 0.0f, -0.32f + oy - 0.10f, 0.36f, 0.02f + oy - 0.10f, 0.085f));
	}
	return d;
}

static float GlyphPickUp(float x, float y)
{
	// Arrow dropping into a tray
	float tray = 1e9f;
	tray = Union(tray, SdCapsule(x, y, -0.42f, 0.12f, -0.42f, 0.46f, 0.065f));
	tray = Union(tray, SdCapsule(x, y, -0.42f, 0.46f, 0.42f, 0.46f, 0.065f));
	tray = Union(tray, SdCapsule(x, y, 0.42f, 0.46f, 0.42f, 0.12f, 0.065f));
	float stem = SdRoundRect(x, y, 0.0f, -0.24f, 0.09f, 0.26f, 0.03f);
	float head = SdTriangle(x, y, 0.0f, 0.30f, 0.25f, 0.00f, -0.25f, 0.00f);
	return Union(tray, Union(stem, head));
}

static float JetExhaust(float x, float y, float cy)
{
	// Jetpack nozzle with three flame tongues below it
	float nozzle = SdRoundRect(x, y, 0.0f, cy, 0.18f, 0.075f, 0.03f);
	float center = SdTriangle(x, y, -0.12f, cy + 0.06f, 0.12f, cy + 0.06f, 0.0f, cy + 0.46f);
	float left = SdTriangle(x, y, -0.19f, cy + 0.06f, -0.04f, cy + 0.06f, -0.17f, cy + 0.32f);
	float right = SdTriangle(x, y, 0.19f, cy + 0.06f, 0.04f, cy + 0.06f, 0.17f, cy + 0.32f);
	return Union(nozzle, Union(center, Union(left, right)));
}

static float GlyphJetUp(float x, float y)
{
	float arrow = SdTriangle(x, y, 0.0f, -0.60f, 0.28f, -0.30f, -0.28f, -0.30f);
	return Union(arrow, JetExhaust(x, y, -0.14f));
}

static float GlyphJetDown(float x, float y)
{
	float arrow = SdTriangle(x, y, 0.0f, 0.60f, 0.28f, 0.30f, -0.28f, 0.30f);
	return Union(arrow, JetExhaust(x, y, -0.44f));
}

static float CycleArrow(float x, float y, float r, float a0, float a1)
{
	float arc = SdArc(x, y, r, a0, a1, 0.06f);

	// Arrowhead at the arc end, pointing along the clockwise tangent
	float ex = r * cosf(a1), ey = r * sinf(a1);
	float tx = -sinf(a1), ty = cosf(a1);		// tangent (direction of travel)
	float nx = cosf(a1), ny = sinf(a1);			// radial
	float head = SdTriangle(x, y,
			ex + tx * 0.22f, ey + ty * 0.22f,
			ex + nx * 0.18f - tx * 0.02f, ey + ny * 0.18f - ty * 0.02f,
			ex - nx * 0.18f - tx * 0.02f, ey - ny * 0.18f - ty * 0.02f);
	return Union(arc, head);
}

static float GlyphNextWeapon(float x, float y)
{
	// Two clockwise arrows chasing each other: "cycle"
	const float r = 0.38f;
	float upper = CycleArrow(x, y, r, -2.75f, -0.55f);
	float lower = CycleArrow(x, y, r, 0.39f, 2.59f);
	return Union(upper, lower);
}

static float GlyphCamera(float x, float y)
{
	float body = SdRoundRect(x, y, 0.0f, 0.08f, 0.44f, 0.28f, 0.08f);
	float hump = SdRoundRect(x, y, -0.16f, -0.22f, 0.16f, 0.08f, 0.04f);
	float lensHole = SdCircle(x, y, 0.02f, 0.08f, 0.17f);
	float lens = SdCircle(x, y, 0.02f, 0.08f, 0.08f);
	return Union(Subtract(Union(body, hump), lensHole), lens);
}

static float GlyphPause(float x, float y)
{
	float a = SdRoundRect(x, y, -0.17f, 0.0f, 0.10f, 0.36f, 0.05f);
	float b = SdRoundRect(x, y, 0.17f, 0.0f, 0.10f, 0.36f, 0.05f);
	return Union(a, b);
}

static void DrawGlyph(const ArtCanvas* canvas, GlyphSdf sdf)
{
	const float glyphScale = 1.0f;		// glyph space == cell space; designs stay within ~0.6 radius
	const float outline = 0.055f;
	const float bevel = 0.05f;

	for (int py = 0; py < TOUCH_ART_CELL_SIZE; py++)
	{
		for (int px = 0; px < TOUCH_ART_CELL_SIZE; px++)
		{
			float x, y;
			CellToSpace(px, py, &x, &y);
			uint8_t* out = CanvasPixel(canvas, px, py);

			float d = sdf(x / glyphScale, y / glyphScale) * glyphScale;

			// Drop shadow, then dark outline, then the amber fill
			float ds = sdf(x / glyphScale, (y - 0.035f) / glyphScale) * glyphScale;
			BlendOver(out, Hex(0x000000, 0.45f), Coverage(ds - outline));
			BlendOver(out, Hex(kGlyphOutline, 0.95f), Coverage(d - outline));

			ArtColor fill = MixColor(Hex(kGlyphTop, 1.0f), Hex(kGlyphBottom, 1.0f), (y + 0.55f) / 1.1f);
			BlendOver(out, fill, Coverage(d));

			// Light inner bevel along the upper edges of the glyph
			float du = sdf(x / glyphScale, (y + bevel) / glyphScale) * glyphScale;
			float rim = Coverage(d) * Clamp01(du / bevel);
			BlendOver(out, Hex(0xFFF6C8, 0.55f), rim);
		}
	}
}

/****************************/
/*      PUBLIC API          */
/****************************/

void TouchArt_BuildAtlas(uint8_t* rgba)
{
	if (!rgba)
		return;

	// Transparent pixels carry the outline colour so filtering never fringes light.
	for (size_t i = 0; i < (size_t) TOUCH_ART_ATLAS_SIZE * TOUCH_ART_ATLAS_SIZE; i++)
	{
		rgba[i * 4 + 0] = 0x06;
		rgba[i * 4 + 1] = 0x10;
		rgba[i * 4 + 2] = 0x08;
		rgba[i * 4 + 3] = 0;
	}

	static const GlyphSdf kGlyphs[NUM_TOUCH_ART_CELLS] =
	{
		[kTouchArt_GlyphArrowUp]		= GlyphArrowUp,
		[kTouchArt_GlyphArrowLeft]		= GlyphArrowLeft,
		[kTouchArt_GlyphConfirm]		= GlyphConfirm,
		[kTouchArt_GlyphBack]			= GlyphBack,
		[kTouchArt_GlyphAttack]			= GlyphAttack,
		[kTouchArt_GlyphJump]			= GlyphJump,
		[kTouchArt_GlyphPickUp]			= GlyphPickUp,
		[kTouchArt_GlyphJetUp]			= GlyphJetUp,
		[kTouchArt_GlyphJetDown]		= GlyphJetDown,
		[kTouchArt_GlyphNextWeapon]		= GlyphNextWeapon,
		[kTouchArt_GlyphCamera]			= GlyphCamera,
		[kTouchArt_GlyphPause]			= GlyphPause,
	};

	for (int cell = 0; cell < NUM_TOUCH_ART_CELLS; cell++)
	{
		ArtCanvas canvas =
		{
			.pixels = rgba,
			.cellX = (cell % TOUCH_ART_GRID) * TOUCH_ART_CELL_SIZE,
			.cellY = (cell / TOUCH_ART_GRID) * TOUCH_ART_CELL_SIZE,
		};

		switch (cell)
		{
			case kTouchArt_ButtonBase:			DrawDisc(&canvas, false);	break;
			case kTouchArt_ButtonBasePressed:	DrawDisc(&canvas, true);	break;
			case kTouchArt_StickRing:			DrawStickRing(&canvas);		break;
			case kTouchArt_StickNub:			DrawStickNub(&canvas);		break;
			default:
				if (kGlyphs[cell])
					DrawGlyph(&canvas, kGlyphs[cell]);
				break;
		}
	}
}

TouchArtUV TouchArt_GetCellUV(TouchArtCell cell, bool flipX, bool flipY)
{
	const float cellUV = 1.0f / (float) TOUCH_ART_GRID;
	// Half-texel inset keeps bilinear/mip sampling inside the cell.
	const float inset = 0.5f / (float) TOUCH_ART_ATLAS_SIZE;

	int col = (int) cell % TOUCH_ART_GRID;
	int row = (int) cell / TOUCH_ART_GRID;

	TouchArtUV uv;
	uv.u0 = col * cellUV + inset;
	uv.u1 = (col + 1) * cellUV - inset;
	uv.v0 = row * cellUV + inset;
	uv.v1 = (row + 1) * cellUV - inset;

	if (flipX)
	{
		float t = uv.u0; uv.u0 = uv.u1; uv.u1 = t;
	}
	if (flipY)
	{
		float t = uv.v0; uv.v0 = uv.v1; uv.v1 = t;
	}
	return uv;
}

bool TouchArt_GetGlyphUV(TouchGlyph glyph, TouchArtUV* outUV)
{
	TouchArtCell cell;
	bool flipX = false;
	bool flipY = false;

	switch (glyph)
	{
		case kTouchGlyph_ArrowUp:		cell = kTouchArt_GlyphArrowUp;							break;
		case kTouchGlyph_ArrowDown:		cell = kTouchArt_GlyphArrowUp;		flipY = true;		break;
		case kTouchGlyph_ArrowLeft:		cell = kTouchArt_GlyphArrowLeft;						break;
		case kTouchGlyph_ArrowRight:	cell = kTouchArt_GlyphArrowLeft;	flipX = true;		break;
		case kTouchGlyph_Confirm:		cell = kTouchArt_GlyphConfirm;							break;
		case kTouchGlyph_Back:			cell = kTouchArt_GlyphBack;								break;
		case kTouchGlyph_Attack:		cell = kTouchArt_GlyphAttack;							break;
		case kTouchGlyph_Jump:			cell = kTouchArt_GlyphJump;								break;
		case kTouchGlyph_PickUp:		cell = kTouchArt_GlyphPickUp;							break;
		case kTouchGlyph_JetUp:			cell = kTouchArt_GlyphJetUp;							break;
		case kTouchGlyph_JetDown:		cell = kTouchArt_GlyphJetDown;							break;
		case kTouchGlyph_NextWeapon:	cell = kTouchArt_GlyphNextWeapon;						break;
		case kTouchGlyph_Camera:		cell = kTouchArt_GlyphCamera;							break;
		case kTouchGlyph_Pause:			cell = kTouchArt_GlyphPause;							break;
		default:
			return false;
	}

	if (outUV)
		*outUV = TouchArt_GetCellUV(cell, flipX, flipY);
	return true;
}
