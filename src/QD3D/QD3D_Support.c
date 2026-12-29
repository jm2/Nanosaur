/****************************/
/*   	QD3D SUPPORT.C	    */
/* By Brian Greenstone      */
/* (c)1997 Pangea Software  */
/* (c)2023 Iliyas Jorio     */
/****************************/


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"

#if defined(NANOSAUR_IOS_ANGLE)
#include "ogl_context_ios_angle.h"
#endif


/****************************/
/*    PROTOTYPES            */
/****************************/

static void CreateLights(QD3DLightDefType *lightDefPtr);
static TQ3Area GetAdjustedPane(Rect paneClip);


/****************************/
/*    CONSTANTS             */
/****************************/


/*********************/
/*    VARIABLES      */
/*********************/

SDL_GLContext					gGLContext = NULL;
extern int						gCurrentAntialiasingLevel;
RenderStats						gRenderStats;

GLuint 							gShadowGLTextureName = 0;

float	gFramesPerSecond = MIN_FPS;				// this is used to maintain a constant timing velocity as frame rates differ
float	gFramesPerSecondFrac = 1.0f/MIN_FPS;

float	gAdditionalClipping = 0;

int		gWindowWidth		= GAME_VIEW_WIDTH;
int		gWindowHeight		= GAME_VIEW_HEIGHT;

static const uint32_t	gDebugTextUpdateInterval = 50;
static uint32_t			gDebugTextFrameAccumulator = 0;
static uint32_t			gDebugTextLastUpdatedAt = 0;
static char				gDebugTextBuffer[1024];


/******************** QD3D: BOOT ******************************/

void QD3D_Boot(void)
{
				/* LET 'ER RIP! */

	GAME_ASSERT_MESSAGE(gSDLWindow, "Gotta have a window to create a context");
	GAME_ASSERT_MESSAGE(!gGLContext, "GL context already created!");

#if defined(NANOSAUR_IOS_ANGLE)
	int aaLevel = gCurrentAntialiasingLevel;
	if (!OGL_Context_ANGLE_Create(gSDLWindow, &aaLevel))
		DoFatalAlert("Failed to initialize ANGLE (Metal) OpenGL ES 3.0 context.");
	gCurrentAntialiasingLevel = aaLevel;
	gGamePrefs.antialiasingLevel = aaLevel;
	gGLContext = (SDL_GLContext) 1;		// non-null sentinel; the real context lives in OGL_Context_ANGLE
#else
	gGLContext = SDL_GL_CreateContext(gSDLWindow);									// also makes it current
	if (!gGLContext)
	{
		static char msg[512];
		SDL_snprintf(msg, sizeof(msg),
#if NANOSAUR_GLES3
				"Nanosaur requires OpenGL ES 3.0.\n\nDetails: %s",
#else
				"Nanosaur requires OpenGL 3.3.\n\nDetails: %s",
#endif
				SDL_GetError());
		DoFatalAlert(msg);
	}
#endif

				/* FLUSH ANY GL ERRORS BEFORE STARTING */

	// On some configs (e.g. virgl), SDL_GL_CreateContext may trigger some GL
	// error and yet return a valid GL context. Ignore that error, and don't
	// let it trickle to our rendering code.
	GLenum err = glGetError();
	if (err != GL_NO_ERROR)
	{
		SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Ignoring GL error 0x%x during context creation", err);
	}

	if (!OGL_LoadFunctions())
	{
		DoFatalAlert("Failed to load required OpenGL 3.3 / ES 3.0 functions.");
	}

	const char* glVer = (const char*) glGetString(GL_VERSION);
	const char* glRen = (const char*) glGetString(GL_RENDERER);
	SDL_Log("OpenGL context ready: %s [%s]", glVer ? glVer : "unknown", glRen ? glRen : "unknown");

	Render_InitResources();
	Render_InitState();
}


/******************** QD3D: SHUTDOWN ***************************/

