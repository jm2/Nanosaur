// tvOS-only persistent storage bridge (see TVOSStorage.h). Stores each save file's
// bytes in NSUserDefaults, keyed by the file's name, because the tvOS Caches
// directory that SDL_GetPrefPath returns is purgeable by the system.

#import <Foundation/Foundation.h>
#include <string.h>
#include "TVOSStorage.h"

int TVOS_SaveUserData(const char* key, const void* data, long length)
{
	if (!key || length < 0 || (!data && length != 0))
		return kTVOSStorage_Error;

	@autoreleasepool
	{
		NSString* defaultsKey = [NSString stringWithUTF8String:key];
		if (!defaultsKey)
			return kTVOSStorage_Error;

		NSData* blob = [NSData dataWithBytes:data length:(NSUInteger)length];

		// NSUserDefaults persists asynchronously on its own; -synchronize is deprecated and not needed.
		[[NSUserDefaults standardUserDefaults] setObject:blob forKey:defaultsKey];
		return kTVOSStorage_OK;
	}
}

int TVOS_LoadUserData(const char* key, void* data, long length)
{
	if (!key || length < 0 || (!data && length != 0))
		return kTVOSStorage_Error;

	@autoreleasepool
	{
		NSString* defaultsKey = [NSString stringWithUTF8String:key];
		if (!defaultsKey)
			return kTVOSStorage_Error;

		NSData* blob = [[NSUserDefaults standardUserDefaults] dataForKey:defaultsKey];
		if (!blob)
			return kTVOSStorage_NotFound;

		if ((long) blob.length != length)
			return kTVOSStorage_Corrupt;

		if (length > 0)
			memcpy(data, blob.bytes, (size_t) length);

		return kTVOSStorage_OK;
	}
}
