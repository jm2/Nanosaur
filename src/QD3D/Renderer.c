// RENDERER.C
// (C)2021 Iliyas Jorio
// This file is part of Nanosaur. https://github.com/jorio/nanosaur
//
// Shader-based renderer targeting OpenGL ES 3.0 (Android, iOS via ANGLE, tvOS)
// and OpenGL 3.3 core (desktop). It emulates the subset of the fixed-function
// pipeline that the game was written against: per-vertex ambient + directional
// lighting with color material, texture modulation, alpha test, linear fog.


/****************************/
/*    EXTERNALS             */
/****************************/

#include "game.h"

#if defined(NANOSAUR_IOS_ANGLE)
#include "ogl_context_ios_angle.h"
#endif

extern TQ3Param2D				gEnvMapUVs[];
extern RenderStats				gRenderStats;
extern PrefsType				gGamePrefs;
extern UInt32*					gBackdropPixels;
extern int						gWindowWidth;
extern int						gWindowHeight;
extern SDL_Window*				gSDLWindow;
extern SDL_GLContext			gGLContext;
extern TQ3Matrix4x4				gCameraWorldToFrustumMatrix;

#pragma mark -

/****************************/
/*    PROTOTYPES            */
/****************************/

enum
{
	kRenderPass_Opaque,
	kRenderPass_Transparent
};

enum
{
	kShader_Blend,				// no alpha test (opaque or alpha-blended geometry)
	kShader_AlphaTest,			// discard fragments with alpha <= 0.4999 (GL_GREATER 0.4999 in the original)
	kShader_COUNT
};

enum
{
	kAttrib_Position	= 0,
	kAttrib_Normal		= 1,
	kAttrib_TexCoord	= 2,
	kAttrib_Color		= 3,
	kAttrib_COUNT
};

typedef struct ShaderUniforms
{
	float			modelView[16];
	float			projection[16];
	float			normalMatrix[9];
	float			diffuseColor[4];
	float			sceneAmbient[3];
	float			lightDirEye[MAX_FILL_LIGHTS * 3];
	float			lightDiffuse[MAX_FILL_LIGHTS * 3];
	float			fogRange[2];
	float			fogColor[3];
	int				lighting;
	int				hasNormal;
	int				useVertexColor;
	int				textured;
	int				fogEnabled;
	int				numLights;
} ShaderUniforms;

typedef struct ShaderProgram
{
	GLuint			program;
	GLint			uModelView;
	GLint			uProjection;
	GLint			uNormalMatrix;
	GLint			uDiffuseColor;
	GLint			uSceneAmbient;
	GLint			uLightDirEye;
	GLint			uLightDiffuse;
	GLint			uFogRange;
	GLint			uFogColor;
	GLint			uLighting;
	GLint			uHasNormal;
	GLint			uUseVertexColor;
	GLint			uTextured;
	GLint			uFogEnabled;
	GLint			uNumLights;
	GLint			uTexture;
	bool			uploadedValid;
	ShaderUniforms	uploaded;
} ShaderProgram;

typedef struct StreamBuffer
{
	GLenum			target;
	GLuint			buffer;
	GLsizeiptr		capacity;
	GLsizeiptr		offset;
} StreamBuffer;

typedef struct RendererState
{
	GLuint			boundTexture;
	bool			hasState_GL_CULL_FACE;
	bool			hasState_GL_DEPTH_TEST;
	bool			hasState_GL_SCISSOR_TEST;
	bool			hasState_GL_BLEND;
	bool			hasFlag_glDepthMask;
	bool			attribEnabled[kAttrib_COUNT];
	GLenum			cullFace;
	int				currentShader;
	bool			in2D;
	TQ3ColorRGBA	viewportClearColor;
	TQ3ColorRGBA	backdropClearColor;
} RendererState;

typedef struct SceneState
{
	TQ3Matrix4x4	worldToView;
	TQ3Matrix4x4	viewToFrustum;
	float			sceneAmbient[3];
	int				numLights;
	TQ3Vector3D		lightDirWorld[MAX_FILL_LIGHTS];		// unit vector pointing TOWARD the light
	float			lightDiffuse[MAX_FILL_LIGHTS * 3];
	float			lightDirEye[MAX_FILL_LIGHTS * 3];
	bool			fogEnabled;
	float			fogStart;
	float			fogEnd;
	float			fogColor[3];
} SceneState;

typedef struct MeshQueueEntry
{
	int						numMeshes;
	TQ3TriMeshData**		meshPtrList;
	TQ3TriMeshData*			mesh0;
	const TQ3Matrix4x4*		transform;
	const RenderModifiers*	mods;
	float					depthSortZ;
} MeshQueueEntry;

#define MESHQUEUE_MAX_SIZE 4096

static MeshQueueEntry		gMeshQueueBuffer[MESHQUEUE_MAX_SIZE];
static MeshQueueEntry*		gMeshQueuePtrs[MESHQUEUE_MAX_SIZE];
static int					gMeshQueueSize = 0;

static int DepthSortCompare(void const* a_void, void const* b_void);
static void DrawMeshList(int renderPass, const MeshQueueEntry* entry);
static void DrawFadeOverlay(float opacity);
static void UpdateEyeSpaceLights(void);

#pragma mark -

/****************************/
/*    CONSTANTS             */
/****************************/

static const RenderModifiers kDefaultRenderMods =
{
	.statusBits = 0,
	.diffuseColor = {1,1,1,1},
};

static const float kFreezeFrameFadeOutDuration = .33f;

//		2----3
//		| \  |
//		|  \ |
//		0----1
static const TQ3Point2D kFullscreenQuadPointsNDC[4] =
{
	{-1.0f, -1.0f},
	{ 1.0f, -1.0f},
	{-1.0f,  1.0f},
	{ 1.0f,  1.0f},
};

static const uint32_t kFullscreenQuadTriangles[2][3] =
{
	{0, 1, 2},
	{1, 3, 2},
};

static const TQ3Param2D kFullscreenQuadUVs[4] =
{
	{0, 1},
	{1, 1},
	{0, 0},
	{1, 0},
};

static const float kIdentityMatrix4[16] =
{
	1, 0, 0, 0,
	0, 1, 0, 0,
	0, 0, 1, 0,
	0, 0, 0, 1,
};

static const float kIdentityMatrix3[9] =
{
	1, 0, 0,
	0, 1, 0,
	0, 0, 1,
};

#define STREAM_VBO_INITIAL_CAPACITY		(4 * 1024 * 1024)
#define STREAM_EBO_INITIAL_CAPACITY		(1 * 1024 * 1024)
#define STREAM_ALIGNMENT				16

#pragma mark -

/****************************/
/*    SHADERS               */
/****************************/

#if NANOSAUR_GLES3
#define SHADER_HEADER "#version 300 es\nprecision highp float;\nprecision highp int;\n"
#else
#define SHADER_HEADER "#version 330 core\n"
#endif

#define STRINGIFY_IMPL(x) #x
#define STRINGIFY(x) STRINGIFY_IMPL(x)

static const char* const kVertexShaderSource =
	SHADER_HEADER
	"#define MAX_LIGHTS " STRINGIFY(MAX_FILL_LIGHTS) "\n"
	"layout(location = 0) in vec3 aPosition;\n"
	"layout(location = 1) in vec3 aNormal;\n"
	"layout(location = 2) in vec2 aTexCoord;\n"
	"layout(location = 3) in vec4 aColor;\n"
	"uniform mat4 uModelView;\n"
	"uniform mat4 uProjection;\n"
	"uniform mat3 uNormalMatrix;\n"
	"uniform int uLighting;\n"
	"uniform int uHasNormal;\n"
	"uniform int uUseVertexColor;\n"
	"uniform vec4 uDiffuseColor;\n"
	"uniform vec3 uSceneAmbient;\n"
	"uniform int uNumLights;\n"
	"uniform vec3 uLightDirEye[MAX_LIGHTS];\n"
	"uniform vec3 uLightDiffuse[MAX_LIGHTS];\n"
	"out vec4 vColor;\n"
	"out vec2 vTexCoord;\n"
	"out float vFogDepth;\n"
	"void main()\n"
	"{\n"
	"	vec4 eyePos = uModelView * vec4(aPosition, 1.0);\n"
	"	gl_Position = uProjection * eyePos;\n"
	"	vTexCoord = aTexCoord;\n"
	"	vFogDepth = abs(eyePos.z);\n"
	"	vec4 baseColor = (uUseVertexColor != 0) ? aColor : uDiffuseColor;\n"
	"	if (uLighting != 0)\n"
	"	{\n"
	"		vec3 n = (uHasNormal != 0) ? aNormal : vec3(0.0, 0.0, 1.0);\n"
	"		vec3 nEye = uNormalMatrix * n;\n"
	"		float lenSq = dot(nEye, nEye);\n"
	"		if (lenSq > 0.0)\n"
	"			nEye *= inversesqrt(lenSq);\n"
	"		vec3 lightAccum = uSceneAmbient;\n"
	"		for (int i = 0; i < MAX_LIGHTS; i++)\n"
	"		{\n"
	"			if (i < uNumLights)\n"
	"				lightAccum += uLightDiffuse[i] * max(dot(nEye, uLightDirEye[i]), 0.0);\n"
	"		}\n"
	"		vColor = vec4(clamp(baseColor.rgb * lightAccum, 0.0, 1.0), clamp(baseColor.a, 0.0, 1.0));\n"
	"	}\n"
	"	else\n"
	"	{\n"
	"		vColor = clamp(baseColor, 0.0, 1.0);\n"
	"	}\n"
	"}\n";

