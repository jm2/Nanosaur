// TVOSStorage.h
// tvOS-only persistent storage bridge.
//
// On tvOS, SDL_GetPrefPath (and therefore Pomme's preferences folder) resolves to the
// app's Caches directory, which the system may purge at any time. Prefs and high scores
// are kept in NSUserDefaults instead. Each save file is stored as one blob keyed by
// the file's name. Implemented in TVOSStorage.m (compiled only for the tvOS target).

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum
{
	kTVOSStorage_OK = 0,			// success
	kTVOSStorage_NotFound = 1,		// no value stored yet (e.g. first launch)
	kTVOSStorage_Corrupt = 2,		// wrong length
	kTVOSStorage_Error = 3,			// bad arguments / internal failure
};

int TVOS_SaveUserData(const char* key, const void* data, long length);
int TVOS_LoadUserData(const char* key, void* data, long length);

#ifdef __cplusplus
}
#endif
