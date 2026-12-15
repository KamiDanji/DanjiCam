// Danji Cam — Persistent JSON storage for user VFX presets (FR-13). Owner: Antigravity.
#include "preset_store.h"

#include <QDir>
#include <QStandardPaths>
#include <QString>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <string_view>

namespace danji::ui {
namespace {

using json = nlohmann::json;

constexpr int kPresetSchemaVersion = 1;

std::string blendModeToJson(vfx::BlendMode mode) {
    switch (mode) {
        case vfx::BlendMode::Normal: return "Normal";
        case vfx::BlendMode::Add: return "Add";
        case vfx::BlendMode::Screen: return "Screen";
        case vfx::BlendMode::Multiply: return "Multiply";
        case vfx::BlendMode::Overlay: return "Overlay";
    }
    return "Normal";
}

vfx::BlendMode blendModeFromJson(std::string_view s) {
    if (s == "Add") return vfx::BlendMode::Add;
    if (s == "Screen") return vfx::BlendMode::Screen;
    if (s == "Multiply") return vfx::BlendMode::Multiply;
    if (s == "Overlay") return vfx::BlendMode::Overlay;
    return vfx::BlendMode::Normal;
}

std::string anchorKindToJson(vfx::AnchorKind kind) {
    switch (kind) {
        case vfx::AnchorKind::Screen: return "Screen";
        case vfx::AnchorKind::BodyJoint: return "BodyJoint";
        case vfx::AnchorKind::Face: return "Face";
        case vfx::AnchorKind::LeftHand: return "LeftHand";
        case vfx::AnchorKind::RightHand: return "RightHand";
        case vfx::AnchorKind::Silhouette: return "Silhouette";
    }
    return "Screen";
}

vfx::AnchorKind anchorKindFromJson(std::string_view s) {
    if (s == "BodyJoint") return vfx::AnchorKind::BodyJoint;
    if (s == "Face") return vfx::AnchorKind::Face;
    if (s == "LeftHand") return vfx::AnchorKind::LeftHand;
    if (s == "RightHand") return vfx::AnchorKind::RightHand;
    if (s == "Silhouette") return vfx::AnchorKind::Silhouette;
    return vfx::AnchorKind::Screen;
}

json paramValueToJson(const vfx::ParamValue& val) {
    if (const auto* b = std::get_if<bool>(&val)) {
        return json{{"type", "bool"}, {"value", *b}};
    }
    if (const auto* i = std::get_if<std::int32_t>(&val)) {
        return json{{"type", "int"}, {"value", *i}};
    }
    if (const auto* f = std::get_if<float>(&val)) {
        return json{{"type", "float"}, {"value", *f}};
    }
    if (const auto* v2 = std::get_if<std::array<float, 2>>(&val)) {
        return json{{"type", "vec2"}, {"value", json::array({(*v2)[0], (*v2)[1]})}};
    }
    if (const auto* c = std::get_if<std::array<float, 4>>(&val)) {
        return json{{"type", "color"},
                    {"value", json::array({(*c)[0], (*c)[1], (*c)[2], (*c)[3]})}};
    }
    if (const auto* s = std::get_if<std::string>(&val)) {
        return json{{"type", "string"}, {"value", *s}};
    }
    return json{{"type", "float"}, {"value", 0.0f}};
}

std::optional<vfx::ParamValue> paramValueFromJson(const json& j) {
    if (!j.is_object() || !j.contains("type") || !j.contains("value") || !j["type"].is_string()) {
        return std::nullopt;
    }
    const std::string type = j["type"].get<std::string>();
    const auto&       val  = j["value"];
    if (type == "bool" && val.is_boolean()) {
        return vfx::ParamValue{val.get<bool>()};
    }
    if (type == "int" && val.is_number_integer()) {
        return vfx::ParamValue{val.get<std::int32_t>()};
    }
    if (type == "float" && val.is_number()) {
        return vfx::ParamValue{val.get<float>()};
    }
    if (type == "vec2" && val.is_array() && val.size() == 2 && val[0].is_number() &&
        val[1].is_number()) {
        return vfx::ParamValue{std::array<float, 2>{val[0].get<float>(), val[1].get<float>()}};
    }
    if (type == "color" && val.is_array() && val.size() == 4 && val[0].is_number() &&
        val[1].is_number() && val[2].is_number() && val[3].is_number()) {
        return vfx::ParamValue{std::array<float, 4>{val[0].get<float>(), val[1].get<float>(),
                                                    val[2].get<float>(), val[3].get<float>()}};
    }
    if (type == "string" && val.is_string()) {
        return vfx::ParamValue{val.get<std::string>()};
    }
    return std::nullopt;
}

json layerToJson(const vfx::Layer& layer) {
    json params = json::object();
    for (const auto& [key, val] : layer.params) {
        params[key] = paramValueToJson(val);
    }
    return json{
        {"id", layer.id},
        {"effectType", layer.effectType},
        {"enabled", layer.enabled},
        {"opacity", layer.opacity},
        {"blend", blendModeToJson(layer.blend)},
        {"anchor",
         json{
             {"kind", anchorKindToJson(layer.anchor.kind)},
             {"index", layer.anchor.index},
         }},
        {"params", std::move(params)},
    };
}

std::optional<vfx::Layer> layerFromJson(const json& j) {
    if (!j.is_object() || !j.contains("effectType") || !j["effectType"].is_string()) {
        return std::nullopt;
    }
    vfx::Layer layer;
    layer.id         = j.value("id", std::string{});
    layer.effectType = j["effectType"].get<std::string>();
    layer.enabled    = j.value("enabled", true);
    layer.opacity    = std::clamp(j.value("opacity", 1.0f), 0.0f, 1.0f);
    layer.blend      = blendModeFromJson(j.value("blend", std::string{"Normal"}));

    if (j.contains("anchor") && j["anchor"].is_object()) {
        const auto& a     = j["anchor"];
        layer.anchor.kind = anchorKindFromJson(a.value("kind", std::string{"Screen"}));
        layer.anchor.index =
            static_cast<std::uint8_t>(std::clamp(a.value("index", 0), 0, 255));
    }

    if (j.contains("params") && j["params"].is_object()) {
        for (const auto& [key, val] : j["params"].items()) {
            if (auto parsed = paramValueFromJson(val)) {
                layer.params.emplace(key, std::move(*parsed));
            }
        }
    }
    return layer;
}

json presetToJson(const StoredPreset& preset) {
    json layers = json::array();
    for (const auto& l : preset.stack.layers) {
        layers.push_back(layerToJson(l));
    }
    return json{
        {"id", preset.id},
        {"name", preset.name},
        {"description", preset.description},
        {"layers", std::move(layers)},
    };
}

std::optional<StoredPreset> presetFromJson(const json& j) {
    if (!j.is_object() || !j.contains("name") || !j["name"].is_string()) {
        return std::nullopt;
    }
    StoredPreset preset;
    preset.id          = j.value("id", std::string{});
    preset.name        = j["name"].get<std::string>();
    preset.description = j.value("description", std::string{});

    if (j.contains("layers") && j["layers"].is_array()) {
        for (const auto& lj : j["layers"]) {
            if (auto layer = layerFromJson(lj)) {
                preset.stack.layers.push_back(std::move(*layer));
            }
        }
    }
    return preset;
}

Result<void> writeJsonAtomically(const std::filesystem::path& path, const json& doc) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return std::unexpected(
                Error{ErrorCode::Platform, "Failed to create preset directory: " + ec.message()});
        }
    }

    std::filesystem::path tmpPath = path;
    tmpPath += ".tmp";

    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return std::unexpected(
                Error{ErrorCode::Platform, "Failed to open temporary preset file for writing."});
        }
        const std::string dumped = doc.dump(2);
        ofs.write(dumped.data(), static_cast<std::streamsize>(dumped.size()));
        ofs.flush();
        if (!ofs.good()) {
            return std::unexpected(Error{ErrorCode::Platform, "Failed while writing preset JSON."});
        }
    }

    std::filesystem::rename(tmpPath, path, ec);
    if (ec) {
        // On Windows, rename fails if target already exists on some filesystems; remove and retry.
        std::error_code rmEc;
        std::filesystem::remove(path, rmEc);
        ec.clear();
        std::filesystem::rename(tmpPath, path, ec);
        if (ec) {
            std::filesystem::remove(tmpPath, rmEc);
            return std::unexpected(
                Error{ErrorCode::Platform, "Failed to finalize preset file: " + ec.message()});
        }
    }
    return {};
}

}  // namespace

