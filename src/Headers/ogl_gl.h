//
// ogl_gl.h
// Cross-platform OpenGL ES 3.0 / desktop OpenGL 3.3+ core header and loader.
//

#pragma once

#include <SDL3/SDL.h>

#if defined(__ANDROID__) || defined(__IOS__) || defined(__TVOS__) || defined(NANOSAUR_USE_GLES3)
	#define NANOSAUR_GLES3 1
#else
	#define NANOSAUR_GLES3 0
#endif

#if NANOSAUR_GLES3
	#define NANOSAUR_USE_GL_LOADER 0
	#if defined(NANOSAUR_IOS_ANGLE)
		#include <GLES3/gl3.h>
	#elif defined(__IOS__) || defined(__TVOS__)
		#include <OpenGLES/ES3/gl.h>
	#else
		#include <GLES3/gl3.h>
	#endif
#elif defined(__APPLE__)
	#define NANOSAUR_USE_GL_LOADER 0
	#include <OpenGL/gl3.h>
#else
	#define NANOSAUR_USE_GL_LOADER 1
	#include <SDL3/SDL_opengl.h>
#endif

// Legacy OpenGL pixel format constants still used by the game's texture code to
// describe its source pixel buffers (Mac-style ARGB1555 and big-endian ARGB8888).
// OpenGL ES 3.0 headers omit them, so define the exact Khronos enum values here.
// The renderer converts these buffers on the CPU before uploading them.
#ifndef GL_BGRA
	#define GL_BGRA 0x80E1
#endif
#ifndef GL_BGRA_EXT
	#define GL_BGRA_EXT 0x80E1
#endif
#ifndef GL_UNSIGNED_SHORT_1_5_5_5_REV
	#define GL_UNSIGNED_SHORT_1_5_5_5_REV 0x8366
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8
	#define GL_UNSIGNED_INT_8_8_8_8 0x8035
#endif
#ifndef GL_UNSIGNED_INT_8_8_8_8_REV
	#define GL_UNSIGNED_INT_8_8_8_8_REV 0x8367
#endif

#if NANOSAUR_USE_GL_LOADER

// GL 1.3 - 3.3 core entry points loaded dynamically via SDL_GL_GetProcAddress
// (required on Windows where opengl32.dll only exports GL 1.1, and also used
// on Linux desktop for clean GLX/EGL portability).
#define NANOSAUR_GL_PROC_LIST(X)													\
	X(PFNGLACTIVETEXTUREPROC,				glActiveTexture)					\
	X(PFNGLGENBUFFERSPROC,					glGenBuffers)						\
	X(PFNGLDELETEBUFFERSPROC,				glDeleteBuffers)					\
	X(PFNGLBINDBUFFERPROC,					glBindBuffer)						\
	X(PFNGLBUFFERDATAPROC,					glBufferData)						\
	X(PFNGLBUFFERSUBDATAPROC,				glBufferSubData)					\
	X(PFNGLGENVERTEXARRAYSPROC,				glGenVertexArrays)					\
	X(PFNGLDELETEVERTEXARRAYSPROC,			glDeleteVertexArrays)				\
	X(PFNGLBINDVERTEXARRAYPROC,				glBindVertexArray)					\
	X(PFNGLENABLEVERTEXATTRIBARRAYPROC,		glEnableVertexAttribArray)			\
	X(PFNGLDISABLEVERTEXATTRIBARRAYPROC,	glDisableVertexAttribArray)			\
	X(PFNGLVERTEXATTRIBPOINTERPROC,			glVertexAttribPointer)				\
	X(PFNGLVERTEXATTRIB4FPROC,				glVertexAttrib4f)					\
	X(PFNGLGENERATEMIPMAPPROC,				glGenerateMipmap)					\
	X(PFNGLCREATESHADERPROC,				glCreateShader)						\
	X(PFNGLDELETESHADERPROC,				glDeleteShader)						\
	X(PFNGLSHADERSOURCEPROC,				glShaderSource)						\
	X(PFNGLCOMPILESHADERPROC,				glCompileShader)					\
	X(PFNGLGETSHADERIVPROC,					glGetShaderiv)						\
	X(PFNGLGETSHADERINFOLOGPROC,			glGetShaderInfoLog)					\
	X(PFNGLCREATEPROGRAMPROC,				glCreateProgram)					\
	X(PFNGLDELETEPROGRAMPROC,				glDeleteProgram)					\
	X(PFNGLATTACHSHADERPROC,				glAttachShader)						\
	X(PFNGLLINKPROGRAMPROC,					glLinkProgram)						\
	X(PFNGLUSEPROGRAMPROC,					glUseProgram)						\
	X(PFNGLGETPROGRAMIVPROC,				glGetProgramiv)						\
	X(PFNGLGETPROGRAMINFOLOGPROC,			glGetProgramInfoLog)				\
	X(PFNGLGETUNIFORMLOCATIONPROC,			glGetUniformLocation)				\
	X(PFNGLUNIFORM1IPROC,					glUniform1i)						\
	X(PFNGLUNIFORM1FPROC,					glUniform1f)						\
	X(PFNGLUNIFORM2FPROC,					glUniform2f)						\
	X(PFNGLUNIFORM3FVPROC,					glUniform3fv)						\
	X(PFNGLUNIFORM4FVPROC,					glUniform4fv)						\
	X(PFNGLUNIFORMMATRIX3FVPROC,			glUniformMatrix3fv)					\
	X(PFNGLUNIFORMMATRIX4FVPROC,			glUniformMatrix4fv)

