#pragma once

#include "CompilerSupport/filesystem.h"

#include <functional>
#include <string>

// Reads one packaged asset by its relative "Data/..." path, or throws.
using PackagedAssetReader = std::function<std::string(const char* relativePath)>;

// Where to extract, given SDL_GetPrefPath(). On Android, SDL_IOFromFile resolves
// a relative "Data/..." path against that same internal-storage directory before
// it falls back to the APK, so extracting to <pref>/Data would make every later
// read return the old extracted copy, even after an app update. Extracting into
// a subfolder keeps relative reads pointed at the APK.
fs::path AndroidAssetExtractionRoot(const fs::path& prefPath);

// Read APK assets through SDL and atomically replace <destinationRoot>/Data
// when the generated content identity differs from the last successful extraction.
void ExtractAndroidAssets(const fs::path& destinationRoot);

// Same, reading packaged assets through readPackaged (tests model SDL's lookup).
void ExtractAndroidAssets(const fs::path& destinationRoot, const PackagedAssetReader& readPackaged);