void QD3D_Shutdown(void)
{
	if (gGLContext)
	{
#if defined(NANOSAUR_IOS_ANGLE)
		if (OGL_Context_ANGLE_MakeCurrent())
		{
			TouchInput_DisposeGraphics();
			Render_DisposeResources();
		}
		OGL_Context_ANGLE_Destroy();
#else
		if (gSDLWindow && SDL_GL_MakeCurrent(gSDLWindow, gGLContext))
		{
			TouchInput_DisposeGraphics();
			Render_DisposeResources();
		}
		SDL_GL_MakeCurrent(gSDLWindow, NULL);
		SDL_GL_DestroyContext(gGLContext);
#endif
		gGLContext = NULL;
	}
}


/******************** QD3D: APP LIFECYCLE ***************************/

void QD3D_OnAppWillEnterBackground(void)
{
#if defined(NANOSAUR_IOS_ANGLE)
	OGL_Context_ANGLE_WillEnterBackground();
#endif
}

void QD3D_OnAppDidEnterForeground(void)
{
#if defined(NANOSAUR_IOS_ANGLE)
	OGL_Context_ANGLE_DidEnterForeground();
#endif
}

bool QD3D_IsAppBackgrounded(void)
{
#if defined(NANOSAUR_IOS_ANGLE)
	return OGL_Context_ANGLE_IsBackgrounded();
#else
	return false;
#endif
}


//=======================================================================================================
//=============================== VIEW WINDOW SETUP STUFF ===============================================
//=======================================================================================================


/*********************** QD3D: NEW VIEW DEF **********************/
//
// fills a view def structure with default values.
//

void QD3D_NewViewDef(QD3DSetupInputType *viewDef)
{
TQ3ColorRGBA		clearColor = {0,0,0,1};
TQ3Point3D			cameraFrom = { 0, 40, 200.0 };
TQ3Point3D			cameraTo = { 0, 0, 0 };
TQ3Vector3D			cameraUp = { 0.0, 1.0, 0.0 };
TQ3ColorRGB			ambientColor = { 1.0, 1.0, 1.0 };
TQ3Vector3D			fillDirection1 = { 1, -.7, -1 };
TQ3Vector3D			fillDirection2 = { -1, -1, .2 };

	Q3Vector3D_Normalize(&fillDirection1,&fillDirection1);
	Q3Vector3D_Normalize(&fillDirection2,&fillDirection2);

	viewDef->view.clearColor 		= clearColor;
	viewDef->view.paneClip.left 	= 0;
	viewDef->view.paneClip.right 	= 0;
	viewDef->view.paneClip.top 		= 0;
	viewDef->view.paneClip.bottom 	= 0;
	viewDef->view.keepBackdropAspectRatio = true;

	viewDef->styles.interpolation 	= kQ3InterpolationStyleVertex;
	viewDef->styles.backfacing 		= kQ3BackfacingStyleRemove; 
	viewDef->styles.fill			= kQ3FillStyleFilled; 
	viewDef->styles.usePhong 		= false; 

	viewDef->camera.from 			= cameraFrom;
	viewDef->camera.to 				= cameraTo;
	viewDef->camera.up 				= cameraUp;
	viewDef->camera.hither 			= 10;
	viewDef->camera.yon 			= 3000;
	viewDef->camera.fov 			= .9;

	viewDef->lights.ambientBrightness = 0.25;
	viewDef->lights.ambientColor 	= ambientColor;
	viewDef->lights.numFillLights 	= 1;
	viewDef->lights.fillDirection[0] = fillDirection1;
	viewDef->lights.fillDirection[1] = fillDirection2;
	viewDef->lights.fillColor[0] 	= ambientColor;
	viewDef->lights.fillColor[1] 	= ambientColor;
	viewDef->lights.fillBrightness[0] = 1.3;
	viewDef->lights.fillBrightness[1] = .3;
	
	viewDef->lights.useFog = true;
	viewDef->lights.fogHither = .4;
	viewDef->lights.fogYon = 1.0;
	viewDef->lights.fogMode = kQ3FogModePlaneBasedLinear;

}

/************** SETUP QD3D WINDOW *******************/