// Compiled twice, with ALPHA_TEST defined to 0 and to 1. Only the alpha-tested
// variant contains a discard, which keeps early-Z intact on tile-based GPUs.
static const char* const kFragmentShaderBody =
	"in vec4 vColor;\n"
	"in vec2 vTexCoord;\n"
	"in float vFogDepth;\n"
	"uniform sampler2D uTexture;\n"
	"uniform int uTextured;\n"
	"uniform int uFogEnabled;\n"
	"uniform vec2 uFogRange;\n"
	"uniform vec3 uFogColor;\n"
	"out vec4 oFragColor;\n"
	"void main()\n"
	"{\n"
	"	vec4 color = vColor;\n"
	"	if (uTextured != 0)\n"
	"		color *= texture(uTexture, vTexCoord);\n"
	"#if ALPHA_TEST\n"
	"	if (color.a <= 0.4999)\n"
	"		discard;\n"
	"#endif\n"
	"	if (uFogEnabled != 0)\n"
	"	{\n"
	"		float fogSpan = max(uFogRange.y - uFogRange.x, 0.0001);\n"
	"		float f = clamp((uFogRange.y - vFogDepth) / fogSpan, 0.0, 1.0);\n"
	"		color.rgb = mix(uFogColor, color.rgb, f);\n"
	"	}\n"
	"	oFragColor = color;\n"
	"}\n";

#pragma mark -

/****************************/
/*    VARIABLES             */
/****************************/

static RendererState	gState;
static SceneState		gScene;
static ShaderUniforms	gUniforms;
static ShaderProgram	gShaders[kShader_COUNT];
static StreamBuffer		gStreamVBO;
static StreamBuffer		gStreamEBO;
static GLuint			gVAO = 0;
static bool				gRendererResourcesReady = false;

static uint8_t*			gConversionBuffer = NULL;
static size_t			gConversionBufferSize = 0;

static	GLuint			gBackdropTextureName = 0;
static	GLuint			gBackdropWidth = 0;
static	GLuint			gBackdropHeight = 0;

float					gFadeOverlayOpacity = 0;

#pragma mark -

/****************************/
/*    MACROS/HELPERS        */
/****************************/

static inline void ClearColorRGBA(TQ3ColorRGBA c)
{
	glClearColor(c.r, c.g, c.b, c.a);
}

static void SetInitialState_Impl(GLenum stateEnum, bool* stateFlagPtr, bool initialValue)
{
	*stateFlagPtr = initialValue;
	if (initialValue)
		glEnable(stateEnum);
	else
		glDisable(stateEnum);
	CHECK_GL_ERROR();
}

static inline void SetState_Impl(GLenum stateEnum, bool* stateFlagPtr, bool enable)
{
	if (enable != *stateFlagPtr)
	{
		if (enable)
			glEnable(stateEnum);
		else
			glDisable(stateEnum);
		*stateFlagPtr = enable;
	}
	else
		gRenderStats.batchedStateChanges++;
}

#define SetInitialState(stateEnum, initialValue) SetInitialState_Impl(stateEnum, &gState.hasState_##stateEnum, initialValue)

#define EnableState(stateEnum) SetState_Impl(stateEnum, &gState.hasState_##stateEnum, true)

#define DisableState(stateEnum) SetState_Impl(stateEnum, &gState.hasState_##stateEnum, false)

#define RestoreStateFromBackup(stateEnum, backup) SetState_Impl(stateEnum, &gState.hasState_##stateEnum, (backup)->hasState_##stateEnum)

#define EnableFlag(glFunction) do {					\
	if (!gState.hasFlag_##glFunction) {				\
		glFunction(GL_TRUE);						\
		gState.hasFlag_##glFunction = true;			\
	} } while(0)

#define DisableFlag(glFunction) do {				\
	if (gState.hasFlag_##glFunction) {				\
		glFunction(GL_FALSE);						\
		gState.hasFlag_##glFunction = false;		\
	} } while(0)

static inline void SetCullFace(GLenum face)
{
	if (gState.cullFace != face)
	{
		glCullFace(face);
		gState.cullFace = face;
	}
}

static inline void SetAttribEnabled(int attrib, bool enable)
{
	if (gState.attribEnabled[attrib] != enable)
	{
		if (enable)
			glEnableVertexAttribArray(attrib);
		else
			glDisableVertexAttribArray(attrib);
		gState.attribEnabled[attrib] = enable;
	}
}

static void* GetConversionBuffer(size_t size)
{
	if (size > gConversionBufferSize)
	{
		void* newBuffer = SDL_realloc(gConversionBuffer, size);
		GAME_ASSERT_MESSAGE(newBuffer, "Out of memory for texture conversion");
		gConversionBuffer = (uint8_t*) newBuffer;
		gConversionBufferSize = size;
	}
	return gConversionBuffer;
}

#pragma mark -

/****************************/
/*    MATRIX HELPERS        */
/****************************/

// Computes the inverse-transpose of the upper-left 3x3 of a column-major 4x4 matrix
// (OpenGL convention), i.e. the matrix the fixed-function pipeline used to transform
// normals. Output is a column-major 3x3 matrix ready for glUniformMatrix3fv.
static void ComputeNormalMatrix(const float* m, float* out)
{
	// a[col][row]
	float a00 = m[0], a01 = m[1], a02 = m[2];
	float a10 = m[4], a11 = m[5], a12 = m[6];
	float a20 = m[8], a21 = m[9], a22 = m[10];

	// Cofactor matrix of A. inverse-transpose(A) = cofactor(A) / det(A).
	float c00 = a11 * a22 - a12 * a21;
	float c01 = a12 * a20 - a10 * a22;
	float c02 = a10 * a21 - a11 * a20;
	float c10 = a02 * a21 - a01 * a22;
	float c11 = a00 * a22 - a02 * a20;
	float c12 = a01 * a20 - a00 * a21;
	float c20 = a01 * a12 - a02 * a11;
	float c21 = a02 * a10 - a00 * a12;
	float c22 = a00 * a11 - a01 * a10;

	float det = a00 * c00 + a01 * c01 + a02 * c02;

	if (SDL_fabsf(det) < 1e-12f)
	{
		// Degenerate transform; fall back to the plain upper-left 3x3.
		out[0] = a00; out[1] = a01; out[2] = a02;
		out[3] = a10; out[4] = a11; out[5] = a12;
		out[6] = a20; out[7] = a21; out[8] = a22;
		return;
	}

	float invDet = 1.0f / det;

	// out is column-major: out[col*3 + row] = N[row][col] where N = cofactor/det,
	// with cXY indexed as [col X][row Y] to match a[col][row] above.
	out[0] = c00 * invDet; out[1] = c01 * invDet; out[2] = c02 * invDet;
	out[3] = c10 * invDet; out[4] = c11 * invDet; out[5] = c12 * invDet;
	out[6] = c20 * invDet; out[7] = c21 * invDet; out[8] = c22 * invDet;
}

#pragma mark -

/****************************/
/*    SHADER MANAGEMENT     */
/****************************/

static GLuint CompileShader(GLenum type, const char* const* sources, GLsizei numSources, const char* label)
{
	GLuint shader = glCreateShader(type);
	GAME_ASSERT_MESSAGE(shader, "glCreateShader failed");

	glShaderSource(shader, numSources, (const GLchar* const*) sources, NULL);
	glCompileShader(shader);

	GLint compiled = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	if (!compiled)
	{
		static char infoLog[1024];
		GLsizei len = 0;
		glGetShaderInfoLog(shader, (GLsizei) sizeof(infoLog) - 1, &len, infoLog);
		if (len < 0)
			len = 0;
		if (len >= (GLsizei) sizeof(infoLog))
			len = (GLsizei) sizeof(infoLog) - 1;
		infoLog[len] = '\0';
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Shader compile error (%s): %s", label, infoLog);
		glDeleteShader(shader);

		static char alertbuf[1200];
		SDL_snprintf(alertbuf, sizeof(alertbuf), "OpenGL shader compile failed (%s):\n%s", label, infoLog);
		DoFatalAlert(alertbuf);
	}

	return shader;
}

