#pragma once

#include "Paths.h"
#include "WidgetLayout.h"
#include <QByteArray>
#include <QFileInfo>
#include <QSize>
#include <json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <vector>

namespace files = std::filesystem;
using Json = nlohmann::json;

struct Package {
    files::path directory;
    std::string entry;
    Json card;
    QSize widgetSize;
};

inline bool plainPath(const files::path& path)
{
    const QFileInfo info(qpath(path));
    return info.exists() && !info.isSymLink() && !info.isJunction();
}

inline bool portablePath(const std::string& value)
{
    static const std::regex pattern(R"([A-Za-z0-9_-][A-Za-z0-9_.-]*(/[A-Za-z0-9_-][A-Za-z0-9_.-]*)*)");
    return std::regex_match(value, pattern);
}

inline bool validFontValue(const std::string& value)
{
    if (value.size() > 160) return false;
    for (const char ch : value) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20 || ch == ';' || ch == '{' || ch == '}' || ch == '<' || ch == '>') return false;
    }
    return true;
}

inline bool validValue(const Json& setting, const Json& value)
{
    const auto type = setting.value("type", "");
    if (type == "boolean") return value.is_boolean();
    if (type == "color") {
        static const std::regex color("#[A-Fa-f0-9]{6}");
        return value.is_string() && std::regex_match(value.get_ref<const std::string&>(), color);
    }
    if (type == "number") {
        if (!value.is_number()) return false;
        const double number = value.get<double>();
        return std::isfinite(number) && number >= setting.at("min").get<double>()
            && number <= setting.at("max").get<double>();
    }
    if (type == "select") {
        const auto& options = setting.at("options");
        return value.is_string() && std::any_of(options.begin(), options.end(),
            [&](const Json& option) { return option.at("value") == value; });
    }
    if (type == "font") {
        return value.is_string() && validFontValue(value.get_ref<const std::string&>());
    }
    return false;
}

inline bool validSettings(const Json& settings)
{
    if (!settings.is_array() || settings.size() > 64) return false;
    static const std::regex keyPattern("[A-Za-z][A-Za-z0-9_]*");
    std::vector<std::string> keys;
    for (const auto& setting : settings) {
        const auto key = setting.at("key").get<std::string>();
        if (!std::regex_match(key, keyPattern) || !setting.at("label").is_string()
            || std::find(keys.begin(), keys.end(), key) != keys.end()) return false;
        keys.push_back(key);
        const auto type = setting.at("type").get<std::string>();
        if (type == "number" && (!setting.at("step").is_number()
            || !std::isfinite(setting.at("step").get<double>()) || setting.at("step").get<double>() <= 0)) return false;
        if (type == "select") {
            const auto& options = setting.at("options");
            if (!options.is_array() || options.empty()) return false;
            std::vector<std::string> values;
            for (const auto& option : options) {
                const auto value = option.at("value").get<std::string>();
                if (!option.at("label").is_string()
                    || std::find(values.begin(), values.end(), value) != values.end()) return false;
                values.push_back(value);
            }
        }
        if (type == "font" && setting.contains("options")) {
            const auto& options = setting.at("options");
            if (!options.is_array()) return false;
            std::vector<std::string> values;
            for (const auto& option : options) {
                const auto value = option.at("value").get<std::string>();
                if (!option.at("label").is_string() || !validFontValue(value)
                    || std::find(values.begin(), values.end(), value) != values.end()) return false;
                values.push_back(value);
            }
        }
        if (!validValue(setting, setting.at("default"))) return false;
    }
    std::map<std::string,std::string> parents;
    for (const auto& setting : settings) {
        const auto parent = setting.find("parent");
        if (parent == setting.end()) continue;
        if (!parent->is_string()) return false;
        const auto key = setting.at("key").get<std::string>(), owner = parent->get<std::string>();
        if (key == owner || std::find(keys.begin(),keys.end(),owner) == keys.end()) return false;
        parents[key] = owner;
    }
    for (const auto& key : keys) {
        std::vector<std::string> visited;
        auto next = key;
        while (parents.count(next)) {
            if (std::find(visited.begin(),visited.end(),next) != visited.end()) return false;
            visited.push_back(next); next = parents.at(next);
        }
    }
    return true;
}