void QD3D_SetupWindow(QD3DSetupInputType *setupDefPtr, QD3DSetupOutputType **outputHandle)
{
QD3DSetupOutputType	*outputPtr;

			/* ALLOC MEMORY FOR OUTPUT DATA */

	*outputHandle = (QD3DSetupOutputType *)AllocPtr(sizeof(QD3DSetupOutputType));
	GAME_ASSERT(*outputHandle);
	outputPtr = *outputHandle;

			/* CREATE & SET DRAW CONTEXT */

	GAME_ASSERT(gGLContext);

				/* PASS BACK INFO */

	outputPtr->paneClip = setupDefPtr->view.paneClip;
	outputPtr->needScissorTest = setupDefPtr->view.paneClip.left != 0 || setupDefPtr->view.paneClip.right != 0
								 || setupDefPtr->view.paneClip.bottom != 0 || setupDefPtr->view.paneClip.top != 0;
	outputPtr->keepBackdropAspectRatio = setupDefPtr->view.keepBackdropAspectRatio;
	outputPtr->hither = setupDefPtr->camera.hither;				// remember hither/yon
	outputPtr->yon = setupDefPtr->camera.yon;
	outputPtr->fov = setupDefPtr->camera.fov;
	outputPtr->viewportAspectRatio = 1;		// filled in later
	outputPtr->clearColor = setupDefPtr->view.clearColor;

	outputPtr->cameraPlacement.upVector				= setupDefPtr->camera.up;
	outputPtr->cameraPlacement.pointOfInterest		= setupDefPtr->camera.to;
	outputPtr->cameraPlacement.cameraLocation		= setupDefPtr->camera.from;

	outputPtr->lights = setupDefPtr->lights;

	outputPtr->isActive = true;							// it's now an active structure

	TQ3Vector3D v = {0, 0, 0};
	QD3D_MoveCameraFromTo(outputPtr,&v,&v);				// call this to set outputPtr->currentCameraCoords & camera matrix

			/* SET UP OPENGL RENDERER PROPERTIES NOW THAT WE HAVE A CONTEXT */

	Render_InitState();									// set up default GL state

	CreateLights(&setupDefPtr->lights);

	if (setupDefPtr->lights.useFog && gGamePrefs.canDoFog)
	{
		float camHither = setupDefPtr->camera.hither;
		float camYon	= setupDefPtr->camera.yon;
		float fogHither	= setupDefPtr->lights.fogHither;
		float fogYon	= setupDefPtr->lights.fogYon;
		Render_SetFog(
				true,
				camHither + fogHither * (camYon - camHither),
				camHither + fogYon    * (camYon - camHither),
				setupDefPtr->view.clearColor);
	}
	else
	{
		Render_SetFog(false, 0, 0, setupDefPtr->view.clearColor);
	}

	Render_AllocBackdrop(GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT);	// creates GL texture for backdrop
	Render_ClearBackdrop(0);									// avoid residual junk from previous backdrop
}


/***************** QD3D_DisposeWindowSetup ***********************/
//
// Disposes of all data created by QD3D_SetupWindow
//
// Make sure all GL textures have been freed before calling this, as this will destroy the GL context.
//

void QD3D_DisposeWindowSetup(QD3DSetupOutputType **dataHandle)
{
QD3DSetupOutputType	*data;

	data = *dataHandle;
	GAME_ASSERT(data);										// see if this setup exists

	Render_DisposeBackdrop();								// deletes GL texture for backdrop

	if (gShadowGLTextureName != 0)
	{
		Render_DeleteTextures(1, &gShadowGLTextureName);
		gShadowGLTextureName = 0;
	}

	data->isActive = false;									// now inactive
	
		/* FREE MEMORY & NIL POINTER */
		
	DisposePtr((Ptr)data);
	*dataHandle = nil;
}



/**************** SET STYLES ****************/
//
// Creates style objects which define how the scene is to be rendered.
// It also sets the shader object.
//

/********************* CREATE LIGHTS ************************/