static GLuint LinkShaderProgram(GLuint vs, GLuint fs, const char* label)
{
	GLuint prog = glCreateProgram();
	GAME_ASSERT_MESSAGE(prog, "glCreateProgram failed");

	glAttachShader(prog, vs);
	glAttachShader(prog, fs);
	glLinkProgram(prog);

	GLint linked = GL_FALSE;
	glGetProgramiv(prog, GL_LINK_STATUS, &linked);
	if (!linked)
	{
		static char infoLog[1024];
		GLsizei len = 0;
		glGetProgramInfoLog(prog, (GLsizei) sizeof(infoLog) - 1, &len, infoLog);
		if (len < 0)
			len = 0;
		if (len >= (GLsizei) sizeof(infoLog))
			len = (GLsizei) sizeof(infoLog) - 1;
		infoLog[len] = '\0';
		SDL_LogError(SDL_LOG_CATEGORY_RENDER, "Shader link error (%s): %s", label, infoLog);
		glDeleteProgram(prog);

		static char alertbuf[1200];
		SDL_snprintf(alertbuf, sizeof(alertbuf), "OpenGL shader link failed (%s):\n%s", label, infoLog);
		DoFatalAlert(alertbuf);
	}

	return prog;
}

static void InitShaderProgram(ShaderProgram* sp, GLuint prog)
{
	SDL_memset(sp, 0, sizeof(*sp));
	sp->program			= prog;
	sp->uModelView		= glGetUniformLocation(prog, "uModelView");
	sp->uProjection		= glGetUniformLocation(prog, "uProjection");
	sp->uNormalMatrix	= glGetUniformLocation(prog, "uNormalMatrix");
	sp->uDiffuseColor	= glGetUniformLocation(prog, "uDiffuseColor");
	sp->uSceneAmbient	= glGetUniformLocation(prog, "uSceneAmbient");
	sp->uLightDirEye	= glGetUniformLocation(prog, "uLightDirEye");
	sp->uLightDiffuse	= glGetUniformLocation(prog, "uLightDiffuse");
	sp->uFogRange		= glGetUniformLocation(prog, "uFogRange");
	sp->uFogColor		= glGetUniformLocation(prog, "uFogColor");
	sp->uLighting		= glGetUniformLocation(prog, "uLighting");
	sp->uHasNormal		= glGetUniformLocation(prog, "uHasNormal");
	sp->uUseVertexColor	= glGetUniformLocation(prog, "uUseVertexColor");
	sp->uTextured		= glGetUniformLocation(prog, "uTextured");
	sp->uFogEnabled		= glGetUniformLocation(prog, "uFogEnabled");
	sp->uNumLights		= glGetUniformLocation(prog, "uNumLights");
	sp->uTexture		= glGetUniformLocation(prog, "uTexture");
	sp->uploadedValid	= false;

	glUseProgram(prog);
	glUniform1i(sp->uTexture, 0);
	CHECK_GL_ERROR();
}

static void UseShader(int shaderID)
{
	GAME_ASSERT(shaderID >= 0 && shaderID < kShader_COUNT);

	if (gState.currentShader != shaderID)
	{
		glUseProgram(gShaders[shaderID].program);
		gState.currentShader = shaderID;
	}
	else
	{
		gRenderStats.batchedStateChanges++;
	}
}

// Uploads the uniforms in gUniforms that differ from what the current program last received.
static void FlushUniforms(void)
{
	ShaderProgram* sp = &gShaders[gState.currentShader];
	const ShaderUniforms* u = &gUniforms;
	ShaderUniforms* up = &sp->uploaded;
	bool force = !sp->uploadedValid;

#define CHANGED(field) (force || 0 != SDL_memcmp(&up->field, &u->field, sizeof(u->field)))
#define COMMIT(field) SDL_memcpy(&up->field, &u->field, sizeof(u->field))

	if (CHANGED(modelView))		{ glUniformMatrix4fv(sp->uModelView, 1, GL_FALSE, u->modelView);		COMMIT(modelView); }
	if (CHANGED(projection))	{ glUniformMatrix4fv(sp->uProjection, 1, GL_FALSE, u->projection);		COMMIT(projection); }
	if (CHANGED(lighting))		{ glUniform1i(sp->uLighting, u->lighting);								COMMIT(lighting); }

	if (u->lighting)
	{
		// Lighting-only uniforms: skip uploading them when they cannot affect the output.
		if (CHANGED(normalMatrix))	{ glUniformMatrix3fv(sp->uNormalMatrix, 1, GL_FALSE, u->normalMatrix);	COMMIT(normalMatrix); }
		if (CHANGED(hasNormal))		{ glUniform1i(sp->uHasNormal, u->hasNormal);							COMMIT(hasNormal); }
		if (CHANGED(sceneAmbient))	{ glUniform3fv(sp->uSceneAmbient, 1, u->sceneAmbient);					COMMIT(sceneAmbient); }
		if (CHANGED(numLights))		{ glUniform1i(sp->uNumLights, u->numLights);							COMMIT(numLights); }
		if (CHANGED(lightDirEye))	{ glUniform3fv(sp->uLightDirEye, MAX_FILL_LIGHTS, u->lightDirEye);		COMMIT(lightDirEye); }
		if (CHANGED(lightDiffuse))	{ glUniform3fv(sp->uLightDiffuse, MAX_FILL_LIGHTS, u->lightDiffuse);	COMMIT(lightDiffuse); }
	}

	if (CHANGED(useVertexColor))	{ glUniform1i(sp->uUseVertexColor, u->useVertexColor);				COMMIT(useVertexColor); }
	if (CHANGED(diffuseColor))		{ glUniform4fv(sp->uDiffuseColor, 1, u->diffuseColor);				COMMIT(diffuseColor); }
	if (CHANGED(textured))			{ glUniform1i(sp->uTextured, u->textured);							COMMIT(textured); }
	if (CHANGED(fogEnabled))		{ glUniform1i(sp->uFogEnabled, u->fogEnabled);						COMMIT(fogEnabled); }

	if (u->fogEnabled)
	{
		if (CHANGED(fogRange))		{ glUniform2f(sp->uFogRange, u->fogRange[0], u->fogRange[1]);		COMMIT(fogRange); }
		if (CHANGED(fogColor))		{ glUniform3fv(sp->uFogColor, 1, u->fogColor);						COMMIT(fogColor); }
	}

#undef CHANGED
#undef COMMIT

	if (force)
	{
		// Lighting/fog uniforms skipped above on a forced upload must still be sent at least
		// once, otherwise a later "unchanged" comparison would skip them forever.
		glUniformMatrix3fv(sp->uNormalMatrix, 1, GL_FALSE, u->normalMatrix);
		glUniform1i(sp->uHasNormal, u->hasNormal);
		glUniform3fv(sp->uSceneAmbient, 1, u->sceneAmbient);
		glUniform1i(sp->uNumLights, u->numLights);
		glUniform3fv(sp->uLightDirEye, MAX_FILL_LIGHTS, u->lightDirEye);
		glUniform3fv(sp->uLightDiffuse, MAX_FILL_LIGHTS, u->lightDiffuse);
		glUniform2f(sp->uFogRange, u->fogRange[0], u->fogRange[1]);
		glUniform3fv(sp->uFogColor, 1, u->fogColor);
		SDL_memcpy(up, u, sizeof(*u));
		sp->uploadedValid = true;
	}
}

#pragma mark -

/****************************/
/*    STREAMING BUFFERS     */
/****************************/

static void InitStreamBuffer(StreamBuffer* sb, GLenum target, GLsizeiptr capacity)
{
	sb->target = target;
	sb->capacity = capacity;
	sb->offset = 0;
	glGenBuffers(1, &sb->buffer);
	glBindBuffer(target, sb->buffer);
	glBufferData(target, capacity, NULL, GL_STREAM_DRAW);
	CHECK_GL_ERROR();
}

static void DisposeStreamBuffer(StreamBuffer* sb)
{
	if (sb->buffer)
	{
		glDeleteBuffers(1, &sb->buffer);
		sb->buffer = 0;
	}
	sb->capacity = 0;
	sb->offset = 0;
}

static inline GLsizeiptr StreamAlign(size_t size)
{
	return (GLsizeiptr) ((size + (STREAM_ALIGNMENT - 1)) & ~(size_t)(STREAM_ALIGNMENT - 1));
}

// Makes sure the next appends totalling 'size' bytes (sum of StreamAlign'd sizes) fit
// without wrapping. When the buffer is full, it is orphaned so the driver can keep
// using the old storage for in-flight draws while we write into fresh storage.
// All attributes of one draw must be reserved together: orphaning between two
// appends of the same draw would discard the data of the first append.
// The buffer must be bound to its target.
static void StreamReserve(StreamBuffer* sb, GLsizeiptr size)
{
	if (sb->offset + size > sb->capacity)
	{
		while (size > sb->capacity)
			sb->capacity *= 2;
		glBufferData(sb->target, sb->capacity, NULL, GL_STREAM_DRAW);	// orphan
		sb->offset = 0;
	}
}