inline std::string coverImage(const files::path& directory, const Json& manifest)
{
    const auto thumbnail = manifest.find("thumbnail");
    if (thumbnail == manifest.end() || !thumbnail->is_string()) return {};
    const auto name = thumbnail->get<std::string>();
    if (!portablePath(name)) return {};
    const auto path = directory / name;
    const auto extension = path.extension().string();
    const char* mime = extension == ".png" ? "image/png" :
        extension == ".webp" ? "image/webp" :
        extension == ".jpg" || extension == ".jpeg" ? "image/jpeg" : nullptr;
    std::error_code error;
    const auto size = files::file_size(path, error);
    if (!mime || error || !size || size > 256 * 1024) return {};
    std::ifstream stream(path, std::ios::binary);
    std::string bytes(static_cast<size_t>(size), '\0');
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(size))) return {};
    const auto encoded = QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())).toBase64().toStdString();
    return std::string("data:") + mime + ";base64," + encoded;
}

inline void scanPackages(const files::path& root, std::vector<Package>& packages, bool widgets = false)
{
    if (!plainPath(root)) return;
    try {
        for (const auto& candidate : files::directory_iterator(root)) {
            try {
                const auto& directory = candidate.path();
                if (!candidate.is_directory() || !plainPath(directory)) continue;
                bool safe = true;
                for (const auto& file : files::recursive_directory_iterator(directory)) {
                    if (!plainPath(file.path())) { safe = false; break; }
                }
                const auto manifestPath = directory / (widgets ? "widget.json" : "wallpaper.json");
                if (!safe || !files::is_regular_file(manifestPath) || files::file_size(manifestPath) > 64 * 1024) continue;
                std::ifstream stream(manifestPath);
                const auto manifest = Json::parse(stream);
                const auto id = manifest.at("id").get<std::string>();
                const auto entry = manifest.at("entry").get<std::string>();
                static const std::regex idPattern("[a-z0-9-]+(\\.[a-z0-9-]+)+");
                if (manifest.at("schemaVersion") != 1 || manifest.at("bridgeVersion") != 1
                    || !std::regex_match(id, idPattern) || !portablePath(entry)
                    || files::path(entry).extension() != ".html" || !files::is_regular_file(directory / entry)
                    || !manifest.at("name").is_string()) continue;
                if (std::any_of(packages.begin(), packages.end(),
                                [&](const Package& package) { return package.card.at("id") == id; })) continue;
                Json card{{"id", id}, {"name", manifest.at("name")},
                          {"cover", coverImage(directory, manifest)}};
                QSize widgetSize;
                const auto settings = manifest.find("settings");
                if (widgets) {
                    const auto& size = manifest.at("size");
                    const auto& width = size.at("width");
                    const auto& height = size.at("height");
                    if (!width.is_number_integer() || !height.is_number_integer()) continue;
                    const auto w = width.get<double>(), h = height.get<double>();
                    if (w < widgetMinimumWidth || w > widgetMaximumWidth || h < widgetMinimumHeight || h > widgetMaximumHeight) continue;
                    widgetSize = QSize(static_cast<int>(w), static_cast<int>(h));
                }
                if (settings == manifest.end()) {
                    if (!widgets) continue;
                    card["settings"] = Json::array();
                } else {
                    if (!validSettings(*settings)) continue;
                    card["settings"] = *settings;
                }
                if (widgets) {
                    if (manifest.contains("media")) {
                        if (!manifest["media"].is_boolean()) continue;
                        card["media"] = manifest["media"];
                    }
                    if (manifest.contains("sizeProfiles")) {
                        if (!validWidgetSizeProfiles(manifest["sizeProfiles"],card["settings"])) continue;
                        card["sizeProfiles"] = manifest["sizeProfiles"];
                    }
                }
                const auto copyOptionalText = [&](const char* field, size_t limit) {
                    const auto it = manifest.find(field);
                    if (it == manifest.end() || !it->is_string()) return;
                    const auto text = QString::fromStdString(it->get<std::string>()).trimmed();
                    if (!text.isEmpty()) card[field] = text.left(static_cast<qsizetype>(limit)).toStdString();
                };
                copyOptionalText("version", 64);
                copyOptionalText("author", 128);
                copyOptionalText("description", 1024);
                packages.push_back({directory, entry, std::move(card), widgetSize});
            } catch (const Json::exception&) {
                continue;
            } catch (const files::filesystem_error&) {
                continue;
            }
        }
    } catch (const files::filesystem_error&) {
        return;
    }
}
