#include "StateStore.h"
#include "Paths.h"
#include <QSaveFile>

#include <cmath>
#include <fstream>

namespace {
using Json = nlohmann::json;
constexpr size_t settingsLimit = 1024 * 1024;

std::optional<int> coordinate(const Json& record, const char* key)
{
    const auto field = record.find(key);
    if (field == record.end() || !field->is_number_integer()) return std::nullopt;
    const auto number = field->get<double>();
    if (std::abs(number) >= 100000) return std::nullopt;
    return static_cast<int>(number);
}

std::optional<WindowState> readWindow(const Json& record)
{
    const auto x = coordinate(record, "x");
    const auto y = coordinate(record, "y");
    if (!x || !y) return std::nullopt;

    WindowState placement{{*x, *y}, std::nullopt, false};
    const auto width = coordinate(record, "width");
    const auto height = coordinate(record, "height");
    if (width && height && *width > 0 && *height > 0) placement.size = QSize(*width, *height);
    const auto maximized = record.find("maximized");
    placement.maximized = maximized != record.end() && maximized->is_boolean() && maximized->get<bool>();
    return placement;
}
}

StateStore::StateStore(std::filesystem::path file) : file(std::move(file)) {}

void StateStore::load()
{
    entries = Json::object();
    std::error_code error;
    if (std::filesystem::file_size(file, error) <= settingsLimit && !error) {
        std::ifstream stream(file);
        auto parsed = Json::parse(stream, nullptr, false);
        if (parsed.is_object()) entries = std::move(parsed);
    }
    for (const auto key : {"values", "widgetValues", "widgetTopmost", "windows"}) {
        if (!entries[key].is_object()) entries[key] = Json::object();
    }
    const auto active = entries.find("widgets");
    if (active == entries.end() || !active->is_array()) return;
    for (const auto& item : *active) {
        const auto id = item.find("id");
        if (id == item.end() || !id->is_string()) continue;
        const auto& key = id->get_ref<const std::string&>();
        if (key.empty() || key == "hub" || window(key)) continue;
        if (const auto placement = readWindow(item)) rememberWindow(key, *placement);
    }
}

bool StateStore::save() const
{
    auto snapshot = entries;
    const auto active = snapshot.find("widgets");
    if (active != snapshot.end() && active->is_array()) {
        for (auto& item : *active) {
            const auto id = item.find("id");
            if (id == item.end() || !id->is_string()) continue;
            if (const auto placement = window(id->get_ref<const std::string&>())) {
                item["x"] = placement->position.x();
                item["y"] = placement->position.y();
            }
        }
    }
    const auto body = snapshot.dump(2);
    if (body.size() > settingsLimit) return false;

    QSaveFile output(qpath(file));
    if (!output.open(QIODevice::WriteOnly)) return false;
    return output.write(body.data(), static_cast<qint64>(body.size())) == static_cast<qint64>(body.size())
        && output.commit();
}

const Json& StateStore::value(const char* key) const
{
    static const Json missing;
    const auto found = entries.find(key);
    return found != entries.end() ? *found : missing;
}

Json& StateStore::value(const char* key)
{
    return entries[key];
}

std::optional<WindowState> StateStore::window(const std::string& key) const
{
    const auto& windows = value("windows");
    const auto found = windows.find(key);
    return found != windows.end() ? readWindow(*found) : std::nullopt;
}

void StateStore::rememberWindow(const std::string& key, const WindowState& placement)
{
    Json record{{"x", placement.position.x()}, {"y", placement.position.y()}};
    if (placement.size) {
        record["width"] = placement.size->width();
        record["height"] = placement.size->height();
    }
    if (placement.maximized) record["maximized"] = true;
    entries["windows"][key] = std::move(record);
}