// Appends data to a streaming buffer and returns its byte offset in the buffer.
// The buffer must be bound to its target.
static GLintptr StreamAppend(StreamBuffer* sb, const void* data, size_t size)
{
	GLsizeiptr alignedSize = StreamAlign(size);

	StreamReserve(sb, alignedSize);

	GLintptr offset = sb->offset;
	glBufferSubData(sb->target, offset, (GLsizeiptr) size, data);
	sb->offset += alignedSize;
	return offset;
}

static void BindStreamAttrib(int attrib, GLint numComponents, const void* data, size_t size)
{
	GLintptr offset = StreamAppend(&gStreamVBO, data, size);
	SetAttribEnabled(attrib, true);
	glVertexAttribPointer(attrib, numComponents, GL_FLOAT, GL_FALSE, 0, (const void*) offset);
}

#pragma mark -

//=======================================================================================================

/****************************/
/*    API IMPLEMENTATION    */
/****************************/

void DoFatalGLError(GLenum error, const char* file, int line)
{
	static char alertbuf[1024];
	SDL_snprintf(alertbuf, sizeof(alertbuf), "OpenGL error 0x%x\nin %s:%d", (int)error, file, line);
	DoFatalAlert(alertbuf);
}

void Render_SetDefaultModifiers(RenderModifiers* dest)
{
	SDL_memcpy(dest, &kDefaultRenderMods, sizeof(RenderModifiers));
}

void Render_InitResources(void)
{
	if (gRendererResourcesReady)
		return;

	const char* vsSources[] = { kVertexShaderSource };
	GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSources, 1, "vertex");

	for (int i = 0; i < kShader_COUNT; i++)
	{
		const char* fsSources[] =
		{
			SHADER_HEADER,
			i == kShader_AlphaTest ? "#define ALPHA_TEST 1\n" : "#define ALPHA_TEST 0\n",
			kFragmentShaderBody,
		};
		GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSources, 3, i == kShader_AlphaTest ? "fragment/alphatest" : "fragment");
		GLuint prog = LinkShaderProgram(vs, fs, i == kShader_AlphaTest ? "alphatest" : "blend");
		glDeleteShader(fs);
		InitShaderProgram(&gShaders[i], prog);
	}

	glDeleteShader(vs);

	// Core profiles require a bound VAO. We keep one bound for the lifetime of the context.
	glGenVertexArrays(1, &gVAO);
	glBindVertexArray(gVAO);

	InitStreamBuffer(&gStreamVBO, GL_ARRAY_BUFFER, STREAM_VBO_INITIAL_CAPACITY);
	InitStreamBuffer(&gStreamEBO, GL_ELEMENT_ARRAY_BUFFER, STREAM_EBO_INITIAL_CAPACITY);

	glActiveTexture(GL_TEXTURE0);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

	for (int i = 0; i < kAttrib_COUNT; i++)
	{
		glDisableVertexAttribArray(i);
		gState.attribEnabled[i] = false;
	}

	gState.currentShader = kShader_Blend;
	glUseProgram(gShaders[kShader_Blend].program);

	// Sensible scene defaults until the game sets up a view
	SDL_memset(&gScene, 0, sizeof(gScene));
	Q3Matrix4x4_SetIdentity(&gScene.worldToView);
	Q3Matrix4x4_SetIdentity(&gScene.viewToFrustum);
	gScene.sceneAmbient[0] = gScene.sceneAmbient[1] = gScene.sceneAmbient[2] = 0.2f;	// GL default light model ambient

	SDL_memset(&gUniforms, 0, sizeof(gUniforms));
	SDL_memcpy(gUniforms.modelView, kIdentityMatrix4, sizeof(kIdentityMatrix4));
	SDL_memcpy(gUniforms.projection, kIdentityMatrix4, sizeof(kIdentityMatrix4));
	SDL_memcpy(gUniforms.normalMatrix, kIdentityMatrix3, sizeof(kIdentityMatrix3));

	CHECK_GL_ERROR();

	gRendererResourcesReady = true;
}

void Render_DisposeResources(void)
{
	if (!gRendererResourcesReady)
		return;

	Render_DisposeBackdrop();

	for (int i = 0; i < kShader_COUNT; i++)
	{
		if (gShaders[i].program)
			glDeleteProgram(gShaders[i].program);
		SDL_memset(&gShaders[i], 0, sizeof(gShaders[i]));
	}

	DisposeStreamBuffer(&gStreamVBO);
	DisposeStreamBuffer(&gStreamEBO);

	if (gVAO)
	{
		glBindVertexArray(0);
		glDeleteVertexArrays(1, &gVAO);
		gVAO = 0;
	}

	SDL_free(gConversionBuffer);
	gConversionBuffer = NULL;
	gConversionBufferSize = 0;

	gRendererResourcesReady = false;
}

void Render_InitState(void)
{
	Render_InitResources();

	SetInitialState(GL_CULL_FACE,		true);
	SetInitialState(GL_DEPTH_TEST,		true);
	SetInitialState(GL_SCISSOR_TEST,	false);
	SetInitialState(GL_BLEND,			false);

	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	glDepthMask(true);
	gState.hasFlag_glDepthMask = true;		// must match glDepthMask call above!

	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

	gState.backdropClearColor = (TQ3ColorRGBA) {0, 0, 0, 1};
	gState.viewportClearColor = (TQ3ColorRGBA) {0, 0, 0.5f, 1};
	ClearColorRGBA(gState.backdropClearColor);

	gState.boundTexture = 0;
	glBindTexture(GL_TEXTURE_2D, 0);
	gState.in2D = false;

	// Set misc GL defaults that apply throughout the entire game
	glCullFace(GL_BACK);
	gState.cullFace = GL_BACK;
	glFrontFace(GL_CCW);

	// Set up mesh queue
	gMeshQueueSize = 0;
	for (int i = 0; i < MESHQUEUE_MAX_SIZE; i++)
		gMeshQueuePtrs[i] = &gMeshQueueBuffer[i];

	// Clear the buffers
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	CHECK_GL_ERROR();
}

void Render_SetBackdropClearColor(TQ3ColorRGBA clearColor)
{
	gState.backdropClearColor = clearColor;
}

void Render_SetViewportClearColor(TQ3ColorRGBA clearColor)
{
	gState.viewportClearColor = clearColor;
}

#pragma mark -

void Render_SetCameraMatrices(const TQ3Matrix4x4* worldToView, const TQ3Matrix4x4* viewToFrustum)
{
	gScene.worldToView = *worldToView;
	gScene.viewToFrustum = *viewToFrustum;
	UpdateEyeSpaceLights();
}

void Render_SetLights(
		const TQ3ColorRGB* ambient,
		int numFillLights,
		const TQ3Vector3D* fillDirections,
		const TQ3ColorRGB* fillColors)
{
	GAME_ASSERT(numFillLights >= 0 && numFillLights <= MAX_FILL_LIGHTS);

	gScene.sceneAmbient[0] = ambient->r;
	gScene.sceneAmbient[1] = ambient->g;
	gScene.sceneAmbient[2] = ambient->b;

	gScene.numLights = numFillLights;

	SDL_memset(gScene.lightDiffuse, 0, sizeof(gScene.lightDiffuse));

	for (int i = 0; i < numFillLights; i++)
	{
		// The fill direction is the direction the light travels in.
		// Lighting math wants the vector pointing toward the light.
		TQ3Vector3D toLight = { -fillDirections[i].x, -fillDirections[i].y, -fillDirections[i].z };
		float len = SDL_sqrtf(toLight.x*toLight.x + toLight.y*toLight.y + toLight.z*toLight.z);
		if (len > 1e-6f)
		{
			toLight.x /= len;
			toLight.y /= len;
			toLight.z /= len;
		}
		gScene.lightDirWorld[i] = toLight;

		gScene.lightDiffuse[i*3 + 0] = fillColors[i].r;
		gScene.lightDiffuse[i*3 + 1] = fillColors[i].g;
		gScene.lightDiffuse[i*3 + 2] = fillColors[i].b;
	}

	UpdateEyeSpaceLights();
}

void Render_SetFog(bool enabled, float fogStart, float fogEnd, TQ3ColorRGBA fogColor)
{
	gScene.fogEnabled	= enabled;
	gScene.fogStart		= fogStart;
	gScene.fogEnd		= fogEnd;
	gScene.fogColor[0]	= fogColor.r;
	gScene.fogColor[1]	= fogColor.g;
	gScene.fogColor[2]	= fogColor.b;
}

