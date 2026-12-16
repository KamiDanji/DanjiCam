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

Result<std::optional<std::vector<gesture::GestureMapping>>> loadGestureMappingsFromFile(
    const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return std::optional<std::vector<gesture::GestureMapping>>{std::nullopt};
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::unexpected(Error{ErrorCode::Platform, "Unable to open gesture mappings file."});
    }

    const json doc = json::parse(ifs, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object() || doc.value("version", 0) != kPresetSchemaVersion) {
        return std::unexpected(
            Error{ErrorCode::InvalidArgument, "Gesture mappings JSON is malformed or unsupported."});
    }

    std::vector<gesture::GestureMapping> out;
    if (doc.contains("mappings") && doc["mappings"].is_array()) {
        for (const auto& mj : doc["mappings"]) {
            if (!mj.is_object() || !mj.contains("gesture") || !mj["gesture"].is_string() ||
                !mj.contains("actionType") || !mj["actionType"].is_string()) {
                continue;
            }
            gesture::GestureMapping m;
            m.gesture.value = mj["gesture"].get<std::string>();
            const std::string ph = mj.value("phase", std::string{"Begin"});
            if (ph == "Hold") m.phase = gesture::GesturePhase::Hold;
            else if (ph == "End") m.phase = gesture::GesturePhase::End;
            else m.phase = gesture::GesturePhase::Begin;

            m.minConfidence = std::clamp(mj.value("minConfidence", 0.75f), 0.1f, 1.0f);
            m.cooldown = std::chrono::milliseconds(std::clamp(mj.value("cooldownMs", 600), 0, 10000));

            const std::string act    = mj["actionType"].get<std::string>();
            const std::string target = mj.value("targetId", std::string{});
            // ADR-0010: only canonical allowed actions are accepted (never EmergencyClean).
            if (act == "TriggerEffect") {
                m.action = gesture::TriggerEffect{.layerId = target};
            } else if (act == "ToggleLayer") {
                m.action = gesture::ToggleLayer{.layerId = target};
            } else if (act == "Disappear") {
                m.action = gesture::Disappear{};
            } else if (act == "Reappear") {
                m.action = gesture::Reappear{};
            } else if (act == "SwitchPreset") {
                m.action = gesture::SwitchPreset{.presetId = target};
            } else if (act == "SetLayerParam") {
                m.action = gesture::SetLayerParam{
                    .layerId = target,
                    .param   = mj.value("param", std::string{}),
                    .value   = mj.value("value", 0.0f),
                };
            } else {
                continue;
            }
            out.push_back(std::move(m));
        }
    }
    return std::optional<std::vector<gesture::GestureMapping>>{std::move(out)};
}

Result<void> saveGestureMappingsToFile(const std::filesystem::path&              path,
                                       const std::vector<gesture::GestureMapping>& mappings) {
    if (path.empty()) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "Gesture store path is empty."});
    }
    json arr = json::array();
    for (const auto& m : mappings) {
        std::string ph = "Begin";
        if (m.phase == gesture::GesturePhase::Hold) ph = "Hold";
        else if (m.phase == gesture::GesturePhase::End) ph = "End";

        json row{
            {"gesture", m.gesture.value},
            {"phase", ph},
            {"minConfidence", m.minConfidence},
            {"cooldownMs",
             static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(m.cooldown).count())},
        };
        if (const auto* trig = std::get_if<gesture::TriggerEffect>(&m.action)) {
            row["actionType"] = "TriggerEffect";
            row["targetId"]   = trig->layerId;
        } else if (const auto* tog = std::get_if<gesture::ToggleLayer>(&m.action)) {
            row["actionType"] = "ToggleLayer";
            row["targetId"]   = tog->layerId;
        } else if (std::holds_alternative<gesture::Disappear>(m.action)) {
            row["actionType"] = "Disappear";
        } else if (std::holds_alternative<gesture::Reappear>(m.action)) {
            row["actionType"] = "Reappear";
        } else if (const auto* sw = std::get_if<gesture::SwitchPreset>(&m.action)) {
            row["actionType"] = "SwitchPreset";
            row["targetId"]   = sw->presetId;
        } else if (const auto* sp = std::get_if<gesture::SetLayerParam>(&m.action)) {
            row["actionType"] = "SetLayerParam";
            row["targetId"]   = sp->layerId;
            row["param"]      = sp->param;
            row["value"]      = sp->value;
        }
        arr.push_back(std::move(row));
    }
    const json doc{
        {"version", kPresetSchemaVersion},
        {"mappings", std::move(arr)},
    };
    return writeJsonAtomically(path, doc);
}

Result<std::vector<StoredAsset>> loadAssetsFromFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(path, ec)) {
        return std::vector<StoredAsset>{};
    }
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::unexpected(Error{ErrorCode::Platform, "Unable to open assets store file."});
    }
    const json doc = json::parse(ifs, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded() || !doc.is_object() || doc.value("version", 0) != kPresetSchemaVersion) {
        return std::unexpected(
            Error{ErrorCode::InvalidArgument, "Assets store JSON is malformed or unsupported."});
    }

    std::vector<StoredAsset> out;
    if (doc.contains("assets") && doc["assets"].is_array()) {
        for (const auto& aj : doc["assets"]) {
            if (!aj.is_object() || !aj.contains("filePath") || !aj["filePath"].is_string()) continue;
            StoredAsset a;
            a.id         = aj.value("id", std::string{});
            a.name       = aj.value("name", std::string{});
            a.format     = aj.value("format", std::string{});
            a.dimensions = aj.value("dimensions", std::string{});
            a.filePath   = aj["filePath"].get<std::string>();
            a.sizeKb     = aj.value("sizeKb", 0);
            out.push_back(std::move(a));
        }
    }
    return out;
}

Result<void> saveAssetsToFile(const std::filesystem::path&    path,
                              const std::vector<StoredAsset>& assets) {
    if (path.empty()) {
        return std::unexpected(Error{ErrorCode::InvalidArgument, "Assets store path is empty."});
    }
    json arr = json::array();
    for (const auto& a : assets) {
        arr.push_back(json{
            {"id", a.id},
            {"name", a.name},
            {"format", a.format},
            {"dimensions", a.dimensions},
            {"filePath", a.filePath},
            {"sizeKb", a.sizeKb},
        });
    }
    const json doc{
        {"version", kPresetSchemaVersion},
        {"assets", std::move(arr)},
    };
    return writeJsonAtomically(path, doc);
}

}  // namespace danji::ui
