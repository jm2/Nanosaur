#pragma once

#include <QD3D.h>

#if !defined(ALLOW_FADE) && !_DEBUG
#define ALLOW_FADE		1
#endif

#define CHECK_GL_ERROR()												\
	do {					 											\
		GLenum err = glGetError();										\
		if (err != GL_NO_ERROR)											\
			DoFatalGLError(err, __func__, __LINE__);					\
	} while(0)

#pragma mark -

typedef struct RenderStats
{
	int			trianglesDrawn;
	int			meshQueueSize;
	int 		batchedStateChanges;
} RenderStats;

typedef struct RenderModifiers
{
	// Copy of the status bits from ObjNode.
	uint32_t 				statusBits;

	// Diffuse color applied to the entire mesh.
	TQ3ColorRGBA			diffuseColor;

	// Set this to override the order in which meshes are drawn.
	// The default value is 0.
	// Positive values will cause the mesh to be drawn as if it were further back in the scene than it really is.
	// Negative values will cause the mesh to be drawn as if it were closer to the camera than it really is.
	// When several meshes have the same priority, they are sorted according to their depth relative to the camera.
	// Note that opaque meshes are drawn front-to-back, and transparent meshes are drawn back-to-front.
	int						sortPriority;
} RenderModifiers;

// A screen-space quad for Render_Draw2DQuads. Coordinates are in window pixels
// (origin at top-left); UVs follow the texture's row order (v0 = top row).
typedef struct Render2DQuad
{
	float					left;
	float					top;
	float					right;
	float					bottom;
	float					u0;
	float					v0;
	float					u1;
	float					v1;
	TQ3ColorRGBA			color;
} Render2DQuad;

typedef enum
{
	kRendererTextureFlags_None			= 0,
	kRendererTextureFlags_ClampU		= (1 << 0),
	kRendererTextureFlags_ClampV		= (1 << 1),
	kRendererTextureFlags_ClampBoth		= kRendererTextureFlags_ClampU | kRendererTextureFlags_ClampV,
	kRendererTextureFlags_Mipmap		= (1 << 2),		// trilinear-filtered mip chain (UI art drawn at many sizes)
} RendererTextureFlags;

#pragma mark -

void DoFatalGLError(GLenum error, const char* function, int line);

#pragma mark -

// Fills the argument with the default mesh rendering modifiers.
void Render_SetDefaultModifiers(RenderModifiers* dest);

// Creates shader programs and streaming buffers.
// Call this function after creating the OpenGL context. Safe to call more than once.
void Render_InitResources(void);

// Frees GPU resources owned by the renderer. Call before destroying the OpenGL context.
void Render_DisposeResources(void);

// Sets up the initial renderer state.
// Call this function after creating the OpenGL context.
void Render_InitState(void);

// Presents the back buffer (SDL_GL_SwapWindow, or the ANGLE swap on iOS).
void Render_SwapWindow(void);

// Sets the swap interval (0 = no vsync, 1 = vsync).
void Render_SetSwapInterval(int interval);

#pragma mark -

// Replaces glLoadMatrixf(GL_PROJECTION/GL_MODELVIEW) for the 3D camera.
// Matrices use QD3D's row-vector layout (identical in memory to OpenGL's column-major layout).
void Render_SetCameraMatrices(const TQ3Matrix4x4* worldToView, const TQ3Matrix4x4* viewToFrustum);

// Replaces glLightModel(GL_LIGHT_MODEL_AMBIENT) and glLight(GL_LIGHTi) for directional fill lights.
// fillDirections are world-space directions in which the light travels.
// fillColors are the final diffuse colors (color * brightness).
void Render_SetLights(
		const TQ3ColorRGB* ambient,
		int numFillLights,
		const TQ3Vector3D* fillDirections,
		const TQ3ColorRGB* fillColors);

// Replaces GL_LINEAR fog. Start/end are eye-space distances.
void Render_SetFog(bool enabled, float fogStart, float fogEnd, TQ3ColorRGBA fogColor);