// Directional lights are specified in eye space, like glLightfv(GL_POSITION) did
// when called with the camera's world-to-view matrix loaded.
static void UpdateEyeSpaceLights(void)
{
	SDL_memset(gScene.lightDirEye, 0, sizeof(gScene.lightDirEye));

	const TQ3Matrix4x4* m = &gScene.worldToView;

	for (int i = 0; i < gScene.numLights; i++)
	{
		const TQ3Vector3D* d = &gScene.lightDirWorld[i];

		// Row-vector convention (QD3D): eye = (d, 0) * worldToView
		float x = d->x * m->value[0][0] + d->y * m->value[1][0] + d->z * m->value[2][0];
		float y = d->x * m->value[0][1] + d->y * m->value[1][1] + d->z * m->value[2][1];
		float z = d->x * m->value[0][2] + d->y * m->value[1][2] + d->z * m->value[2][2];

		float len = SDL_sqrtf(x*x + y*y + z*z);
		if (len > 1e-6f)
		{
			x /= len;
			y /= len;
			z /= len;
		}

		gScene.lightDirEye[i*3 + 0] = x;
		gScene.lightDirEye[i*3 + 1] = y;
		gScene.lightDirEye[i*3 + 2] = z;
	}
}

#pragma mark -

void Render_BindTexture(GLuint textureName)
{
	if (gState.boundTexture != textureName)
	{
		glBindTexture(GL_TEXTURE_2D, textureName);
		gState.boundTexture = textureName;
	}
	else
	{
		gRenderStats.batchedStateChanges++;
	}
}

// Converts a pixel buffer in one of the game's legacy layouts to a layout that
// OpenGL ES 3.0 can ingest directly (RGBA5551 or RGBA8).
// Returns a pointer to the converted pixels (possibly the input pointer itself).
static const void* ConvertPixels(
		GLenum internalFormat,
		int width,
		int height,
		int rowPixels,
		GLenum bufferFormat,
		GLenum bufferType,
		const void* pixels,
		GLint* outInternalFormat,
		GLenum* outFormat,
		GLenum* outType)
{
	bool forceOpaque = (internalFormat == GL_RGB);

	if (bufferType == GL_UNSIGNED_SHORT_1_5_5_5_REV)
	{
		// Mac 16-bit: A1 R5 G5 B5, native-endian shorts -> R5 G5 B5 A1
		GAME_ASSERT(bufferFormat == GL_BGRA);

		*outInternalFormat	= GL_RGB5_A1;
		*outFormat			= GL_RGBA;
		*outType			= GL_UNSIGNED_SHORT_5_5_5_1;

		if (!pixels)
			return NULL;

		uint16_t* out = (uint16_t*) GetConversionBuffer((size_t) width * height * sizeof(uint16_t));
		const uint16_t forcedAlpha = forceOpaque ? 1 : 0;

		for (int y = 0; y < height; y++)
		{
			const uint16_t* in = ((const uint16_t*) pixels) + (size_t) y * rowPixels;
			uint16_t* row = out + (size_t) y * width;
			for (int x = 0; x < width; x++)
			{
				uint16_t p = in[x];
				row[x] = (uint16_t) (((p & 0x7FFF) << 1) | (p >> 15) | forcedAlpha);
			}
		}

		return out;
	}
	else if (bufferType == GL_UNSIGNED_INT_8_8_8_8 || bufferType == GL_UNSIGNED_INT_8_8_8_8_REV)
	{
		// Packed 32-bit BGRA (big-endian ARGB in memory with the original code's
		// endian-dependent type choice) -> RGBA bytes
		GAME_ASSERT(bufferFormat == GL_BGRA);

		*outInternalFormat	= GL_RGBA8;
		*outFormat			= GL_RGBA;
		*outType			= GL_UNSIGNED_BYTE;

		if (!pixels)
			return NULL;

		uint8_t* out = (uint8_t*) GetConversionBuffer((size_t) width * height * 4);
		const bool rev = (bufferType == GL_UNSIGNED_INT_8_8_8_8_REV);

		for (int y = 0; y < height; y++)
		{
			const uint32_t* in = ((const uint32_t*) pixels) + (size_t) y * rowPixels;
			uint8_t* row = out + (size_t) y * width * 4;
			for (int x = 0; x < width; x++)
			{
				uint32_t v = in[x];
				uint8_t b, g, r, a;
				if (!rev)
				{
					b = (uint8_t) (v >> 24);
					g = (uint8_t) (v >> 16);
					r = (uint8_t) (v >> 8);
					a = (uint8_t) (v);
				}
				else
				{
					b = (uint8_t) (v);
					g = (uint8_t) (v >> 8);
					r = (uint8_t) (v >> 16);
					a = (uint8_t) (v >> 24);
				}
				row[x*4 + 0] = r;
				row[x*4 + 1] = g;
				row[x*4 + 2] = b;
				row[x*4 + 3] = forceOpaque ? 0xFF : a;
			}
		}

		return out;
	}
	else if (bufferFormat == GL_RGBA && bufferType == GL_UNSIGNED_BYTE)
	{
		*outInternalFormat	= GL_RGBA8;
		*outFormat			= GL_RGBA;
		*outType			= GL_UNSIGNED_BYTE;

		if (!pixels || rowPixels == width)
			return pixels;

		uint8_t* out = (uint8_t*) GetConversionBuffer((size_t) width * height * 4);
		for (int y = 0; y < height; y++)
		{
			SDL_memcpy(out + (size_t) y * width * 4, ((const uint8_t*) pixels) + (size_t) y * rowPixels * 4, (size_t) width * 4);
		}
		return out;
	}

	DoFatalAlert("Render: unsupported texture pixel format");
	return NULL;
}

GLuint Render_LoadTexture(
		GLenum internalFormat,
		int width,
		int height,
		GLenum bufferFormat,
		GLenum bufferType,
		const GLvoid* pixels,
		RendererTextureFlags flags)
{
	GLuint textureName;

	glGenTextures(1, &textureName);
	CHECK_GL_ERROR();

	Render_BindTexture(textureName);				// this is now the currently active texture
	CHECK_GL_ERROR();

	if (flags & kRendererTextureFlags_Mipmap)
	{
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	}
	else
	{
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gGamePrefs.highQualityTextures? GL_LINEAR: GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gGamePrefs.highQualityTextures? GL_LINEAR: GL_NEAREST);
	}

	if (flags & kRendererTextureFlags_ClampU)
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);

	if (flags & kRendererTextureFlags_ClampV)
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	GLint uploadInternalFormat = 0;
	GLenum uploadFormat = 0;
	GLenum uploadType = 0;
	const void* uploadPixels = ConvertPixels(internalFormat, width, height, width, bufferFormat, bufferType, pixels,
			&uploadInternalFormat, &uploadFormat, &uploadType);

	glTexImage2D(
			GL_TEXTURE_2D,
			0,						// mipmap level
			uploadInternalFormat,	// format in OpenGL
			width,					// width in pixels
			height,					// height in pixels
			0,						// border
			uploadFormat,			// what my format is
			uploadType,				// size of each r,g,b
			uploadPixels);			// pointer to the actual texture pixels
	CHECK_GL_ERROR();

	if (flags & kRendererTextureFlags_Mipmap)
	{
		glGenerateMipmap(GL_TEXTURE_2D);
		CHECK_GL_ERROR();
	}

	return textureName;
}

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
		const GLvoid* pixels)
{
	if (width <= 0 || height <= 0)
		return;

	GLint uploadInternalFormat = 0;
	GLenum uploadFormat = 0;
	GLenum uploadType = 0;
	const void* uploadPixels = ConvertPixels(internalFormat, width, height, rowPixels, bufferFormat, bufferType, pixels,
			&uploadInternalFormat, &uploadFormat, &uploadType);

	Render_BindTexture(textureName);
	glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, uploadFormat, uploadType, uploadPixels);
	CHECK_GL_ERROR();
}

void Render_DeleteTextures(int count, GLuint* textureNames)
{
	for (int i = 0; i < count; i++)
	{
		if (textureNames[i] == gState.boundTexture)
			gState.boundTexture = 0;
	}
	glDeleteTextures(count, textureNames);
}

void Render_Load3DMFTextures(TQ3MetaFile* metaFile, GLuint* outTextureNames)
{
	for (int i = 0; i < metaFile->numTextures; i++)
	{
		TQ3TextureShader* textureShader = &metaFile->textures[i];

		GAME_ASSERT(textureShader->pixmap);

		TQ3TexturingMode meshTexturingMode = kQ3TexturingModeOff;
		GLenum internalFormat;
		GLenum format;
		GLenum type;
		switch (textureShader->pixmap->pixelType)
		{
			case kQ3PixelTypeRGB16:
				meshTexturingMode = kQ3TexturingModeOpaque;
				internalFormat = GL_RGB;
				format = GL_BGRA;
				type = GL_UNSIGNED_SHORT_1_5_5_5_REV;
				break;
			case kQ3PixelTypeARGB16:
				meshTexturingMode = kQ3TexturingModeAlphaTest;
				internalFormat = GL_RGBA;
				format = GL_BGRA;
				type = GL_UNSIGNED_SHORT_1_5_5_5_REV;
				break;
			default:
				DoAlert("3DMF texture: Unsupported kQ3PixelType");
				continue;
		}

		outTextureNames[i] = Render_LoadTexture(
				internalFormat,						// format in OpenGL
				textureShader->pixmap->width,		// width in pixels
				textureShader->pixmap->height,		// height in pixels
				format,								// what my format is
				type,								// size of each r,g,b
				textureShader->pixmap->image,		// pointer to the actual texture pixels
				0);

		// Set glTextureName on meshes
		for (int j = 0; j < metaFile->numMeshes; j++)
		{
			if (metaFile->meshes[j]->internalTextureID == i)
			{
				metaFile->meshes[j]->glTextureName = outTextureNames[i];
				metaFile->meshes[j]->texturingMode = meshTexturingMode;
			}
		}
	}
}