std::filesystem::path defaultPresetStorePath() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.danjicam");
    }
    const std::filesystem::path dir(base.toStdWString());
    return dir / "presets.json";
}

Result<std::vector<StoredPreset>> loadPresetsFromFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return std::vector<StoredPreset>{};
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::unexpected(Error{ErrorCode::Platform, "Unable to open preset store file."});
    }

    const json doc = json::parse(ifs, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "Preset store JSON is malformed."});
    }

    const int version = doc.value("version", 0);
    if (version != kPresetSchemaVersion) {
        return std::unexpected(
            Error{ErrorCode::InvalidArgument, "Unsupported preset store schema version."});
    }

    std::vector<StoredPreset> result;
    if (doc.contains("presets") && doc["presets"].is_array()) {
        for (const auto& pj : doc["presets"]) {
            if (auto p = presetFromJson(pj)) {
                result.push_back(std::move(*p));
            }
        }
    }
    return result;
}

Result<void> savePresetsToFile(const std::filesystem::path&   path,
                               const std::vector<StoredPreset>& presets) {
    if (path.empty()) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "Preset store path is empty."});
    }
    json arr = json::array();
    for (const auto& p : presets) {
        arr.push_back(presetToJson(p));
    }
    const json doc{
        {"version", kPresetSchemaVersion},
        {"presets", std::move(arr)},
    };
    return writeJsonAtomically(path, doc);
}

Result<void> exportPresetToFile(const std::filesystem::path& path, const StoredPreset& preset) {
    if (path.empty()) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "Export path is empty."});
    }
    const json doc{
        {"version", kPresetSchemaVersion},
        {"preset", presetToJson(preset)},
    };
    return writeJsonAtomically(path, doc);
}

Result<StoredPreset> importPresetFromFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return std::unexpected(Error{ErrorCode::NotFound, "Preset file not found."});
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::unexpected(Error{ErrorCode::Platform, "Unable to open preset file."});
    }

    const json doc = json::parse(ifs, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object()) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "Preset JSON is malformed."});
    }

    if (doc.contains("version") && doc.value("version", 0) != kPresetSchemaVersion) {
        return std::unexpected(
            Error{ErrorCode::InvalidArgument, "Unsupported preset schema version."});
    }

    if (doc.contains("preset")) {
        if (auto p = presetFromJson(doc["preset"])) {
            return *p;
        }
    } else if (doc.contains("presets") && doc["presets"].is_array() && !doc["presets"].empty()) {
        if (auto p = presetFromJson(doc["presets"][0])) {
            return *p;
        }
    } else if (auto p = presetFromJson(doc)) {
        return *p;
    }

    return std::unexpected(
        Error{ErrorCode::InvalidArgument, "Preset file does not contain a valid preset."});
}

}  // namespace danji::ui
