#include "assetextract.h"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

static void Check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

static void Write(const fs::path& path, const std::string& bytes)
{
    fs::create_directories(path.parent_path());
    std::ofstream file(path.c_str(), std::ios::binary);
    file << bytes;
    Check(file.good(), "fixture write failed");
}

static std::string Read(const fs::path& path)
{
    std::ifstream file(path.c_str(), std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

// SDL_IOFromFile on Android resolves a relative "Data/..." path against internal
// storage (the directory SDL_GetPrefPath returns) before the APK's assets. Run an
// app update through that lookup order.
static void TestAndroidInternalStorageLookup(const fs::path& scratch)
{
    const fs::path apk = scratch / "android-apk";
    const fs::path internal = scratch / "android-internal";
    const auto sdlAndroidRead = [&](const char* relativePath) -> std::string
    {
        if (fs::is_regular_file(internal / relativePath))
            return Read(internal / relativePath);
        Check(fs::is_regular_file(apk / relativePath), "asset missing from APK");
        return Read(apk / relativePath);
    };
    const auto installApk = [&](const std::string& bytes, char contentId)
    {
        Write(apk / "Data/System/gamecontrollerdb.txt", "controllers");
        Write(apk / "Data/asset.bin", bytes);
        Write(apk / "Data/files.txt", "Data/System/gamecontrollerdb.txt\nData/asset.bin\n");
        Write(apk / "Data/content.sha256", std::string(64, contentId));
    };

    const fs::path root = AndroidAssetExtractionRoot(internal);
    installApk("v1 bytes", 'a');
    ExtractAndroidAssets(root, sdlAndroidRead);
    Check(Read(root / "Data/asset.bin") == "v1 bytes", "Android first-launch extraction failed");
    Check(!fs::exists(internal / "Data"), "extraction shadows the APK's relative Data/ paths");
    installApk("v2 bytes", 'b');	// app update: same version name, new packaged bytes
    ExtractAndroidAssets(root, sdlAndroidRead);
    Check(Read(root / "Data/asset.bin") == "v2 bytes", "app update extracted stale internal-storage copies");
    Check(Read(root / "Data/.asset-content") == std::string(64, 'b'), "app update did not record the new content");

    // Control: extracting straight into <pref>/Data shadows the APK, so the
    // update re-extracts the old copy under the new identity. If this stops
    // reproducing, the lookup model above no longer matches SDL.
    fs::remove_all(internal);
    installApk("v1 bytes", 'a');
    ExtractAndroidAssets(internal, sdlAndroidRead);
    installApk("v2 bytes", 'b');
    ExtractAndroidAssets(internal, sdlAndroidRead);
    Check(Read(internal / "Data/asset.bin") == "v1 bytes", "lookup model no longer reproduces internal-storage shadowing");
}

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "scratch directory required");
        fs::current_path(argv[1]);
        const auto destination = fs::current_path() / "installed";
        Write("Data/System/gamecontrollerdb.txt", "controllers");
        Write("Data/asset.bin", "old bytes");
        Write("Data/files.txt", "Data/System/gamecontrollerdb.txt\nData/asset.bin\n");
        Write("Data/content.sha256", std::string(64, 'a'));
        ExtractAndroidAssets(destination);
        Check(Read(destination / "Data/asset.bin") == "old bytes", "initial extraction failed");
        Write(destination / "Data/retained", "same content ID");
        ExtractAndroidAssets(destination);
        Check(fs::exists(destination / "Data/retained"), "same-content launch unnecessarily extracted");

        // A damaged installed marker must be repaired even without an APK update.
        fs::remove(destination / "Data/.asset-content");
        fs::create_directory(destination / "Data/.asset-content");
        Write(destination / "Data/asset.bin", "damaged bytes");
        ExtractAndroidAssets(destination);
        Check(Read(destination / "Data/asset.bin") == "old bytes", "unreadable marker prevented repair");
        Check(Read(destination / "Data/.asset-content") == std::string(64, 'a'), "marker was not repaired");

        // Marketing version never changes: only the packaged bytes/content ID do.
        Write("Data/asset.bin", "new bytes");
        Write("Data/content.sha256", std::string(64, 'b'));
        fs::remove("Data/System/gamecontrollerdb.txt");
        bool failed = false;
        try { ExtractAndroidAssets(destination); } catch (const std::exception&) { failed = true; }
        Check(failed, "incomplete extraction unexpectedly succeeded");
        Check(Read(destination / "Data/asset.bin") == "old bytes", "failure lost old installation");
        Check(Read(destination / "Data/.asset-content") == std::string(64, 'a'), "failure marked new assets current");
        Write("Data/System/gamecontrollerdb.txt", "controllers");
        ExtractAndroidAssets(destination);
        Check(Read(destination / "Data/asset.bin") == "new bytes", "same-version update left stale bytes");
        Check(!fs::exists(destination / "Data/retained"), "update retained deleted assets");

        fs::rename(destination / "Data", destination / "Data.old");
        ExtractAndroidAssets(destination);
        Check(Read(destination / "Data/asset.bin") == "new bytes", "interrupted swap not recovered");

        Write(destination / "Data.old/asset.bin", "stale backup");
        Write(destination / "Data.new/asset.bin", "abandoned staging");
        ExtractAndroidAssets(destination);
        Check(!fs::exists(destination / "Data.old"), "completed swap retained old backup");
        Check(!fs::exists(destination / "Data.new"), "current assets retained abandoned staging");

        Write("Data/content.sha256", std::string(64, 'c'));
        Write("Data/files.txt", "Data/../../outside\n");
        failed = false;
        try { ExtractAndroidAssets(destination); } catch (const std::exception&) { failed = true; }
        Check(failed, "unsafe manifest accepted");
        Check(Read(destination / "Data/asset.bin") == "new bytes", "unsafe manifest lost installed data");

        TestAndroidInternalStorageLookup(fs::current_path());
        std::cout << "Asset extraction tests passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