#pragma mark -

void Render_StartFrame(void)
{
	// Clear rendering statistics
	SDL_memset(&gRenderStats, 0, sizeof(gRenderStats));

	// Clear transparent queue
	gMeshQueueSize = 0;
}

void Render_SetViewport(TQ3Area pane)
{
	int x = pane.min.x;
	int y = pane.min.y;
	int w = pane.max.x-pane.min.x;
	int h = pane.max.y-pane.min.y;
	bool needScissor = x != 0 || y != 0 || ((int)pane.max.x != gWindowWidth) || ((int)pane.max.y != gWindowHeight);

	if (needScissor)
	{
		EnableState(GL_SCISSOR_TEST);
		glScissor(x,y,w,h);
	}
	else
	{
		DisableState(GL_SCISSOR_TEST);
	}

	glViewport(x,y,w,h);

	// Clear color & depth buffers
	ClearColorRGBA(gState.viewportClearColor);
	EnableFlag(glDepthMask);	// The depth mask must be re-enabled so we can clear the depth buffer.
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void Render_EndFrame(void)
{
	// Keep track of transparent queue size for debug stats
	gRenderStats.meshQueueSize = gMeshQueueSize;

	// Flush mesh draw queue
	if (gMeshQueueSize != 0)
	{
		// Sort mesh draw queue, front to back
		SDL_qsort(
				gMeshQueuePtrs,
				gMeshQueueSize,
				sizeof(gMeshQueuePtrs[0]),
				DepthSortCompare
		);

		// PASS 1: draw opaque meshes, front to back
		for (int i = 0; i < gMeshQueueSize; i++)
		{
			DrawMeshList(kRenderPass_Opaque, gMeshQueuePtrs[i]);
		}

		// PASS 2: draw transparent meshes, back to front
		for (int i = gMeshQueueSize-1; i >= 0; i--)
		{
			DrawMeshList(kRenderPass_Transparent, gMeshQueuePtrs[i]);
		}

		// Clear mesh draw queue
		gMeshQueueSize = 0;
	}

	if (gState.hasState_GL_SCISSOR_TEST)
	{
		DisableState(GL_SCISSOR_TEST);
	}

#if ALLOW_FADE
	// Draw fade overlay
	if (gFadeOverlayOpacity > 0.01f)
	{
		DrawFadeOverlay(gFadeOverlayOpacity);
	}
#endif
}

void Render_SwapWindow(void)
{
	TouchInput_DrawOverlay();			// touch controls sit on top of every presented frame

#if defined(NANOSAUR_IOS_ANGLE)
	OGL_Context_ANGLE_SwapWindow();
#else
	SDL_GL_SwapWindow(gSDLWindow);
#endif
}

void Render_SetSwapInterval(int interval)
{
#if defined(NANOSAUR_IOS_ANGLE)
	OGL_Context_ANGLE_SetSwapInterval(interval);
#else
	SDL_GL_SetSwapInterval(interval);
#endif
}

#pragma mark -

void Render_SubmitMeshList(
		int						numMeshes,
		TQ3TriMeshData**		meshList,
		const TQ3Matrix4x4*		transform,
		const RenderModifiers*	mods,
		const TQ3Point3D*		centerCoord)
{
	TQ3Point3D coordInFrustum;
	Q3Point3D_Transform(centerCoord, &gCameraWorldToFrustumMatrix, &coordInFrustum);

	GAME_ASSERT(gMeshQueueSize < MESHQUEUE_MAX_SIZE);

	MeshQueueEntry* entry = gMeshQueuePtrs[gMeshQueueSize++];
	entry->numMeshes		= numMeshes;
	entry->meshPtrList		= meshList;
	entry->mesh0			= nil;
	entry->transform		= transform;
	entry->mods				= mods ? mods : &kDefaultRenderMods;
	entry->depthSortZ		= coordInFrustum.z;
}

void Render_SubmitMesh(
		TQ3TriMeshData*			mesh,
		const TQ3Matrix4x4*		transform,
		const RenderModifiers*	mods,
		const TQ3Point3D*		centerCoord)
{
	TQ3Point3D coordInFrustum;
	Q3Point3D_Transform(centerCoord, &gCameraWorldToFrustumMatrix, &coordInFrustum);

	GAME_ASSERT(gMeshQueueSize < MESHQUEUE_MAX_SIZE);

	MeshQueueEntry* entry = gMeshQueuePtrs[gMeshQueueSize++];
	entry->numMeshes		= 1;
	entry->meshPtrList		= &entry->mesh0;
	entry->mesh0			= mesh;
	entry->transform		= transform;
	entry->mods				= mods ? mods : &kDefaultRenderMods;
	entry->depthSortZ		= coordInFrustum.z;
}

#pragma mark -

static int DepthSortCompare(void const* a_void, void const* b_void)
{
	static const int AFirst		= -1;
	static const int BFirst		= +1;
	static const int DontCare	= 0;

	const MeshQueueEntry* a = *(MeshQueueEntry**) a_void;
	const MeshQueueEntry* b = *(MeshQueueEntry**) b_void;

	// First check manual priority
	if (a->mods->sortPriority < b->mods->sortPriority)
		return AFirst;

	if (a->mods->sortPriority > b->mods->sortPriority)
		return BFirst;

	// Next, if both A and B have the same manual priority, compare their depth coord
	if (a->depthSortZ < b->depthSortZ)		// A is closer to the camera
		return AFirst;

	if (a->depthSortZ > b->depthSortZ)		// B is closer to the camera
		return BFirst;

	return DontCare;
}

static void Load3DSceneUniforms(const TQ3Matrix4x4* transform)
{
	if (transform)
	{
		// Row-vector convention: v * transform * worldToView.
		// The raw float layout of the product is the column-major GL modelview.
		TQ3Matrix4x4 modelView;
		Q3Matrix4x4_Multiply(transform, &gScene.worldToView, &modelView);
		SDL_memcpy(gUniforms.modelView, &modelView.value[0][0], sizeof(gUniforms.modelView));
	}
	else
	{
		SDL_memcpy(gUniforms.modelView, &gScene.worldToView.value[0][0], sizeof(gUniforms.modelView));
	}

	SDL_memcpy(gUniforms.projection, &gScene.viewToFrustum.value[0][0], sizeof(gUniforms.projection));

	gUniforms.sceneAmbient[0] = gScene.sceneAmbient[0];
	gUniforms.sceneAmbient[1] = gScene.sceneAmbient[1];
	gUniforms.sceneAmbient[2] = gScene.sceneAmbient[2];
	gUniforms.numLights = gScene.numLights;
	SDL_memcpy(gUniforms.lightDirEye, gScene.lightDirEye, sizeof(gUniforms.lightDirEye));
	SDL_memcpy(gUniforms.lightDiffuse, gScene.lightDiffuse, sizeof(gUniforms.lightDiffuse));

	gUniforms.fogEnabled = gScene.fogEnabled ? 1 : 0;
	gUniforms.fogRange[0] = gScene.fogStart;
	gUniforms.fogRange[1] = gScene.fogEnd;
	SDL_memcpy(gUniforms.fogColor, gScene.fogColor, sizeof(gUniforms.fogColor));
}

static void DrawMeshList(int renderPass, const MeshQueueEntry* entry)
{
	bool applyEnvironmentMap = entry->mods->statusBits & STATUS_BIT_REFLECTIONMAP;
	bool sceneUniformsLoaded = false;

	for (int i = 0; i < entry->numMeshes; i++)
	{
		const TQ3TriMeshData* mesh = entry->meshPtrList[i];

		bool meshIsTransparent = mesh->texturingMode == kQ3TexturingModeAlphaBlend
				|| mesh->diffuseColor.a < .999f
				|| entry->mods->diffuseColor.a < .999f;

		// Decide whether or not to draw this mesh in this pass, depending on which pass we're in
		// (opaque or transparent), and whether the mesh has transparency.
		if ((renderPass == kRenderPass_Opaque		&& meshIsTransparent) ||
			(renderPass == kRenderPass_Transparent	&& !meshIsTransparent))
		{
			// Skip this mesh in this pass
			continue;
		}

		if (mesh->numTriangles <= 0 || mesh->numPoints <= 0)
		{
			continue;
		}

		// Lazily compute the modelview for this entry (shared by all its meshes)
		if (!sceneUniformsLoaded)
		{
			Load3DSceneUniforms(entry->transform);
			ComputeNormalMatrix(gUniforms.modelView, gUniforms.normalMatrix);
			sceneUniformsLoaded = true;
		}

		// Enable alpha blending if the mesh has transparency
		if (meshIsTransparent)
		{
			EnableState(GL_BLEND);
			UseShader(kShader_Blend);
		}
		else
		{
			DisableState(GL_BLEND);
			UseShader(kShader_AlphaTest);
		}

		// Environment map effect
		if (applyEnvironmentMap)
		{
			EnvironmentMapTriMesh(mesh, entry->transform);
		}

		// Cull backfaces or not
		if (entry->mods->statusBits & STATUS_BIT_KEEPBACKFACES)
		{
			if (meshIsTransparent)
			{
				// If we want to keep backfaces on a transparent mesh, keep GL_CULL_FACE enabled,
				// draw the backfaces first, then the frontfaces. This enhances the appearance of
				// e.g. Nanosaur shield spheres, without the need to depth-sort individual faces.

				EnableState(GL_CULL_FACE);
				SetCullFace(GL_FRONT);		// Pass 1: draw backfaces (cull frontfaces)

				// Pass 2 (below) will draw the mesh again with backfaces culled.
				// It will restore glCullFace to GL_BACK.
			}
			else
			{
				DisableState(GL_CULL_FACE);		// opaque mesh -- don't cull faces
			}
		}
		else
		{
			EnableState(GL_CULL_FACE);
		}

		// Apply gouraud or null illumination
		bool lighting = !(entry->mods->statusBits & STATUS_BIT_NULLSHADER);
		gUniforms.lighting = lighting ? 1 : 0;

		// Write geometry to depth buffer or not
		if (meshIsTransparent || entry->mods->statusBits & STATUS_BIT_NOZWRITE)
		{
			DisableFlag(glDepthMask);
		}
		else
		{
			EnableFlag(glDepthMask);
		}

		bool textured		= mesh->texturingMode != kQ3TexturingModeOff;
		bool vertexColors	= mesh->hasVertexColors && mesh->vertexColors;
		bool vertexNormals	= mesh->hasVertexNormals && mesh->vertexNormals && lighting;

		// Reserve room for all of this mesh's vertex attributes at once
		glBindBuffer(GL_ARRAY_BUFFER, gStreamVBO.buffer);
		StreamReserve(&gStreamVBO,
				StreamAlign(sizeof(mesh->points[0]) * mesh->numPoints)
				+ (textured ? StreamAlign(sizeof(TQ3Param2D) * mesh->numPoints) : 0)
				+ (vertexColors ? StreamAlign(sizeof(TQ3ColorRGBA) * mesh->numPoints) : 0)
				+ (vertexNormals ? StreamAlign(sizeof(TQ3Vector3D) * mesh->numPoints) : 0));

		// Submit vertex data
		BindStreamAttrib(kAttrib_Position, 3, mesh->points, sizeof(mesh->points[0]) * mesh->numPoints);

		// Texture mapping
		if (textured)
		{
			Render_BindTexture(mesh->glTextureName);
			const TQ3Param2D* uvs = applyEnvironmentMap ? gEnvMapUVs : mesh->vertexUVs;
			BindStreamAttrib(kAttrib_TexCoord, 2, uvs, sizeof(uvs[0]) * mesh->numPoints);
			gUniforms.textured = 1;
		}
		else
		{
			SetAttribEnabled(kAttrib_TexCoord, false);
			gUniforms.textured = 0;
		}

		// Per-vertex colors (unused in Nanosaur, will be in Bugdom)
		if (vertexColors)
		{
			BindStreamAttrib(kAttrib_Color, 4, mesh->vertexColors, sizeof(mesh->vertexColors[0]) * mesh->numPoints);
			gUniforms.useVertexColor = 1;
		}
		else
		{
			SetAttribEnabled(kAttrib_Color, false);
			gUniforms.useVertexColor = 0;
		}

		// Apply diffuse color for the entire mesh
		gUniforms.diffuseColor[0] = mesh->diffuseColor.r * entry->mods->diffuseColor.r;
		gUniforms.diffuseColor[1] = mesh->diffuseColor.g * entry->mods->diffuseColor.g;
		gUniforms.diffuseColor[2] = mesh->diffuseColor.b * entry->mods->diffuseColor.b;
		gUniforms.diffuseColor[3] = mesh->diffuseColor.a * entry->mods->diffuseColor.a;

		// Submit normal data if any
		if (vertexNormals)
		{
			BindStreamAttrib(kAttrib_Normal, 3, mesh->vertexNormals, sizeof(mesh->vertexNormals[0]) * mesh->numPoints);
			gUniforms.hasNormal = 1;
		}
		else
		{
			SetAttribEnabled(kAttrib_Normal, false);
			gUniforms.hasNormal = 0;
		}

		FlushUniforms();

		// Submit index data
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gStreamEBO.buffer);
		GLintptr indexOffset = StreamAppend(&gStreamEBO, mesh->triangles, sizeof(mesh->triangles[0]) * mesh->numTriangles);

		// Draw the mesh
		glDrawElements(GL_TRIANGLES, mesh->numTriangles * 3, GL_UNSIGNED_INT, (const void*) indexOffset);
		CHECK_GL_ERROR();

		// Pass 2 to draw transparent meshes without face culling (see above for an explanation)
		if (meshIsTransparent && entry->mods->statusBits & STATUS_BIT_KEEPBACKFACES)
		{
			SetCullFace(GL_BACK);	// pass 2: draw frontfaces (cull backfaces)
			// We've restored glCullFace to GL_BACK, which is the default for all other meshes.

			// Draw the mesh again
			glDrawElements(GL_TRIANGLES, mesh->numTriangles * 3, GL_UNSIGNED_INT, (const void*) indexOffset);
			CHECK_GL_ERROR();
		}

		// Update stats
		gRenderStats.trianglesDrawn += mesh->numTriangles;
	}
}