static void CreateLights(QD3DLightDefType *lightDefPtr)
{
	GAME_ASSERT(lightDefPtr->numFillLights >= 0 && lightDefPtr->numFillLights <= MAX_FILL_LIGHTS);

			/************************/
			/* CREATE AMBIENT LIGHT */
			/************************/

	TQ3ColorRGB ambient =
	{
		lightDefPtr->ambientBrightness * lightDefPtr->ambientColor.r,
		lightDefPtr->ambientBrightness * lightDefPtr->ambientColor.g,
		lightDefPtr->ambientBrightness * lightDefPtr->ambientColor.b,
	};

			/**********************/
			/* CREATE FILL LIGHTS */
			/**********************/

	TQ3ColorRGB diffuse[MAX_FILL_LIGHTS];

	for (int i = 0; i < lightDefPtr->numFillLights; i++)
	{
		Q3Vector3D_Normalize(&lightDefPtr->fillDirection[i], &lightDefPtr->fillDirection[i]);

		diffuse[i].r = lightDefPtr->fillColor[i].r * lightDefPtr->fillBrightness[i];
		diffuse[i].g = lightDefPtr->fillColor[i].g * lightDefPtr->fillBrightness[i];
		diffuse[i].b = lightDefPtr->fillColor[i].b * lightDefPtr->fillBrightness[i];
	}

	Render_SetLights(&ambient, lightDefPtr->numFillLights, lightDefPtr->fillDirection, diffuse);
}





/******************* QD3D DRAW SCENE *********************/

void QD3D_DrawScene(QD3DSetupOutputType *setupInfo, void (*drawRoutine)(QD3DSetupOutputType *))
{
	GAME_ASSERT(setupInfo);
	GAME_ASSERT(setupInfo->isActive);							// make sure it's legit
	GAME_ASSERT(gGLContext);

#if defined(NANOSAUR_IOS_ANGLE)
	if (OGL_Context_ANGLE_IsBackgrounded())
	{
		// Keep the terrain's CPU-only supertile release pass running while GPU
		// rendering is gated off so background frames cannot exhaust the pool.
		SDL_Delay(16);
		return;
	}
	bool didMakeCurrent = OGL_Context_ANGLE_MakeCurrent();
	GAME_ASSERT_MESSAGE(didMakeCurrent, "Failed to make ANGLE EGL context current");
#endif

			/* CALC VIEWPORT DIMENSIONS */

	SDL_GetWindowSizeInPixels(gSDLWindow, &gWindowWidth, &gWindowHeight);
	TQ3Area viewportPane = GetAdjustedPane(setupInfo->paneClip);
	float viewportWidth = viewportPane.max.x - viewportPane.min.x;
	float viewportHeight = viewportPane.max.y - viewportPane.min.y;
	setupInfo->viewportAspectRatio = (viewportHeight < 1) ? (1.0f) : (viewportWidth / viewportHeight);

			/* UPDATE CAMERA MATRICES */

	CalcCameraMatrixInfo(setupInfo);

			/* START RENDERING */

	Render_StartFrame();

			/* DRAW BACKDROP */

	if (setupInfo->needScissorTest)
	{
		Render_DrawBackdrop(setupInfo->keepBackdropAspectRatio);
	}
	else if (gGamePrefs.force4x3 && (viewportPane.min.x != 0 || viewportPane.min.y != 0))
	{
		Render_DrawBackdrop(true);		// Forces clearing pillarbox/letterbox zones
	}

			/* ENTER 3D VIEWPORT */

	Render_SetViewportClearColor(setupInfo->clearColor);
	Render_SetViewport(viewportPane);

			/* PREPARE FRUSTUM CULLING PLANES */

	UpdateFrustumPlanes();

			/* 3D SCENE RENDER LOOP */

	if (drawRoutine)
		drawRoutine(setupInfo);

			/* DONE RENDERING */

	Render_EndFrame();

	Render_SwapWindow();
}


//=======================================================================================================
//=============================== CAMERA STUFF ==========================================================
//=======================================================================================================

#pragma mark ---------- camera -------------

/*************** QD3D_UpdateCameraFromTo ***************/

void QD3D_UpdateCameraFromTo(QD3DSetupOutputType *setupInfo, TQ3Point3D *from, TQ3Point3D *to)
{
	setupInfo->cameraPlacement.pointOfInterest = *to;					// set camera look at
	setupInfo->cameraPlacement.cameraLocation = *from;					// set camera coords
	CalcCameraMatrixInfo(setupInfo);									// update matrices
}


/*************** QD3D_UpdateCameraFrom ***************/

void QD3D_UpdateCameraFrom(QD3DSetupOutputType *setupInfo, TQ3Point3D *from)
{
	setupInfo->cameraPlacement.cameraLocation = *from;					// set camera coords
	CalcCameraMatrixInfo(setupInfo);									// update matrices
}


