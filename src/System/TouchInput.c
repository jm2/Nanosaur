//
// TouchInput.c
// Runtime glue for the touch overlay: SDL event routing, context detection,
// safe-area aware layout, and drawing via the 2D quad renderer.
//

#include "game.h"
#include "touch_input.h"
#include "touch_art.h"

/****************************/
/*    STATE                 */
/****************************/

static TouchControllerState	gTouchState;
static TouchLayout			gTouchLayout;
static bool					gTouchLayoutValid = false;
static float				gTouchLayoutLastW = 0.0f;
static float				gTouchLayoutLastH = 0.0f;
static TouchSafeInsets		gTouchLayoutLastInsets;
static TouchContext			gTouchLayoutLastContext = kTouchContext_Menu;
static TouchConfig			gTouchLayoutLastConfig;
static bool					gTouchTappedThisFrame = false;

static GLuint				gTouchAtlasTexture = 0;

// Logical overlay height: buttons are sized against a 480-unit-tall screen so
// they keep the same physical proportion at any resolution.
#define TOUCH_LOGICAL_HEIGHT	480.0f

/****************************/
/*    PREVIEW (SMOKE TESTS) */
/****************************/

// NANOSAUR_TOUCH_PREVIEW = menu | stick | floating | dpad
// Forces the overlay visible (and the gameplay layout) without a touchscreen,
// so CI and screenshots can exercise the overlay renderer.
static const char* GetTouchPreviewMode(void)
{
	const char* mode = SDL_getenv("NANOSAUR_TOUCH_PREVIEW");
	return (mode && mode[0]) ? mode : NULL;
}

/****************************/
/*    CONFIG / CONTEXT      */
/****************************/

static TouchConfig GetCurrentTouchConfig(void)
{
	TouchConfig cfg =
	{
		.overlayMode	= gGamePrefs.touchOverlayMode,
		.moveLayout		= gGamePrefs.touchMoveLayout,
		.opacity		= gGamePrefs.touchOpacity,
		.scale			= gGamePrefs.touchScale,
	};

	if (cfg.overlayMode >= NUM_TOUCH_OVERLAY_MODES)	cfg.overlayMode = kTouchOverlayMode_Auto;
	if (cfg.moveLayout >= NUM_TOUCH_MOVE_LAYOUTS)	cfg.moveLayout = kTouchMoveLayout_FixedStick;
	if (cfg.opacity >= NUM_TOUCH_OPACITY_LEVELS)	cfg.opacity = kTouchOpacity_Medium;
	if (cfg.scale >= NUM_TOUCH_SCALE_LEVELS)		cfg.scale = TouchControls_GetDefaultScale();

	const char* preview = GetTouchPreviewMode();
	if (preview)
	{
		cfg.overlayMode = kTouchOverlayMode_Auto;
		if (0 == SDL_strcmp(preview, "floating"))
			cfg.moveLayout = kTouchMoveLayout_FloatingStick;
		else if (0 == SDL_strcmp(preview, "dpad"))
			cfg.moveLayout = kTouchMoveLayout_DPad;
		else if (0 == SDL_strcmp(preview, "stick"))
			cfg.moveLayout = kTouchMoveLayout_FixedStick;
	}

	return cfg;
}

static TouchContext GetCurrentTouchContext(void)
{
	const char* preview = GetTouchPreviewMode();
	if (preview)
		return 0 == SDL_strcmp(preview, "menu") ? kTouchContext_Menu : kTouchContext_Gameplay;

	// In a level and not paused: gameplay controls. Everything else (title screens,
	// main menu, settings, pause menu, high-score entry) gets the menu D-pad.
	if (gTerrainPtr && !gGamePaused && !SDL_TextInputActive(gSDLWindow))
		return kTouchContext_Gameplay;

	return kTouchContext_Menu;
}

