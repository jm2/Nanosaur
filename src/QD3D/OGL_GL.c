//
// OGL_GL.c
// Dynamic OpenGL 3.3 core function loader for desktop platforms that do not
// export post-1.1 entry points directly (Windows, Linux).
//

#include "ogl_gl.h"

#if NANOSAUR_USE_GL_LOADER

#define NANOSAUR_GL_DEFINE_PROC(type, name) type nanosaur_##name = NULL;
NANOSAUR_GL_PROC_LIST(NANOSAUR_GL_DEFINE_PROC)
#undef NANOSAUR_GL_DEFINE_PROC

bool OGL_LoadFunctions(void)
{
	bool ok = true;

#define NANOSAUR_GL_LOAD_PROC(type, name)												\
	do {																				\
		SDL_FunctionPointer proc = SDL_GL_GetProcAddress(#name);						\
		if (!proc)																		\
		{																				\
			SDL_LogError(SDL_LOG_CATEGORY_RENDER,										\
					"OGL_LoadFunctions: missing OpenGL symbol %s", #name);				\
			ok = false;																	\
		}																				\
		nanosaur_##name = (type) proc;													\
	} while (0);

	NANOSAUR_GL_PROC_LIST(NANOSAUR_GL_LOAD_PROC)
#undef NANOSAUR_GL_LOAD_PROC

	return ok;
}

#else

bool OGL_LoadFunctions(void)
{
	return true;
}

#endif