/*************** QD3D_MoveCameraFromTo ***************/

void QD3D_MoveCameraFromTo(QD3DSetupOutputType *setupInfo, TQ3Vector3D *moveVector, TQ3Vector3D *lookAtVector)
{
	setupInfo->cameraPlacement.cameraLocation.x += moveVector->x;		// set camera coords
	setupInfo->cameraPlacement.cameraLocation.y += moveVector->y;
	setupInfo->cameraPlacement.cameraLocation.z += moveVector->z;

	setupInfo->cameraPlacement.pointOfInterest.x += lookAtVector->x;	// set camera look at
	setupInfo->cameraPlacement.pointOfInterest.y += lookAtVector->y;
	setupInfo->cameraPlacement.pointOfInterest.z += lookAtVector->z;

	CalcCameraMatrixInfo(setupInfo);									// update matrices
}


//=======================================================================================================
//=============================== MISC ==================================================================
//=======================================================================================================

/************** QD3D REFRESH WINDOW SIZE *****************/

void QD3D_OnWindowResized(void)
{
	SDL_GetWindowSizeInPixels(gSDLWindow, &gWindowWidth, &gWindowHeight);
}

/************** QD3D CALC FRAMES PER SECOND *****************/

void QD3D_CalcFramesPerSecond(void)
{
	static uint64_t performanceFrequency = 0;
	static uint64_t prevTime = 0;
	uint64_t currTime;

	if (performanceFrequency == 0)
	{
		performanceFrequency = SDL_GetPerformanceFrequency();
	}

	slow_down:
	currTime = SDL_GetPerformanceCounter();
	uint64_t deltaTime = currTime - prevTime;

	if (deltaTime <= 0)
	{
		gFramesPerSecond = MIN_FPS;						// avoid divide by 0
	}
	else
	{
		gFramesPerSecond = performanceFrequency / (float)(deltaTime);

		if (gFramesPerSecond > MAX_FPS)					// keep from cooking the GPU
		{
			if (gFramesPerSecond - MAX_FPS > 1000)		// try to sneak in some sleep if we have 1 ms to spare
			{
				SDL_Delay(1);
			}
			goto slow_down;
		}

		if (gFramesPerSecond < MIN_FPS)					// (avoid divide by 0's later)
		{
			gFramesPerSecond = MIN_FPS;
		}
	}

	// In debug builds, speed up with KP_PLUS
#if _DEBUG
	if (GetSDLKeyState(SDL_SCANCODE_KP_PLUS))
#else
	if (GetSDLKeyState(SDL_SCANCODE_GRAVE) && GetSDLKeyState(SDL_SCANCODE_KP_PLUS))
#endif
	{
		gFramesPerSecond = MIN_FPS;
	}

	gFramesPerSecondFrac = 1.0f / gFramesPerSecond;		// calc fractional for multiplication

	prevTime = currTime;								// reset for next time interval


			/* UPDATE DEBUG TEXT */

	if (gGamePrefs.debugInfoInTitleBar)
	{
		uint32_t ticksNow = SDL_GetTicks();
		uint32_t ticksElapsed = ticksNow - gDebugTextLastUpdatedAt;
		if (ticksElapsed >= gDebugTextUpdateInterval)
		{
			float fps = 1000 * gDebugTextFrameAccumulator / (float)ticksElapsed;
			SDL_snprintf(
					gDebugTextBuffer, sizeof(gDebugTextBuffer),
					"%s%s %s - %dfps %dt %dm %dn %dp %dK x:%.0f z:%.0f",
					GAME_FULL_NAME,
					PRO_MODE ? " Extreme" : "",
					GAME_VERSION,
					(int)round(fps),
					gRenderStats.trianglesDrawn,
					gRenderStats.meshQueueSize,
					gObjNodePool? Pool_Size(gObjNodePool): 0,
					(int)Pomme_GetNumAllocs(),
					(int)(Pomme_GetHeapSize()/1024),
					gMyCoord.x,
					gMyCoord.z
			);
			SDL_SetWindowTitle(gSDLWindow, gDebugTextBuffer);
			gDebugTextFrameAccumulator = 0;
			gDebugTextLastUpdatedAt = ticksNow;
		}
		gDebugTextFrameAccumulator++;
	}
}