static TouchSafeInsets GetTouchSafeInsets(void)
{
	TouchSafeInsets insets = {0};
	if (!gSDLWindow)
		return insets;

	int winW = 0, winH = 0;
	SDL_Rect safe = {0};
	if (SDL_GetWindowSize(gSDLWindow, &winW, &winH) && winW > 0 && winH > 0
		&& SDL_GetWindowSafeArea(gSDLWindow, &safe) && safe.w > 0 && safe.h > 0)
	{
		float fw = (float) winW;
		float fh = (float) winH;
		insets.left		= (float) safe.x / fw;
		insets.top		= (float) safe.y / fh;
		insets.right	= (float) (winW - (safe.x + safe.w)) / fw;
		insets.bottom	= (float) (winH - (safe.y + safe.h)) / fh;
	}
	return insets;
}

static void RefreshTouchLayout(void)
{
	int winW = 0, winH = 0;
	if (gSDLWindow)
		SDL_GetWindowSize(gSDLWindow, &winW, &winH);
	if (winW <= 0 || winH <= 0)
	{
		winW = 640;
		winH = 480;
	}

	float lh = TOUCH_LOGICAL_HEIGHT;
	float lw = lh * (float) winW / (float) winH;

	TouchSafeInsets insets = GetTouchSafeInsets();
	TouchContext context = GetCurrentTouchContext();
	TouchConfig cfg = GetCurrentTouchConfig();

	if (gTouchLayoutValid
		&& lw == gTouchLayoutLastW
		&& lh == gTouchLayoutLastH
		&& 0 == SDL_memcmp(&insets, &gTouchLayoutLastInsets, sizeof(insets))
		&& context == gTouchLayoutLastContext
		&& 0 == SDL_memcmp(&cfg, &gTouchLayoutLastConfig, sizeof(cfg)))
	{
		return;
	}

	TouchControls_ComputeLayout(lw, lh, &insets, context, &cfg, &gTouchLayout);
	gTouchLayoutLastW = lw;
	gTouchLayoutLastH = lh;
	gTouchLayoutLastInsets = insets;
	gTouchLayoutLastContext = context;
	gTouchLayoutLastConfig = cfg;
	gTouchLayoutValid = true;
}

/****************************/
/*    PUBLIC: INPUT         */
/****************************/

void TouchInput_Reset(void)
{
	TouchControls_Reset(&gTouchState);
	gTouchLayoutValid = false;
	gTouchTappedThisFrame = false;
}

void TouchInput_BeginFrame(void)
{
	gTouchTappedThisFrame = false;
	gTouchState.freshTapPending = false;
	RefreshTouchLayout();		// keep layout fresh for this frame's hit-testing
	if (gTouchLayoutValid)
		TouchControls_SyncContext(&gTouchState, &gTouchLayout);	// before this frame's new fingers arrive
}

bool TouchInput_IsVisible(void)
{
	if (GetTouchPreviewMode())
		return true;

#if defined(__TVOS__)
	return false;
#else
	TouchConfig cfg = GetCurrentTouchConfig();
	if (cfg.overlayMode == kTouchOverlayMode_Off && GetCurrentTouchContext() != kTouchContext_Menu)
		return false;
	return gTouchState.visible;
#endif
}

bool TouchInput_TappedThisFrame(void)
{
	return gTouchTappedThisFrame;
}

void TouchInput_Hide(void)
{
	TouchControls_Hide(&gTouchState);
}

void TouchInput_ClearFingers(void)
{
	TouchControls_ClearFingers(&gTouchState);
}

const TouchOutputState* TouchInput_GetOutput(void)
{
	static const TouchOutputState kIdle = {0};
	if (!gTouchState.visible)
		return &kIdle;
	return &gTouchState.output;
}

static bool IsSystemKey(SDL_Scancode sc)
{
	switch (sc)
	{
		// Android navigation and hardware volume keys must not dismiss the overlay.
		case SDL_SCANCODE_AC_BACK:
		case SDL_SCANCODE_AC_HOME:
		case SDL_SCANCODE_MENU:
		case SDL_SCANCODE_VOLUMEUP:
		case SDL_SCANCODE_VOLUMEDOWN:
		case SDL_SCANCODE_MUTE:
			return true;
		default:
			return false;
	}
}