#pragma mark -

//=======================================================================================================

/****************************/
/*    2D    */
/****************************/

static RendererState gBackup3DState;

void Render_Enter2D(void)
{
	GAME_ASSERT_MESSAGE(!gState.in2D, "already in 2D");

	gBackup3DState = gState;
	gState.in2D = true;
	DisableState(GL_DEPTH_TEST);

	SDL_memcpy(gUniforms.modelView, kIdentityMatrix4, sizeof(kIdentityMatrix4));
	SDL_memcpy(gUniforms.projection, kIdentityMatrix4, sizeof(kIdentityMatrix4));
	SDL_memcpy(gUniforms.normalMatrix, kIdentityMatrix3, sizeof(kIdentityMatrix3));
	gUniforms.lighting = 0;
	gUniforms.fogEnabled = 0;
	gUniforms.hasNormal = 0;
	gUniforms.useVertexColor = 0;

	SetAttribEnabled(kAttrib_Normal, false);
	SetAttribEnabled(kAttrib_Color, false);

	UseShader(kShader_Blend);
}

void Render_Exit2D(void)
{
	GAME_ASSERT_MESSAGE(gState.in2D, "not in 2D");

	gState.in2D = false;
	RestoreStateFromBackup(GL_DEPTH_TEST,	&gBackup3DState);
	RestoreStateFromBackup(GL_BLEND,		&gBackup3DState);
}

// Draws a quad given by 4 NDC points (order 0=BL, 1=BR, 2=TL, 3=TR). Must be in 2D mode.
static void Draw2DQuadNDC(const TQ3Point2D* pts, const TQ3Param2D* uvs, const TQ3ColorRGBA* vertexColors, TQ3ColorRGBA color)
{
	glBindBuffer(GL_ARRAY_BUFFER, gStreamVBO.buffer);
	StreamReserve(&gStreamVBO,
			StreamAlign(sizeof(TQ3Point2D) * 4)
			+ (uvs ? StreamAlign(sizeof(TQ3Param2D) * 4) : 0)
			+ (vertexColors ? StreamAlign(sizeof(TQ3ColorRGBA) * 4) : 0));
	BindStreamAttrib(kAttrib_Position, 2, pts, sizeof(TQ3Point2D) * 4);

	if (uvs)
	{
		BindStreamAttrib(kAttrib_TexCoord, 2, uvs, sizeof(TQ3Param2D) * 4);
		gUniforms.textured = 1;
	}
	else
	{
		SetAttribEnabled(kAttrib_TexCoord, false);
		gUniforms.textured = 0;
	}

	if (vertexColors)
	{
		BindStreamAttrib(kAttrib_Color, 4, vertexColors, sizeof(TQ3ColorRGBA) * 4);
		gUniforms.useVertexColor = 1;
	}
	else
	{
		SetAttribEnabled(kAttrib_Color, false);
		gUniforms.useVertexColor = 0;
	}

	gUniforms.diffuseColor[0] = color.r;
	gUniforms.diffuseColor[1] = color.g;
	gUniforms.diffuseColor[2] = color.b;
	gUniforms.diffuseColor[3] = color.a;

	FlushUniforms();

	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gStreamEBO.buffer);
	GLintptr indexOffset = StreamAppend(&gStreamEBO, kFullscreenQuadTriangles, sizeof(kFullscreenQuadTriangles));
	glDrawElements(GL_TRIANGLES, 3*2, GL_UNSIGNED_INT, (const void*) indexOffset);
	CHECK_GL_ERROR();
}