/*********************** MAKE SHADOW TEXTURE ***************************/
//
// The shadow is acutally just an alpha map, but we load in the PICT resource, then
// convert it to a texture, then convert the texture to an alpha channel with a texture of all white.
//

void MakeShadowTexture(void)
{
	if (gShadowGLTextureName != 0)			// already allocated
		return;

			/* LOAD IMAGE FROM RESOURCE */

	FSSpec spec;
	OSErr err = FSMakeFSSpec(gDataSpec.vRefNum, gDataSpec.parID, ":Images:Shadow.tga", &spec);
	GAME_ASSERT(!err);

	PicHandle picHandle = GetPictureFromTGA(&spec);
	GAME_ASSERT(picHandle);
	GAME_ASSERT(*picHandle);


		/* GET QD3D PIXMAP DATA INFO */

	int16_t width = (**picHandle).picFrame.right - (**picHandle).picFrame.left;
	int16_t height = (**picHandle).picFrame.bottom - (**picHandle).picFrame.top;
	uint32_t *const pixelData =  (uint32_t*) (**picHandle).__pomme_pixelsARGB32;


			/* REMAP THE ALPHA */

	uint32_t* pixelPtr = pixelData;

	for (int y = 0; y < height; y++)
	{
		for (int x = 0; x < width; x++)
		{
			// put Blue into Alpha & leave map white
			unsigned char* argb = (unsigned char *)(&pixelPtr[x]);
			argb[0] = argb[3];	// put blue into alpha
			argb[1] = 255;
			argb[2] = 255;
			argb[3] = 255;
		}

		pixelPtr += width;
	}


		/* UPDATE THE MAP */

	GAME_ASSERT_MESSAGE(gShadowGLTextureName == 0, "shadow texture already allocated");

	gShadowGLTextureName = Render_LoadTexture(
			GL_RGBA,
			width,
			height,
			GL_BGRA,
#if !(__BIG_ENDIAN__)
			GL_UNSIGNED_INT_8_8_8_8,
#else
			GL_UNSIGNED_INT_8_8_8_8_REV,
#endif
			pixelData,
			0
			);

	DisposeHandle((Handle) picHandle);
}


#pragma mark -

static TQ3Area GetAdjustedPane(Rect paneClip)
{
	TQ3Area pane;
	TQ3Vector2D scale;
	TQ3Vector2D offset;

	pane.min.x = paneClip.left;					// set bounds?
	pane.max.x = GAME_VIEW_WIDTH - paneClip.right;
	pane.min.y = paneClip.bottom;							// bottom is min for OpenGL viewport
	pane.max.y = GAME_VIEW_HEIGHT - paneClip.top;			// top is max for OpenGL viewport

	pane.min.x += gAdditionalClipping;						// offset bounds by user clipping
	pane.max.x -= gAdditionalClipping;
	pane.min.y += gAdditionalClipping*.75f;
	pane.max.y -= gAdditionalClipping*.75f;

	if (gGamePrefs.force4x3)
	{
		TQ3Vector2D fit = FitRectKeepAR(GAME_VIEW_WIDTH, GAME_VIEW_HEIGHT, gWindowWidth, gWindowHeight);
		scale.x = fit.x / (float) GAME_VIEW_WIDTH;
		scale.y = fit.y / (float) GAME_VIEW_HEIGHT;
		offset.x = (gWindowWidth  - fit.x) / 2;
		offset.y = (gWindowHeight - fit.y) / 2;
	}
	else
	{
		scale.x = gWindowWidth	/ (float) GAME_VIEW_WIDTH;
		scale.y = gWindowHeight	/ (float) GAME_VIEW_HEIGHT;
		offset.x = 0;
		offset.y = 0;
	}

	pane.min.x *= scale.x;	// scale clip pane to window size
	pane.max.x *= scale.x;
	pane.min.y *= scale.y;
	pane.max.y *= scale.y;

	pane.min.x += offset.x;
	pane.max.x += offset.x;
	pane.min.y += offset.y;
	pane.max.y += offset.y;

	return pane;
}