#ifdef __cplusplus
extern "C" {
#endif

#define NANOSAUR_GL_DECLARE_PROC(type, name) extern type nanosaur_##name;
NANOSAUR_GL_PROC_LIST(NANOSAUR_GL_DECLARE_PROC)
#undef NANOSAUR_GL_DECLARE_PROC

#ifdef __cplusplus
}
#endif

#define glActiveTexture				nanosaur_glActiveTexture
#define glGenBuffers				nanosaur_glGenBuffers
#define glDeleteBuffers				nanosaur_glDeleteBuffers
#define glBindBuffer				nanosaur_glBindBuffer
#define glBufferData				nanosaur_glBufferData
#define glBufferSubData				nanosaur_glBufferSubData
#define glGenVertexArrays			nanosaur_glGenVertexArrays
#define glDeleteVertexArrays		nanosaur_glDeleteVertexArrays
#define glBindVertexArray			nanosaur_glBindVertexArray
#define glEnableVertexAttribArray	nanosaur_glEnableVertexAttribArray
#define glDisableVertexAttribArray	nanosaur_glDisableVertexAttribArray
#define glVertexAttribPointer		nanosaur_glVertexAttribPointer
#define glVertexAttrib4f			nanosaur_glVertexAttrib4f
#define glGenerateMipmap			nanosaur_glGenerateMipmap
#define glCreateShader				nanosaur_glCreateShader
#define glDeleteShader				nanosaur_glDeleteShader
#define glShaderSource				nanosaur_glShaderSource
#define glCompileShader				nanosaur_glCompileShader
#define glGetShaderiv				nanosaur_glGetShaderiv
#define glGetShaderInfoLog			nanosaur_glGetShaderInfoLog
#define glCreateProgram				nanosaur_glCreateProgram
#define glDeleteProgram				nanosaur_glDeleteProgram
#define glAttachShader				nanosaur_glAttachShader
#define glLinkProgram				nanosaur_glLinkProgram
#define glUseProgram				nanosaur_glUseProgram
#define glGetProgramiv				nanosaur_glGetProgramiv
#define glGetProgramInfoLog			nanosaur_glGetProgramInfoLog
#define glGetUniformLocation		nanosaur_glGetUniformLocation
#define glUniform1i					nanosaur_glUniform1i
#define glUniform1f					nanosaur_glUniform1f
#define glUniform2f					nanosaur_glUniform2f
#define glUniform3fv				nanosaur_glUniform3fv
#define glUniform4fv				nanosaur_glUniform4fv
#define glUniformMatrix3fv			nanosaur_glUniformMatrix3fv
#define glUniformMatrix4fv			nanosaur_glUniformMatrix4fv

#endif // NANOSAUR_USE_GL_LOADER

#ifdef __cplusplus
extern "C" {
#endif

bool OGL_LoadFunctions(void);

#ifdef __cplusplus
}
#endif
