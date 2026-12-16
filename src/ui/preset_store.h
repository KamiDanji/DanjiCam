// Danji Cam — Persistent JSON storage for user VFX presets (FR-13). Owner: Antigravity.
#pragma once

#include <danji/core/types.h>
#include <danji/gesture/gesture.h>
#include <danji/vfx/effect.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace danji::ui {

struct StoredPreset {
    std::string     id;
    std::string     name;
    std::string     description;
    vfx::LayerStack stack;
};

// Default location under %LOCALAPPDATA%\DanjiCam\presets.json (via QStandardPaths).
[[nodiscard]] std::filesystem::path defaultPresetStorePath();

// Loads user presets from a JSON file. A missing file returns an empty vector.
[[nodiscard]] Result<std::vector<StoredPreset>> loadPresetsFromFile(
    const std::filesystem::path& path);

// Atomically writes user presets to a JSON file (temp file + rename).
[[nodiscard]] Result<void> savePresetsToFile(const std::filesystem::path&   path,
                                             const std::vector<StoredPreset>& presets);

// Exports a single preset to a standalone JSON file.
[[nodiscard]] Result<void> exportPresetToFile(const std::filesystem::path& path,
                                              const StoredPreset&          preset);

// Imports a single preset from a standalone preset JSON file (or first entry of a bundle).
[[nodiscard]] Result<StoredPreset> importPresetFromFile(const std::filesystem::path& path);

struct StoredAsset {
    std::string id;
    std::string name;
    std::string format;
    std::string dimensions;
    std::string filePath;
    int         sizeKb = 0;
};

// Loads persisted gesture mappings. Missing file returns std::nullopt (keep engine defaults).
[[nodiscard]] Result<std::optional<std::vector<gesture::GestureMapping>>> loadGestureMappingsFromFile(
    const std::filesystem::path& path);
[[nodiscard]] Result<void> saveGestureMappingsToFile(
    const std::filesystem::path& path, const std::vector<gesture::GestureMapping>& mappings);

// Loads persisted user custom assets. Missing file returns an empty vector.
[[nodiscard]] Result<std::vector<StoredAsset>> loadAssetsFromFile(const std::filesystem::path& path);
[[nodiscard]] Result<void> saveAssetsToFile(const std::filesystem::path&    path,
                                            const std::vector<StoredAsset>& assets);

}  // namespace danji::ui