void TouchInput_HandleEvent(const SDL_Event* event)
{
	switch (event->type)
	{
#if !defined(__TVOS__)
		// Direct touchscreen input (strictly gated on direct touchscreens; never
		// activated by motion, trackpads, mouse/pen-emulated touch, or pads).
		case SDL_EVENT_FINGER_DOWN:
		{
			SDL_TouchID tid = event->tfinger.touchID;
			SDL_TouchDeviceType dtype = SDL_GetTouchDeviceType(tid);
			const char* dname = SDL_GetTouchDeviceName(tid);
			TouchConfig cfg = GetCurrentTouchConfig();
			bool wasVisible = gTouchState.visible;

			if (TouchControls_HandleFingerDown(
					&gTouchState, &cfg, gTouchLayoutValid ? &gTouchLayout : NULL,
					tid, dtype, dname, event->tfinger.fingerID, event->tfinger.x, event->tfinger.y))
			{
				gTouchTappedThisFrame = true;
				if (!wasVisible)
				{
					SDL_Log("Touch overlay activated: touchID=%llu type=%d name='%s'",
							(unsigned long long) tid, (int) dtype, dname ? dname : "");
				}
			}
			break;
		}

		case SDL_EVENT_FINGER_MOTION:
		{
			SDL_TouchID tid = event->tfinger.touchID;
			TouchControls_HandleFingerMotion(
					&gTouchState, gTouchLayoutValid ? &gTouchLayout : NULL,
					tid, SDL_GetTouchDeviceType(tid), SDL_GetTouchDeviceName(tid),
					event->tfinger.fingerID, event->tfinger.x, event->tfinger.y);
			break;
		}

		case SDL_EVENT_FINGER_UP:
		case SDL_EVENT_FINGER_CANCELED:
			TouchControls_HandleFingerUp(&gTouchState, event->tfinger.touchID, event->tfinger.fingerID);
			break;
#endif

		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
		case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
			gTouchLayoutValid = false;
			break;

		case SDL_EVENT_WINDOW_FOCUS_LOST:
		case SDL_EVENT_WINDOW_MINIMIZED:
			// Release fingers so nothing stays stuck across focus loss.
			TouchControls_ClearFingers(&gTouchState);
			break;

		case SDL_EVENT_KEY_DOWN:
			if (!event->key.repeat && !IsSystemKey(event->key.scancode))
				TouchControls_HandleOtherDeviceInput(&gTouchState);
			break;

		case SDL_EVENT_MOUSE_BUTTON_DOWN:
			if (event->button.which != SDL_TOUCH_MOUSEID && event->button.which != SDL_PEN_MOUSEID)
				TouchControls_HandleOtherDeviceInput(&gTouchState);
			break;

		case SDL_EVENT_MOUSE_WHEEL:
			if (event->wheel.which != SDL_TOUCH_MOUSEID && event->wheel.which != SDL_PEN_MOUSEID)
				TouchControls_HandleOtherDeviceInput(&gTouchState);
			break;

		case SDL_EVENT_MOUSE_MOTION:
			if (event->motion.which != SDL_TOUCH_MOUSEID && event->motion.which != SDL_PEN_MOUSEID)
				TouchControls_HandleMouseMotion(&gTouchState, event->motion.xrel, event->motion.yrel);
			break;

		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
			TouchControls_HandleOtherDeviceInput(&gTouchState);
			break;

		case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			// Ignore drift and resting triggers: only a deliberate push hides the overlay.
			if (event->gaxis.value > 16000 || event->gaxis.value < -16000)
				TouchControls_HandleOtherDeviceInput(&gTouchState);
			break;

		default:
			break;
	}
}

static void PruneGhostTouchFingers(void)
{
#if !defined(__TVOS__)
	if (!gTouchState.visible)
		return;

	bool anyActive = false;
	for (int i = 0; i < TOUCH_MAX_FINGERS; i++)
	{
		if (gTouchState.fingers[i].active)
		{
			anyActive = true;
			break;
		}
	}
	if (!anyActive)
		return;

	TouchLiveFinger liveFingers[TOUCH_MAX_FINGERS * 2];
	int numLiveFingers = 0;

	int numDevices = 0;
	SDL_TouchID* devices = SDL_GetTouchDevices(&numDevices);
	if (devices)
	{
		for (int d = 0; d < numDevices; d++)
		{
			SDL_TouchID tid = devices[d];
			if (!TouchControls_IsDirectTouchDeviceAllowed(tid, SDL_GetTouchDeviceType(tid), SDL_GetTouchDeviceName(tid)))
				continue;

			int numFingers = 0;
			SDL_Finger** fingers = SDL_GetTouchFingers(tid, &numFingers);
			if (!fingers)
				continue;

			for (int f = 0; f < numFingers && numLiveFingers < (int) SDL_arraysize(liveFingers); f++)
			{
				liveFingers[numLiveFingers].touchId = tid;
				liveFingers[numLiveFingers].fingerId = fingers[f]->id;
				numLiveFingers++;
			}
			SDL_free(fingers);
		}
		SDL_free(devices);
	}

	// ~10 frames of grace for OS gestures or transient drops.
	TouchControls_PruneMissingFingers(&gTouchState, liveFingers, numLiveFingers, 10);
#endif
}