#pragma mark -

void Render_BindTexture(GLuint textureName);

// Wrapper for glTexImage that takes care of all the boilerplate associated with texture creation.
// Returns an OpenGL texture name.
// Aborts the game on failure.
GLuint Render_LoadTexture(
		GLenum internalFormat,
		int width,
		int height,
		GLenum bufferFormat,
		GLenum bufferType,
		const GLvoid* pixels,
		RendererTextureFlags flags
);

// Uploads all textures from a 3DMF file to the GPU.
// Requires an OpenGL context to be active.
// Replaces glTexSubImage2D. The source rectangle starts at 'pixels' and its rows are
// 'rowPixels' pixels apart. Accepts the same buffer formats as Render_LoadTexture.
// internalFormat should match what the texture was created with (GL_RGB forces opaque alpha).
void Render_UpdateTexture(
		GLuint textureName,
		int x,
		int y,
		int width,
		int height,
		int rowPixels,
		GLenum internalFormat,
		GLenum bufferFormat,
		GLenum bufferType,
		const GLvoid* pixels);

// Replaces glDeleteTextures, keeping the renderer's texture binding cache coherent.
void Render_DeleteTextures(int count, GLuint* textureNames);

void Render_Load3DMFTextures(TQ3MetaFile* metaFile, GLuint* outTextureNames);

#pragma mark -

// Instructs the renderer to get ready to draw a new frame.
// Call this function before any draw/submit calls.
void Render_StartFrame(void);

// Flushes the rendering queue.
void Render_EndFrame(void);

void Render_SetBackdropClearColor(TQ3ColorRGBA clearColor);

void Render_SetViewportClearColor(TQ3ColorRGBA clearColor);

void Render_SetViewport(TQ3Area pane);

#pragma mark -

// Submits a list of trimeshes for drawing.
// Arguments transform and mods may be nil.
// Rendering will actually occur in Render_EndFrame(), after all meshes have been submitted.
// IMPORTANT: the pointers must remain valid until you call Render_EndFrame(),
// INCLUDING THE POINTER TO THE LIST OF MESHES!
void Render_SubmitMeshList(
		int numMeshes,
		TQ3TriMeshData** meshList,
		const TQ3Matrix4x4* transform,
		const RenderModifiers* mods,
		const TQ3Point3D* centerCoord);

// Submits one trimesh for drawing.
// Arguments transform and mods may be nil.
// Rendering will actually occur in Render_EndFrame(), after all meshes have been submitted.
// IMPORTANT: the pointers must remain valid until you call Render_EndFrame().
void Render_SubmitMesh(
		TQ3TriMeshData* mesh,
		const TQ3Matrix4x4* transform,
		const RenderModifiers* mods,
		const TQ3Point3D* centerCoord);

#pragma mark -

void Render_Enter2D(void);

void Render_Exit2D(void);

// Draws alpha-blended screen-space quads with an optional texture (0 for flat color).
// Can be called inside or outside Render_Enter2D/Render_Exit2D.
void Render_Draw2DQuads(GLuint textureName, int numQuads, const Render2DQuad* quads);

#pragma mark -

void Render_AllocBackdrop(int width, int height);

void Render_DisposeBackdrop(void);

void Render_ClearBackdrop(uint32_t argb);

void Render_DrawBackdrop(bool keepBackdropAspectRatio);

// Draws and presents one frame of the 2D backdrop (title, movies, settings,
// freeze-frame fades). While iOS has the app in the background it issues no GL
// work at all and just paces the loop; pending backdrop damage is kept for the
// next visible frame.
void Render_PresentBackdropFrame(void);

#pragma mark -

void Render_SetWindowGamma(float percent);

void Render_FreezeFrameFadeOut(void);

#pragma mark -

TQ3Vector2D FitRectKeepAR(
		int logicalWidth,
		int logicalHeight,
		float displayWidth,
		float displayHeight);