static void Render_DrawBackdropQuad(bool keepBackdropAspectRatio)
{
	float screenLeft   = 0.0f;
	float screenRight  = (float)gWindowWidth;
	float screenTop    = 0.0f;
	float screenBottom = (float)gWindowHeight;

	// Adjust screen coordinates if we want to pillarbox/letterbox the image.
	if (keepBackdropAspectRatio)
	{
		TQ3Vector2D fit	= FitRectKeepAR(gBackdropWidth, gBackdropHeight, gWindowWidth, gWindowHeight);
		screenLeft		= (gWindowWidth - fit.x) * 0.5f;
		screenTop		= (gWindowHeight - fit.y) * 0.5f;
		screenRight		= screenLeft + fit.x;
		screenBottom	= screenTop + fit.y;
	}

	// Compute normalized device coordinates for the quad vertices.
	float ndcLeft   = 2.0f * screenLeft  / gWindowWidth - 1.0f;
	float ndcRight  = 2.0f * screenRight / gWindowWidth - 1.0f;
	float ndcTop    = 1.0f - 2.0f * screenTop    / gWindowHeight;
	float ndcBottom = 1.0f - 2.0f * screenBottom / gWindowHeight;

	//		2----3
	//		| \  |
	//		|  \ |
	//		0----1
	TQ3Point2D pts[4] =
	{
		{ ndcLeft, ndcBottom },
		{ ndcRight, ndcBottom },
		{ ndcLeft, ndcTop },
		{ ndcRight, ndcTop },
	};

	DisableState(GL_BLEND);
	Draw2DQuadNDC(pts, kFullscreenQuadUVs, NULL, (TQ3ColorRGBA){1, 1, 1, 1});
}

void Render_Draw2DQuads(GLuint textureName, int numQuads, const Render2DQuad* quads)
{
	if (numQuads <= 0 || gWindowWidth <= 0 || gWindowHeight <= 0)
		return;

	glViewport(0, 0, gWindowWidth, gWindowHeight);

	bool wasIn2D = gState.in2D;
	if (!wasIn2D)
		Render_Enter2D();

	DisableState(GL_SCISSOR_TEST);
	EnableState(GL_BLEND);

	if (textureName)
		Render_BindTexture(textureName);

	for (int i = 0; i < numQuads; i++)
	{
		const Render2DQuad* q = &quads[i];

		float l = 2.0f * q->left   / gWindowWidth - 1.0f;
		float r = 2.0f * q->right  / gWindowWidth - 1.0f;
		float t = 1.0f - 2.0f * q->top    / gWindowHeight;
		float b = 1.0f - 2.0f * q->bottom / gWindowHeight;

		TQ3Point2D pts[4] = { {l, b}, {r, b}, {l, t}, {r, t} };
		TQ3Param2D uvs[4] = { {q->u0, q->v1}, {q->u1, q->v1}, {q->u0, q->v0}, {q->u1, q->v0} };

		Draw2DQuadNDC(pts, textureName ? uvs : NULL, NULL, q->color);
	}

	if (!wasIn2D)
		Render_Exit2D();
}

#pragma mark -

//=======================================================================================================

TQ3Vector2D FitRectKeepAR(
		int logicalWidth,
		int logicalHeight,
		float displayWidth,
		float displayHeight)
{
	float displayAR = (float)displayWidth / (float)displayHeight;
	float logicalAR = (float)logicalWidth / (float)logicalHeight;

	if (displayAR >= logicalAR)
	{
		return (TQ3Vector2D) { displayHeight * logicalAR, displayHeight };
	}
	else
	{
		return (TQ3Vector2D) { displayWidth, displayWidth / logicalAR };
	}
}

/*******************************************/
/*    BACKDROP/OVERLAY (COVER WINDOW)      */
/*******************************************/

void Render_AllocBackdrop(int width, int height)
{
	GAME_ASSERT_MESSAGE(gBackdropTextureName == 0, "cover texture already allocated");

	gBackdropWidth = width;
	gBackdropHeight = height;

	gBackdropTextureName = Render_LoadTexture(
			GL_RGBA,
			width,
			height,
			GL_BGRA,
#if !(__BIG_ENDIAN__)
			GL_UNSIGNED_INT_8_8_8_8,
#else
			GL_UNSIGNED_INT_8_8_8_8_REV,
#endif
			gBackdropPixels,
			kRendererTextureFlags_ClampBoth
	);

	ClearPortDamage();
}

void Render_DisposeBackdrop(void)
{
	if (gBackdropTextureName == 0)
		return;

	Render_DeleteTextures(1, &gBackdropTextureName);
	gBackdropTextureName = 0;
}

void Render_ClearBackdrop(UInt32 argb)
{
	UInt32 bgra = UnpackU32BE(&argb);

	UInt32* backdropPixPtr = gBackdropPixels;

	for (GLuint i = 0; i < gBackdropWidth * gBackdropHeight; i++)
	{
		*(backdropPixPtr++) = bgra;
	}

	GrafPtr port;
	GetPort(&port);
	DamagePortRegion(&port->portRect);
}

void Render_DrawBackdrop(bool keepBackdropAspectRatio)
{
	if (keepBackdropAspectRatio)
	{
		ClearColorRGBA(gState.backdropClearColor);
		glClear(GL_COLOR_BUFFER_BIT);
	}

	if (gBackdropTextureName == 0)
		return;

	// If the screen port has dirty pixels ("damaged"), update the texture
	if (IsPortDamaged())
	{
		Rect damageRect;
		GetPortDamageRegion(&damageRect);

		int left	= SDL_max(0, damageRect.left);
		int top		= SDL_max(0, damageRect.top);
		int right	= SDL_min((int) gBackdropWidth, damageRect.right);
		int bottom	= SDL_min((int) gBackdropHeight, damageRect.bottom);

		if (right > left && bottom > top)
		{
			Render_UpdateTexture(
					gBackdropTextureName,
					left,
					top,
					right - left,
					bottom - top,
					gBackdropWidth,
					GL_RGBA,
					GL_BGRA,
#if !(__BIG_ENDIAN__)
					GL_UNSIGNED_INT_8_8_8_8,
#else
					GL_UNSIGNED_INT_8_8_8_8_REV,
#endif
					gBackdropPixels + (top * gBackdropWidth + left));
		}

		ClearPortDamage();
	}

	Render_BindTexture(gBackdropTextureName);

	glViewport(0, 0, gWindowWidth, gWindowHeight);
	Render_Enter2D();
	Render_DrawBackdropQuad(keepBackdropAspectRatio);
	Render_Exit2D();
}

static void DrawFadeOverlay(float opacity)
{
	glViewport(0, 0, gWindowWidth, gWindowHeight);
	Render_Enter2D();
	EnableState(GL_BLEND);
	Draw2DQuadNDC(kFullscreenQuadPointsNDC, NULL, NULL, (TQ3ColorRGBA){0, 0, 0, opacity});
	Render_Exit2D();
}

#pragma mark -

void Render_SetWindowGamma(float percent)
{
	gFadeOverlayOpacity = (100.0f - percent) / 100.0f;
}

void Render_PresentBackdropFrame(void)
{
#if defined(NANOSAUR_IOS_ANGLE)
	// iOS suspends GPU work in the background, and ANGLE can submit Metal
	// command buffers before the present, so skip the whole frame (as
	// QD3D_DrawScene does for 3D scenes).
	if (OGL_Context_ANGLE_IsBackgrounded())
	{
		SDL_Delay(16);
		return;
	}
	if (!OGL_Context_ANGLE_MakeCurrent())
		return;
#endif

	Render_StartFrame();
	Render_DrawBackdrop(true);
	Render_EndFrame();
	Render_SwapWindow();
}

void Render_FreezeFrameFadeOut(void)
{
#if !ALLOW_FADE
	return;
#endif

	Uint32 startTicks = SDL_GetTicks();
//	gFadeOverlayOpacity = 0;

	while (gFadeOverlayOpacity < 1)
	{
		Uint32 ticks = SDL_GetTicks();
		gFadeOverlayOpacity = ((ticks - startTicks) / 1000.0f / kFreezeFrameFadeOutDuration);
		if (gFadeOverlayOpacity > 1.0f)
			gFadeOverlayOpacity = 1.0f;

		UpdateInput();

		if (!gGameViewInfoPtr)
		{
			Render_PresentBackdropFrame();
		}
		else if (gTerrainPtr)
		{
			QD3D_DrawScene(gGameViewInfoPtr, DrawTerrain);
		}
		else
		{
			QD3D_DrawScene(gGameViewInfoPtr, DrawObjects);
		}

		QD3D_CalcFramesPerSecond();
	}

	gFadeOverlayOpacity = 1;		// hold pitch black until fading back in
}