void TouchInput_EndFrame(void)
{
	PruneGhostTouchFingers();

	// Context may have changed while events were processed (e.g. pause toggled).
	RefreshTouchLayout();

	TouchConfig cfg = GetCurrentTouchConfig();
	if (GetTouchPreviewMode())
		gTouchState.visible = true;

	TouchControls_Evaluate(&gTouchState, &cfg, &gTouchLayout);
}

/****************************/
/*    PUBLIC: DRAWING       */
/****************************/

static void EnsureAtlasTexture(void)
{
	if (gTouchAtlasTexture)
		return;

	size_t numBytes = (size_t) TOUCH_ART_ATLAS_SIZE * TOUCH_ART_ATLAS_SIZE * 4;
	uint8_t* pixels = (uint8_t*) SDL_malloc(numBytes);
	if (!pixels)
		return;

	TouchArt_BuildAtlas(pixels);

	gTouchAtlasTexture = Render_LoadTexture(
			GL_RGBA,
			TOUCH_ART_ATLAS_SIZE,
			TOUCH_ART_ATLAS_SIZE,
			GL_RGBA,
			GL_UNSIGNED_BYTE,
			pixels,
			kRendererTextureFlags_ClampBoth | kRendererTextureFlags_Mipmap);

	SDL_free(pixels);
}

void TouchInput_DisposeGraphics(void)
{
	if (gTouchAtlasTexture)
	{
		Render_DeleteTextures(1, &gTouchAtlasTexture);
		gTouchAtlasTexture = 0;
	}
}

typedef struct
{
	float scaleX;		// window pixels per logical unit
	float scaleY;
	float originX;		// window pixel of logical (0,0)
	float originY;
} OverlayMapping;

static void PushQuad(Render2DQuad* quads, int* numQuads, int maxQuads,
		const OverlayMapping* m, float cx, float cy, float diameter,
		TouchArtUV uv, float alpha, float brightness)
{
	if (*numQuads >= maxQuads)
		return;

	float halfW = diameter * 0.5f * m->scaleX;
	float halfH = diameter * 0.5f * m->scaleY;
	float px = m->originX + cx * m->scaleX;
	float py = m->originY + cy * m->scaleY;

	Render2DQuad* q = &quads[(*numQuads)++];
	q->left		= px - halfW;
	q->right	= px + halfW;
	q->top		= py - halfH;
	q->bottom	= py + halfH;
	q->u0		= uv.u0;
	q->v0		= uv.v0;
	q->u1		= uv.u1;
	q->v1		= uv.v1;
	q->color	= (TQ3ColorRGBA) { brightness, brightness, brightness, alpha };
}

void TouchInput_DrawOverlay(void)
{
	if (!TouchInput_IsVisible() || !gTouchLayoutValid || gWindowWidth <= 0 || gWindowHeight <= 0)
		return;

	// iOS suspends GPU work in the background; the screens that present frames
	// directly (title, movies, settings) still call Render_SwapWindow then.
	if (QD3D_IsAppBackgrounded())
		return;

	EnsureAtlasTexture();
	if (!gTouchAtlasTexture)
		return;

	const TouchLayout* layout = &gTouchLayout;
	TouchConfig cfg = GetCurrentTouchConfig();

	// Logical units span the whole window (the overlay ignores 4:3 pillarboxing
	// so the controls stay under the thumbs at the screen edges).
	OverlayMapping m;
	m.scaleX = (float) gWindowWidth / layout->logicalWidth;
	m.scaleY = (float) gWindowHeight / layout->logicalHeight;
	m.originX = gWindowWidth * 0.5f;
	m.originY = gWindowHeight * 0.5f;

	float idleAlpha = TouchControls_GetOpacityAlpha(cfg.opacity, false);
	float pressedAlpha = TouchControls_GetOpacityAlpha(cfg.opacity, true);

	enum { kMaxQuads = 4 + TOUCH_MAX_LAYOUT_BUTTONS * 2 };
	Render2DQuad quads[kMaxQuads];
	int numQuads = 0;

	TouchArtUV ringUV = TouchArt_GetCellUV(kTouchArt_StickRing, false, false);
	TouchArtUV nubUV = TouchArt_GetCellUV(kTouchArt_StickNub, false, false);
	TouchArtUV baseUV = TouchArt_GetCellUV(kTouchArt_ButtonBase, false, false);
	TouchArtUV basePressedUV = TouchArt_GetCellUV(kTouchArt_ButtonBasePressed, false, false);

	// ---- Movement stick ----

	const TouchStickSpec* st = &layout->stick;
	if (st->enabled)
	{
		bool active = gTouchState.stickFingerActive;
		float ax = active ? gTouchState.stickAnchorX : st->restX;
		float ay = active ? gTouchState.stickAnchorY : st->restY;

		// A floating stick at rest is only a hint of where it will appear.
		float ringAlpha = (st->floating && !active) ? idleAlpha * 0.55f : idleAlpha;

		float nubX = ax;
		float nubY = ay;
		if (active)
		{
			nubX += gTouchState.stickX * st->maxTravel;
			nubY += gTouchState.stickY * st->maxTravel;
		}

		PushQuad(quads, &numQuads, kMaxQuads, &m, ax, ay, st->ringDiameter, ringUV, ringAlpha, 1.0f);
		PushQuad(quads, &numQuads, kMaxQuads, &m, nubX, nubY, st->nubDiameter, nubUV,
				active ? pressedAlpha : ringAlpha, 1.0f);
	}

	// ---- D-pad backing ----

	{
		// Draw a recessed ring behind any four-way pad so it reads as one control.
		float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
		int numArrows = 0;
		for (int b = 0; b < layout->numButtons; b++)
		{
			const TouchButtonSpec* btn = &layout->buttons[b];
			if (btn->control >= kTouchControl_DirUp && btn->control <= kTouchControl_DirRight)
			{
				numArrows++;
				if (btn->cx < minX) minX = btn->cx;
				if (btn->cx > maxX) maxX = btn->cx;
				if (btn->cy < minY) minY = btn->cy;
				if (btn->cy > maxY) maxY = btn->cy;
			}
		}
		if (numArrows == 4)
		{
			float cx = (minX + maxX) * 0.5f;
			float cy = (minY + maxY) * 0.5f;
			float d = (maxX - minX) * 1.55f;
			PushQuad(quads, &numQuads, kMaxQuads, &m, cx, cy, d, ringUV, idleAlpha * 0.6f, 1.0f);
		}
	}

	// ---- Buttons ----

	for (int b = 0; b < layout->numButtons; b++)
	{
		const TouchButtonSpec* btn = &layout->buttons[b];
		bool pressed = btn->control > kTouchControl_None
				&& btn->control < NUM_TOUCH_CONTROLS
				&& gTouchState.controlPressed[btn->control];

		float alpha = pressed ? pressedAlpha : idleAlpha;
		float d = pressed ? btn->diameter * 0.94f : btn->diameter;		// a little "push"

		PushQuad(quads, &numQuads, kMaxQuads, &m, btn->cx, btn->cy, d,
				pressed ? basePressedUV : baseUV, alpha, 1.0f);

		TouchArtUV glyphUV;
		if (TouchArt_GetGlyphUV(btn->glyph, &glyphUV))
		{
			PushQuad(quads, &numQuads, kMaxQuads, &m, btn->cx, btn->cy, d, glyphUV,
					pressed ? 1.0f : SDL_min(1.0f, alpha + 0.15f), 1.0f);
		}
	}

	Render_Draw2DQuads(gTouchAtlasTexture, numQuads, quads);
}
